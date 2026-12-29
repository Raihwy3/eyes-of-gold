/* Channel 0 carries the main bus. Channels 1..23 play direct ADPCM. */
#include <3ds.h>
#include <opendsp.h>
#include <opendsp/effects.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "native_audio.h"
#include "native_dsp_mix.h"
extern void sysLogPrintf(int level,const char *fmt,...);
extern void sysFatalError(const char *fmt,...) __attribute__((noreturn));
#define BUFFERS 6
#define BUFFER_BYTES 4096
/* ~70 ms of queued audio: 23 ms more scheduling slack than the old target. */
#define AUDIO_TARGET_FRAMES 1536
#define CHANNELS (NATIVE_DSP_DRY_CHANNELS+1)
static ndspWaveBuf waves[CHANNELS][BUFFERS];
static unsigned char *pcm;
#include "direct_sfx.inc"
static int ready,opendsp_mode;
static void audio_firmware_exit(void){if(opendsp_mode)opendspExit();else ndspExit();}
static LightLock audio_lock;
static volatile int stopping,producer_parked;
static unsigned pending[BUFFERS],callback_cursor;
static void audio_stop_boundary(void) {
    if(!__atomic_load_n(&stopping,__ATOMIC_ACQUIRE))return;
    __atomic_store_n(&producer_parked,1,__ATOMIC_RELEASE);
    threadExit(0);
}
int native_audio_shutdown(void) {
    __atomic_store_n(&stopping,1,__ATOMIC_RELEASE);
    LightLock_Lock(&audio_lock);
    if(ready) {
        if(direct_bank)ndspSetCallback(NULL,NULL);
        for(unsigned ch=0;ch<(direct_bank?CHANNELS:1);ch++)ndspChnWaveBufClear(ch);
        audio_firmware_exit();ready=0;
    }
    LightLock_Unlock(&audio_lock);
    return 1;
}
static uint32_t cursor,last_bytes;
static uint64_t submitted;
/* Queue the main bus before synchronizing the direct voices.
 * Never block on the app lock: ndspExit may be joining this worker. */
