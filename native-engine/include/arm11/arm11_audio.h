#ifndef ARM11_AUDIO_H
#define ARM11_AUDIO_H

/* Reusable ARM11 audio kernels for N64-audio style fixed-point mixing.
 *
 * Each kernel has up to three implementations:
 *   *_ref  original C reference (bit-exact source algorithm)
 *   *_c    optimized C (restrict, unrolled loop structure)
 *   *_asm  ARMv6K integer DSP assembly (falls back to *_ref off target)
 *
 * All integer kernels leave FPSCR untouched and preserve callee-saved
 * registers through the compiler's normal ABI handling. Buffers must not
 * overlap unless the reference says so. */

#include <stdint.h>
#include "arm11_common.h"

/* ------------------------------------------------------------------------- */
/* aMixImpl-style gain scale + saturating accumulate                        */
/* ------------------------------------------------------------------------- */

static inline void arm11_mix_ref(const int16_t *in, int16_t *out, uint32_t count, int32_t gain) {
    int32_t g = (int16_t)gain;
    for (uint32_t i = 0; i < count; i++) {
        int32_t sample = ((int32_t)out[i] * 0x7fff + (int32_t)in[i] * g + 0x4000) >> 15;
        out[i] = arm11_clamp16(sample);
    }
}

static inline void arm11_mix_c(const int16_t *ARM11_RESTRICT in, int16_t *ARM11_RESTRICT out,
                               uint32_t count, int32_t gain) {
    const int32_t g = (int16_t)gain;
    uint32_t i = 0;
    for (; i + 4 <= count; i += 4) {
        for (uint32_t k = 0; k < 4; k++) {
            int32_t s = ((int32_t)out[i + k] * 0x7fff + (int32_t)in[i + k] * g + 0x4000) >> 15;
            out[i + k] = arm11_clamp16(s);
        }
    }
    for (; i < count; i++) {
        int32_t s = ((int32_t)out[i] * 0x7fff + (int32_t)in[i] * g + 0x4000) >> 15;
        out[i] = arm11_clamp16(s);
    }
}

static inline void arm11_mix_asm(const int16_t *in, int16_t *out, uint32_t count, int32_t gain) {
#if ARM11_ASM
    if (!count) return;
    register const int16_t *ip __asm__("r0") = in;
    register int16_t *op __asm__("r1") = out;
    register uint32_t n __asm__("r2") = count;
    register int32_t g __asm__("r3") = (int16_t)gain;
    register int32_t c __asm__("r4") = 0x7fff;
    __asm__ volatile(
        ".syntax unified\n\t"
        "cmp    %[n], #2\n\t"
        "blo    2f\n\t"
        "1:\n\t"
        "ldrsh  r5, [%[op]]\n\t"
        "ldrsh  r6, [%[ip]], #2\n\t"
        "smulbb r5, r5, %[c]\n\t"
        "smlabb r5, r6, %[g], r5\n\t"
        "add    r5, r5, #0x4000\n\t"
        "asr    r5, r5, #15\n\t"
        "ssat   r5, #16, r5\n\t"
        "strh   r5, [%[op]], #2\n\t"
        "ldrsh  r7, [%[op]]\n\t"
        "ldrsh  r8, [%[ip]], #2\n\t"
        "smulbb r7, r7, %[c]\n\t"
        "smlabb r7, r8, %[g], r7\n\t"
        "add    r7, r7, #0x4000\n\t"
        "asr    r7, r7, #15\n\t"
        "ssat   r7, #16, r7\n\t"
        "strh   r7, [%[op]], #2\n\t"
        "sub    %[n], %[n], #2\n\t"
        "cmp    %[n], #2\n\t"
        "bhs    1b\n\t"
        "2:\n\t"
        "cmp    %[n], #0\n\t"
        "beq    3f\n\t"
        "ldrsh  r5, [%[op]]\n\t"
        "ldrsh  r6, [%[ip]], #2\n\t"
        "smulbb r5, r5, %[c]\n\t"
        "smlabb r5, r6, %[g], r5\n\t"
        "add    r5, r5, #0x4000\n\t"
        "asr    r5, r5, #15\n\t"
        "ssat   r5, #16, r5\n\t"
        "strh   r5, [%[op]], #2\n\t"
        "3:\n\t"
        : [ip] "+r"(ip), [op] "+r"(op), [n] "+r"(n)
        : [g] "r"(g), [c] "r"(c)
        : "r5", "r6", "r7", "r8", "cc", "memory"
    );
#else
    arm11_mix_ref(in, out, count, gain);
#endif
}

