#include "pica_texture_format.h"
#include <cassert>
#include <cstdio>
#include <vector>

static unsigned morton_idx(unsigned x, unsigned y) {
  return (x & 1u) | ((y & 1u) << 1) | ((x & 2u) << 1) | ((y & 2u) << 2) |
         ((x & 4u) << 2) | ((y & 4u) << 3);
}

static size_t texel_offset(unsigned x, unsigned y, unsigned pw, unsigned bpp) {
  return (((size_t(y >> 3) * (pw >> 3)) + (x >> 3)) * 64u +
          morton_idx(x & 7u, y & 7u)) *
         bpp;
}

static void unpack_texel(const uint8_t *in, uint8_t out[4], GPU_TEXCOLOR fmt) {
  switch (fmt) {
  case GPU_L8:
    out[0] = out[1] = out[2] = in[0];
    out[3] = 255;
    break;
  case GPU_LA8:
    out[0] = out[1] = out[2] = in[1];
    out[3] = in[0];
    break;
  case GPU_RGBA4: {
    const uint8_t a4 = in[0] & 15u, b4 = in[0] >> 4;
    const uint8_t g4 = in[1] & 15u, r4 = in[1] >> 4;
    out[0] = uint8_t((r4 << 4) | r4);
    out[1] = uint8_t((g4 << 4) | g4);
    out[2] = uint8_t((b4 << 4) | b4);
    out[3] = uint8_t((a4 << 4) | a4);
    break;
  }
  case GPU_RGBA5551: {
    const uint16_t p = uint16_t(in[0] | (uint16_t(in[1]) << 8));
    const uint8_t r = uint8_t((p >> 11) & 31u);
    const uint8_t g = uint8_t((p >> 6) & 31u);
    const uint8_t b = uint8_t((p >> 1) & 31u);
    out[0] = uint8_t((r << 3) | (r >> 2));
    out[1] = uint8_t((g << 3) | (g >> 2));
    out[2] = uint8_t((b << 3) | (b >> 2));
    out[3] = (p & 1u) ? 255 : 0;
    break;
  }
  case GPU_RGB565: {
    const uint16_t p = uint16_t(in[0] | (uint16_t(in[1]) << 8));
    const uint8_t r = uint8_t((p >> 11) & 31u);
    const uint8_t g = uint8_t((p >> 5) & 63u);
    const uint8_t b = uint8_t(p & 31u);
    out[0] = uint8_t((r << 3) | (r >> 2));
    out[1] = uint8_t((g << 2) | (g >> 4));
    out[2] = uint8_t((b << 3) | (b >> 2));
    out[3] = 255;
    break;
  }
  case GPU_RGBA8:
  default:
    out[0] = in[3];
    out[1] = in[2];
    out[2] = in[1];
    out[3] = in[0];
    break;
  }
}

static uint8_t rep5(unsigned v) { return uint8_t((v << 3) | (v >> 2)); }

static void verify_swizzle(const std::vector<uint8_t> &rgba, unsigned w,
                           unsigned h, unsigned pw, unsigned ph,
                           GPU_TEXCOLOR fmt, bool exact_rgb) {
  const unsigned bpp = pica_tex_bpp(fmt);
  std::vector<uint8_t> dst(size_t(pw) * ph * bpp, 0xcd);
  pica_swizzle_texture(rgba.data(), w, h, dst.data(), pw, ph, fmt);
  for (unsigned y = 0; y < ph; ++y) {
    for (unsigned x = 0; x < pw; ++x) {
      const unsigned sx = std::min(x, w - 1u), sy = std::min(y, h - 1u);
      const uint8_t *src = &rgba[(size_t(sy) * w + sx) * 4u];
      uint8_t dec[4];
      unpack_texel(&dst[texel_offset(x, y, pw, bpp)], dec, fmt);
      if (exact_rgb) {
        assert(dec[0] == src[0] && dec[1] == src[1] && dec[2] == src[2] &&
               dec[3] == src[3]);
      } else {
        assert((dec[0] >> 3) == (src[0] >> 3));
        assert((dec[1] >> 2) == (src[1] >> 2));
        assert((dec[2] >> 3) == (src[2] >> 3));
        assert(dec[3] == 255);
      }
    }
  }
}

static size_t mip_total_bytes(unsigned pw, unsigned ph, unsigned max_level,
                              unsigned bpp) {
  size_t total = 0;
  unsigned w = pw, h = ph;
  for (unsigned level = 0; level <= max_level; ++level) {
    total += size_t(w) * h * bpp;
    if (w > 8)
      w >>= 1;
    if (h > 8)
      h >>= 1;
  }
  return total;
}

