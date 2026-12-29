#ifndef ARM11_FAST3D_H
#define ARM11_FAST3D_H

/* Reusable ARM11 (ARMv6K + VFPv2) kernels for Fast3D vertex lighting,
 * clipping interpolation, and branchless float-to-integer attribute packing. */

#include <stdint.h>
#include "arm11_common.h"

/* Exact floor(value + 0.5f) saturated to [0, 255] for finite and NaN inputs. */
static inline uint8_t arm11_clip_u8_ref(float value) {
    float rounded = value + 0.5f;
    if (!(rounded > 0.0f)) return 0;
    if (rounded >= 255.0f) return 255;
    return (uint8_t)rounded;
}

static inline uint8_t arm11_clip_u8_asm(float value) {
#if ARM11_VFP_ASM
    uint32_t res;
    const float half = 0.5f;
    __asm__ volatile(
        ".syntax unified\n\t"
        "vadd.f32 %[v], %[v], %[h]\n\t"
        "vcmp.f32 %[v], #0.0\n\t"
        "vmrs     APSR_nzcv, fpscr\n\t"
        "movle    %[r], #0\n\t"
        "ble      1f\n\t"
        "vcvt.s32.f32 %[v], %[v]\n\t"
        "vmov     %[r], %[v]\n\t"
        "usat     %[r], #8, %[r]\n\t"
        "1:\n\t"
        : [v] "+t"(value), [r] "=&r"(res)
        : [h] "t"(half)
        : "cc"
    );
    return (uint8_t)res;
#else
    return arm11_clip_u8_ref(value);
#endif
}

/* Exact unsigned(clamp(v, 0.f, 1.f) * 255.f + 0.5f) using VFPv2 + USAT #8. */
static inline uint8_t arm11_unorm_to_u8_ref(float v) {
    if (!(v > 0.0f)) return 0;
    if (v >= 1.0f) return 255;
    return (uint8_t)(v * 255.0f + 0.5f);
}

static inline uint8_t arm11_unorm_to_u8_asm(float v) {
#if ARM11_VFP_ASM
    uint32_t res;
    const float scale = 255.0f;
    const float half = 0.5f;
    __asm__ volatile(
        ".syntax unified\n\t"
        "vcmp.f32 %[v], #0.0\n\t"
        "vmrs     APSR_nzcv, fpscr\n\t"
        "movle    %[r], #0\n\t"
        "ble      1f\n\t"
        "vmul.f32 %[v], %[v], %[sc]\n\t"
        "vadd.f32 %[v], %[v], %[h]\n\t"
        "vcvt.s32.f32 %[v], %[v]\n\t"
        "vmov     %[r], %[v]\n\t"
        "usat     %[r], #8, %[r]\n\t"
        "1:\n\t"
        : [v] "+t"(v), [r] "=&r"(res)
        : [sc] "t"(scale), [h] "t"(half)
        : "cc"
    );
    return (uint8_t)res;
#else
    return arm11_unorm_to_u8_ref(v);
#endif
}

/* Round-half-away-from-zero saturated to int16_t [-32768, 32767] via SSAT #16. */
static inline int16_t arm11_s16_round_sat_ref(float v) {
    if (v < -32768.0f) v = -32768.0f;
    else if (v > 32767.0f) v = 32767.0f;
    return (int16_t)(v >= 0.0f ? v + 0.5f : v - 0.5f);
}

static inline int16_t arm11_s16_round_sat_asm(float v) {
#if ARM11_VFP_ASM
    int32_t res;
    const float half = 0.5f;
    __asm__ volatile(
        ".syntax unified\n\t"
        "vcmp.f32 %[v], #0.0\n\t"
        "vmrs     APSR_nzcv, fpscr\n\t"
        "vaddge.f32 %[v], %[v], %[h]\n\t"
        "vsublt.f32 %[v], %[v], %[h]\n\t"
        "vcvt.s32.f32 %[v], %[v]\n\t"
        "vmov     %[r], %[v]\n\t"
        "ssat     %[r], #16, %[r]\n\t"
        : [v] "+t"(v), [r] "=&r"(res)
        : [h] "t"(half)
        : "cc"
    );
    return (int16_t)res;
#else
    return arm11_s16_round_sat_ref(v);
#endif
}

/* Directional + ambient vertex lighting in scalar VFPv2 + USAT #8.
 * Pre-scales the signed 8-bit normal by 1/127 once outside the light loop. */