/* ------------------------------------------------------------------------- */
/* aInterleaveImpl-style L/R interleave                                      */
/* ------------------------------------------------------------------------- */

static inline void arm11_interleave_ref(const int16_t *l, const int16_t *r,
                                        int16_t *out, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        out[2 * i] = l[i];
        out[2 * i + 1] = r[i];
    }
}

static inline void arm11_interleave_c(const int16_t *ARM11_RESTRICT l, const int16_t *ARM11_RESTRICT r,
                                      int16_t *ARM11_RESTRICT out, uint32_t count) {
    uint32_t i = 0;
    if ((((uintptr_t)l | (uintptr_t)r | (uintptr_t)out) & 3u) == 0) {
        for (; i + 2 <= count; i += 2) {
            uint32_t lw = *(const uint32_t *)(l + i);
            uint32_t rw = *(const uint32_t *)(r + i);
            ((uint32_t *)out)[i] = (lw & 0xffffu) | (rw << 16);
            ((uint32_t *)out)[i + 1] = (lw >> 16) | (rw & 0xffff0000u);
        }
    }
    for (; i < count; i++) {
        out[2 * i] = l[i];
        out[2 * i + 1] = r[i];
    }
}

static inline void arm11_interleave_asm(const int16_t *l, const int16_t *r,
                                        int16_t *out, uint32_t count) {
#if ARM11_ASM
    if (!count) return;
    if ((((uintptr_t)l | (uintptr_t)r | (uintptr_t)out) & 3u) == 0) {
        register const int16_t *lp __asm__("r0") = l;
        register const int16_t *rp __asm__("r1") = r;
        register int16_t *dp __asm__("r2") = out;
        register uint32_t n __asm__("r3") = count;
        __asm__ volatile(
            ".syntax unified\n\t"
            "cmp    %[n], #2\n\t"
            "blo    2f\n\t"
            "1:\n\t"
            "ldr    r4, [%[lp]], #4\n\t"
            "ldr    r5, [%[rp]], #4\n\t"
            "pkhbt  r6, r4, r5, lsl #16\n\t"
            "pkhtb  r7, r5, r4, asr #16\n\t"
            "str    r6, [%[dp]], #4\n\t"
            "str    r7, [%[dp]], #4\n\t"
            "sub    %[n], %[n], #2\n\t"
            "cmp    %[n], #2\n\t"
            "bhs    1b\n\t"
            "2:\n\t"
            "cmp    %[n], #0\n\t"
            "beq    3f\n\t"
            "ldrh   r4, [%[lp]]\n\t"
            "ldrh   r5, [%[rp]]\n\t"
            "orr    r4, r4, r5, lsl #16\n\t"
            "str    r4, [%[dp]]\n\t"
            "3:\n\t"
            : [lp] "+r"(lp), [rp] "+r"(rp), [dp] "+r"(dp), [n] "+r"(n)
            :
            : "r4", "r5", "r6", "r7", "cc", "memory"
        );
    } else {
        register const int16_t *lp __asm__("r0") = l;
        register const int16_t *rp __asm__("r1") = r;
        register int16_t *dp __asm__("r2") = out;
        register uint32_t n __asm__("r3") = count;
        __asm__ volatile(
            ".syntax unified\n\t"
            "1:\n\t"
            "ldrh   r4, [%[lp]], #2\n\t"
            "ldrh   r5, [%[rp]], #2\n\t"
            "strh   r4, [%[dp]], #2\n\t"
            "strh   r5, [%[dp]], #2\n\t"
            "subs   %[n], %[n], #1\n\t"
            "bne    1b\n\t"
            : [lp] "+r"(lp), [rp] "+r"(rp), [dp] "+r"(dp), [n] "+r"(n)
            :
            : "r4", "r5", "cc", "memory"
        );
    }
#else
    arm11_interleave_ref(l, r, out, count);
#endif
}

