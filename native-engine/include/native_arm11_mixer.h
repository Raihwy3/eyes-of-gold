#ifndef EOG_NATIVE_ARM11_MIXER_H
#define EOG_NATIVE_ARM11_MIXER_H

/* Compatibility wrapper for the Eyes of Gold mixer overlay. The reusable
 * kernels live in arm11/arm11_audio.h; both names call the same code, so the
 * framework test and benchmark cover the game build. */

#include <stdint.h>
#include "arm11/arm11_audio.h"

static inline void native_mix_loop(const int16_t *in, int16_t *out,
                                   uint32_t count, int32_t gain) {
    arm11_mix_asm(in, out, count, gain);
}

static inline void native_interleave_loop(const int16_t *l, const int16_t *r,
                                          int16_t *out, uint32_t count) {
    arm11_interleave_asm(l, r, out, count);
}

static inline const int16_t *native_resample_loop(const int16_t *in, int16_t *out,
                                                  uint32_t count, uint32_t pitch,
                                                  uint32_t *accum,
                                                  const int16_t table[64][4]) {
    return arm11_resample_asm(in, out, count, pitch, accum, table);
}

#endif
