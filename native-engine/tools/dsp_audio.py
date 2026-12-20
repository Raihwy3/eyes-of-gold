"""Synchronize direct ADPCM control events with the main audio bus."""
def synth(text):
    text='#include "native_dsp_mix.h"\n'+text
    needle='        outLen -= nOut;'
    assert text.count(needle)==1
    text=text.replace(needle,'        native_dsp_mix_advance(nOut);\n'+needle)
    return text

def envelope(text):
    """Keep the event clock for instrument and effect starts."""
    text='#include "native_direct_sfx.h"\n'+text
    def before(anchor, code):
        nonlocal text
        assert text.count(anchor)==1, anchor
        text=text.replace(anchor,code+'\n'+anchor)
    before('                  if (param->unity)', '                  native_direct_start(e,(uintptr_t)param->wave->base);')
    before('                  if (p->unity)', '                  native_direct_start(e,(uintptr_t)p->wave->base);')
    before('          e->motion = AL_STOPPED;', '          native_direct_start(e,0);')
    before('                _freePVoice(drvr, (PVoice *)param->pvoice);','                native_direct_start(e,0);')
    before('    ptr = (*source->handler)(source, inp, outCount, sampleOffset, p);', '''
    if (native_direct_candidate(e)) {
        ALResampler *resampler=(ALResampler *)source;
        if (e->first) {
            e->ltgt=(e->volume*eqpower[e->pan])>>15;
            e->rtgt=(e->volume*eqpower[EQPOWER_LENGTH-e->pan-1])>>15;
            e->lratm=_getRate(e->cvolL,e->ltgt,e->segEnd,&e->lratl);
            e->rratm=_getRate(e->cvolR,e->rtgt,e->segEnd,&e->rratl);
        }
        /* Evaluate the same linear ramp at the midpoint of this pull. */
        s32 mid=e->delta+outCount/2;
        float frac=mid>=e->segEnd?1.f:(float)mid/e->segEnd;
        float scale=1.f/32768.f;
        float l=(e->cvolL+(e->ltgt-e->cvolL)*frac)*scale;
        float r=(e->cvolR+(e->rtgt-e->cvolR)*frac)*scale;
        if(native_direct_pull(e,*outp/2,outCount,e->dryamt,e->wetamt,
                              resampler->upitch?1.f:resampler->ratio,l,r)){
            e->first=0;
            *inp+=outCount<<1;
            return ptr;
        }
    }
''')
    return text