/* ------------------------------------------------------------------------- */
/* aResampleImpl-style 4-tap Q15 polyphase resampler                         */
/* ------------------------------------------------------------------------- */

/* in points to the 4-sample history window (samples [0..3] are read for the
 * first output). table is 64 rows of 4 Q15 taps. count is the number of
 * output samples. *accum carries the 16-bit phase accumulator; pitch is the
 * original u16 pitch (the loop advances the phase by pitch << 1). Returns
 * the advanced input pointer. Bit-exact with the original per-tap rounding:
 * each tap adds 0x4000 and shifts right 15 before the signed sum. */

static inline const int16_t *arm11_resample_ref(const int16_t *in, int16_t *out,
                                                uint32_t count, uint32_t pitch,
                                                uint32_t *accum,
                                                const int16_t table[64][4]) {
    uint32_t pa = *accum;
    for (uint32_t i = 0; i < count; i++) {
        const int16_t *tbl = table[(pa * 64) >> 16];
        int32_t sample = ((in[0] * tbl[0] + 0x4000) >> 15) +
                         ((in[1] * tbl[1] + 0x4000) >> 15) +
                         ((in[2] * tbl[2] + 0x4000) >> 15) +
                         ((in[3] * tbl[3] + 0x4000) >> 15);
        *out++ = arm11_clamp16(sample);
        pa += pitch << 1;
        in += pa >> 16;
        pa %= 0x10000u;
    }
    *accum = pa;
    return in;
}

static inline const int16_t *arm11_resample_c(const int16_t *ARM11_RESTRICT in,
                                              int16_t *ARM11_RESTRICT out,
                                              uint32_t count, uint32_t pitch,
                                              uint32_t *ARM11_RESTRICT accum,
                                              const int16_t table[64][4]) {
    const uint32_t step = pitch << 1;
    uint32_t pa = *accum;
    const int16_t *tab = &table[0][0];
    for (uint32_t i = 0; i < count; i++) {
        const int16_t *tbl = tab + ((pa >> 10) & 63u) * 4;
        int32_t s0 = (in[0] * tbl[0] + 0x4000) >> 15;
        int32_t s1 = (in[1] * tbl[1] + 0x4000) >> 15;
        int32_t s2 = (in[2] * tbl[2] + 0x4000) >> 15;
        int32_t s3 = (in[3] * tbl[3] + 0x4000) >> 15;
        *out++ = arm11_clamp16(s0 + s1 + s2 + s3);
        pa += step;
        in += pa >> 16;
        pa &= 0xffffu;
    }
    *accum = pa;
    return in;
}

