#ifndef ARM11_TEXTURE_H
#define ARM11_TEXTURE_H

/* Reusable ARM11 texture conversion kernels for PICA200-style tiled textures.
 *
 * Format values match GPU_TEXCOLOR from libctru for convenient interop, but
 * this header does not include libctru.
 *
 * Swizzle output layout: 8x8 Morton tiles, source rows are RGBA8 bytes, edges
 * are clamped to w-1/h-1 like pica_swizzle_texture. pw/ph must be multiples
 * of 8. bpp: L8/A8=1, LA8/RGBA4/RGBA5551/RGB565=2, RGBA8=4. */

#include <stdint.h>
#include <stddef.h>
#include "arm11_common.h"

enum arm11_tex_format {
    ARM11_TEX_RGBA8    = 0x0,
    ARM11_TEX_RGB8     = 0x1,
    ARM11_TEX_RGBA5551 = 0x2,
    ARM11_TEX_RGB565   = 0x3,
    ARM11_TEX_RGBA4    = 0x4,
    ARM11_TEX_LA8      = 0x5,
    ARM11_TEX_HILO8    = 0x6,
    ARM11_TEX_L8       = 0x7,
    ARM11_TEX_A8       = 0x8,
    ARM11_TEX_LA4      = 0x9,
    ARM11_TEX_L4       = 0xA,
    ARM11_TEX_A4       = 0xB,
    ARM11_TEX_ETC1     = 0xC,
    ARM11_TEX_ETC1A4   = 0xD
};

static inline unsigned arm11_tex_bpp(unsigned fmt) {
    switch (fmt) {
    case ARM11_TEX_L8:
    case ARM11_TEX_A8:
    case ARM11_TEX_LA4:
    case ARM11_TEX_L4:
    case ARM11_TEX_A4:
        return 1;
    case ARM11_TEX_LA8:
    case ARM11_TEX_RGBA4:
    case ARM11_TEX_RGBA5551:
    case ARM11_TEX_RGB565:
    case ARM11_TEX_HILO8:
    case ARM11_TEX_ETC1:
    case ARM11_TEX_ETC1A4:
        return 2;
    case ARM11_TEX_RGB8:
        return 3;
    case ARM11_TEX_RGBA8:
    default:
        return 4;
    }
}

static inline void arm11_tex_store_ref(uint8_t *out, const uint8_t *src, unsigned fmt) {
    const uint8_t r = src[0], g = src[1], b = src[2], a = src[3];
    switch (fmt) {
    case ARM11_TEX_L8:
        out[0] = r;
        break;
    case ARM11_TEX_A8:
        out[0] = a;
        break;
    case ARM11_TEX_LA8:
        out[0] = a;
        out[1] = r;
        break;
    case ARM11_TEX_RGBA4:
        out[0] = (uint8_t)((b & 0xf0u) | (a >> 4));
        out[1] = (uint8_t)((r & 0xf0u) | (g >> 4));
        break;
    case ARM11_TEX_RGBA5551: {
        const uint16_t p = (uint16_t)(((r >> 3) << 11) | ((g >> 3) << 6) |
                                      ((b >> 3) << 1) | (a >> 7));
        out[0] = (uint8_t)p;
        out[1] = (uint8_t)(p >> 8);
        break;
    }
    case ARM11_TEX_RGB565: {
        const uint16_t p = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
        out[0] = (uint8_t)p;
        out[1] = (uint8_t)(p >> 8);
        break;
    }
    case ARM11_TEX_RGBA8:
    default:
        out[0] = a;
        out[1] = b;
        out[2] = g;
        out[3] = r;
        break;
    }
}

