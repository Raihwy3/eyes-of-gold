#ifndef ARM11_COLLISION_H
#define ARM11_COLLISION_H

/* Reusable 2D point-in-triangle batch test for collision/culling hot loops.
 *
 * The reference mirrors the STAN edge test: a point is inside when the signed
 * distance to every infinite edge is not negative. Edge length is positive so
 * its division cannot change the sign, and a zero-length edge yields a
 * non-negative distance (always passes). The VFP kernel computes the same
 * cross product expression with scalar VFPv2 instructions and no FPSCR
 * vector-mode switch. FPSCR is saved and restored. */

#include <stdint.h>
#include "arm11_common.h"

static inline int arm11_point_in_tri2d_ref(const float tri[3][2],
                                           float px, float pz) {
    for (int i = 0; i < 3; i++) {
        const int j = (i == 2) ? 0 : i + 1;
        const float sx = tri[i][0], sz = tri[i][1];
        const float ex = tri[j][0], ez = tri[j][1];
        const float edgeX = ex - sx;
        const float edgeZ = ez - sz;
        const float cross = (edgeZ * (px - sx)) + (-edgeX * (pz - sz));
        if (cross < 0.0f) return 0;
    }
    return 1;
}

static inline void arm11_point_in_tri2d_batch_ref(const float tri[3][2],
                                                  const float (*pts)[2],
                                                  uint32_t count,
                                                  uint8_t *out) {
    for (uint32_t k = 0; k < count; k++)
        out[k] = (uint8_t)arm11_point_in_tri2d_ref(tri, pts[k][0], pts[k][1]);
}

static inline void arm11_point_in_tri2d_batch_c(const float tri[3][2],
                                                const float (*ARM11_RESTRICT pts)[2],
                                                uint32_t count,
                                                uint8_t *ARM11_RESTRICT out) {
    float sx0 = tri[0][0], sz0 = tri[0][1];
    float sx1 = tri[1][0], sz1 = tri[1][1];
    float sx2 = tri[2][0], sz2 = tri[2][1];
    float ex0 = sx1 - sx0, ez0 = sz1 - sz0;
    float ex1 = sx2 - sx1, ez1 = sz2 - sz1;
    float ex2 = sx0 - sx2, ez2 = sz0 - sz2;
    for (uint32_t k = 0; k < count; k++) {
        const float px = pts[k][0], pz = pts[k][1];
        float c0 = (ez0 * (px - sx0)) + (-ex0 * (pz - sz0));
        float c1 = (ez1 * (px - sx1)) + (-ex1 * (pz - sz1));
        float c2 = (ez2 * (px - sx2)) + (-ex2 * (pz - sz2));
        out[k] = (uint8_t)(c0 >= 0.0f && c1 >= 0.0f && c2 >= 0.0f);
    }
}

