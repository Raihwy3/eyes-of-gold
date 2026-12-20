#include "native_dsp_mix.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    int keys[NATIVE_DSP_MIX_JOBS+1];
    assert(!native_dsp_mix_init(0));
    native_dsp_mix_begin(keys,128);assert(!native_dsp_mix_current());
    assert(native_dsp_mix_init(1));
    for(unsigned i=0;i<NATIVE_DSP_MIX_JOBS;i++) {
        native_dsp_mix_begin(keys+i,128);
        struct NativeDspMixJob *job=native_dsp_mix_current();
        assert(job && !job->offset && !native_dsp_mix_peek(keys+i,128));
        job->direct.tick[0][0].rate=11025.f;
        native_dsp_mix_advance(64);native_dsp_mix_advance(65);
        assert(job->offset==64);
        native_dsp_mix_end();
        assert(native_dsp_mix_peek(keys+i,128)==job && !native_dsp_mix_peek(keys+i,64));
    }
    native_dsp_mix_begin(keys+NATIVE_DSP_MIX_JOBS,128);
    assert(!native_dsp_mix_current());
    native_dsp_mix_release(keys);
    native_dsp_mix_begin(keys,128);
    assert(native_dsp_mix_current()->direct.tick[0][0].rate==0);
    puts("PASS ADPCM control job lifetime, overflow, offset and reuse");
}
