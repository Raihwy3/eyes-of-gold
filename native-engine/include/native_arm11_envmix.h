#ifndef EOG_NATIVE_ARM11_ENVMIX_H
#define EOG_NATIVE_ARM11_ENVMIX_H

/* Compatibility wrapper for the Eyes of Gold aEnvMixer overlay. The reusable
 * envelope-mix kernel lives in arm11/arm11_audio.h and keeps the exact field
 * layout expected by the overlay and the assembly kernel. */

#include <stdint.h>
#include "arm11/arm11_audio.h"

#define native_envmix_args arm11_envmix_args

static inline int16_t native_envmix_clamp16(int32_t v) {
    return arm11_clamp16(v);
}

static inline void native_envmix_loop(struct arm11_envmix_args *a) {
    arm11_envmix_asm(a);
}

#endif
