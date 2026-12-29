/* ARMv6K entry points for the emulator equivalence check. Compiled with
 * -D__3DS__ and -mfloat-abi=hard so the framework selects its assembly
 * paths. */
#include <stdint.h>
#include "arm11/arm11_audio.h"
#include "arm11/arm11_math.h"
#include "arm11/arm11_texture.h"
#include "arm11/arm11_collision.h"
#include "arm11/arm11_memory.h"

void t_mix(const int16_t *in, int16_t *out, uint32_t n, int32_t g) {
    arm11_mix_asm(in, out, n, g);
}
void t_interleave(const int16_t *l, const int16_t *r, int16_t *out, uint32_t n) {
    arm11_interleave_asm(l, r, out, n);
}
const int16_t *t_resample(const int16_t *in, int16_t *out, uint32_t n,
                          uint32_t pitch, uint32_t *acc,
                          const int16_t table[64][4]) {
    return arm11_resample_asm(in, out, n, pitch, acc, table);
}
void t_envmix(struct arm11_envmix_args *a) {
    arm11_envmix_asm(a);
}
void t_mtx4_scalar(float res[4][4], const float a[4][4], const float b[4][4]) {
    arm11_mtx4_mul_vfp_scalar(res, a, b);
}
void t_mtx4_vector(float res[4][4], const float a[4][4], const float b[4][4]) {
    arm11_mtx4_mul_vfp_vector(res, a, b);
}
void t_vtx_scalar(const float mp[4][4], const float (*xyz)[3],
                  float (*out)[4], unsigned n) {
    arm11_vtx_transform_vfp_scalar(mp, xyz, out, n);
}
void t_vtx_vector(const float mp[4][4], const float (*xyz)[3],
                  float (*out)[4], unsigned n) {
    arm11_vtx_transform_vfp_vector(mp, xyz, out, n);
}
void t_mtx4_vec_scalar(const float m[4][4], const float v[3], float out[3]) {
    arm11_mtx4_transform_vec_vfp_scalar(m, v, out);
}
void t_tex_swizzle(const uint8_t *rgba, unsigned w, unsigned h, uint8_t *dst,
                   unsigned pw, unsigned ph, unsigned fmt) {
    arm11_tex_swizzle_asm(rgba, w, h, dst, pw, ph, fmt);
}
void t_collision(const float tri[3][2], const float (*pts)[2], uint32_t n,
                 uint8_t *out) {
    arm11_point_in_tri2d_batch_vfp_scalar(tri, pts, n, out);
}
void t_memcpy(void *dst, const void *src, unsigned n) {
    arm11_mem_copy_asm(dst, src, n);
}
