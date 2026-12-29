#ifndef ARM11_MATH_H
#define ARM11_MATH_H

/* Reusable ARM11 VFPv2 matrix and vertex batched math kernels.
 *
 * Variants:
 *   *_ref          scalar C reference (left-to-right evaluation)
 *   *_c            optimized C with restrict + explicit temporaries
 *   *_vfp_scalar   scheduled scalar VFPv2 (no FPSCR vector-mode switch)
 *   *_vfp_vector   VFPv2 short-vector mode (len=3/4), FPSCR saved/restored
 *
 * Float results are compared with a small relative tolerance because VMLA
 * fuses the multiply and add, while the C reference rounds between them.
 * All VFP kernels save and restore FPSCR, including LEN/STRIDE. */

#include <stdint.h>
#include "arm11_common.h"

/* ------------------------------------------------------------------------- */
/* 4x4 matrix multiply: res[i][j] = sum_k a[i][k] * b[k][j]                  */
/* ------------------------------------------------------------------------- */

static inline void arm11_mtx4_mul_ref(float res[4][4], const float a[4][4],
                                      const float b[4][4]) {
    float tmp[4][4];
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            tmp[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] +
                        a[i][2] * b[2][j] + a[i][3] * b[3][j];
        }
    }
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            res[i][j] = tmp[i][j];
}

static inline void arm11_mtx4_mul_c(float res[4][4], const float a[4][4],
                                    const float b[4][4]) {
    /* Load all inputs before any store so res may alias a and/or b like the
     * reference (which stages through a temporary). */
    const float a00 = a[0][0], a01 = a[0][1], a02 = a[0][2], a03 = a[0][3];
    const float a10 = a[1][0], a11 = a[1][1], a12 = a[1][2], a13 = a[1][3];
    const float a20 = a[2][0], a21 = a[2][1], a22 = a[2][2], a23 = a[2][3];
    const float a30 = a[3][0], a31 = a[3][1], a32 = a[3][2], a33 = a[3][3];
    const float b00 = b[0][0], b01 = b[0][1], b02 = b[0][2], b03 = b[0][3];
    const float b10 = b[1][0], b11 = b[1][1], b12 = b[1][2], b13 = b[1][3];
    const float b20 = b[2][0], b21 = b[2][1], b22 = b[2][2], b23 = b[2][3];
    const float b30 = b[3][0], b31 = b[3][1], b32 = b[3][2], b33 = b[3][3];
    res[0][0] = ((a00 * b00 + a01 * b10) + a02 * b20) + a03 * b30;
    res[0][1] = ((a00 * b01 + a01 * b11) + a02 * b21) + a03 * b31;
    res[0][2] = ((a00 * b02 + a01 * b12) + a02 * b22) + a03 * b32;
    res[0][3] = ((a00 * b03 + a01 * b13) + a02 * b23) + a03 * b33;
    res[1][0] = ((a10 * b00 + a11 * b10) + a12 * b20) + a13 * b30;
    res[1][1] = ((a10 * b01 + a11 * b11) + a12 * b21) + a13 * b31;
    res[1][2] = ((a10 * b02 + a11 * b12) + a12 * b22) + a13 * b32;
    res[1][3] = ((a10 * b03 + a11 * b13) + a12 * b23) + a13 * b33;
    res[2][0] = ((a20 * b00 + a21 * b10) + a22 * b20) + a23 * b30;
    res[2][1] = ((a20 * b01 + a21 * b11) + a22 * b21) + a23 * b31;
    res[2][2] = ((a20 * b02 + a21 * b12) + a22 * b22) + a23 * b32;
    res[2][3] = ((a20 * b03 + a21 * b13) + a22 * b23) + a23 * b33;
    res[3][0] = ((a30 * b00 + a31 * b10) + a32 * b20) + a33 * b30;
    res[3][1] = ((a30 * b01 + a31 * b11) + a32 * b21) + a33 * b31;
    res[3][2] = ((a30 * b02 + a31 * b12) + a32 * b22) + a33 * b32;
    res[3][3] = ((a30 * b03 + a31 * b13) + a32 * b23) + a33 * b33;
}