/* Lossless format selection matching pica_choose_texture_format. */
static inline unsigned arm11_tex_choose_format_ref(const uint8_t *rgba,
                                                   unsigned w, unsigned h) {
    int all_opaque = 1, all_binary_alpha = 1, all_gray = 1;
    int all_rgba4 = 1, all_5551 = 1;
    const uint64_t count = (uint64_t)w * (uint64_t)h;
    for (uint64_t i = 0; i < count; ++i) {
        const uint8_t r = rgba[i * 4], g = rgba[i * 4 + 1];
        const uint8_t b = rgba[i * 4 + 2], a = rgba[i * 4 + 3];
        if (a != 255) {
            all_opaque = 0;
            if (a != 0) all_binary_alpha = 0;
        }
        if (all_gray && (r != g || g != b)) all_gray = 0;
        if (all_rgba4 &&
            (((r ^ (r >> 4)) | (g ^ (g >> 4)) | (b ^ (b >> 4)) |
              (a ^ (a >> 4))) & 15u) != 0)
            all_rgba4 = 0;
        if (all_5551) {
            const uint8_t r5 = (uint8_t)(((r >> 3) << 3) | (r >> 5));
            const uint8_t g5 = (uint8_t)(((g >> 3) << 3) | (g >> 5));
            const uint8_t b5 = (uint8_t)(((b >> 3) << 3) | (b >> 5));
            if (r != r5 || g != g5 || b != b5) all_5551 = 0;
        }
        if (!all_opaque && !all_binary_alpha && !all_gray &&
            !all_rgba4 && !all_5551)
            return ARM11_TEX_RGBA8;
    }
    if (all_gray && all_opaque) return ARM11_TEX_L8;
    if (all_gray) return ARM11_TEX_LA8;
    if (all_rgba4) return ARM11_TEX_RGBA4;
    if (all_binary_alpha && all_5551) return ARM11_TEX_RGBA5551;
    if (all_opaque) return ARM11_TEX_RGB565;
    return ARM11_TEX_RGBA8;
}

static inline unsigned arm11_tex_choose_format_c(const uint8_t *ARM11_RESTRICT rgba,
                                                 unsigned w, unsigned h) {
    uint32_t all_opaque = 1, all_binary_alpha = 1, all_gray = 1;
    uint32_t all_rgba4 = 1, all_5551 = 1;
    const uint32_t count = w * h;
    const uint32_t *p = (const uint32_t *)rgba;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t v = p[i];
        const uint32_t r = v & 0xffu, g = (v >> 8) & 0xffu;
        const uint32_t b = (v >> 16) & 0xffu, a = v >> 24;
        if (a != 255u) {
            all_opaque = 0;
            if (a != 0u) all_binary_alpha = 0;
        }
        if (all_gray && (r != g || g != b)) all_gray = 0;
        if (all_rgba4 &&
            (((r ^ (r >> 4)) | (g ^ (g >> 4)) | (b ^ (b >> 4)) |
              (a ^ (a >> 4))) & 15u) != 0)
            all_rgba4 = 0;
        if (all_5551) {
            const uint32_t r5 = ((r >> 3) << 3) | (r >> 5);
            const uint32_t g5 = ((g >> 3) << 3) | (g >> 5);
            const uint32_t b5 = ((b >> 3) << 3) | (b >> 5);
            if (r != r5 || g != g5 || b != b5) all_5551 = 0;
        }
        if (!all_opaque && !all_binary_alpha && !all_gray &&
            !all_rgba4 && !all_5551)
            return ARM11_TEX_RGBA8;
    }
    if (all_gray && all_opaque) return ARM11_TEX_L8;
    if (all_gray) return ARM11_TEX_LA8;
    if (all_rgba4) return ARM11_TEX_RGBA4;
    if (all_binary_alpha && all_5551) return ARM11_TEX_RGBA5551;
    if (all_opaque) return ARM11_TEX_RGB565;
    return ARM11_TEX_RGBA8;
}

/* General Morton swizzle (reference). Handles padded destinations and edge
 * clamping exactly like pica_swizzle_texture. */
static inline void arm11_tex_swizzle_ref(const uint8_t *rgba, unsigned w,
                                         unsigned h, uint8_t *dst,
                                         unsigned pw, unsigned ph, unsigned fmt) {
    static const uint8_t morton_xy[8] = {0, 1, 4, 5, 16, 17, 20, 21};
    const unsigned bpp = arm11_tex_bpp(fmt);
    const unsigned tiles_x = pw >> 3;
    const unsigned tiles_y = ph >> 3;
    const size_t tile_bytes = 64u * bpp;
    for (unsigned ty = 0; ty < tiles_y; ++ty) {
        const unsigned y0 = ty << 3;
        const int full_y = y0 + 8u <= h;
        for (unsigned tx = 0; tx < tiles_x; ++tx) {
            const unsigned x0 = tx << 3;
            uint8_t *tile = dst + ((size_t)(ty) * tiles_x + tx) * tile_bytes;
            if (full_y && x0 + 8u <= w) {
                for (unsigned ly = 0; ly < 8; ++ly) {
                    const unsigned my = (unsigned)morton_xy[ly] << 1;
                    const uint8_t *row = rgba + ((size_t)(y0 + ly) * w + x0) * 4u;
                    for (unsigned lx = 0; lx < 8; ++lx) {
                        arm11_tex_store_ref(tile + (my + morton_xy[lx]) * bpp,
                                            row + lx * 4u, fmt);
                    }
                }
            } else {
                for (unsigned ly = 0; ly < 8; ++ly) {
                    const unsigned my = (unsigned)morton_xy[ly] << 1;
                    const unsigned sy = (y0 + ly < h) ? (y0 + ly) : (h - 1u);
                    const uint8_t *row = rgba + (size_t)sy * w * 4u;
                    for (unsigned lx = 0; lx < 8; ++lx) {
                        const unsigned sx = (x0 + lx < w) ? (x0 + lx) : (w - 1u);
                        arm11_tex_store_ref(tile + (my + morton_xy[lx]) * bpp,
                                            row + sx * 4u, fmt);
                    }
                }
            }
        }
    }
}

