/* Included only by the 3DS audio backend. The producer owns the routes.
 * The callback reads only immutable bank data and submitted block copies. */
#include "native_direct_sfx.h"
#include "native_dsp_adpcm.h"
#define FIRST_DIRECT (CHANNELS - DIRECT_VOICES)
static int direct_reverb;
static char direct_path[512];
static DirectRow *direct_bank;
static unsigned char *direct_bytes;
static struct DirectBlock controls[BUFFERS];
static uint32_t direct_block_id[BUFFERS], direct_sequence;
static unsigned direct_recovered;
static struct DirectRoute {
  const void *env;
  unsigned row, serial;
  int started;
} routes[DIRECT_VOICES];
static unsigned serial, playing[DIRECT_VOICES], direct_starts, music_starts;
static unsigned direct_submitted, direct_loops, direct_stops, direct_fallbacks;
static struct DirectControl last_control[DIRECT_VOICES];
static ndspWaveBuf effects[DIRECT_VOICES][2];
static ndspAdpcmData histories[DIRECT_VOICES][2];

static int mount_direct(void) {
  if (!direct_path[0])
    return 0;
  FILE *f = fopen(direct_path, "rb");
  if (!f)
    return 0;
  uint32_t h[8];
  int ok = fread(h, 1, sizeof h, f) == sizeof h && !memcmp(h, "EOGDSP01", 8) &&
           h[2] == DSP_BANK_ROWS && h[3] > DSP_BANK_ROWS * sizeof(DirectRow) &&
           h[3] <= DSP_BANK_LIMIT;
  unsigned char *data = ok ? linearAlloc(h[3]) : NULL;
  ok = data && fread(data, 1, h[3], f) == h[3] && fgetc(f) == EOF && !ferror(f);
  fclose(f);
  if (!ok) {
    if (data)
      linearFree(data);
    return 0;
  }
  uint32_t hash = 2166136261u;
  for (unsigned i = 0; i < h[3]; i++)
    hash = (hash ^ data[i]) * 16777619u;
  DirectRow *rows = (DirectRow *)data;
  unsigned bytes = 0;
  for (unsigned i = 0; i < DSP_BANK_ROWS; i++) {
    DirectRow r = rows[i];
    if (!r.samples || r.samples > 1000000 || r.offset != bytes ||
        (r.repeats && r.repeats != UINT32_MAX) || r.start > r.end ||
        r.end > r.samples || !!r.repeats != (r.end > r.start)) {
      ok = 0;
      break;
    }
    bytes += NATIVE_DSP_BYTES(r.samples);
    if (bytes != r.loop_offset) {
      ok = 0;
      break;
    }
    bytes += NATIVE_DSP_BYTES(r.end - r.start);
  }
  if (!ok || hash != h[4] ||
      bytes != h[3] - DSP_BANK_ROWS * sizeof(DirectRow)) {
    linearFree(data);
    return 0;
  }
  unsigned char *payload = data + DSP_BANK_ROWS * sizeof(DirectRow);
  for (unsigned i = 0; i < bytes; i += 8)
    if (payload[i] >= 128 || (payload[i] & 15) > 12) {
      linearFree(data);
      return 0;
    }
  DSP_FlushDataCache(data, h[3]);
  direct_bank = rows;
  direct_bytes = payload;
  return 1;
}

int native_direct_candidate(const void *env) {
  if (direct_bank)
    for (unsigned i = 0; i < DIRECT_VOICES; i++)
      if (routes[i].env == env)
        return 1;
  return 0;
}
void native_direct_start(const void *env, uintptr_t address) {
  if (!direct_bank)
    return;
  struct DirectRoute *slot = NULL;
  for (unsigned i = 0; i < DIRECT_VOICES; i++) {
    if (routes[i].env == env)
      routes[i].env = NULL;
    if (!routes[i].env)
      slot = &routes[i];
  }
  if (!address)
    return;
  if (!slot) {
    direct_fallbacks++;
    return;
  }
  if (address >= 0x10000000u)
    address -= 0x10000000u;

  for (unsigned i = 0; i < DSP_BANK_ROWS; i++) {
    const DirectRow *r = &direct_bank[i];
    if (r->address != address)
      continue;
    if (!++serial)
      ++serial;
    *slot = (struct DirectRoute){env, i, serial, 0};
    return;
  }
}

