/* ARMv6K object entry points for the emulator equivalence check. Compiled
 * with -D__3DS__ so native_arm11_mixer.h selects the assembly path. */
#include "native_arm11_mixer.h"

void asm_mix(const int16_t *in, int16_t *out, uint32_t count, int32_t gain) {
    native_mix_loop(in, out, count, gain);
}

void asm_interleave(const int16_t *l, const int16_t *r, int16_t *out, uint32_t count) {
    native_interleave_loop(l, r, out, count);
}