static void audio_dsp_callback(void *unused) {
    (void)unused;
    if(__atomic_load_n(&stopping,__ATOMIC_ACQUIRE) || LightLock_TryLock(&audio_lock))return;
    if(ready && !__atomic_load_n(&stopping,__ATOMIC_ACQUIRE)) {
        while(__atomic_load_n(&pending[callback_cursor],__ATOMIC_ACQUIRE)) {
            ndspChnWaveBufAdd(0,&waves[0][callback_cursor]);
            __atomic_store_n(&pending[callback_cursor],0,__ATOMIC_RELEASE);
            callback_cursor=(callback_cursor+1)%BUFFERS;
        }
        if(direct_bank)dispatch_direct();
    }
    LightLock_Unlock(&audio_lock);
}
void native_audio_configure(const char *directory) {
    direct_path[0]=0;
    if(!directory)return;
    int len=snprintf(direct_path,sizeof direct_path,"%s/native-audio.dsp",directory);
    if(len<0 || (unsigned)len>=sizeof direct_path)direct_path[0]=0;
}
int native_audio_direct_active(void){return ready && direct_bank && direct_reverb;}
int native_audio_ready(void) {return ready;}
int native_audio_init(void) {
    LightLock_Init(&audio_lock);
    native_dsp_mix_init(0);
    Result result=opendspInit();
    opendsp_mode=!R_FAILED(result);
    if(!opendsp_mode) {
        sysLogPrintf(1,"OpenDSP init failed (%08lx); trying NDSP firmware",(unsigned long)result);
        ndspUseComponent(NULL,0,0,0);
        result=ndspInit();
    }
    if (R_FAILED(result)) {
        sysLogPrintf(1,"NDSP unavailable (%08lx); original sound remains disabled",(unsigned long)result);return 0;
    }
    pcm=linearAlloc(BUFFERS*BUFFER_BYTES);
    if(!pcm){audio_firmware_exit();sysLogPrintf(1,"NDSP buffer allocation failed; sound disabled");return 0;}
    if(mount_direct()){
        native_dsp_mix_init(1);
        sysLogPrintf(2,"Direct DSP-ADPCM: 23 channels ready");
    }else sysLogPrintf(1,"ADPCM bank unavailable; main bus only");
    if(opendsp_mode && direct_bank) {
        u32 caps=0;Result cap=opendspGetCapabilities(&caps);
        opendspReverbConfig fx={.struct_size=sizeof(fx),.room_size=.65f,.decay_time=1.2f,
            .damping=.4f,.diffusion=.75f,.width=0.f,.level=.65f};
        Result effect=R_FAILED(cap) || !(caps&OPENDSP_CAP_REVERB)?-1:opendspReverbSet(0,&fx);
        direct_reverb=!R_FAILED(effect);
        if(direct_reverb)ndspAuxSetVolume(0,1.f);
        else sysLogPrintf(1,"OpenDSP reverb unavailable (%08lx); keeping original CPU effect",(unsigned long)effect);
    }
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    for(unsigned ch=0;ch<(direct_bank?CHANNELS:1);ch++) {
        ndspChnReset(ch);
        if(direct_bank && ch>=FIRST_DIRECT){
            uint16_t coefs[16];memcpy(coefs,native_dsp_coefs,sizeof coefs);
            ndspChnSetFormat(ch,NDSP_FORMAT_MONO_ADPCM);
            ndspChnSetAdpcmCoefs(ch,coefs);
            ndspChnSetInterp(ch,NDSP_INTERP_LINEAR);
            continue;
        }
        ndspChnSetFormat(ch,NDSP_FORMAT_STEREO_PCM16);
        ndspChnSetRate(ch,22050.0f);ndspChnSetInterp(ch,NDSP_INTERP_LINEAR);
        float mix[12]={1.f,1.f};
        ndspChnSetMix(ch,mix);
    }
    ready=1;
    if(direct_bank)ndspSetCallback(audio_dsp_callback,NULL);
    sysLogPrintf(2,"Audio output: firmware=%s mode=%s",opendsp_mode?"OpenDSP":"original NDSP",
        direct_bank?(direct_reverb?"23 direct voices + DSP reverb + CPU overflow":"23 direct voices + CPU wet/overflow"):"main bus only");return 1;
}
uint32_t audioGetAiLengthBytes(void) {
    audio_stop_boundary();
    LightLock_Lock(&audio_lock);
    if(__atomic_load_n(&stopping,__ATOMIC_ACQUIRE)){LightLock_Unlock(&audio_lock);audio_stop_boundary();}
    if(!ready){LightLock_Unlock(&audio_lock);return 0;}
    uint32_t queued=0;
    for(unsigned i=0;i<BUFFERS;i++) {
        unsigned status=*(volatile uint8_t *)&waves[0][i].status;
        if(direct_bank && __atomic_load_n(&pending[i],__ATOMIC_ACQUIRE))queued+=waves[0][i].nsamples*4;
        else if(status==NDSP_WBUF_QUEUED)queued+=waves[0][i].nsamples*4;
        else if(status==NDSP_WBUF_PLAYING) {
            uint32_t pos=ndspChnGetSamplePos(0);
            if(pos<waves[0][i].nsamples)queued+=(waves[0][i].nsamples-pos)*4;
        }
    }
    const uint32_t target_bytes=AUDIO_TARGET_FRAMES*4u;
    queued=queued>target_bytes?queued-target_bytes:0;
    uint32_t result=queued>last_bytes?last_bytes:queued;
    LightLock_Unlock(&audio_lock);return result;
}
static int audio_slot_busy(unsigned slot) {
    if(direct_bank && __atomic_load_n(&pending[slot],__ATOMIC_ACQUIRE))return 1;
    for(unsigned ch=0;ch<(direct_bank?CHANNELS:1);ch++) {
        unsigned status=*(volatile uint8_t *)&waves[ch][slot].status;
        if(status==NDSP_WBUF_QUEUED || status==NDSP_WBUF_PLAYING)return 1;
    }
    return 0;
}
void audioSetNextBuffer(const int16_t *buffer,uint32_t bytes) {
    audio_stop_boundary();
    if(!buffer || !bytes || (bytes&3) || bytes>BUFFER_BYTES)
        sysFatalError("Invalid native audio submission: %u bytes",(unsigned)bytes);
    /* Six full buffers represent less than 280 ms at 22050 Hz. Never
     * overwrite a live DSP buffer, or wait forever if a channel stops. */
    unsigned waits=0;
    while(audio_slot_busy(cursor)){
        audio_stop_boundary();
        if(++waits==250 && direct_bank){
            /* Recover a stuck direct voice channel instead of freezing gameplay. */
            LightLock_Lock(&audio_lock);
            __atomic_store_n(&pending[cursor],0,__ATOMIC_RELEASE);
            for(unsigned ch=1;ch<CHANNELS;ch++){
                unsigned status=*(volatile uint8_t *)&waves[ch][cursor].status;
                if(status==NDSP_WBUF_QUEUED || status==NDSP_WBUF_PLAYING){
                    ndspChnWaveBufClear(ch);
                    waves[ch][cursor].status=NDSP_WBUF_FREE;
                    direct_recovered++;
                }
            }
            LightLock_Unlock(&audio_lock);
            if(!audio_slot_busy(cursor))break;
        }
        if(waits>=500){
            /* Main channel stalled too: clear slot 0 and drop this block rather than hanging. */
            LightLock_Lock(&audio_lock);
            ndspChnWaveBufClear(0);
            waves[0][cursor].status=NDSP_WBUF_FREE;
            direct_recovered++;
            LightLock_Unlock(&audio_lock);
            sysLogPrintf(1,"Audio output recovered from %s stall (slot=%u recovered=%u)",
                opendsp_mode?"OpenDSP":"NDSP",cursor,direct_recovered);
            break;
        }
        svcSleepThread(1000000);
    }
    LightLock_Lock(&audio_lock);
    if(__atomic_load_n(&stopping,__ATOMIC_ACQUIRE)){LightLock_Unlock(&audio_lock);audio_stop_boundary();}
    if(!ready){LightLock_Unlock(&audio_lock);return;}
    const struct NativeDspMixJob *job=direct_bank?native_dsp_mix_peek(buffer,bytes/4):NULL;
    unsigned char *slot_base=pcm+cursor*BUFFER_BYTES;
    if(direct_bank){
        direct_block_id[cursor]=++direct_sequence;
        if(job)controls[cursor]=job->direct;
        else memset(&controls[cursor],0,sizeof controls[cursor]);
        static unsigned reported; if(++reported%300==0)sysLogPrintf(2,
            "Direct audio: SFX=%u music=%u submitted=%u loops=%u stops=%u fallback=%u recovered=%u",
            direct_starts,music_starts,direct_submitted,direct_loops,direct_stops,direct_fallbacks,direct_recovered);
    }
    ndspWaveBuf *wave=&waves[0][cursor];
    memset(wave,0,sizeof *wave);
    memcpy(slot_base,buffer,bytes);
    wave->data_vaddr=slot_base;
    wave->nsamples=bytes/4;
    DSP_FlushDataCache(slot_base,bytes);
    native_dsp_mix_release(buffer);
    if(direct_bank)__atomic_store_n(&pending[cursor],1,__ATOMIC_RELEASE);
    else ndspChnWaveBufAdd(0,&waves[0][cursor]);
    last_bytes=bytes;submitted+=bytes;cursor=(cursor+1)%BUFFERS;
    LightLock_Unlock(&audio_lock);
    static int first=1;
    if(first){sysLogPrintf(2,"Audio submitted first block (%u bytes; DSP mixing=%d)",(unsigned)bytes,direct_bank!=NULL);first=0;}
}
uint64_t audioDumpBytePos(void) {return submitted;}