/* Optimized C: specialized word path for full RGBA8 and RGB565 textures,
 * generic fallback otherwise. */
static inline void arm11_tex_swizzle_c(const uint8_t *ARM11_RESTRICT rgba, unsigned w,
                                       unsigned h, uint8_t *ARM11_RESTRICT dst,
                                       unsigned pw, unsigned ph, unsigned fmt) {
    static const uint8_t morton_xy[8] = {0, 1, 4, 5, 16, 17, 20, 21};
    const unsigned full = (pw == w) && (ph == h) &&
                          ((w | h) & 7u) == 0 && w && h;
    if (full && fmt == ARM11_TEX_RGBA8 &&
        (((uintptr_t)rgba | (uintptr_t)dst) & 3u) == 0) {
        const unsigned tiles_x = w >> 3;
        const unsigned tiles_y = h >> 3;
        for (unsigned ty = 0; ty < tiles_y; ++ty) {
            for (unsigned tx = 0; tx < tiles_x; ++tx) {
                uint32_t *tile = (uint32_t *)(dst + (size_t)(ty * tiles_x + tx) * 256u);
                for (unsigned ly = 0; ly < 8; ++ly) {
                    const unsigned my = (unsigned)morton_xy[ly] << 1;
                    const uint32_t *row = (const uint32_t *)(rgba +
                        ((size_t)(ty * 8u + ly) * w + tx * 8u) * 4u);
                    for (unsigned lx = 0; lx < 8; ++lx) {
                        tile[my + morton_xy[lx]] = __builtin_bswap32(row[lx]);
                    }
                }
            }
        }
        return;
    }
    if (full && fmt == ARM11_TEX_RGB565) {
        const unsigned tiles_x = w >> 3;
        const unsigned tiles_y = h >> 3;
        for (unsigned ty = 0; ty < tiles_y; ++ty) {
            for (unsigned tx = 0; tx < tiles_x; ++tx) {
                uint16_t *tile = (uint16_t *)(dst + (size_t)(ty * tiles_x + tx) * 128u);
                for (unsigned ly = 0; ly < 8; ++ly) {
                    const unsigned my = (unsigned)morton_xy[ly] << 1;
                    const uint8_t *row = rgba + ((size_t)(ty * 8u + ly) * w +
                                                 tx * 8u) * 4u;
                    for (unsigned lx = 0; lx < 8; ++lx) {
                        const uint8_t *s = row + lx * 4u;
                        const uint16_t p = (uint16_t)(((s[0] >> 3) << 11) |
                                                      ((s[1] >> 2) << 5) |
                                                      (s[2] >> 3));
                        tile[my + morton_xy[lx]] = p;
                    }
                }
            }
        }
        return;
    }
    arm11_tex_swizzle_ref(rgba, w, h, dst, pw, ph, fmt);
}

/* ARMv6K assembly fast path for full, aligned RGBA8 textures. Each source
 * word is byte-reversed with REV (R,G,B,A -> A,B,G,R) and stored directly to
 * its Morton offset. Other shapes/formats fall back to optimized C. */
