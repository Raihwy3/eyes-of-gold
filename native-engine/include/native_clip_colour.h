#ifndef EOG_NATIVE_CLIP_COLOUR_H
#define EOG_NATIVE_CLIP_COLOUR_H
#include <stdint.h>
#include "arm11/arm11_fast3d.h"
static inline uint8_t native_clip_colour(float value) {
 return arm11_clip_u8_asm(value);
}
#endif