static inline void arm11_mtx4_mul_vfp_scalar(float res[4][4], const float a[4][4],
                                             const float b[4][4]) {
#if ARM11_VFP_ASM
    const float *ap = &a[0][0];
    const float *bp = &b[0][0];
    float *rp = &res[0][0];
    uint32_t old_fpscr, tmp;
    register const float *ap_r __asm__("r0") = ap;
    register const float *bp_r __asm__("r1") = bp;
    register float *rp_r __asm__("r2") = rp;
    __asm__ volatile(
        ".syntax unified\n\t"
        "vmrs   %[old_f], fpscr\n\t"
        "bic    %[tmp], %[old_f], #0x00370000\n\t"
        "vmsr   fpscr, %[tmp]\n\t"
        "vldmia %[bp], {s8-s23}\n\t"
        /* row 0 */
        "vldmia %[ap]!, {s0-s3}\n\t"
        "vmul.f32 s24, s8,  s0\n\t"
        "vmul.f32 s25, s9,  s0\n\t"
        "vmul.f32 s26, s10, s0\n\t"
        "vmul.f32 s27, s11, s0\n\t"
        "vmla.f32 s24, s12, s1\n\t"
        "vmla.f32 s25, s13, s1\n\t"
        "vmla.f32 s26, s14, s1\n\t"
        "vmla.f32 s27, s15, s1\n\t"
        "vmla.f32 s24, s16, s2\n\t"
        "vmla.f32 s25, s17, s2\n\t"
        "vmla.f32 s26, s18, s2\n\t"
        "vmla.f32 s27, s19, s2\n\t"
        "vmla.f32 s24, s20, s3\n\t"
        "vmla.f32 s25, s21, s3\n\t"
        "vmla.f32 s26, s22, s3\n\t"
        "vmla.f32 s27, s23, s3\n\t"
        "vstmia %[rp]!, {s24-s27}\n\t"
        /* row 1 */
        "vldmia %[ap]!, {s0-s3}\n\t"
        "vmul.f32 s24, s8,  s0\n\t"
        "vmul.f32 s25, s9,  s0\n\t"
        "vmul.f32 s26, s10, s0\n\t"
        "vmul.f32 s27, s11, s0\n\t"
        "vmla.f32 s24, s12, s1\n\t"
        "vmla.f32 s25, s13, s1\n\t"
        "vmla.f32 s26, s14, s1\n\t"
        "vmla.f32 s27, s15, s1\n\t"
        "vmla.f32 s24, s16, s2\n\t"
        "vmla.f32 s25, s17, s2\n\t"
        "vmla.f32 s26, s18, s2\n\t"
        "vmla.f32 s27, s19, s2\n\t"
        "vmla.f32 s24, s20, s3\n\t"
        "vmla.f32 s25, s21, s3\n\t"
        "vmla.f32 s26, s22, s3\n\t"
        "vmla.f32 s27, s23, s3\n\t"
        "vstmia %[rp]!, {s24-s27}\n\t"
        /* row 2 */
        "vldmia %[ap]!, {s0-s3}\n\t"
        "vmul.f32 s24, s8,  s0\n\t"
        "vmul.f32 s25, s9,  s0\n\t"
        "vmul.f32 s26, s10, s0\n\t"
        "vmul.f32 s27, s11, s0\n\t"
        "vmla.f32 s24, s12, s1\n\t"
        "vmla.f32 s25, s13, s1\n\t"
        "vmla.f32 s26, s14, s1\n\t"
        "vmla.f32 s27, s15, s1\n\t"
        "vmla.f32 s24, s16, s2\n\t"
        "vmla.f32 s25, s17, s2\n\t"
        "vmla.f32 s26, s18, s2\n\t"
        "vmla.f32 s27, s19, s2\n\t"
        "vmla.f32 s24, s20, s3\n\t"
        "vmla.f32 s25, s21, s3\n\t"
        "vmla.f32 s26, s22, s3\n\t"
        "vmla.f32 s27, s23, s3\n\t"
        "vstmia %[rp]!, {s24-s27}\n\t"
        /* row 3 */
        "vldmia %[ap]!, {s0-s3}\n\t"
        "vmul.f32 s24, s8,  s0\n\t"
        "vmul.f32 s25, s9,  s0\n\t"
        "vmul.f32 s26, s10, s0\n\t"
        "vmul.f32 s27, s11, s0\n\t"
        "vmla.f32 s24, s12, s1\n\t"
        "vmla.f32 s25, s13, s1\n\t"
        "vmla.f32 s26, s14, s1\n\t"
        "vmla.f32 s27, s15, s1\n\t"
        "vmla.f32 s24, s16, s2\n\t"
        "vmla.f32 s25, s17, s2\n\t"
        "vmla.f32 s26, s18, s2\n\t"
        "vmla.f32 s27, s19, s2\n\t"
        "vmla.f32 s24, s20, s3\n\t"
        "vmla.f32 s25, s21, s3\n\t"
        "vmla.f32 s26, s22, s3\n\t"
        "vmla.f32 s27, s23, s3\n\t"
        "vstmia %[rp]!, {s24-s27}\n\t"
        "vmsr   fpscr, %[old_f]\n\t"
        : [ap] "+r"(ap_r), [rp] "+r"(rp_r),
          [old_f] "=&r"(old_fpscr), [tmp] "=&r"(tmp)
        : [bp] "r"(bp_r)
        : "s0","s1","s2","s3","s4","s5","s6","s7",
          "s8","s9","s10","s11","s12","s13","s14","s15",
          "s16","s17","s18","s19","s20","s21","s22","s23",
          "s24","s25","s26","s27","s28","s29","s30","s31",
          "memory"
    );
#else
    arm11_mtx4_mul_c(res, a, b);
#endif
}

