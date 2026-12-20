#include <3ds.h>
#include <opendsp/effects.h>
#include "native_audio.h"
#include "native_dsp_mix.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <setjmp.h>
extern void audioSetNextBuffer(const int16_t *,uint32_t);
extern uint32_t audioGetAiLengthBytes(void);
static int missing_firmware;static int direct;static unsigned position,direct_clears;
static int stall_test,expect_stall;static jmp_buf stalled;
static int stats_calls,stats_fail,request_fx,use_fx,fail_open,fail_fx,open_calls,effect_calls,reset_component;
static int lock_held,channel_count,initializations,exited,allocations,fail_linear,fail_stage,fail_init,added,cleared,sleeps;
static void (*callback)(void *);static void *callback_data;
static ndspWaveBuf *submitted[24][640];static unsigned channel_added[24];
static float channel_gain[24],send_l[24],send_r[24];static jmp_buf stopped;
void *audio_test_calloc(size_t n,size_t s){return fail_stage?NULL:calloc(n,s);}
void LightLock_Init(LightLock *l){*l=0;}
void LightLock_Lock(LightLock *l){(void)l;assert(!lock_held);lock_held=1;}
void LightLock_Unlock(LightLock *l){(void)l;assert(lock_held);lock_held=0;}
int LightLock_TryLock(LightLock *l){(void)l;if(lock_held)return 1;lock_held=1;return 0;}
_Noreturn void threadExit(int code){assert(!code);longjmp(stopped,1);}
void svcSleepThread(int64_t ns){assert(ns>0);sleeps++;if(stall_test)return;for(unsigned c=0;c<(unsigned)channel_count;c++)for(unsigned j=0;j<channel_added[c];j++)submitted[c][j]->status=NDSP_WBUF_DONE;}
Result ndspInit(void){initializations++;return fail_init || (missing_firmware && !open_calls)?-1:0;}
Result opendspInit(void){open_calls++;return fail_open?-1:ndspInit();}
void opendspExit(void){ndspExit();}
void ndspUseComponent(const void *p,uint32_t n,uint16_t a,uint16_t b){assert(!p && !n && !a && !b);reset_component++;}
void ndspAuxSetVolume(int bus,float v){assert(request_fx && !bus && v==1.f);}
Result opendspGetCapabilities(uint32_t *caps){*caps=OPENDSP_CAP_REVERB;return 0;}
Result opendspReverbSet(unsigned bus,const opendspReverbConfig *config){assert(!bus);effect_calls++;if(config)assert(config->struct_size==sizeof(*config));return fail_fx?-1:0;}
Result opendspGetStats(opendspStats *s,bool reset){assert(s->struct_size==sizeof(*s) && reset);assert(lock_held);stats_calls++;if(stats_fail)return -1;s->load=.25f;s->load_max=.5f;return 0;}
void ndspExit(void){assert(!callback && (lock_held || !channel_count));exited++;}
void *linearAlloc(size_t bytes){allocations++;return fail_linear && (allocations==1 || fail_linear==2)?NULL:calloc(1,bytes);}
void linearFree(void *p){free(p);}
void ndspSetOutputMode(int mode){assert(mode==NDSP_OUTPUT_STEREO);}
void ndspChnReset(int ch){assert(ch==channel_count);channel_count++;}
void ndspChnSetAdpcmCoefs(int ch,uint16_t *coefs){assert(direct && ch>=1 && coefs[2]==2048);}
void ndspChnSetFormat(int ch,int f){assert(ch<channel_count && f==(direct && ch>=1?NDSP_FORMAT_MONO_ADPCM:NDSP_FORMAT_STEREO_PCM16));}
void ndspChnSetRate(int ch,float rate){assert(ch<channel_count && (rate==22050.f || (direct && ch>=1 && rate==11025.f)));}
void ndspChnSetInterp(int ch,int mode){assert(ch<channel_count && mode==NDSP_INTERP_LINEAR);}
void ndspChnSetMix(int ch,float *mix){channel_gain[ch]=mix[0];send_l[ch]=mix[4];send_r[ch]=mix[5];
    if(direct && use_fx && ch>0){assert(!mix[2] && !mix[3]);for(int i=6;i<12;i++)assert(!mix[i]);return;}
    assert(mix[0]==mix[1]);for(int i=2;i<12;i++)assert(mix[i]==(use_fx && ch==23 && (i==4 || i==5)?1.f:0.f));}