static inline const int16_t *arm11_resample_asm(const int16_t *in, int16_t *out,
                                                uint32_t count, uint32_t pitch,
                                                uint32_t *accum,
                                                const int16_t table[64][4]) {
#if ARM11_ASM
    if (!count) return in;
    register const int16_t *ip __asm__("r0") = in;
    register int16_t *op __asm__("r1") = out;
    register uint32_t n __asm__("r2") = count;
    register uint32_t step __asm__("r3") = pitch << 1;
    register uint32_t pa __asm__("r4") = *accum;
    register const int16_t *tab __asm__("r5") = &table[0][0];
    __asm__ volatile(
        ".syntax unified\n\t"
        "1:\n\t"
        "lsr    r6, %[pa], #10\n\t"
        "and    r6, r6, #63\n\t"
        "add    r6, %[tab], r6, lsl #3\n\t"
        "ldrsh  r7, [r6, #0]\n\t"
        "ldrsh  r8, [r6, #2]\n\t"
        "ldrsh  r9, [r6, #4]\n\t"
        "ldrsh  r10, [r6, #6]\n\t"
        "ldrsh  r11, [%[ip], #0]\n\t"
        "smulbb r11, r11, r7\n\t"
        "add    r11, r11, #0x4000\n\t"
        "asr    r11, r11, #15\n\t"
        "ldrsh  r12, [%[ip], #2]\n\t"
        "smulbb r12, r12, r8\n\t"
        "add    r12, r12, #0x4000\n\t"
        "asr    r12, r12, #15\n\t"
        "add    r11, r11, r12\n\t"
        "ldrsh  r12, [%[ip], #4]\n\t"
        "smulbb r12, r12, r9\n\t"
        "add    r12, r12, #0x4000\n\t"
        "asr    r12, r12, #15\n\t"
        "add    r11, r11, r12\n\t"
        "ldrsh  r12, [%[ip], #6]\n\t"
        "smulbb r12, r12, r10\n\t"
        "add    r12, r12, #0x4000\n\t"
        "asr    r12, r12, #15\n\t"
        "add    r11, r11, r12\n\t"
        "ssat   r11, #16, r11\n\t"
        "strh   r11, [%[op]], #2\n\t"
        "add    %[pa], %[pa], %[step]\n\t"
        "lsr    r7, %[pa], #16\n\t"
        "add    %[ip], %[ip], r7, lsl #1\n\t"
        "lsl    %[pa], %[pa], #16\n\t"
        "lsr    %[pa], %[pa], #16\n\t"
        "subs   %[n], %[n], #1\n\t"
        "bne    1b\n\t"
        : [ip] "+r"(ip), [op] "+r"(op), [n] "+r"(n), [pa] "+r"(pa)
        : [step] "r"(step), [tab] "r"(tab)
        : "r6", "r7", "r8", "r9", "r10", "r11", "r12", "cc", "memory"
    );
    *accum = pa;
    return ip;
#else
    return arm11_resample_ref(in, out, count, pitch, accum, table);
#endif
}

/* ------------------------------------------------------------------------- */
/* aEnvMixerImpl inner sample loop                                           */
/* ------------------------------------------------------------------------- */

struct arm11_envmix_args {
    const int16_t *in;
    int16_t *dry[2];
    int16_t *wet[2];
    uint32_t count;
    int32_t t[2];
    int32_t rate[2];
    int32_t tgt[2];
    int32_t voldry;
    int32_t volwet;
};
typedef struct arm11_envmix_args arm11_envmix_args;

static inline void arm11_envmix_ref(struct arm11_envmix_args *a) {
    const int16_t *in = a->in;
    int16_t *dry0 = a->dry[0], *dry1 = a->dry[1];
    int16_t *wet0 = a->wet[0], *wet1 = a->wet[1];
    uint32_t n = a->count;
    int32_t t0 = a->t[0], r0 = a->rate[0], g0 = a->tgt[0];
    int32_t t1 = a->t[1], r1 = a->rate[1], g1 = a->tgt[1];
    const int32_t voldry = a->voldry, volwet = a->volwet;
    while (n--) {
        int32_t insamp = *in++;
        int32_t vol, gain;
        t0 += r0;
        if ((r0 <= 0 && t0 <= g0) || (r0 > 0 && t0 >= g0)) { t0 = g0; r0 = 0; }
        t1 += r1;
        if ((r1 <= 0 && t1 <= g1) || (r1 > 0 && t1 >= g1)) { t1 = g1; r1 = 0; }
        vol = t0 >> 16;
        gain = arm11_clamp16((vol * voldry + 0x4000) >> 15);
        *dry0 = arm11_clamp16(*dry0 + ((insamp * gain) >> 15));
        dry0++;
        gain = arm11_clamp16((vol * volwet + 0x4000) >> 15);
        *wet0 = arm11_clamp16(*wet0 + ((insamp * gain) >> 15));
        wet0++;
        vol = t1 >> 16;
        gain = arm11_clamp16((vol * voldry + 0x4000) >> 15);
        *dry1 = arm11_clamp16(*dry1 + ((insamp * gain) >> 15));
        dry1++;
        gain = arm11_clamp16((vol * volwet + 0x4000) >> 15);
        *wet1 = arm11_clamp16(*wet1 + ((insamp * gain) >> 15));
        wet1++;
    }
    a->t[0] = t0; a->rate[0] = r0;
    a->t[1] = t1; a->rate[1] = r1;
}