static inline void arm11_mtx4_mul_vfp_vector(float res[4][4], const float a[4][4],
                                             const float b[4][4]) {
#if ARM11_VFP_ASM
    const float *ap = &a[0][0];
    const float *bp = &b[0][0];
    float *rp = &res[0][0];
    uint32_t old_fpscr, tmp;
    __asm__ volatile(
        ".syntax unified\n\t"
        "vmrs   %[old_f], fpscr\n\t"
        "bic    %[tmp], %[old_f], #0x00370000\n\t"
        "orr    %[tmp], %[tmp],   #0x00030000\n\t"
        "vmsr   fpscr, %[tmp]\n\t"
        "vldmia %[bp], {s8-s23}\n\t"
        "vldmia %[ap]!, {s0-s7}\n\t"
        "vmul.f32 s24, s8,  s0\n\t"
        "vmul.f32 s28, s8,  s4\n\t"
        "vmla.f32 s24, s12, s1\n\t"
        "vmla.f32 s28, s12, s5\n\t"
        "vmla.f32 s24, s16, s2\n\t"
        "vmla.f32 s28, s16, s6\n\t"
        "vmla.f32 s24, s20, s3\n\t"
        "vmla.f32 s28, s20, s7\n\t"
        "vldmia %[ap], {s0-s7}\n\t"
        "vstmia %[rp]!, {s24-s31}\n\t"
        "vmul.f32 s24, s8,  s0\n\t"
        "vmul.f32 s28, s8,  s4\n\t"
        "vmla.f32 s24, s12, s1\n\t"
        "vmla.f32 s28, s12, s5\n\t"
        "vmla.f32 s24, s16, s2\n\t"
        "vmla.f32 s28, s16, s6\n\t"
        "vmla.f32 s24, s20, s3\n\t"
        "vmla.f32 s28, s20, s7\n\t"
        "vstmia %[rp], {s24-s31}\n\t"
        "vmsr   fpscr, %[old_f]\n\t"
        : [ap] "+r"(ap), [rp] "+r"(rp), [old_f] "=&r"(old_fpscr), [tmp] "=&r"(tmp)
        : [bp] "r"(bp)
        : "s0","s1","s2","s3","s4","s5","s6","s7",
          "s8","s9","s10","s11","s12","s13","s14","s15",
          "s16","s17","s18","s19","s20","s21","s22","s23",
          "s24","s25","s26","s27","s28","s29","s30","s31",
          "memory"
    );
#else
    arm11_mtx4_mul_c(res, a, b);
#endif
}

