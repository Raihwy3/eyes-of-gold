#include "native_arm11_vfp.h"
#include "native_frustum_cache.h"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

static uint32_t rng_state = 0x12345678u;
static float next_float(float lo = -10.f, float hi = 10.f) {
    rng_state = rng_state * 1664525u + 1013904223u;
    float t = float(rng_state >> 8) / float(1u << 24);
    return lo + t * (hi - lo);
}

static void fill_mtx(float m[4][4]) {
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            m[i][j] = next_float(-8.f, 8.f);
}

static void ref_mtx4_mul(float res[4][4], const float a[4][4], const float b[4][4]) {
    float tmp[4][4];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            tmp[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + a[i][3] * b[3][j];
    memcpy(res, tmp, sizeof(tmp));
}

static void ref_mtx4_mul_homog(float res[4][4], const float lhs[4][4], const float rhs[4][4]) {
    float tmp[4][4];
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 4; ++j) {
            tmp[j][i] = lhs[0][i] * rhs[j][0] + lhs[1][i] * rhs[j][1] + lhs[2][i] * rhs[j][2];
            if (j == 3) tmp[j][i] += lhs[3][i];
        }
    }
    tmp[0][3] = 0.f;
    tmp[1][3] = 0.f;
    tmp[2][3] = 0.f;
    tmp[3][3] = 1.f;
    memcpy(res, tmp, sizeof(tmp));
}

static void check_mtx_close(const float got[4][4], const float exp[4][4], float tol = 1e-4f) {
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            assert(std::fabs(got[i][j] - exp[i][j]) <= tol * (1.f + std::fabs(exp[i][j])));
        }
    }
}

static int ref_cam_is_pos_in_screen_box(
    const float m[4][4], float near_offset,
    float c_screenleft, float c_screentop,
    float c_halfwidth, float c_halfheight,
    float c_scalex, float c_scaley,
    const float pos[3], float margin,
    float min_x, float min_y, float max_x, float max_y)
{
    if (near_offset + margin < m[2][0] * pos[0] + m[2][1] * pos[1] + m[2][2] * pos[2])
        return 0;

    float xslope = (min_x - c_screenleft - c_halfwidth) * c_scalex;
    float leftinvlen = 1.0f / sqrtf(xslope * xslope + 1.0f);
    xslope *= leftinvlen;
    float leftneginvlen = -leftinvlen;
    float lx = leftneginvlen * m[0][0] - xslope * m[2][0];
    float ly = leftneginvlen * m[0][1] - xslope * m[2][1];
    float lz = leftneginvlen * m[0][2] - xslope * m[2][2];
    float loff = lx * m[3][0] + ly * m[3][1] + lz * m[3][2];
    if (loff + margin < lx * pos[0] + ly * pos[1] + lz * pos[2])
        return 0;

    xslope = -(max_x - c_screenleft - c_halfwidth) * c_scalex;
    float rightinvlen = 1.0f / sqrtf(xslope * xslope + 1.0f);
    xslope *= rightinvlen;
    float rightneginvlen = -rightinvlen;
    float rx = -rightneginvlen * m[0][0] - xslope * m[2][0];
    float ry = -rightneginvlen * m[0][1] - xslope * m[2][1];
    float rz = -rightneginvlen * m[0][2] - xslope * m[2][2];
    float roff = rx * m[3][0] + ry * m[3][1] + rz * m[3][2];
    if (roff + margin < rx * pos[0] + ry * pos[1] + rz * pos[2])
        return 0;

    float yslope = (c_halfheight - (min_y - c_screentop)) * c_scaley;
    float topinvlen = 1.0f / sqrtf(yslope * yslope + 1.0f);
    yslope *= topinvlen;
    float topneginvlen = -topinvlen;
    float tx = -topneginvlen * m[1][0] + yslope * m[2][0];
    float ty = -topneginvlen * m[1][1] + yslope * m[2][1];
    float tz = -topneginvlen * m[1][2] + yslope * m[2][2];
    float toff = tx * m[3][0] + ty * m[3][1] + tz * m[3][2];
    if (toff + margin < tx * pos[0] + ty * pos[1] + tz * pos[2])
        return 0;

    yslope = -(c_halfheight - (max_y - c_screentop)) * c_scaley;
    float bottominvlen = 1.0f / sqrtf(yslope * yslope + 1.0f);
    yslope *= bottominvlen;
    float bottomneginvlen = -bottominvlen;
    float bx = bottomneginvlen * m[1][0] + yslope * m[2][0];
    float by = bottomneginvlen * m[1][1] + yslope * m[2][1];
    float bz = bottomneginvlen * m[1][2] + yslope * m[2][2];
    float boff = bx * m[3][0] + by * m[3][1] + bz * m[3][2];
    if (boff + margin < bx * pos[0] + by * pos[1] + bz * pos[2])
        return 0;

    return 1;
}

