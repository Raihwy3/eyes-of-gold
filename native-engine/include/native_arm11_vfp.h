#ifndef EOG_NATIVE_ARM11_VFP_H
#define EOG_NATIVE_ARM11_VFP_H

#include <stdint.h>
#include <string.h>

#if defined(__3DS__) && defined(__ARM_ARCH_6K__) && defined(__VFP_FP__) && !defined(__SOFTFP__)

static inline void native_mtx4_copy(void *dst, const void *src) {
    __asm__ volatile(
        ".syntax unified\n\t"
        "vldmia %[s], {s0-s15}\n\t"
        "vstmia %[d], {s0-s15}\n\t"
        :
        : [s] "r"(src), [d] "r"(dst)
        : "s0","s1","s2","s3","s4","s5","s6","s7",
          "s8","s9","s10","s11","s12","s13","s14","s15",
          "memory"
    );
}

static inline void native_mtx4_mul(float res[4][4], const float a[4][4], const float b[4][4]) {
    const float *ap = &a[0][0];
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
        : [bp] "r"(&b[0][0])
        : "s0","s1","s2","s3","s4","s5","s6","s7",
          "s8","s9","s10","s11","s12","s13","s14","s15",
          "s16","s17","s18","s19","s20","s21","s22","s23",
          "s24","s25","s26","s27","s28","s29","s30","s31",
          "memory"
    );
}

static inline void native_mtx4_mul_homog(float res[4][4], const float rhs[4][4], const float lhs[4][4]) {
    const float *ap = &rhs[0][0];
    float *rp = &res[0][0];
    uint32_t old_fpscr, tmp;
    uint32_t zero = 0u, one = 0x3f800000u;
    __asm__ volatile(
        ".syntax unified\n\t"
        "vmrs   %[old_f], fpscr\n\t"
        "bic    %[tmp], %[old_f], #0x00370000\n\t"
        "orr    %[tmp], %[tmp],   #0x00020000\n\t"
        "vmsr   fpscr, %[tmp]\n\t"
        "vldmia %[bp], {s8-s23}\n\t"
        "vldmia %[ap]!, {s0-s7}\n\t"
        "vmov   s27, %[zero]\n\t"
        "vmov   s31, %[zero]\n\t"
        "vmul.f32 s24, s8,  s0\n\t"
        "vmul.f32 s28, s8,  s4\n\t"
        "vmla.f32 s24, s12, s1\n\t"
        "vmla.f32 s28, s12, s5\n\t"
        "vmla.f32 s24, s16, s2\n\t"
        "vmla.f32 s28, s16, s6\n\t"
        "vldmia %[ap], {s0-s7}\n\t"
        "vstmia %[rp]!, {s24-s31}\n\t"
        "vmov   s31, %[one]\n\t"
        "vmul.f32 s24, s8,  s0\n\t"
        "vmul.f32 s28, s8,  s4\n\t"
        "vmla.f32 s24, s12, s1\n\t"
        "vmla.f32 s28, s12, s5\n\t"
        "vmla.f32 s24, s16, s2\n\t"
        "vmla.f32 s28, s16, s6\n\t"
        "vadd.f32 s28, s28, s20\n\t"
        "vstmia %[rp], {s24-s31}\n\t"
        "vmsr   fpscr, %[old_f]\n\t"
        : [ap] "+r"(ap), [rp] "+r"(rp), [old_f] "=&r"(old_fpscr), [tmp] "=&r"(tmp)
        : [bp] "r"(&lhs[0][0]), [zero] "r"(zero), [one] "r"(one)
        : "s0","s1","s2","s3","s4","s5","s6","s7",
          "s8","s9","s10","s11","s12","s13","s14","s15",
          "s16","s17","s18","s19","s20","s21","s22","s23",
          "s24","s25","s26","s27","s28","s29","s30","s31",
          "memory"
    );
}

static inline void native_vtx_transform_f32_batch(const float mp[4][4], const float (*xyz)[3], float (*out)[4], unsigned count) {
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
}

#else

static inline void native_mtx4_copy(void *dst, const void *src) {
    memcpy(dst, src, 64);
}

static inline void native_mtx4_mul(float res[4][4], const float a[4][4], const float b[4][4]) {
    float tmp[4][4];
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            tmp[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + a[i][3] * b[3][j];
        }
    }
    memcpy(res, tmp, sizeof(tmp));
}

static inline void native_mtx4_mul_homog(float res[4][4], const float rhs[4][4], const float lhs[4][4]) {
    float tmp[4][4];
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 4; j++) {
            tmp[j][i] = lhs[0][i] * rhs[j][0] + lhs[1][i] * rhs[j][1] + lhs[2][i] * rhs[j][2];
            if (j == 3) {
                tmp[j][i] += lhs[3][i];
            }
        }
    }
    tmp[0][3] = 0.0f;
    tmp[1][3] = 0.0f;
    tmp[2][3] = 0.0f;
    tmp[3][3] = 1.0f;
    memcpy(res, tmp, sizeof(tmp));
}

static inline void native_vtx_transform_f32_batch(const float mp[4][4], const float (*xyz)[3], float (*out)[4], unsigned count) {
    for (unsigned k = 0; k < count; k++) {
        const float x = xyz[k][0], y = xyz[k][1], z = xyz[k][2];
        out[k][0] = ((x * mp[0][0] + y * mp[1][0]) + z * mp[2][0]) + mp[3][0];
        out[k][1] = ((x * mp[0][1] + y * mp[1][1]) + z * mp[2][1]) + mp[3][1];
        out[k][2] = ((x * mp[0][2] + y * mp[1][2]) + z * mp[2][2]) + mp[3][2];
        out[k][3] = ((x * mp[0][3] + y * mp[1][3]) + z * mp[2][3]) + mp[3][3];
    }
}

#endif

#endif