/* ------------------------------------------------------------------------- */
/* Batched vertex transform: out[k][c] = xyz[k] . mp[0..2][c] + mp[3][c]     */
/* Supports out == NULL? No: in/out must be distinct or exactly equal count. */
/* ------------------------------------------------------------------------- */

static inline void arm11_vtx_transform_ref(const float mp[4][4],
                                           const float (*xyz)[3],
                                           float (*out)[4], unsigned count) {
    for (unsigned k = 0; k < count; k++) {
        const float x = xyz[k][0], y = xyz[k][1], z = xyz[k][2];
        out[k][0] = ((x * mp[0][0] + y * mp[1][0]) + z * mp[2][0]) + mp[3][0];
        out[k][1] = ((x * mp[0][1] + y * mp[1][1]) + z * mp[2][1]) + mp[3][1];
        out[k][2] = ((x * mp[0][2] + y * mp[1][2]) + z * mp[2][2]) + mp[3][2];
        out[k][3] = ((x * mp[0][3] + y * mp[1][3]) + z * mp[2][3]) + mp[3][3];
    }
}

static inline void arm11_vtx_transform_c(const float mp[4][4],
                                         const float (*ARM11_RESTRICT xyz)[3],
                                         float (*ARM11_RESTRICT out)[4], unsigned count) {
    float m00 = mp[0][0], m01 = mp[0][1], m02 = mp[0][2], m03 = mp[0][3];
    float m10 = mp[1][0], m11 = mp[1][1], m12 = mp[1][2], m13 = mp[1][3];
    float m20 = mp[2][0], m21 = mp[2][1], m22 = mp[2][2], m23 = mp[2][3];
    float m30 = mp[3][0], m31 = mp[3][1], m32 = mp[3][2], m33 = mp[3][3];
    for (unsigned k = 0; k < count; k++) {
        const float x = xyz[k][0], y = xyz[k][1], z = xyz[k][2];
        out[k][0] = ((x * m00 + y * m10) + z * m20) + m30;
        out[k][1] = ((x * m01 + y * m11) + z * m21) + m31;
        out[k][2] = ((x * m02 + y * m12) + z * m22) + m32;
        out[k][3] = ((x * m03 + y * m13) + z * m23) + m33;
    }
}

