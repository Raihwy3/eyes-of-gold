#ifndef EOG_PICA_TEXTURE_FORMAT_H
#define EOG_PICA_TEXTURE_FORMAT_H
#include <3ds/types.h>
#include <3ds/gpu/gpu.h>
#include <algorithm>
#include <cstdint>
#include <cstring>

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
  bool all_opaque = true;
  bool all_binary_alpha = true;
  bool all_gray = true;
  bool all_rgba4 = true;
  bool all_5551 = true;
  const size_t count = size_t(w) * size_t(h);
  for (size_t i = 0; i < count; ++i) {
    const uint8_t r = rgba[i * 4];
    const uint8_t g = rgba[i * 4 + 1];
    const uint8_t b = rgba[i * 4 + 2];
    const uint8_t a = rgba[i * 4 + 3];
    if (a != 255) {
      all_opaque = false;
      if (a != 0)
        all_binary_alpha = false;
    }
    if (all_gray && (r != g || g != b))
      all_gray = false;
    if (all_rgba4 &&
        (((r ^ (r >> 4)) | (g ^ (g >> 4)) | (b ^ (b >> 4)) | (a ^ (a >> 4))) &
         15u) != 0)
      all_rgba4 = false;
    if (all_5551) {
      const uint8_t r5 = uint8_t(((r >> 3) << 3) | (r >> 5));
      const uint8_t g5 = uint8_t(((g >> 3) << 3) | (g >> 5));
      const uint8_t b5 = uint8_t(((b >> 3) << 3) | (b >> 5));
      if (r != r5 || g != g5 || b != b5)
        all_5551 = false;
    }
    if (!all_opaque && !all_binary_alpha && !all_gray && !all_rgba4 && !all_5551)
      return GPU_RGBA8;
  }
  if (all_gray && all_opaque)
    return GPU_L8;
  if (all_gray)
    return GPU_LA8;
  if (all_rgba4)
    return GPU_RGBA4;
  if (all_binary_alpha && all_5551)
    return GPU_RGBA5551;
  if (all_opaque)
    return GPU_RGB565;
  return GPU_RGBA8;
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
  static constexpr uint8_t morton_xy[8] = {0, 1, 4, 5, 16, 17, 20, 21};
  const unsigned bpp = pica_tex_bpp(fmt);
  const unsigned tiles_x = pw >> 3;
  const unsigned tiles_y = ph >> 3;
  const size_t tile_bytes = 64u * bpp;
  for (unsigned ty = 0; ty < tiles_y; ++ty) {
    const unsigned y0 = ty << 3;
    const bool full_y = y0 + 8u <= h;
    for (unsigned tx = 0; tx < tiles_x; ++tx) {
      const unsigned x0 = tx << 3;
      uint8_t *tile = dst + (size_t(ty) * tiles_x + tx) * tile_bytes;
      if (full_y && x0 + 8u <= w) {
        for (unsigned ly = 0; ly < 8; ++ly) {
          const unsigned my = unsigned(morton_xy[ly]) << 1;
          const uint8_t *row = rgba + (size_t(y0 + ly) * w + x0) * 4u;
          for (unsigned lx = 0; lx < 8; ++lx) {
            pica_store_texel(tile + (my + morton_xy[lx]) * bpp, row + lx * 4u,
                             fmt);
          }
        }
      } else {
        for (unsigned ly = 0; ly < 8; ++ly) {
          const unsigned my = unsigned(morton_xy[ly]) << 1;
          const unsigned sy = std::min(y0 + ly, h - 1u);
          const uint8_t *row = rgba + size_t(sy) * w * 4u;
          for (unsigned lx = 0; lx < 8; ++lx) {
            const unsigned sx = std::min(x0 + lx, w - 1u);
            pica_store_texel(tile + (my + morton_xy[lx]) * bpp, row + sx * 4u,
                             fmt);
          }
        }
      }
    }
  }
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