static inline void arm11_tex_swizzle_asm(const uint8_t *rgba, unsigned w,
                                         unsigned h, uint8_t *dst,
                                         unsigned pw, unsigned ph, unsigned fmt) {
#if ARM11_ASM
    if (fmt == ARM11_TEX_RGBA8 && pw == w && ph == h &&
        ((w | h) & 7u) == 0 && w && h &&
        (((uintptr_t)rgba | (uintptr_t)dst) & 3u) == 0) {
        register const uint8_t *src __asm__("r0") = rgba;
        register uint32_t tiles_x __asm__("r1") = w >> 3;
        register uint32_t tiles_y __asm__("r2") = h >> 3;
        register uint8_t *out __asm__("r3") = dst;
        register uint32_t row_bytes __asm__("r4") = w * 4u;
        __asm__ volatile(
            ".syntax unified\n\t"
            "mov    r5, #0\n\t"              /* ty */
            "mov    r7, %[src]\n\t"          /* source tile-row base */
            "1:\n\t"                         /* ty loop */
            "cmp    r5, %[tiles_y]\n\t"
            "bhs    9f\n\t"
            "mov    r6, %[tiles_x]\n\t"      /* tx countdown */
            "2:\n\t"                         /* tx loop */
            "cmp    r6, #0\n\t"
            "beq    8f\n\t"
            "mov    r11, r7\n\t"             /* row pointer */
            /* ly 0, my = 0 */
            "ldr r10,[r11,#0];  rev r10,r10; str r10,[%[out],#0]\n\t"
            "ldr r10,[r11,#4];  rev r10,r10; str r10,[%[out],#4]\n\t"
            "ldr r10,[r11,#8];  rev r10,r10; str r10,[%[out],#16]\n\t"
            "ldr r10,[r11,#12]; rev r10,r10; str r10,[%[out],#20]\n\t"
            "ldr r10,[r11,#16]; rev r10,r10; str r10,[%[out],#64]\n\t"
            "ldr r10,[r11,#20]; rev r10,r10; str r10,[%[out],#68]\n\t"
            "ldr r10,[r11,#24]; rev r10,r10; str r10,[%[out],#80]\n\t"
            "ldr r10,[r11,#28]; rev r10,r10; str r10,[%[out],#84]\n\t"
            "add r11,r11,%[row]\n\t"
            /* ly 1, my = 2 */
            "ldr r10,[r11,#0];  rev r10,r10; str r10,[%[out],#8]\n\t"
            "ldr r10,[r11,#4];  rev r10,r10; str r10,[%[out],#12]\n\t"
            "ldr r10,[r11,#8];  rev r10,r10; str r10,[%[out],#24]\n\t"
            "ldr r10,[r11,#12]; rev r10,r10; str r10,[%[out],#28]\n\t"
            "ldr r10,[r11,#16]; rev r10,r10; str r10,[%[out],#72]\n\t"
            "ldr r10,[r11,#20]; rev r10,r10; str r10,[%[out],#76]\n\t"
            "ldr r10,[r11,#24]; rev r10,r10; str r10,[%[out],#88]\n\t"
            "ldr r10,[r11,#28]; rev r10,r10; str r10,[%[out],#92]\n\t"
            "add r11,r11,%[row]\n\t"
            /* ly 2, my = 8 */
            "ldr r10,[r11,#0];  rev r10,r10; str r10,[%[out],#32]\n\t"
            "ldr r10,[r11,#4];  rev r10,r10; str r10,[%[out],#36]\n\t"
            "ldr r10,[r11,#8];  rev r10,r10; str r10,[%[out],#48]\n\t"
            "ldr r10,[r11,#12]; rev r10,r10; str r10,[%[out],#52]\n\t"
            "ldr r10,[r11,#16]; rev r10,r10; str r10,[%[out],#96]\n\t"
            "ldr r10,[r11,#20]; rev r10,r10; str r10,[%[out],#100]\n\t"
            "ldr r10,[r11,#24]; rev r10,r10; str r10,[%[out],#112]\n\t"
            "ldr r10,[r11,#28]; rev r10,r10; str r10,[%[out],#116]\n\t"
            "add r11,r11,%[row]\n\t"
            /* ly 3, my = 10 */
            "ldr r10,[r11,#0];  rev r10,r10; str r10,[%[out],#40]\n\t"
            "ldr r10,[r11,#4];  rev r10,r10; str r10,[%[out],#44]\n\t"
            "ldr r10,[r11,#8];  rev r10,r10; str r10,[%[out],#56]\n\t"
            "ldr r10,[r11,#12]; rev r10,r10; str r10,[%[out],#60]\n\t"
            "ldr r10,[r11,#16]; rev r10,r10; str r10,[%[out],#104]\n\t"
            "ldr r10,[r11,#20]; rev r10,r10; str r10,[%[out],#108]\n\t"
            "ldr r10,[r11,#24]; rev r10,r10; str r10,[%[out],#120]\n\t"
            "ldr r10,[r11,#28]; rev r10,r10; str r10,[%[out],#124]\n\t"
            "add r11,r11,%[row]\n\t"
            /* ly 4, my = 32 */
            "ldr r10,[r11,#0];  rev r10,r10; str r10,[%[out],#128]\n\t"
            "ldr r10,[r11,#4];  rev r10,r10; str r10,[%[out],#132]\n\t"
            "ldr r10,[r11,#8];  rev r10,r10; str r10,[%[out],#144]\n\t"
            "ldr r10,[r11,#12]; rev r10,r10; str r10,[%[out],#148]\n\t"
            "ldr r10,[r11,#16]; rev r10,r10; str r10,[%[out],#192]\n\t"
            "ldr r10,[r11,#20]; rev r10,r10; str r10,[%[out],#196]\n\t"
            "ldr r10,[r11,#24]; rev r10,r10; str r10,[%[out],#208]\n\t"
            "ldr r10,[r11,#28]; rev r10,r10; str r10,[%[out],#212]\n\t"
            "add r11,r11,%[row]\n\t"
            /* ly 5, my = 34 */
            "ldr r10,[r11,#0];  rev r10,r10; str r10,[%[out],#136]\n\t"
            "ldr r10,[r11,#4];  rev r10,r10; str r10,[%[out],#140]\n\t"
            "ldr r10,[r11,#8];  rev r10,r10; str r10,[%[out],#152]\n\t"
            "ldr r10,[r11,#12]; rev r10,r10; str r10,[%[out],#156]\n\t"
            "ldr r10,[r11,#16]; rev r10,r10; str r10,[%[out],#200]\n\t"
            "ldr r10,[r11,#20]; rev r10,r10; str r10,[%[out],#204]\n\t"
            "ldr r10,[r11,#24]; rev r10,r10; str r10,[%[out],#216]\n\t"
            "ldr r10,[r11,#28]; rev r10,r10; str r10,[%[out],#220]\n\t"
            "add r11,r11,%[row]\n\t"
            /* ly 6, my = 40 */
            "ldr r10,[r11,#0];  rev r10,r10; str r10,[%[out],#160]\n\t"
            "ldr r10,[r11,#4];  rev r10,r10; str r10,[%[out],#164]\n\t"
            "ldr r10,[r11,#8];  rev r10,r10; str r10,[%[out],#176]\n\t"
            "ldr r10,[r11,#12]; rev r10,r10; str r10,[%[out],#180]\n\t"
            "ldr r10,[r11,#16]; rev r10,r10; str r10,[%[out],#224]\n\t"
            "ldr r10,[r11,#20]; rev r10,r10; str r10,[%[out],#228]\n\t"
            "ldr r10,[r11,#24]; rev r10,r10; str r10,[%[out],#240]\n\t"
            "ldr r10,[r11,#28]; rev r10,r10; str r10,[%[out],#244]\n\t"
            "add r11,r11,%[row]\n\t"
            /* ly 7, my = 42 */
            "ldr r10,[r11,#0];  rev r10,r10; str r10,[%[out],#168]\n\t"
            "ldr r10,[r11,#4];  rev r10,r10; str r10,[%[out],#172]\n\t"
            "ldr r10,[r11,#8];  rev r10,r10; str r10,[%[out],#184]\n\t"
            "ldr r10,[r11,#12]; rev r10,r10; str r10,[%[out],#188]\n\t"
            "ldr r10,[r11,#16]; rev r10,r10; str r10,[%[out],#232]\n\t"
            "ldr r10,[r11,#20]; rev r10,r10; str r10,[%[out],#236]\n\t"
            "ldr r10,[r11,#24]; rev r10,r10; str r10,[%[out],#248]\n\t"
            "ldr r10,[r11,#28]; rev r10,r10; str r10,[%[out],#252]\n\t"
            "add r7, r7, #32\n\t"            /* next tile in this row */
            "add %[out], %[out], #256\n\t"
            "sub r6, r6, #1\n\t"
            "b      2b\n\t"
            "8:\n\t"                         /* next tile row */
            "add r5, r5, #1\n\t"
            /* r7 advanced by w*4 during the tile row; add 7*w*4 */
            "add r7, r7, %[row], lsl #3\n\t"
            "sub r7, r7, %[row]\n\t"
            "b      1b\n\t"
            "9:\n\t"
            : [out] "+r"(out)
            : [src] "r"(src), [tiles_x] "r"(tiles_x), [tiles_y] "r"(tiles_y),
              [row] "r"(row_bytes)
            : "r5", "r6", "r7", "r10", "r11", "cc", "memory"
        );
    } else {
        arm11_tex_swizzle_c(rgba, w, h, dst, pw, ph, fmt);
    }
#else
    arm11_tex_swizzle_c(rgba, w, h, dst, pw, ph, fmt);
#endif
}

#endif