static inline void arm11_vtx_transform_vfp_scalar(const float mp[4][4],
                                                  const float (*xyz)[3],
                                                  float (*out)[4], unsigned count) {
#if ARM11_VFP_ASM
    if (!count) return;
    const float *in = &xyz[0][0];
    float *dst = &out[0][0];
    uint32_t n = count;
    uint32_t old_fpscr, tmp;
    register const float *in_r __asm__("r1") = in;
    register float *dst_r __asm__("r2") = dst;
    register uint32_t n_r __asm__("r3") = n;
    __asm__ volatile(
        ".syntax unified\n\t"
        "vmrs   %[old_f], fpscr\n\t"
        "bic    %[tmp], %[old_f], #0x00370000\n\t"
        "vmsr   fpscr, %[tmp]\n\t"
        "vldmia %[mp], {s8-s23}\n\t"
        "1:\n\t"
        "vldmia %[in]!, {s0-s2}\n\t"
        "vmul.f32 s24, s8,  s0\n\t"
        "vmul.f32 s25, s9,  s0\n\t"
        "vmul.f32 s26, s10, s0\n\t"
        "vmul.f32 s27, s11, s0\n\t"
        "vmla.f32 s24, s12, s1\n\t"
        "vmla.f32 s25, s13, s1\n\t"
        "vmla.f32 s26, s14, s1\n\t"
        "vmla.f32 s27, s15, s1\n\t"
        "vmla.f32 s24, s16, s2\n\t"
        "vmla.f32 s25, s17, s2\n\t"
        "vmla.f32 s26, s18, s2\n\t"
        "vmla.f32 s27, s19, s2\n\t"
        "vadd.f32 s24, s24, s20\n\t"
        "vadd.f32 s25, s25, s21\n\t"
        "vadd.f32 s26, s26, s22\n\t"
        "vadd.f32 s27, s27, s23\n\t"
        "vstmia %[dst]!, {s24-s27}\n\t"
        "subs   %[n], %[n], #1\n\t"
        "bne    1b\n\t"
        "vmsr   fpscr, %[old_f]\n\t"
        : [in] "+r"(in_r), [dst] "+r"(dst_r), [n] "+r"(n_r),
          [old_f] "=&r"(old_fpscr), [tmp] "=&r"(tmp)
        : [mp] "r"(&mp[0][0])
        : "s0","s1","s2","s3","s4","s5","s6","s7",
          "s8","s9","s10","s11","s12","s13","s14","s15",
          "s16","s17","s18","s19","s20","s21","s22","s23",
          "s24","s25","s26","s27","s28","s29","s30","s31",
          "cc", "memory"
    );
#else
    arm11_vtx_transform_c(mp, xyz, out, count);
#endif
}

static inline void arm11_vtx_transform_vfp_vector(const float mp[4][4],
                                                  const float (*xyz)[3],
                                                  float (*out)[4], unsigned count) {
#if ARM11_VFP_ASM
    if (!count) return;
    const float *in = &xyz[0][0];
    float *dst = &out[0][0];
    uint32_t n = count, old_fpscr, tmp;
    __asm__ volatile(
        ".syntax unified\n\t"
        "vmrs   %[old_f], fpscr\n\t"
        "bic    %[tmp], %[old_f], #0x00370000\n\t"
        "orr    %[tmp], %[tmp],   #0x00030000\n\t"
        "vmsr   fpscr, %[tmp]\n\t"
        "vldmia %[mp], {s8-s23}\n\t"
        "cmp    %[n], #2\n\t"
        "blo    2f\n\t"
        "1:\n\t"
        "vldmia %[in]!, {s0-s5}\n\t"
        "vmul.f32 s24, s8,  s0\n\t"
        "vmul.f32 s28, s8,  s3\n\t"
        "vmla.f32 s24, s12, s1\n\t"
        "vmla.f32 s28, s12, s4\n\t"
        "vmla.f32 s24, s16, s2\n\t"
        "vmla.f32 s28, s16, s5\n\t"
        "vadd.f32 s24, s24, s20\n\t"
        "vadd.f32 s28, s28, s20\n\t"
        "vstmia %[dst]!, {s24-s31}\n\t"
        "sub    %[n], %[n], #2\n\t"
        "cmp    %[n], #2\n\t"
        "bhs    1b\n\t"
        "2:\n\t"
        "cmp    %[n], #0\n\t"
        "beq    3f\n\t"
        "vldmia %[in], {s0-s2}\n\t"
        "vmul.f32 s24, s8,  s0\n\t"
        "vmla.f32 s24, s12, s1\n\t"
        "vmla.f32 s24, s16, s2\n\t"
        "vadd.f32 s24, s24, s20\n\t"
        "vstmia %[dst], {s24-s27}\n\t"
        "3:\n\t"
        "vmsr   fpscr, %[old_f]\n\t"
        : [in] "+r"(in), [dst] "+r"(dst), [n] "+r"(n),
          [old_f] "=&r"(old_fpscr), [tmp] "=&r"(tmp)
        : [mp] "r"(&mp[0][0])
        : "s0","s1","s2","s3","s4","s5","s6","s7",
          "s8","s9","s10","s11","s12","s13","s14","s15",
          "s16","s17","s18","s19","s20","s21","s22","s23",
          "s24","s25","s26","s27","s28","s29","s30","s31",
          "cc", "memory"
    );
#else
    arm11_vtx_transform_c(mp, xyz, out, count);
#endif
}

