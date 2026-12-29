/* Host C reference and optimized-C entry points. Host has no __3DS__, so
 * every header selects its C paths; the _ref functions are the original
 * algorithm and the _c functions are the optimized C variants. */
#include <stdint.h>
#include "arm11/arm11_audio.h"
#include "arm11/arm11_math.h"
#include "arm11/arm11_texture.h"
#include "arm11/arm11_collision.h"
#include "arm11/arm11_memory.h"

void r_mix_ref(const int16_t *in, int16_t *out, uint32_t n, int32_t g) {
    arm11_mix_ref(in, out, n, g);
}
void r_mix_c(const int16_t *in, int16_t *out, uint32_t n, int32_t g) {
    arm11_mix_c(in, out, n, g);
}
void r_interleave_ref(const int16_t *l, const int16_t *r, int16_t *out, uint32_t n) {
    arm11_interleave_ref(l, r, out, n);
}
void r_interleave_c(const int16_t *l, const int16_t *r, int16_t *out, uint32_t n) {
    arm11_interleave_c(l, r, out, n);
}
const int16_t *r_resample_ref(const int16_t *in, int16_t *out, uint32_t n,
                              uint32_t pitch, uint32_t *acc,
                              const int16_t table[64][4]) {
    return arm11_resample_ref(in, out, n, pitch, acc, table);
}
const int16_t *r_resample_c(const int16_t *in, int16_t *out, uint32_t n,
                            uint32_t pitch, uint32_t *acc,
                            const int16_t table[64][4]) {
    return arm11_resample_c(in, out, n, pitch, acc, table);
}
void r_envmix_ref(struct arm11_envmix_args *a) { arm11_envmix_ref(a); }
void r_envmix_c(struct arm11_envmix_args *a) { arm11_envmix_c(a); }

void r_mtx4_ref(float res[4][4], const float a[4][4], const float b[4][4]) {
    arm11_mtx4_mul_ref(res, a, b);
}
void r_mtx4_c(float res[4][4], const float a[4][4], const float b[4][4]) {
    arm11_mtx4_mul_c(res, a, b);
}
void r_vtx_ref(const float mp[4][4], const float (*xyz)[3],
               float (*out)[4], unsigned n) {
    arm11_vtx_transform_ref(mp, xyz, out, n);
}
void r_vtx_c(const float mp[4][4], const float (*xyz)[3],
             float (*out)[4], unsigned n) {
    arm11_vtx_transform_c(mp, xyz, out, n);
}
void r_mtx4_vec_ref(const float m[4][4], const float v[3], float out[3]) {
    arm11_mtx4_transform_vec_ref(m, v, out);
}
void r_mtx4_vec_c(const float m[4][4], const float v[3], float out[3]) {
    arm11_mtx4_transform_vec_c(m, v, out);
}

void r_tex_swizzle_ref(const uint8_t *rgba, unsigned w, unsigned h, uint8_t *dst,
                       unsigned pw, unsigned ph, unsigned fmt) {
    arm11_tex_swizzle_ref(rgba, w, h, dst, pw, ph, fmt);
}
void r_tex_swizzle_c(const uint8_t *rgba, unsigned w, unsigned h, uint8_t *dst,
                     unsigned pw, unsigned ph, unsigned fmt) {
    arm11_tex_swizzle_c(rgba, w, h, dst, pw, ph, fmt);
}
unsigned r_tex_choose_ref(const uint8_t *rgba, unsigned w, unsigned h) {
    return arm11_tex_choose_format_ref(rgba, w, h);
}
unsigned r_tex_choose_c(const uint8_t *rgba, unsigned w, unsigned h) {
    return arm11_tex_choose_format_c(rgba, w, h);
}
void r_collision_ref(const float tri[3][2], const float (*pts)[2], uint32_t n,
                     uint8_t *out) {
    arm11_point_in_tri2d_batch_ref(tri, pts, n, out);
}
void r_collision_c(const float tri[3][2], const float (*pts)[2], uint32_t n,
                   uint8_t *out) {
    arm11_point_in_tri2d_batch_c(tri, pts, n, out);
}
void r_memcpy_ref(void *dst, const void *src, unsigned n) {
    arm11_mem_copy_ref(dst, src, n);
}
void r_memcpy_c(void *dst, const void *src, unsigned n) {
    arm11_mem_copy_c(dst, src, n);
}
