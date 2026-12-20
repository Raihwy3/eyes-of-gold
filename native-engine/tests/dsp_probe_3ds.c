/* Standalone NDSP listening and voice-load test. No game threads or mixer. */
#include "native_dsp_adpcm.h"
#ifndef NATIVE_DSP_HOST_TEST
#include <3ds.h>
#define SD_DIR "sdmc:/3ds/eog-dsp-probe/"
#else
#define SD_DIR ""
#endif
#include <stdio.h>
#include <string.h>

typedef struct {
  u32 address, wave, offset, samples, start, end, repeats, loop_offset;
} Row;
enum { COUNT = 291, CHANNELS = 24 };
static Row rows[COUNT];
static u32 reference_offsets[COUNT];
static u8 *bank, *reference;
static ndspWaveBuf waves[CHANNELS][2];
static ndspAdpcmData context[CHANNELS][2];
static u16 coefs[16];

static int load(void) {
  FILE *f = fopen(SD_DIR "native-audio.dsp", "rb");
  if (!f)
    return 0;
  u32 h[8];
  int ok = fread(h, 1, sizeof h, f) == sizeof h && !memcmp(h, "EOGDSP01", 8) &&
           h[2] == COUNT && h[3] > sizeof rows && h[3] <= 4 * 1024 * 1024;
  if (ok) {
    bank = linearAlloc(h[3]);
    ok = bank && fread(bank, 1, h[3], f) == h[3] && fgetc(f) == EOF &&
         !ferror(f);
  }
  fclose(f);
  if (!ok)
    return 0;
  u32 hash = 2166136261u;
  for (u32 i = 0; i < h[3]; i++)
    hash = (hash ^ bank[i]) * 16777619u;
  if (hash != h[4])
    return 0;
  memcpy(rows, bank, sizeof rows);
  u32 bytes = 0, pcm = 0, loops = 0;
  for (int i = 0; i < COUNT; i++) {
    Row r = rows[i];
    if (!r.samples || r.samples > 1000000 || r.offset != bytes ||
        r.start > r.end || r.end > r.samples ||
        !!r.repeats != (r.end > r.start))
      return 0;
    loops += !!r.repeats;
    bytes += NATIVE_DSP_BYTES(r.samples);
    if (bytes != r.loop_offset)
      return 0;
    bytes += NATIVE_DSP_BYTES(r.end - r.start);
    reference_offsets[i] = pcm;
    pcm += 2 * (r.samples + r.end - r.start);
  }
  if (loops != 75 || bytes != h[3] - sizeof rows || pcm > 16 * 1024 * 1024)
    return 0;
  DSP_FlushDataCache(bank, h[3]);
  f = fopen(SD_DIR "reference.pcm", "rb");
  if (!f)
    return 0;
  reference = linearAlloc(pcm);
  ok = reference && fread(reference, 1, pcm, f) == pcm && fgetc(f) == EOF &&
       !ferror(f);
  fclose(f);
  if (!ok)
    return 0;
  hash = 2166136261u;
  for (u32 i = 0; i < pcm; i++)
    hash = (hash ^ reference[i]) * 16777619u;
  if (hash != h[5])
    return 0;
  DSP_FlushDataCache(reference, pcm);
  return ok;
}

static void stop(void) {
  for (int c = 0; c < CHANNELS; c++)
    ndspChnWaveBufClear(c);
}