/* ------------------------------------------------------------------------- */
/* 4x4 * vec3 rotation + translation helper                                  */
/* ------------------------------------------------------------------------- */

static inline void arm11_mtx4_transform_vec_ref(const float m[4][4], const float v[3],
                                                float out[3]) {
    float r[3];
    for (int i = 0; i < 3; i++)
        r[i] = ((m[0][i] * v[0] + m[1][i] * v[1]) + m[2][i] * v[2]) + m[3][i];
    out[0] = r[0]; out[1] = r[1]; out[2] = r[2];
}

static inline void arm11_mtx4_transform_vec_c(const float m[4][4], const float v[3],
                                              float out[3]) {
    const float x = v[0], y = v[1], z = v[2];
    float r0 = ((m[0][0] * x + m[1][0] * y) + m[2][0] * z) + m[3][0];
    float r1 = ((m[0][1] * x + m[1][1] * y) + m[2][1] * z) + m[3][1];
    float r2 = ((m[0][2] * x + m[1][2] * y) + m[2][2] * z) + m[3][2];
    out[0] = r0; out[1] = r1; out[2] = r2;
}

static inline void arm11_mtx4_transform_vec_vfp_scalar(const float m[4][4],
                                                       const float v[3], float out[3]) {
#if ARM11_VFP_ASM
    uint32_t old_fpscr, tmp;
    register const float *mp __asm__("r0") = &m[0][0];
    register const float *vp __asm__("r1") = v;
    register float *op __asm__("r2") = out;
    __asm__ volatile(
        ".syntax unified\n\t"
        "vmrs   %[old_f], fpscr\n\t"
        "bic    %[tmp], %[old_f], #0x00370000\n\t"
        "vmsr   fpscr, %[tmp]\n\t"
        "vldmia %[mp], {s8-s23}\n\t"
        "vldmia %[vp], {s0-s2}\n\t"
        "vmul.f32 s24, s8,  s0\n\t"
        "vmul.f32 s25, s9,  s0\n\t"
        "vmul.f32 s26, s10, s0\n\t"
        "vmla.f32 s24, s12, s1\n\t"
        "vmla.f32 s25, s13, s1\n\t"
        "vmla.f32 s26, s14, s1\n\t"
        "vmla.f32 s24, s16, s2\n\t"
        "vmla.f32 s25, s17, s2\n\t"
        "vmla.f32 s26, s18, s2\n\t"
        "vadd.f32 s24, s24, s20\n\t"
        "vadd.f32 s25, s25, s21\n\t"
        "vadd.f32 s26, s26, s22\n\t"
        "vstmia %[op], {s24-s26}\n\t"
        "vmsr   fpscr, %[old_f]\n\t"
        : [old_f] "=&r"(old_fpscr), [tmp] "=&r"(tmp)
        : [mp] "r"(mp), [vp] "r"(vp), [op] "r"(op)
        : "s0","s1","s2","s3","s4","s5","s6","s7",
          "s8","s9","s10","s11","s12","s13","s14","s15",
          "s16","s17","s18","s19","s20","s21","s22","s23",
          "s24","s25","s26","s27","memory"
    );
#else
    arm11_mtx4_transform_vec_c(m, v, out);
#endif
}

