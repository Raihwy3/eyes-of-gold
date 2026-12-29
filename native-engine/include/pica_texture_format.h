#ifndef EOG_PICA_TEXTURE_FORMAT_H
#define EOG_PICA_TEXTURE_FORMAT_H
#include <3ds/types.h>
#include <3ds/gpu/gpu.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include "arm11/arm11_texture.h"

/* Lossless compact PICA200 texture format selection, Morton-tiled swizzling,
 * and direct Morton-tiled 2x2 mipmap generation (libcitro3d's
 * C3D_TexGenerateMipmap only handles GPU_RGBA8 and GPU_RGB8). */

inline unsigned pica_tex_bpp(GPU_TEXCOLOR fmt) {
  switch (fmt) {
  case GPU_L8:
  case GPU_A8:
    return 1;
  case GPU_LA8:
  case GPU_RGBA4:
  case GPU_RGBA5551:
  case GPU_RGB565:
    return 2;
  case GPU_RGB8:
    return 3;
  case GPU_RGBA8:
  default:
    return 4;
  }
}

inline GPU_TEXCOLOR pica_choose_texture_format(const uint8_t *rgba, unsigned w,
                                               unsigned h) {
  unsigned fmt = (((uintptr_t)rgba & 3u) == 0)
                     ? arm11_tex_choose_format_c(rgba, w, h)
                     : arm11_tex_choose_format_ref(rgba, w, h);
  return static_cast<GPU_TEXCOLOR>(fmt);
}

inline void pica_store_texel(uint8_t *out, const uint8_t *src,
                             GPU_TEXCOLOR fmt) {
  const uint8_t r = src[0], g = src[1], b = src[2], a = src[3];
  switch (fmt) {
  case GPU_L8:
    out[0] = r;
    break;
  case GPU_LA8:
    out[0] = a;
    out[1] = r;
    break;
  case GPU_RGBA4:
    out[0] = uint8_t((b & 0xf0u) | (a >> 4));
    out[1] = uint8_t((r & 0xf0u) | (g >> 4));
    break;
  case GPU_RGBA5551: {
    const uint16_t p = uint16_t(((r >> 3) << 11) | ((g >> 3) << 6) |
                                ((b >> 3) << 1) | (a >> 7));
    out[0] = uint8_t(p);
    out[1] = uint8_t(p >> 8);
    break;
  }
  case GPU_RGB565: {
    const uint16_t p =
        uint16_t(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    out[0] = uint8_t(p);
    out[1] = uint8_t(p >> 8);
    break;
  }
  case GPU_RGBA8:
  default:
    out[0] = a;
    out[1] = b;
    out[2] = g;
    out[3] = r;
    break;
  }
}

inline void pica_swizzle_texture(const uint8_t *rgba, unsigned w, unsigned h,
                                 uint8_t *dst, unsigned pw, unsigned ph,
                                 GPU_TEXCOLOR fmt) {
  arm11_tex_swizzle_asm(rgba, w, h, dst, pw, ph, static_cast<unsigned>(fmt));
}

inline void pica_avg_texel(uint8_t *out, const uint8_t *in, GPU_TEXCOLOR fmt) {
  switch (fmt) {
  case GPU_L8:
    out[0] = uint8_t((unsigned(in[0]) + in[1] + in[2] + in[3] + 2u) >> 2);
    break;
  case GPU_LA8:
    out[0] = uint8_t((unsigned(in[0]) + in[2] + in[4] + in[6] + 2u) >> 2);
    out[1] = uint8_t((unsigned(in[1]) + in[3] + in[5] + in[7] + 2u) >> 2);
    break;
  case GPU_RGBA4: {
    unsigned b0 = 0, a0 = 0, g0 = 0, r0 = 0;
    for (unsigned i = 0; i < 4; ++i) {
      const uint8_t lo = in[i * 2];
      const uint8_t hi = in[i * 2 + 1];
      a0 += lo & 15u;
      b0 += lo >> 4;
      g0 += hi & 15u;
      r0 += hi >> 4;
    }
    out[0] = uint8_t((((b0 + 2u) >> 2) << 4) | ((a0 + 2u) >> 2));
    out[1] = uint8_t((((r0 + 2u) >> 2) << 4) | ((g0 + 2u) >> 2));
    break;
  }
  case GPU_RGBA5551: {
    unsigned r = 0, g = 0, b = 0, a = 0;
    for (unsigned i = 0; i < 4; ++i) {
      const uint16_t p = uint16_t(in[i * 2] | (uint16_t(in[i * 2 + 1]) << 8));
      r += (p >> 11) & 31u;
      g += (p >> 6) & 31u;
      b += (p >> 1) & 31u;
      a += p & 1u;
    }
    const uint16_t res =
        uint16_t((((r + 2u) >> 2) << 11) | (((g + 2u) >> 2) << 6) |
                 (((b + 2u) >> 2) << 1) | (a >= 2u ? 1u : 0u));
    out[0] = uint8_t(res);
    out[1] = uint8_t(res >> 8);
    break;
  }
  case GPU_RGB565: {
    unsigned r = 0, g = 0, b = 0;
    for (unsigned i = 0; i < 4; ++i) {
      const uint16_t p = uint16_t(in[i * 2] | (uint16_t(in[i * 2 + 1]) << 8));
      r += (p >> 11) & 31u;
      g += (p >> 5) & 63u;
      b += p & 31u;
    }
    const uint16_t res =
        uint16_t((((r + 2u) >> 2) << 11) | (((g + 2u) >> 2) << 5) |
                 ((b + 2u) >> 2));
    out[0] = uint8_t(res);
    out[1] = uint8_t(res >> 8);
    break;
  }
  case GPU_RGBA8:
  default:
    for (unsigned c = 0; c < 4; ++c) {
      out[c] = uint8_t((unsigned(in[c]) + in[4 + c] + in[8 + c] + in[12 + c] +
                        2u) >>
                       2);
    }
    break;
  }
}

inline void pica_generate_mipmaps(uint8_t *data, unsigned pw, unsigned ph,
                                  unsigned max_level, GPU_TEXCOLOR fmt) {
  const unsigned bpp = pica_tex_bpp(fmt);
  const size_t tile_bytes = 64u * bpp;
  uint8_t *parent = data;
  unsigned w = pw, h = ph;
  for (unsigned level = 1; level <= max_level; ++level) {
    if (w < 16u || h < 16u)
      break;
    const unsigned ptx = w >> 3;
    const unsigned cw = w >> 1, ch = h >> 1;
    const unsigned ctx = cw >> 3, cty = ch >> 3;
    uint8_t *child = parent + size_t(w) * size_t(h) * bpp;
    for (unsigned ty = 0; ty < cty; ++ty) {
      for (unsigned tx = 0; tx < ctx; ++tx) {
        uint8_t *ctile = child + (size_t(ty) * ctx + tx) * tile_bytes;
        for (unsigned q = 0; q < 4; ++q) {
          const unsigned px = (tx << 1) + (q & 1u);
          const unsigned py = (ty << 1) + (q >> 1);
          const uint8_t *ptile =
              parent + (size_t(py) * ptx + px) * tile_bytes;
          uint8_t *qout = ctile + q * 16u * bpp;
          for (unsigned k = 0; k < 16; ++k) {
            pica_avg_texel(qout + k * bpp, ptile + k * 4u * bpp, fmt);
          }
        }
      }
    }
    parent = child;
    w = cw;
    h = ch;
  }
}

#endif
