#ifndef ARM11_COMMON_H
#define ARM11_COMMON_H

/* Reusable ARM11 (ARMv6K / VFPv2) optimization helpers for Nintendo 3DS
 * homebrew ports. No Eyes of Gold headers are required. Include this file
 * before the kernel headers.
 *
 * Assembly gates follow the repository convention:
 *   integer kernels: __3DS__ && __ARM_ARCH_6K__ && !__thumb__
 *   VFP kernels:     an additional __VFP_FP__ && !__SOFTFP__
 * On the host, or when a gate is false, every kernel uses its exact C
 * fallback so host tests exercise the same API. */

#include <stdint.h>

#if defined(__cplusplus)
#define ARM11_RESTRICT __restrict__
#else
#define ARM11_RESTRICT restrict
#endif

#if defined(__3DS__) && defined(__ARM_ARCH_6K__) && !defined(__thumb__)
#define ARM11_ASM 1
#else
#define ARM11_ASM 0
#endif

#if ARM11_ASM && defined(__VFP_FP__) && !defined(__SOFTFP__)
#define ARM11_VFP_ASM 1
#else
#define ARM11_VFP_ASM 0
#endif

/* Integer clamping helpers. The ARM paths use SSAT/USAT where it is safe;
 * the C paths match the exact integer result for all int32_t inputs. */
static inline int16_t arm11_clamp16(int32_t v) {
    return v < -32768 ? (int16_t)-32768 : v > 32767 ? (int16_t)32767 : (int16_t)v;
}

static inline uint8_t arm11_clamp_u8(int32_t v) {
    return v < 0 ? (uint8_t)0 : v > 255 ? (uint8_t)255 : (uint8_t)v;
}

/* CPU feature/ABI sanity flags for diagnostics and benchmark reports. */
static inline const char *arm11_asm_mode(void) {
#if ARM11_ASM
    return "ARMv6K integer assembly";
#else
    return "C fallback (integer assembly gated off)";
#endif
}

static inline const char *arm11_vfp_mode(void) {
#if ARM11_VFP_ASM
    return "VFPv2 assembly";
#else
    return "C fallback (VFP assembly gated off)";
#endif
}

#endif
