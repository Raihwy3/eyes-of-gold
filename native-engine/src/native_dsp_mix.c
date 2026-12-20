/* Audio-producer-owned sidecars follow the original three AudioInfo buffers.
 * Once copied to the backend's linear ring, a job can be reused. DSP callbacks
 * never read these jobs, allocate memory or touch original libaudio state. */
#include "native_dsp_mix.h"
#include <stdlib.h>
#include <string.h>
static struct NativeDspMixJob jobs[NATIVE_DSP_MIX_JOBS],*current;
static int active;
struct NativeDspMixJob *native_dsp_mix_current(void){return current;}

int native_dsp_mix_init(int enabled) {
    current=NULL;
    memset(jobs,0,sizeof jobs);
    return active=enabled!=0;
}
void native_dsp_mix_begin(const void *key,unsigned frames) {
    current=NULL;if(!active || !key || !frames || frames>NATIVE_DSP_MIX_FRAMES)return;
    for(unsigned j=0;j<NATIVE_DSP_MIX_JOBS;j++)if(!jobs[j].key) {
        current=&jobs[j];
        memset(current,0,sizeof *current);
        current->key=key;
        current->frames=frames;
        return;
    }
}
void native_dsp_mix_advance(unsigned frames) {
    if(current && frames<=current->frames-current->offset)current->offset+=frames;
}
void native_dsp_mix_end(void){if(current)current->sealed=1;current=NULL;}
const struct NativeDspMixJob *native_dsp_mix_peek(const void *key,unsigned frames) {
    for(unsigned j=0;j<NATIVE_DSP_MIX_JOBS;j++)if(jobs[j].key==key && jobs[j].frames==frames && jobs[j].sealed)return &jobs[j];
    return NULL;
}
void native_dsp_mix_release(const void *key) {
    for(unsigned j=0;j<NATIVE_DSP_MIX_JOBS;j++)if(jobs[j].key==key){jobs[j].key=NULL;jobs[j].sealed=0;}
}