static inline void arm11_envmix_c(struct arm11_envmix_args *a) {
    const int16_t *ARM11_RESTRICT in = a->in;
    int16_t *ARM11_RESTRICT dry0 = a->dry[0], *ARM11_RESTRICT dry1 = a->dry[1];
    int16_t *ARM11_RESTRICT wet0 = a->wet[0], *ARM11_RESTRICT wet1 = a->wet[1];
    uint32_t n = a->count;
    int32_t t0 = a->t[0], rate0 = a->rate[0], tgt0 = a->tgt[0];
    int32_t t1 = a->t[1], rate1 = a->rate[1], tgt1 = a->tgt[1];
    const int32_t voldry = a->voldry, volwet = a->volwet;
    for (uint32_t i = 0; i < n; i++) {
        const int32_t insamp = in[i];
        t0 += rate0;
        if ((rate0 <= 0 && t0 <= tgt0) || (rate0 > 0 && t0 >= tgt0)) { t0 = tgt0; rate0 = 0; }
        t1 += rate1;
        if ((rate1 <= 0 && t1 <= tgt1) || (rate1 > 0 && t1 >= tgt1)) { t1 = tgt1; rate1 = 0; }
        const int32_t v0 = t0 >> 16, v1 = t1 >> 16;
        const int32_t gd0 = arm11_clamp16((v0 * voldry + 0x4000) >> 15);
        const int32_t gd1 = arm11_clamp16((v1 * voldry + 0x4000) >> 15);
        const int32_t gw0 = arm11_clamp16((v0 * volwet + 0x4000) >> 15);
        const int32_t gw1 = arm11_clamp16((v1 * volwet + 0x4000) >> 15);
        dry0[i] = arm11_clamp16(dry0[i] + ((insamp * gd0) >> 15));
        dry1[i] = arm11_clamp16(dry1[i] + ((insamp * gd1) >> 15));
        wet0[i] = arm11_clamp16(wet0[i] + ((insamp * gw0) >> 15));
        wet1[i] = arm11_clamp16(wet1[i] + ((insamp * gw1) >> 15));
    }
    a->t[0] = t0; a->rate[0] = rate0;
    a->t[1] = t1; a->rate[1] = rate1;
}