int native_direct_pull(const void *env, unsigned offset, unsigned samples,
                       int dry, int wet, float ratio, float left, float right) {
  if (!direct_bank)
    return 0;
  for (unsigned i = 0; i < DIRECT_VOICES; i++) {
    struct DirectRoute *v = &routes[i];
    if (v->env != env)
      continue;
    struct NativeDspMixJob *job = native_dsp_mix_current();
    if (!v->started && ((wet && !direct_reverb) || !job || !(ratio > 0.f && ratio <= 2.f))) {
      direct_fallbacks++;
      v->env = NULL;
      return 0;
    }
    /* Never fall back to a stale CPU decoder halfway through a sound. */
    if (!job || offset > job->frames - job->offset ||
        samples > job->frames - job->offset - offset)
      return 1;
    if (!v->started) {
      v->started = 1;
      if (direct_bank[v->row].address >= 0x3b87f0)
        music_starts++;
      else
        direct_starts++;
    }
    unsigned start = job->offset + offset;
    unsigned end = start + samples;
    // The envelope provides independent Q15 dry and wet gains. Never
    // reconstruct the wet level by dividing by a possibly silent dry bus.
    const float main_gain = dry * (1.f / 32768.f);
    const float send = direct_reverb ? wet * (1.f / 32768.f) : 0.f;
    struct DirectControl value = {
        v->serial, v->row,
        22050.f * (ratio > 0.f ? (ratio > 2.f ? 2.f : ratio) : 1.f),
        left * main_gain, right * main_gain, left * send, right * send};
    for (unsigned t = start / DIRECT_STEP; t * DIRECT_STEP < end; t++)
      job->direct.tick[t][i] = value;
    return 1;
  }
  return 0;
}

/* Follow the playing main bus, not the producer's several-block lead. */
static void dispatch_direct(void) {
  const struct DirectControl *tick = NULL, *previous = NULL;
  static uint32_t last_block;
  static unsigned last_step;
  uint32_t block = 0;
  unsigned step = 0;
  for (unsigned j = 0; j < BUFFERS; j++) {
    if (waves[0][j].status != NDSP_WBUF_PLAYING)
      continue;
    uint32_t pos = ndspChnGetSamplePos(0);
    if (pos < waves[0][j].nsamples) {
      block = direct_block_id[j];
      step = pos / DIRECT_STEP;
      tick = controls[j].tick[step];
      // The callback can advance by more than one 64-sample control
      // interval. Recover at most one missed attack per idle channel.
      if (step) {
        previous = controls[j].tick[step - 1];
      } else {
        unsigned prior = (j + BUFFERS - 1) % BUFFERS;
        unsigned length = waves[0][prior].nsamples;
        if (length && direct_block_id[prior] + 1u == block)
          previous = controls[prior].tick[(length - 1) / DIRECT_STEP];
      }
    }
    break;
  }
  /* A starved clock must not leave a loop playing indefinitely. Allow
   * transient gaps while libctru retires one block and posts the next. */
  static unsigned idle;
  if (!tick) {
    if (idle < 3) {
      idle++;
      return;
    }
    for (unsigned i = 0; i < DIRECT_VOICES; i++)
      if (playing[i]) {
        ndspChnWaveBufClear(FIRST_DIRECT + i);
        playing[i] = 0;
        direct_stops++;
      }
    return;
  }
  if (!idle && block == last_block && step == last_step)
    return;
  last_block = block;
  last_step = step;
  idle = 0;
  for (unsigned i = 0; i < DIRECT_VOICES; i++) {
    unsigned ch = FIRST_DIRECT + i;
    const struct DirectControl *v = tick + i;
    if (!v->serial && previous && previous[i].serial &&
        previous[i].serial != last_control[i].serial) {
      v = previous + i;
      direct_recovered++;
    }
    int change = playing[i] != v->serial;
    if (change && playing[i]) {
      ndspChnWaveBufClear(ch);
      direct_stops++;
    }
    playing[i] = v->serial;
    if (!v->serial)
      continue;
    if (change || last_control[i].rate != v->rate)
      ndspChnSetRate(ch, v->rate);
    if (change || last_control[i].left != v->left ||
        last_control[i].right != v->right ||
        last_control[i].send_left != v->send_left ||
        last_control[i].send_right != v->send_right) {
      float mix[12] = {v->left, v->right, 0, 0, v->send_left, v->send_right};
      ndspChnSetMix(ch, mix);
    }
    last_control[i] = *v;
    if (!change)
      continue;
    const DirectRow *row = &direct_bank[v->row];
    /* Queue an intro ending at the precise loop boundary. The independent
     * loop has its own zero-history ADPCM stream and authored restart PCM. */
    for (unsigned j = 0; j <= (row->repeats != 0); j++) {
      const unsigned char *data =
          direct_bytes + (j ? row->loop_offset : row->offset);
      histories[i][j] = (ndspAdpcmData){.index = data[0]};
      effects[i][j] = (ndspWaveBuf){.data_vaddr = data,
                                    .nsamples = j ? row->end - row->start
                                                : row->repeats ? row->end
                                                               : row->samples,
                                    .adpcm_data = &histories[i][j],
                                    .looping = j != 0};
      ndspChnWaveBufAdd(ch, &effects[i][j]);
    }
    direct_submitted++;
    direct_loops += row->repeats != 0;
  }
}
