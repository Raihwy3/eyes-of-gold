#include "native_dsp_adpcm.h"
#include <string.h>

/* Evaluate candidates using reconstructed history, including saturation.
 * The final frame is zero padded. Submit the exact sample count to NDSP. */
void native_dsp_encode(const int16_t *src, unsigned n, uint8_t *dst) {
  int last = 0, older = 0;
  while (n) {
    unsigned len = n < 14 ? n : 14;
    uint64_t best = UINT64_MAX;
    int next = 0, prev = 0;
    for (unsigned p = 0; p < 8; p++) {
      int a = (int16_t)native_dsp_coefs[2 * p],
          b = (int16_t)native_dsp_coefs[2 * p + 1];
      for (unsigned shift = 0; shift <= 12; shift++) {
        int x = last, y = older;
        uint64_t error = 0;
        uint8_t frame[8] = {(uint8_t)(p * 16 + shift)};
        for (unsigned j = 0; j < len; j++) {
          int prediction = (a * x + b * y + 1024) >> 11;
          int q = (src[j] - prediction + ((1 << shift) >> 1)) >> shift;
          q = q < -8 ? -8 : q > 7 ? 7 : q;
          frame[1 + j / 2] |= (q & 15) << (j % 2 ? 0 : 4);
          int v = prediction + q * (1 << shift);
          y = x;
          x = v < -32768 ? -32768 : v > 32767 ? 32767 : v;
          int64_t delta = x - src[j];
          error += (uint64_t)(delta * delta);
          if (error >= best)
            break;
        }
        if (error < best) {
          best = error;
          next = x;
          prev = y;
          memcpy(dst, frame, 8);
        }
        if (!best)
          break;
      }
      if (!best)
        break;
    }
    last = next;
    older = prev;
    src += len;
    n -= len;
    dst += 8;
  }
}