static void play(int id, int voices, int pcm, int loop, int rate) {
  stop();
  memset(waves, 0, sizeof waves);
  memset(context, 0, sizeof context);
  int i = id;
  for (int c = 0; c < voices; c++) {
    if (c) {
      do {
        i = (i + 1) % COUNT;
      } while (loop && rows[id].repeats && !rows[i].repeats);
    }
    Row r = rows[i];
    int repeat = loop && r.repeats;
    ndspChnReset(c);
    ndspChnSetFormat(c, pcm ? NDSP_FORMAT_MONO_PCM16 : NDSP_FORMAT_MONO_ADPCM);
    if (!pcm)
      ndspChnSetAdpcmCoefs(c, coefs);
    ndspChnSetRate(c, rate);
    ndspChnSetInterp(c, NDSP_INTERP_LINEAR);
    float gain = 0.65f / voices, mix[12] = {gain, gain};
    ndspChnSetMix(c, mix);
    for (int j = 0; j <= repeat; j++) {
      ndspWaveBuf *w = &waves[c][j];
      w->nsamples = j ? r.end - r.start : repeat ? r.end : r.samples;
      w->looping = j;
      if (pcm)
        w->data_vaddr =
            reference + reference_offsets[i] + (j ? 2 * r.samples : 0);
      else {
        const u8 *src = bank + sizeof rows + (j ? r.loop_offset : r.offset);
        w->data_vaddr = src;
        w->adpcm_data = &context[c][j];
        w->adpcm_data->index = *src;
      }
    }
  }
  for (int c = 0; c < voices; c++) {
    ndspChnWaveBufAdd(c, &waves[c][0]);
    if (waves[c][1].nsamples)
      ndspChnWaveBufAdd(c, &waves[c][1]);
  }
}

#ifndef NATIVE_DSP_HOST_TEST
int main(void) {
  gfxInitDefault();
  consoleInit(GFX_TOP, NULL);
  memcpy(coefs, native_dsp_coefs, sizeof coefs);
  int ready = R_SUCCEEDED(ndspInit());
  int ok = ready && load();
  if (!ok)
    printf("%s\nSTART exits.\n", ready ? "Check bank and reference files."
                                       : "NDSP initialization failed.");
  int id = 0, voices = 1, loop = 1, rate = 22050, pcm = 0, redraw = 1;
  while (aptMainLoop()) {
    hidScanInput();
    u32 k = hidKeysDown();
    if (k & KEY_START)
      break;
    if (ok) {
      if (k & (KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN)) {
        int step = k & (KEY_LEFT | KEY_DOWN) ? -1 : 1;
        do {
          id = (id + COUNT + step) % COUNT;
        } while ((k & (KEY_UP | KEY_DOWN)) && !rows[id].repeats);
      }
      if (k & KEY_X)
        voices = voices == 1 ? 8 : voices == 8 ? 24 : 1;
      if (k & KEY_Y)
        loop = !loop;
      if (k & KEY_R)
        rate = rate == 22050 ? 11025 : 22050;
      if (k & KEY_B)
        stop();
      if (k & (KEY_A | KEY_L)) {
        pcm = !!(k & KEY_L);
        play(id, voices, pcm, loop, rate);
      }
      if (redraw || k) {
        redraw = 0;
        printf("\x1b[2J\x1b[HEyes of Gold | NDSP test\n\n"
               "Wave %d/%d   ROM %08lx\n%lu samples   loop %lu..%lu\n"
               "%d voices   %d Hz   loops %s\nLast mode: %s\n\n"
               "Left/right   select wave\nUp/down      seek looped wave\n"
               "A            DSP-ADPCM\nL            original PCM\n"
               "B            stop\nX            cycle 1/8/24 voices\n"
               "Y            toggle repeating loops\nR            change "
               "rate\nSTART        exit\n",
               id + 1, COUNT, (unsigned long)rows[id].address,
               (unsigned long)rows[id].samples, (unsigned long)rows[id].start,
               (unsigned long)rows[id].end, voices, rate, loop ? "on" : "off",
               pcm ? "PCM" : "ADPCM");
      }
      int active = 0;
      for (int c = 0; c < CHANNELS; c++)
        active += !!ndspChnIsPlaying(c);
      printf("\x1b[20;1HActive channels: %2d", active);
    }
    gfxFlushBuffers();
    gfxSwapBuffers();
    gspWaitForVBlank();
  }
  if (ready) {
    stop();
    ndspExit();
  }
  if (reference)
    linearFree(reference);
  if (bank)
    linearFree(bank);
  gfxExit();
  return 0;
}
#endif