static inline void arm11_envmix_asm(struct arm11_envmix_args *a) {
#if ARM11_ASM
    register struct arm11_envmix_args *ap __asm__("r0") = a;
    __asm__ volatile(
        ".syntax unified\n\t"
        "ldr     r1, [r0, #0]\n\t"
        "ldr     r2, [r0, #4]\n\t"
        "ldr     r3, [r0, #8]\n\t"
        "ldr     r4, [r0, #12]\n\t"
        "ldr     r5, [r0, #16]\n\t"
        "ldr     r6, [r0, #20]\n\t"
        "ldr     r7, [r0, #24]\n\t"
        "ldr     r8, [r0, #32]\n\t"
        "ldr     r9, [r0, #28]\n\t"
        "ldr     r10, [r0, #36]\n\t"
        "cmp     r6, #0\n\t"
        "beq     9f\n\t"
        "1:\n\t"
        "ldrsh   r11, [r1], #2\n\t"
        "add     r7, r7, r8\n\t"
        "ldr     r12, [r0, #40]\n\t"
        "cmp     r8, #0\n\t"
        "ble     2f\n\t"
        "cmp     r7, r12\n\t"
        "movge   r7, r12\n\t"
        "movge   r8, #0\n\t"
        "b       3f\n\t"
        "2:\n\t"
        "cmp     r7, r12\n\t"
        "movle   r7, r12\n\t"
        "movle   r8, #0\n\t"
        "3:\n\t"
        "add     r9, r9, r10\n\t"
        "ldr     r12, [r0, #44]\n\t"
        "cmp     r10, #0\n\t"
        "ble     4f\n\t"
        "cmp     r9, r12\n\t"
        "movge   r9, r12\n\t"
        "movge   r10, #0\n\t"
        "b       5f\n\t"
        "4:\n\t"
        "cmp     r9, r12\n\t"
        "movle   r9, r12\n\t"
        "movle   r10, #0\n\t"
        "5:\n\t"
        "asr     r12, r7, #16\n\t"
        "ldr     lr, [r0, #48]\n\t"
        "smulbb  lr, r12, lr\n\t"
        "add     lr, lr, #0x4000\n\t"
        "asr     lr, lr, #15\n\t"
        "ssat    lr, #16, lr\n\t"
        "smulbb  lr, r11, lr\n\t"
        "ldrsh   r12, [r2]\n\t"
        "add     lr, r12, lr, asr #15\n\t"
        "ssat    lr, #16, lr\n\t"
        "strh    lr, [r2], #2\n\t"
        "asr     r12, r9, #16\n\t"
        "ldr     lr, [r0, #48]\n\t"
        "smulbb  lr, r12, lr\n\t"
        "add     lr, lr, #0x4000\n\t"
        "asr     lr, lr, #15\n\t"
        "ssat    lr, #16, lr\n\t"
        "smulbb  lr, r11, lr\n\t"
        "ldrsh   r12, [r3]\n\t"
        "add     lr, r12, lr, asr #15\n\t"
        "ssat    lr, #16, lr\n\t"
        "strh    lr, [r3], #2\n\t"
        "asr     r12, r7, #16\n\t"
        "ldr     lr, [r0, #52]\n\t"
        "smulbb  lr, r12, lr\n\t"
        "add     lr, lr, #0x4000\n\t"
        "asr     lr, lr, #15\n\t"
        "ssat    lr, #16, lr\n\t"
        "smulbb  lr, r11, lr\n\t"
        "ldrsh   r12, [r4]\n\t"
        "add     lr, r12, lr, asr #15\n\t"
        "ssat    lr, #16, lr\n\t"
        "strh    lr, [r4], #2\n\t"
        "asr     r12, r9, #16\n\t"
        "ldr     lr, [r0, #52]\n\t"
        "smulbb  lr, r12, lr\n\t"
        "add     lr, lr, #0x4000\n\t"
        "asr     lr, lr, #15\n\t"
        "ssat    lr, #16, lr\n\t"
        "smulbb  lr, r11, lr\n\t"
        "ldrsh   r12, [r5]\n\t"
        "add     lr, r12, lr, asr #15\n\t"
        "ssat    lr, #16, lr\n\t"
        "strh    lr, [r5], #2\n\t"
        "subs    r6, r6, #1\n\t"
        "bne     1b\n\t"
        "9:\n\t"
        "str     r7, [r0, #24]\n\t"
        "str     r9, [r0, #28]\n\t"
        "str     r8, [r0, #32]\n\t"
        "str     r10, [r0, #36]\n\t"
        :
        : "r"(ap)
        : "r1", "r2", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10",
          "r11", "r12", "lr", "cc", "memory"
    );
#else
    arm11_envmix_ref(a);
#endif
}

#endif
