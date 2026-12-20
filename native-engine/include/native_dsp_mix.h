#ifndef EOG_NATIVE_DSP_MIX_H
#define EOG_NATIVE_DSP_MIX_H
#include <stdint.h>
#include "native_direct_sfx.h"
#define NATIVE_DSP_DRY_CHANNELS 23
#define NATIVE_DSP_MIX_FRAMES 1024
#define NATIVE_DSP_MIX_JOBS 3
struct NativeDspMixJob {const void *key;unsigned frames,offset,sealed;struct DirectBlock direct;};
struct NativeDspMixJob *native_dsp_mix_current(void);
int native_dsp_mix_init(int enabled);
void native_dsp_mix_begin(const void *key,unsigned frames);
void native_dsp_mix_advance(unsigned frames);
void native_dsp_mix_end(void);
const struct NativeDspMixJob *native_dsp_mix_peek(const void *key,unsigned frames);
void native_dsp_mix_release(const void *key);
#endif
