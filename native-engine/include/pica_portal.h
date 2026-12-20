#ifndef EOG_PICA_PORTAL_H
#define EOG_PICA_PORTAL_H
#include <stdint.h>

/* A single atomic word keeps the render worker's eye separation and
 * convergence paired. Round both upward for conservative visibility. */
static inline uint32_t pica_portal_pack(float separation,float convergence) {
    if(!(separation>0.f && convergence>0.f))return 0;
    float s=separation*65536.f;
    unsigned fixed=s>=65535.f?65535u:(unsigned)s+1;
    unsigned depth=convergence>=65535.f?65535u:(unsigned)convergence+1;
    return (depth<<16)|fixed;
}

/* The maximum of |1-C/W| over W >= nearest is at nearest or infinity.
 * Both eyes share the same room list and scissor. Keep a logical pixel
 * for projection rounding even with stereo disabled. */
static inline float pica_portal_pad(uint32_t eyes,float nearest,float width) {
    if(!eyes || !(width>0.f))return 1.f;
    float shift=(eyes&65535u)*(0.5f/65536.f)*width;
    if(!(nearest>0.f))return width+1.f;
    float near_factor=(eyes>>16)/nearest-1.f;
    if(near_factor>1.f)shift*=near_factor;
    return 1.f+(shift<width?shift:width);
}
#endif