static inline void arm11_point_in_tri2d_batch_vfp_scalar(const float tri[3][2],
                                                         const float (*pts)[2],
                                                         uint32_t count,
                                                         uint8_t *out) {
#if ARM11_VFP_ASM
    if (!count) return;
    register const float *tp __asm__("r0") = &tri[0][0];
    register const float *pp __asm__("r1") = &pts[0][0];
    register uint32_t n __asm__("r2") = count;
    register uint8_t *op __asm__("r3") = out;
    uint32_t old_fpscr, tmp;
    __asm__ volatile(
        ".syntax unified\n\t"
        "vmrs   %[old_f], fpscr\n\t"
        "bic    %[tmp], %[old_f], #0x00370000\n\t"
        "vmsr   fpscr, %[tmp]\n\t"
        /* Load the triangle (3 x 2 floats in s0-s5) and build edge data:
         * s8=sx0,s9=sz0,s10=ex0,s11=ez0, and likewise for edges 1 and 2. */
        "vldmia %[tp], {s0-s5}\n\t"
        "vmov.f32 s8, s0\n\t"
        "vmov.f32 s9, s1\n\t"
        "vsub.f32 s10, s2, s0\n\t"
        "vsub.f32 s11, s3, s1\n\t"
        "vmov.f32 s12, s2\n\t"
        "vmov.f32 s13, s3\n\t"
        "vsub.f32 s14, s4, s2\n\t"
        "vsub.f32 s15, s5, s3\n\t"
        "vmov.f32 s16, s4\n\t"
        "vmov.f32 s17, s5\n\t"
        "vsub.f32 s18, s0, s4\n\t"
        "vsub.f32 s19, s1, s5\n\t"
        "mov r4, #0\n\t"
        "vmov s6, r4\n\t"
        "1:\n\t"
        "vldmia %[pp]!, {s0-s1}\n\t"
        /* edge 0: s8=sx,s9=sz,s10=ex,s11=ez */
        "vsub.f32 s2, s0, s8\n\t"
        "vsub.f32 s3, s1, s9\n\t"
        "vmul.f32 s4, s11, s2\n\t"
        "vneg.f32 s5, s10\n\t"
        "vmul.f32 s5, s5, s3\n\t"
        "vadd.f32 s4, s4, s5\n\t"
        "vcmp.f32 s4, s6\n\t"
        "vmrs r4, fpscr\n\t"
        "tst r4, #0x80000000\n\t"
        "bne 8f\n\t"
        /* edge 1 */
        "vsub.f32 s2, s0, s12\n\t"
        "vsub.f32 s3, s1, s13\n\t"
        "vmul.f32 s4, s15, s2\n\t"
        "vneg.f32 s5, s14\n\t"
        "vmul.f32 s5, s5, s3\n\t"
        "vadd.f32 s4, s4, s5\n\t"
        "vcmp.f32 s4, s6\n\t"
        "vmrs r4, fpscr\n\t"
        "tst r4, #0x80000000\n\t"
        "bne 8f\n\t"
        /* edge 2 */
        "vsub.f32 s2, s0, s16\n\t"
        "vsub.f32 s3, s1, s17\n\t"
        "vmul.f32 s4, s19, s2\n\t"
        "vneg.f32 s5, s18\n\t"
        "vmul.f32 s5, s5, s3\n\t"
        "vadd.f32 s4, s4, s5\n\t"
        "vcmp.f32 s4, s6\n\t"
        "vmrs r4, fpscr\n\t"
        "tst r4, #0x80000000\n\t"
        "bne 8f\n\t"
        "mov r4, #1\n\t"
        "b 9f\n\t"
        "8:\n\t"
        "mov r4, #0\n\t"
        "9:\n\t"
        "strb r4, [%[op]], #1\n\t"
        "subs %[n], %[n], #1\n\t"
        "bne 1b\n\t"
        "vmsr   fpscr, %[old_f]\n\t"
        : [pp] "+r"(pp), [n] "+r"(n), [op] "+r"(op),
          [old_f] "=&r"(old_fpscr), [tmp] "=&r"(tmp)
        : [tp] "r"(tp)
        : "r4", "s0","s1","s2","s3","s4","s5","s6",
          "s8","s9","s10","s11","s12","s13","s14","s15",
          "s16","s17","s18","s19","cc", "memory"
    );
#else
    arm11_point_in_tri2d_batch_c(tri, pts, count, out);
#endif
}

/* Single-point scalar VFPv2 test for STAN tile queries: avoids 3x sqrtf and
 * 3x fdiv per tile while preserving exact cross-product sign semantics. */
static inline int arm11_point_in_tri2d_vfp_scalar(const float tri[3][2],
                                                  float px, float pz) {
#if ARM11_VFP_ASM
    uint8_t res = 0;
    float pt[2] = { px, pz };
    arm11_point_in_tri2d_batch_vfp_scalar(tri, (const float (*)[2])pt, 1u, &res);
    return (int)res;
#else
    return arm11_point_in_tri2d_ref(tri, px, pz);
#endif
}

#endif