static void verify_mipmaps(GPU_TEXCOLOR fmt, const std::vector<uint8_t> &rgba,
                           unsigned w, unsigned h) {
  const unsigned bpp = pica_tex_bpp(fmt);
  const unsigned max_level = 2;
  std::vector<uint8_t> dst(mip_total_bytes(w, h, max_level, bpp), 0xaa);
  pica_swizzle_texture(rgba.data(), w, h, dst.data(), w, h, fmt);
  pica_generate_mipmaps(dst.data(), w, h, max_level, fmt);

  const uint8_t *parent = dst.data();
  unsigned pw = w, ph = h;
  for (unsigned level = 1; level <= max_level; ++level) {
    const unsigned cw = pw >> 1, ch = ph >> 1;
    const uint8_t *child = parent + size_t(pw) * ph * bpp;
    for (unsigned y = 0; y < ch; ++y) {
      for (unsigned x = 0; x < cw; ++x) {
        uint8_t p[4][4];
        unpack_texel(&parent[texel_offset(x * 2, y * 2, pw, bpp)], p[0], fmt);
        unpack_texel(&parent[texel_offset(x * 2 + 1, y * 2, pw, bpp)], p[1],
                     fmt);
        unpack_texel(&parent[texel_offset(x * 2, y * 2 + 1, pw, bpp)], p[2],
                     fmt);
        unpack_texel(&parent[texel_offset(x * 2 + 1, y * 2 + 1, pw, bpp)], p[3],
                     fmt);
        uint8_t got[4];
        unpack_texel(&child[texel_offset(x, y, cw, bpp)], got, fmt);
        if (fmt == GPU_RGBA5551) {
          unsigned a_sum = 0;
          for (int i = 0; i < 4; ++i)
            a_sum += p[i][3] ? 1u : 0u;
          assert(got[3] == (a_sum >= 2u ? 255 : 0));
          for (int c = 0; c < 3; ++c) {
            unsigned s5 = 0;
            for (int i = 0; i < 4; ++i)
              s5 += p[i][c] >> 3;
            assert((got[c] >> 3) == ((s5 + 2u) >> 2));
          }
        } else if (fmt == GPU_RGB565) {
          const int shifts[3] = {3, 2, 3};
          for (int c = 0; c < 3; ++c) {
            unsigned sum = 0;
            for (int i = 0; i < 4; ++i)
              sum += p[i][c] >> shifts[c];
            assert(unsigned(got[c] >> shifts[c]) == ((sum + 2u) >> 2));
          }
          assert(got[3] == 255);
        } else if (fmt == GPU_RGBA4) {
          for (int c = 0; c < 4; ++c) {
            unsigned sum = 0;
            for (int i = 0; i < 4; ++i)
              sum += p[i][c] >> 4;
            assert((got[c] >> 4) == ((sum + 2u) >> 2));
          }
        } else {
          for (int c = 0; c < 4; ++c) {
            unsigned sum = 0;
            for (int i = 0; i < 4; ++i)
              sum += p[i][c];
            assert(got[c] == ((sum + 2u) >> 2));
          }
        }
      }
    }
    parent = child;
    pw = cw;
    ph = ch;
  }
}