static inline void arm11_light_vertex_ref(int8_t nx, int8_t ny, int8_t nz,
                                          const float (*coeffs)[3],
                                          const uint8_t *lights_col_base,
                                          uint32_t light_stride,
                                          uint32_t num_dir_lights,
                                          const uint8_t ambient[3],
                                          uint8_t out_rgb[3]) {
    int32_t r = ambient[0];
    int32_t g = ambient[1];
    int32_t b = ambient[2];
    for (uint32_t i = 0; i < num_dir_lights; i++) {
        float intensity = (nx * coeffs[i][0] + ny * coeffs[i][1] + nz * coeffs[i][2]) / 127.0f;
        if (intensity > 0.0f) {
            const uint8_t *col = lights_col_base + i * light_stride;
            r += (int32_t)(intensity * col[0]);
            g += (int32_t)(intensity * col[1]);
            b += (int32_t)(intensity * col[2]);
        }
    }
    out_rgb[0] = (uint8_t)(r > 255 ? 255 : (r < 0 ? 0 : r));
    out_rgb[1] = (uint8_t)(g > 255 ? 255 : (g < 0 ? 0 : g));
    out_rgb[2] = (uint8_t)(b > 255 ? 255 : (b < 0 ? 0 : b));
}

static inline void arm11_light_vertex_vfp_scalar(int8_t nx, int8_t ny, int8_t nz,
                                                 const float (*coeffs)[3],
                                                 const uint8_t *lights_col_base,
                                                 uint32_t light_stride,
                                                 uint32_t num_dir_lights,
                                                 const uint8_t ambient[3],
                                                 uint8_t out_rgb[3]) {
#if ARM11_VFP_ASM
    int32_t r = ambient[0];
    int32_t g = ambient[1];
    int32_t b = ambient[2];
    if (num_dir_lights) {
        const float inv127 = 1.0f / 127.0f;
        const float fnx = (float)nx * inv127;
        const float fny = (float)ny * inv127;
        const float fnz = (float)nz * inv127;
        const float *cp = &coeffs[0][0];
        const uint8_t *lp = lights_col_base;
        for (uint32_t i = 0; i < num_dir_lights; i++) {
            float intensity;
            __asm__ volatile(
                ".syntax unified\n\t"
                "vldmia   %[cp], {s12-s14}\n\t"
                "vmul.f32 %[in], %[x], s12\n\t"
                "vmla.f32 %[in], %[y], s13\n\t"
                "vmla.f32 %[in], %[z], s14\n\t"
                : [in] "=&t"(intensity)
                : [cp] "r"(cp), [x] "t"(fnx), [y] "t"(fny), [z] "t"(fnz)
                : "s12", "s13", "s14"
            );
            if (intensity > 0.0f) {
                r += (int32_t)(intensity * lp[0]);
                g += (int32_t)(intensity * lp[1]);
                b += (int32_t)(intensity * lp[2]);
            }
            cp += 3;
            lp += light_stride;
        }
    }
    __asm__ volatile(
        ".syntax unified\n\t"
        "usat %[r], #8, %[r]\n\t"
        "usat %[g], #8, %[g]\n\t"
        "usat %[b], #8, %[b]\n\t"
        : [r] "+r"(r), [g] "+r"(g), [b] "+r"(b)
    );
    out_rgb[0] = (uint8_t)r;
    out_rgb[1] = (uint8_t)g;
    out_rgb[2] = (uint8_t)b;
#else
    arm11_light_vertex_ref(nx, ny, nz, coeffs, lights_col_base, light_stride,
                           num_dir_lights, ambient, out_rgb);
#endif
}

/* 4-float linear interpolation out = a + (b - a) * t in VFPv2 vector mode. */
static inline void arm11_lerp4_ref(const float a[4], const float b[4],
                                   float t, float out[4]) {
    for (int i = 0; i < 4; i++) out[i] = a[i] + (b[i] - a[i]) * t;
}

static inline void arm11_lerp4_vfp_vector(const float a[4], const float b[4],
                                          float t, float out[4]) {
#if ARM11_VFP_ASM
    uint32_t old_fpscr, tmp;
    __asm__ volatile(
        ".syntax unified\n\t"
        "vmrs   %[old_f], fpscr\n\t"
        "bic    %[tmp], %[old_f], #0x00370000\n\t"
        "orr    %[tmp], %[tmp],   #0x00030000\n\t" /* LEN=4, STRIDE=1 */
        "vmsr   fpscr, %[tmp]\n\t"
        "vmov   s0, %[t]\n\t"
        "vldmia %[ap], {s8-s11}\n\t"
        "vldmia %[bp], {s12-s15}\n\t"
        "vsub.f32 s12, s12, s8\n\t"
        "vmla.f32 s8,  s12, s0\n\t"
        "vstmia %[op], {s8-s11}\n\t"
        "vmsr   fpscr, %[old_f]\n\t"
        : [old_f] "=&r"(old_fpscr), [tmp] "=&r"(tmp)
        : [ap] "r"(a), [bp] "r"(b), [op] "r"(out), [t] "r"(t)
        : "s0", "s8","s9","s10","s11", "s12","s13","s14","s15", "memory"
    );
#else
    arm11_lerp4_ref(a, b, t, out);
#endif
}

#endif