int main() {
    // 1. Matrix copy, full mul, homog mul with all aliasing modes.
    for (int trial = 0; trial < 200; ++trial) {
        float a[4][4], b[4][4], got[4][4], exp[4][4];
        fill_mtx(a);
        fill_mtx(b);
        if (trial == 0) {
            memset(a, 0, sizeof a);
            memset(b, 0, sizeof b);
        } else if (trial == 1) {
            memset(a, 0, sizeof a);
            memset(b, 0, sizeof b);
            for (int i = 0; i < 4; ++i) a[i][i] = b[i][i] = 1.f;
        }

        native_mtx4_copy(got, a);
        assert(memcmp(got, a, sizeof a) == 0);

        ref_mtx4_mul(exp, a, b);
        native_mtx4_mul(got, a, b);
        check_mtx_close(got, exp);

        memcpy(got, a, sizeof a);
        native_mtx4_mul(got, got, b);
        check_mtx_close(got, exp);

        memcpy(got, b, sizeof b);
        native_mtx4_mul(got, a, got);
        check_mtx_close(got, exp);

        ref_mtx4_mul(exp, a, a);
        memcpy(got, a, sizeof a);
        native_mtx4_mul(got, got, got);
        check_mtx_close(got, exp);

        // Homogeneous: lhs=b, rhs=a
        ref_mtx4_mul_homog(exp, b, a);
        native_mtx4_mul_homog(got, a, b);
        check_mtx_close(got, exp);
        assert(got[0][3] == 0.f && got[1][3] == 0.f && got[2][3] == 0.f && got[3][3] == 1.f);

        memcpy(got, a, sizeof a);
        native_mtx4_mul_homog(got, got, b);
        check_mtx_close(got, exp);

        memcpy(got, b, sizeof b);
        native_mtx4_mul_homog(got, a, got);
        check_mtx_close(got, exp);

        ref_mtx4_mul_homog(exp, a, a);
        memcpy(got, a, sizeof a);
        native_mtx4_mul_homog(got, got, got);
        check_mtx_close(got, exp);
    }

    // 2. Batch vertex transform for edge and typical counts.
    const unsigned counts[] = {0u, 1u, 2u, 3u, 4u, 5u, 31u, 32u, 64u};
    for (unsigned count : counts) {
        float mp[4][4];
        fill_mtx(mp);
        float xyz[64][3] = {};
        float out[64][4] = {};
        for (unsigned i = 0; i < count; ++i) {
            xyz[i][0] = next_float(-500.f, 500.f);
            xyz[i][1] = next_float(-500.f, 500.f);
            xyz[i][2] = next_float(-500.f, 500.f);
        }
        native_vtx_transform_f32_batch(mp, xyz, out, count);
        for (unsigned i = 0; i < count; ++i) {
            for (int c = 0; c < 4; ++c) {
                float expected = ((xyz[i][0] * mp[0][c] + xyz[i][1] * mp[1][c]) + xyz[i][2] * mp[2][c]) + mp[3][c];
                assert(std::fabs(out[i][c] - expected) <= 1e-4f * (1.f + std::fabs(expected)));
            }
        }
    }

    // 3. Portal-box frustum plane cache exact equivalence.
    NativeFrustumBoxCache cache = {};
    int passes = 0, fails = 0;
    for (int cam = 0; cam < 24; ++cam) {
        float m[4][4];
        fill_mtx(m);
        float near_off = next_float(-200.f, 200.f);
        float sl = next_float(0.f, 20.f);
        float st = next_float(0.f, 20.f);
        float hw = next_float(120.f, 200.f);
        float hh = next_float(80.f, 120.f);
        float sx = next_float(0.002f, 0.01f);
        float sy = next_float(0.002f, 0.01f);

        float boxes[24][4];
        for (int bi = 0; bi < 24; ++bi) {
            float x0 = sl + next_float(0.f, hw * 1.4f);
            float x1 = x0 + next_float(10.f, hw * 0.8f);
            float y0 = st + next_float(0.f, hh * 1.4f);
            float y1 = y0 + next_float(10.f, hh * 0.8f);
            boxes[bi][0] = x0; boxes[bi][1] = y0; boxes[bi][2] = x1; boxes[bi][3] = y1;
        }

        // Hit repeated boxes, collide across >16 slots, and verify exact match.
        for (int q = 0; q < 60; ++q) {
            const float *box = boxes[q < 30 ? (q % 6) : (q % 24)];
            float pos[3] = { next_float(-400.f, 400.f), next_float(-400.f, 400.f), next_float(-400.f, 400.f) };
            float margin = (q % 7 == 0) ? 0.f : next_float(5.f, 150.f);
            int expected = ref_cam_is_pos_in_screen_box(m, near_off, sl, st, hw, hh, sx, sy, pos, margin, box[0], box[1], box[2], box[3]);
            int actual = native_frustum_box_test(&cache, m, near_off, sl, st, hw, hh, sx, sy, pos, margin, box[0], box[1], box[2], box[3]);
            assert(actual == expected);
            if (actual) passes++; else fails++;
        }
    }
    assert(passes > 0 && fails > 0);
    puts("PASS arm11-vfp-math: matrix copy/mul/homog aliasing, batch vertex transform, and frustum plane cache exact match");
    return 0;
}