int main() {
  const unsigned w = 32, h = 32;
  auto make = [&](auto fn) {
    std::vector<uint8_t> img(size_t(w) * h * 4);
    for (unsigned y = 0; y < h; ++y)
      for (unsigned x = 0; x < w; ++x)
        fn(x, y, &img[(size_t(y) * w + x) * 4u]);
    return img;
  };

  // L8: opaque grayscale
  auto l8 = make([](unsigned x, unsigned y, uint8_t *p) {
    p[0] = p[1] = p[2] = uint8_t((x * 7 + y * 13) & 255u);
    p[3] = 255;
  });
  assert(pica_choose_texture_format(l8.data(), w, h) == GPU_L8);
  assert(pica_tex_bpp(GPU_L8) == 1);
  verify_swizzle(l8, w, h, w, h, GPU_L8, true);
  verify_mipmaps(GPU_L8, l8, w, h);

  // LA8: grayscale with translucent alpha
  auto la8 = make([](unsigned x, unsigned y, uint8_t *p) {
    p[0] = p[1] = p[2] = uint8_t((x * 11 + y * 5) & 255u);
    p[3] = uint8_t((x * 3 + y * 17) & 255u);
  });
  assert(pica_choose_texture_format(la8.data(), w, h) == GPU_LA8);
  assert(pica_tex_bpp(GPU_LA8) == 2);
  verify_swizzle(la8, w, h, w, h, GPU_LA8, true);
  verify_mipmaps(GPU_LA8, la8, w, h);

  // RGBA4: replicated 4-bit nibbles, color, translucent alpha
  auto rgba4 = make([](unsigned x, unsigned y, uint8_t *p) {
    p[0] = uint8_t(((x & 15u) << 4) | (x & 15u));
    p[1] = uint8_t(((y & 15u) << 4) | (y & 15u));
    p[2] = uint8_t((((x + y) & 15u) << 4) | ((x + y) & 15u));
    p[3] = uint8_t((((x ^ y) & 15u) << 4) | ((x ^ y) & 15u));
  });
  assert(pica_choose_texture_format(rgba4.data(), w, h) == GPU_RGBA4);
  assert(pica_tex_bpp(GPU_RGBA4) == 2);
  verify_swizzle(rgba4, w, h, w, h, GPU_RGBA4, true);
  verify_mipmaps(GPU_RGBA4, rgba4, w, h);

  // RGBA5551: replicated 5-bit RGB, binary alpha
  auto rgba5551 = make([](unsigned x, unsigned y, uint8_t *p) {
    p[0] = rep5((x * 3) & 31u);
    p[1] = rep5((y * 5) & 31u);
    p[2] = rep5((x + y) & 31u);
    p[3] = ((x + y) & 1u) ? 255 : 0;
  });
  assert(pica_choose_texture_format(rgba5551.data(), w, h) == GPU_RGBA5551);
  assert(pica_tex_bpp(GPU_RGBA5551) == 2);
  verify_swizzle(rgba5551, w, h, w, h, GPU_RGBA5551, true);
  verify_mipmaps(GPU_RGBA5551, rgba5551, w, h);

  // RGB565: opaque color not matching 4444 or 5551
  auto rgb565 = make([](unsigned x, unsigned y, uint8_t *p) {
    p[0] = uint8_t((x * 7 + 1) & 255u);
    p[1] = uint8_t((y * 9 + 2) & 255u);
    p[2] = uint8_t((x * 3 + y * 5 + 3) & 255u);
    p[3] = 255;
  });
  assert(pica_choose_texture_format(rgb565.data(), w, h) == GPU_RGB565);
  assert(pica_tex_bpp(GPU_RGB565) == 2);
  verify_swizzle(rgb565, w, h, w, h, GPU_RGB565, false);
  verify_mipmaps(GPU_RGB565, rgb565, w, h);

  // RGBA8: translucent color not matching 4444 or 5551
  auto rgba8 = make([](unsigned x, unsigned y, uint8_t *p) {
    p[0] = uint8_t((x * 7 + 1) & 255u);
    p[1] = uint8_t((y * 9 + 2) & 255u);
    p[2] = uint8_t((x * 3 + y * 5 + 3) & 255u);
    p[3] = uint8_t((x + y * 3) & 255u);
  });
  assert(pica_choose_texture_format(rgba8.data(), w, h) == GPU_RGBA8);
  assert(pica_tex_bpp(GPU_RGBA8) == 4);
  verify_swizzle(rgba8, w, h, w, h, GPU_RGBA8, true);
  verify_mipmaps(GPU_RGBA8, rgba8, w, h);

  // Non-POT edge-clamping swizzle (13x19 -> 16x32)
  const unsigned nw = 13, nh = 19, pw = 16, ph = 32;
  std::vector<uint8_t> npot(size_t(nw) * nh * 4);
  for (unsigned y = 0; y < nh; ++y)
    for (unsigned x = 0; x < nw; ++x) {
      uint8_t *p = &npot[(size_t(y) * nw + x) * 4u];
      p[0] = rep5((x * 2) & 31u);
      p[1] = rep5((y * 3) & 31u);
      p[2] = rep5((x + y) & 31u);
      p[3] = (x & 1u) ? 255 : 0;
    }
  verify_swizzle(npot, nw, nh, pw, ph, GPU_RGBA5551, true);
  verify_swizzle(npot, nw, nh, pw, ph, GPU_RGBA8, true);

  puts("PASS pica texture format: selection, lossless/565 POT & non-POT Morton swizzle, and multi-level mipmaps across all 6 formats");
  return 0;
}
