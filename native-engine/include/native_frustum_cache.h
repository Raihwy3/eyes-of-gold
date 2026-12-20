#ifndef EOG_NATIVE_FRUSTUM_CACHE_H
#define EOG_NATIVE_FRUSTUM_CACHE_H

#include <math.h>
#include <stdint.h>
#include <string.h>

struct NativeFrustumBoxEntry {
    float box[4];
    float planes[4][4];
    uint8_t valid_mask;
};

struct NativeFrustumBoxCache {
    float cam_basis[12];
    float screen_params[6];
    int initialized;
    struct NativeFrustumBoxEntry slots[16];
};

static inline int native_frustum_box_test(
    struct NativeFrustumBoxCache *cache,
    const float m[4][4], float near_offset,
    float c_screenleft, float c_screentop,
    float c_halfwidth, float c_halfheight,
    float c_scalex, float c_scaley,
    const float pos[3], float margin,
    float min_x, float min_y, float max_x, float max_y)
{
    if (near_offset + margin < m[2][0] * pos[0] + m[2][1] * pos[1] + m[2][2] * pos[2]) {
        return 0;
    }

    float cur_cam[12];
    cur_cam[0]  = m[0][0]; cur_cam[1]  = m[0][1]; cur_cam[2]  = m[0][2];
    cur_cam[3]  = m[1][0]; cur_cam[4]  = m[1][1]; cur_cam[5]  = m[1][2];
    cur_cam[6]  = m[2][0]; cur_cam[7]  = m[2][1]; cur_cam[8]  = m[2][2];
    cur_cam[9]  = m[3][0]; cur_cam[10] = m[3][1]; cur_cam[11] = m[3][2];

    float cur_scr[6];
    cur_scr[0] = c_screenleft;
    cur_scr[1] = c_screentop;
    cur_scr[2] = c_halfwidth;
    cur_scr[3] = c_halfheight;
    cur_scr[4] = c_scalex;
    cur_scr[5] = c_scaley;

    if (!cache->initialized ||
        memcmp(cache->cam_basis, cur_cam, sizeof cur_cam) != 0 ||
        memcmp(cache->screen_params, cur_scr, sizeof cur_scr) != 0) {
        memcpy(cache->cam_basis, cur_cam, sizeof cur_cam);
        memcpy(cache->screen_params, cur_scr, sizeof cur_scr);
        for (unsigned i = 0; i < 16; i++) {
            cache->slots[i].valid_mask = 0;
        }
        cache->initialized = 1;
    }

    float cur_box[4] = { min_x, min_y, max_x, max_y };
    uint32_t k[4];
    memcpy(k, cur_box, sizeof k);
    unsigned slot = (((k[0] ^ (k[1] * 31u) ^ (k[2] * 131u) ^ (k[3] * 8191u)) >> 16) ^
                     k[0] ^ k[1] ^ k[2] ^ k[3]) & 15u;
    struct NativeFrustumBoxEntry *e = &cache->slots[slot];

    if (e->valid_mask && memcmp(e->box, cur_box, sizeof cur_box) != 0) {
        e->valid_mask = 0;
        memcpy(e->box, cur_box, sizeof cur_box);
    } else if (!e->valid_mask) {
        memcpy(e->box, cur_box, sizeof cur_box);
    }

    for (unsigned p = 0; p < 4; p++) {
        float *plane = e->planes[p];
        if (!(e->valid_mask & (1u << p))) {
            if (p == 0) {
                float xslope = (min_x - c_screenleft - c_halfwidth) * c_scalex;
                float leftinvlen = 1.0f / sqrtf(xslope * xslope + 1.0f);
                xslope *= leftinvlen;
                float leftneginvlen = -leftinvlen;
                plane[0] = leftneginvlen * m[0][0] - xslope * m[2][0];
                plane[1] = leftneginvlen * m[0][1] - xslope * m[2][1];
                plane[2] = leftneginvlen * m[0][2] - xslope * m[2][2];
            } else if (p == 1) {
                float xslope = -(max_x - c_screenleft - c_halfwidth) * c_scalex;
                float rightinvlen = 1.0f / sqrtf(xslope * xslope + 1.0f);
                xslope *= rightinvlen;
                float rightneginvlen = -rightinvlen;
                plane[0] = -rightneginvlen * m[0][0] - xslope * m[2][0];
                plane[1] = -rightneginvlen * m[0][1] - xslope * m[2][1];
                plane[2] = -rightneginvlen * m[0][2] - xslope * m[2][2];
            } else if (p == 2) {
                float yslope = (c_halfheight - (min_y - c_screentop)) * c_scaley;
                float topinvlen = 1.0f / sqrtf(yslope * yslope + 1.0f);
                yslope *= topinvlen;
                float topneginvlen = -topinvlen;
                plane[0] = -topneginvlen * m[1][0] + yslope * m[2][0];
                plane[1] = -topneginvlen * m[1][1] + yslope * m[2][1];
                plane[2] = -topneginvlen * m[1][2] + yslope * m[2][2];
            } else {
                float yslope = -(c_halfheight - (max_y - c_screentop)) * c_scaley;
                float bottominvlen = 1.0f / sqrtf(yslope * yslope + 1.0f);
                yslope *= bottominvlen;
                float bottomneginvlen = -bottominvlen;
                plane[0] = bottomneginvlen * m[1][0] + yslope * m[2][0];
                plane[1] = bottomneginvlen * m[1][1] + yslope * m[2][1];
                plane[2] = bottomneginvlen * m[1][2] + yslope * m[2][2];
            }
            plane[3] = plane[0] * m[3][0] + plane[1] * m[3][1] + plane[2] * m[3][2];
            e->valid_mask |= (uint8_t)(1u << p);
        }
        if (plane[3] + margin < plane[0] * pos[0] + plane[1] * pos[1] + plane[2] * pos[2]) {
            return 0;
        }
    }

    return 1;
}

#endif
