/* C reference loops copied from upstream/goldeneye-pc/port/src/mixer.c:
 * aMixImpl and aInterleaveImpl. Host-compiled without __3DS__. */
#include <stdint.h>

static int16_t ref_clamp16(int32_t v) {
    return v < -32768 ? -32768 : v > 32767 ? 32767 : (int16_t)v;
}

void ref_mix(const int16_t *in, int16_t *out, uint32_t count, int32_t gain) {
    for (uint32_t i = 0; i < count; i++) {
        int32_t sample = ((int32_t)out[i] * 0x7fff + (int32_t)in[i] * (int16_t)gain + 0x4000) >> 15;
        out[i] = ref_clamp16(sample);
    }
}

void ref_interleave(const int16_t *l, const int16_t *r, int16_t *out, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        out[2 * i] = l[i];
        out[2 * i + 1] = r[i];
    }
}