void ndspSetCallback(void (*cb)(void *),void *data){callback=cb;callback_data=data;}
void ndspChnWaveBufAdd(int ch,ndspWaveBuf *wave){assert(lock_held && ch<channel_count && wave->status!=NDSP_WBUF_QUEUED && wave->status!=NDSP_WBUF_PLAYING);submitted[ch][channel_added[ch]++]=wave;wave->status=NDSP_WBUF_QUEUED;added++;}
void ndspChnWaveBufClear(int ch){if(direct && ch>=1 && !cleared){assert(lock_held);direct_clears++;return;}assert(lock_held && ch==cleared);cleared++;}
uint32_t ndspChnGetSamplePos(int ch){assert(ch==0);return position;}
void DSP_FlushDataCache(const void *p,uint32_t bytes){assert(p && bytes && (bytes<=24*4096 || direct));}
void sysLogPrintf(int level,const char *fmt,...){(void)level;(void)fmt;}
_Noreturn void sysFatalError(const char *fmt,...){assert(strstr(fmt,"Audio output stalled") && expect_stall);longjmp(stalled,1);}
int main(int argc,char **argv) {
    assert(argc==3);missing_firmware=strstr(argv[1],"missing-fw")!=NULL;direct=!strncmp(argv[1],"direct",6);
    fail_init=!strcmp(argv[1],"ndsp-fail");
    fail_linear=!strcmp(argv[1],"all-linear-fail")?2:0;
    fail_open=fail_init || !strcmp(argv[1],"direct-open-fail");
    fail_fx=!strcmp(argv[1],"direct-fx-fail");
    request_fx=direct && !fail_open;
    use_fx=request_fx && !fail_fx;
    native_audio_configure(argv[2]);
    if(fail_init || fail_linear==2) {
        assert(!native_audio_init() && !native_audio_ready());
        native_dsp_mix_begin(argv,128);assert(!native_dsp_mix_current());native_dsp_mix_end();
        assert(native_audio_shutdown() && !channel_count && !callback && exited==!fail_init);
        printf("PASS actual DSP unavailable (%s): clean muted boot, no voice diversion and safe shutdown\n",argv[1]);return 0;
    }
    assert(native_audio_init() && native_audio_ready());
    assert(channel_count==(direct?24:1) && initializations==1 && channel_gain[0]==1.f);
    assert(open_calls==1 && reset_component==fail_open && effect_calls==request_fx);
    int16_t base[1024*2];for(unsigned i=0;i<2048;i++)base[i]=(int16_t)(i-1024);
    assert(native_audio_direct_active()==(direct && use_fx));
    if(direct){
        int ids[24];
#ifdef DIRECT_ENV_CHECK
        extern int test_pull(void);
        native_dsp_mix_begin(base,128);
        assert(test_pull());
        native_dsp_mix_end();
        const struct NativeDspMixJob *j=native_dsp_mix_peek(base,128);
        assert(j && j->direct.tick[0][22].rate==11025.f && j->direct.tick[0][22].left>0.15f);
        native_dsp_mix_release(base);
        puts("PASS actual SFX and instrument start, envelope and reset bypass software mixer commands");
#endif
        native_dsp_mix_begin(base,256);
        native_direct_start(ids,0xdeadbeef);
        assert(!native_direct_candidate(ids));
        native_direct_start(ids,0x102f19a0);
        assert(native_direct_candidate(ids));
        assert(native_direct_pull(ids,0,64,0,32767,1,.5f,.25f)==use_fx);
        if(use_fx) {
            struct DirectControl c=native_dsp_mix_current()->direct.tick[0][22];
            assert(!c.left && !c.right && c.send_left>.49f && c.send_right>.24f);
            native_direct_start(ids,0);
            memset(&native_dsp_mix_current()->direct,0,sizeof(struct DirectBlock));
        }
        assert(!native_direct_candidate(ids));
        for(unsigned i=0;i<23;i++){
            native_direct_start(ids+i,i==0?0x103b87f0:i==1?0x102faaf8:0x102f19a0);
            assert(native_direct_pull(ids+i,64,64,32768,0,1,.5f,.5f));
            assert(native_direct_pull(ids+i,128,64,32768,use_fx?16384:0,.5f,.25f,.25f));
        }
        native_direct_start(ids+23,0x102f19a0);
        assert(!native_direct_candidate(ids+23));
        native_dsp_mix_end();
        audioSetNextBuffer(base,1024);
        callback(NULL);assert(added==1);
        submitted[0][0]->status=NDSP_WBUF_PLAYING;
        callback(NULL);assert(added==1);
        position=64;callback(NULL);assert(added==26);
        for(unsigned c=1;c<24;c++){
            ndspWaveBuf *w=submitted[c][0];
            assert(w->nsamples && w->adpcm_data && w->data_vaddr && !w->looping);
            assert(channel_gain[c]==.5f);
            if(c>=22){
                ndspWaveBuf *loop=submitted[c][1];
                assert(loop->looping && loop->adpcm_data!=w->adpcm_data);
                assert(w->nsamples==(c==22?2669u:2288u));
                assert(loop->nsamples==(c==22?1404u:1732u));
            }
        }
        position=128;callback(NULL);assert(added==26 && channel_gain[16]==.25f);
        assert(send_l[16]==(use_fx?.125f:0.f) && send_r[16]==send_l[16]);
        assert(!direct_clears);
        position=192;callback(NULL);assert(direct_clears==23);
        for(unsigned i=0;i<23;i++)native_direct_start(ids+i,0);
        assert(!native_direct_candidate(ids));
        for(unsigned n=0;n<20;n++){
            submitted[0][n]->status=NDSP_WBUF_DONE;
            native_dsp_mix_begin(base,1024);
            native_direct_start(ids,0x103b87f0);
            assert(native_direct_pull(ids,0,1024,32768,0,1,.5f,.5f));
            if(n==2 && use_fx) {
                assert(native_direct_pull(ids,64,64,32768,16384,1,.5f,.5f));
            }
            if(n==0) {
                native_direct_start(ids+1,0x102f19a0);
                assert(native_direct_pull(ids+1,64,64,32768,0,1,.5f,.5f));
                native_direct_start(ids+1,0);
                native_direct_start(ids+2,0x102f19a0);
                assert(native_direct_pull(ids+2,960,64,32768,0,1,.5f,.5f));
                native_direct_start(ids+2,0);
            }
            native_dsp_mix_end();
            audioSetNextBuffer(base,4096);callback(NULL);
            submitted[0][n+1]->status=NDSP_WBUF_PLAYING;
            position=n==0?128:0;
            unsigned previous=channel_added[22];
            callback(NULL);
            if(n==2 && use_fx) {
                int started=added;
                assert(channel_gain[23]==.5f && send_l[23]==0);
                position=64;callback(NULL);
                assert(channel_gain[23]==.5f && send_l[23]==.25f && send_r[23]==.25f);
                position=128;callback(NULL);
                assert(channel_gain[23]==.5f && send_l[23]==0 && added==started);
            }
            if(n<2) {
                assert(channel_added[22]==previous+1);
                unsigned cleared_before=direct_clears;
                callback(NULL);
                assert(channel_added[22]==previous+1 && direct_clears==cleared_before);
                position+=64;callback(NULL);
                assert(direct_clears==cleared_before+1);
            }
        }
        assert(channel_added[23]==42);
        submitted[0][20]->status=NDSP_WBUF_DONE;
        unsigned before=direct_clears;
        for(int i=0;i<5;i++)callback(NULL);
        assert(direct_clears==before+1);
        assert(native_audio_shutdown() && cleared==24);
        puts("PASS 23 direct voices: SFX and music loops, wet/overflow fallback, timing, pitch, ring wrap, retrigger, starvation and stop");
        return 0;
    }
    assert(!callback && !native_audio_direct_active());
    audioSetNextBuffer(base,512);
    assert(added==1 && !memcmp(submitted[0][0]->data_vaddr,base,512));
    assert(native_audio_shutdown() && !native_audio_ready() && cleared==1 && exited==1);
    puts("PASS missing or invalid bank keeps main bus and clean shutdown");
}
