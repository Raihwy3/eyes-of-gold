#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef struct {
  u16 index;
  short h0, h1;
} ndspAdpcmData;
typedef struct {
  const void *data_vaddr;
  u32 nsamples;
  ndspAdpcmData *adpcm_data;
  int looping;
} ndspWaveBuf;
#define linearAlloc malloc
#define DSP_FlushDataCache(...)
#define ndspChnReset(...)
#define ndspChnSetFormat(...)
#define ndspChnSetAdpcmCoefs(...)
#define ndspChnSetRate(...)
#define ndspChnSetInterp(...)
#define ndspChnSetMix(...)
static int queued[24];
#define ndspChnWaveBufClear(c) queued[c] = 0
static void ndspChnWaveBufAdd(int, ndspWaveBuf *);
/* Standalone NDSP listening and voice-load test. No game threads or mixer. */
#define NATIVE_DSP_HOST_TEST
#include "dsp_probe_3ds.c"
static void ndspChnWaveBufAdd(int c, ndspWaveBuf *w) {
  assert(c >= 0 && c < 24 && w->nsamples && queued[c] == w->looping);
  queued[c]++;
  const u8 *ptr = w->data_vaddr;
  if (w->adpcm_data) {
    assert(w->adpcm_data->index == *ptr && !w->adpcm_data->h0 &&
           !w->adpcm_data->h1);
    assert(ptr >= bank + sizeof rows);
    volatile u8 x = ptr[NATIVE_DSP_BYTES(w->nsamples) - 1];
    (void)x;
  } else {
    assert(ptr >= reference);
    volatile u8 x = ptr[2 * w->nsamples - 1];
    (void)x;
  }
}
int main() {
  assert(load());
  int n = 0;
  for (int id = 0; id < COUNT; id++)
    for (int p = 0; p < 2; p++)
      for (int l = 0; l < 2; l++)
        for (int v = 1; v <= 24; v = v == 1 ? 8 : v * 3) {
          play(id, v, p, l, 22050);
          for (int c = 0; c < 24; c++) {
            if (c >= v)
              assert(!queued[c]);
            else if (l && rows[id].repeats)
              assert(queued[c] == 2);
            else
              assert(queued[c] >= 1);
          }
          n++;
        }
  printf("PASS %d queue configurations\n", n);
  free(bank);
  free(reference);
}