static inline void arm11_mtx4_rotate_vec_c(const float m[4][4],
                                           const float v[3], float out[3]) {
    float x = v[0], y = v[1], z = v[2];
    float r0 = (m[0][0] * x + m[1][0] * y) + m[2][0] * z;
    float r1 = (m[0][1] * x + m[1][1] * y) + m[2][1] * z;
    float r2 = (m[0][2] * x + m[1][2] * y) + m[2][2] * z;
    out[0] = r0; out[1] = r1; out[2] = r2;
}

static inline void arm11_mtx4_rotate_vec_vfp_scalar(const float m[4][4],
                                                    const float v[3], float out[3]) {
#if ARM11_VFP_ASM
    uint32_t old_fpscr, tmp;
    register const float *mp __asm__("r0") = &m[0][0];
    register const float *vp __asm__("r1") = v;
    register float *op __asm__("r2") = out;
    __asm__ volatile(
        ".syntax unified\n\t"
        "vmrs   %[old_f], fpscr\n\t"
        "bic    %[tmp], %[old_f], #0x00370000\n\t"
        "vmsr   fpscr, %[tmp]\n\t"
        "vldmia %[mp], {s8-s19}\n\t"
        "vldmia %[vp], {s0-s2}\n\t"
        "vmul.f32 s24, s8,  s0\n\t"
        "vmul.f32 s25, s9,  s0\n\t"
        "vmul.f32 s26, s10, s0\n\t"
        "vmla.f32 s24, s12, s1\n\t"
        "vmla.f32 s25, s13, s1\n\t"
        "vmla.f32 s26, s14, s1\n\t"
        "vmla.f32 s24, s16, s2\n\t"
        "vmla.f32 s25, s17, s2\n\t"
        "vmla.f32 s26, s18, s2\n\t"
        "vstmia %[op], {s24-s26}\n\t"
        "vmsr   fpscr, %[old_f]\n\t"
        : [old_f] "=&r"(old_fpscr), [tmp] "=&r"(tmp)
        : [mp] "r"(mp), [vp] "r"(vp), [op] "r"(op)
        : "s0","s1","s2",
          "s8","s9","s10","s11","s12","s13","s14","s15",
          "s16","s17","s18","s19",
          "s24","s25","s26","memory"
    );
#else
    arm11_mtx4_rotate_vec_c(m, v, out);
#endif
}

static inline void arm11_mtx4_scale12_vfp_vector(float scalar, float *m) {
#if ARM11_VFP_ASM
    uint32_t old_fpscr, tmp;
    __asm__ volatile(
        ".syntax unified\n\t"
        "vmrs   %[old_f], fpscr\n\t"
        "bic    %[tmp], %[old_f], #0x00370000\n\t"
        "orr    %[tmp], %[tmp],   #0x00030000\n\t" /* LEN=4, STRIDE=1 */
        "vmsr   fpscr, %[tmp]\n\t"
        "vmov   s0, %[sc]\n\t"
        "vldmia %[mp], {s8-s19}\n\t"
        "vmul.f32 s8,  s8,  s0\n\t"
        "vmul.f32 s12, s12, s0\n\t"
        "vmul.f32 s16, s16, s0\n\t"
        "vstmia %[mp], {s8-s19}\n\t"
        "vmsr   fpscr, %[old_f]\n\t"
        : [old_f] "=&r"(old_fpscr), [tmp] "=&r"(tmp)
        : [mp] "r"(m), [sc] "r"(scalar)
        : "s0",
          "s8","s9","s10","s11","s12","s13","s14","s15",
          "s16","s17","s18","s19","memory"
    );
#else
    for (int i = 0; i < 12; i++) m[i] *= scalar;
#endif
}

#endif
