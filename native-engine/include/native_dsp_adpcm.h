#ifndef NATIVE_DSP_ADPCM_H
#define NATIVE_DSP_ADPCM_H
#include <stdint.h>
/* Q11 predictor pairs shared by all voices. Each stream has zero initial
 * history, including loop restarts. Store signed bits as u16 for libctru. */
static const uint16_t native_dsp_coefs[16] = {
    0,    0,     2048, 0,     0,    2048,  1024, 1024,
    4096, -2048, 3584, -1536, 3072, -1024, 2048, -1024};
#define NATIVE_DSP_BYTES(n) ((((n) + 13u) / 14u) * 8u)
void native_dsp_encode(const int16_t *src, unsigned n, uint8_t *dst);
#define DSP_BANK_ROWS 291u
#define DSP_BANK_HEADER 32u
#define DSP_BANK_LIMIT (2u*1024u*1024u)
typedef struct {
  uint32_t address, wave, offset, samples, start, end, repeats, loop_offset;
} DirectRow;
#endif
