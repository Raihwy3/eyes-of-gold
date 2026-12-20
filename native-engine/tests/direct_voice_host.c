/* Drive the actual overlay with the first non-looped retail SFX address. */
#include "env.c"
static s32 fakeparam(void *f, s32 p, void *v) { return 0; }
int test_pull(void) {
  ALResampler src = {0};
  src.ratio = 0.5f;
  src.filter.setParam = fakeparam;
  ALEnvMixer e = {0};
  e.filter.source = (ALFilter *)&src;
  e.filter.setParam = alEnvmixerParam;
  e.first = 1;
  e.pan = 64;
  e.volume = 20000;
  e.dryamt = 32767;
  e.cvolL = e.cvolR = 1;
  e.segEnd = 128;
  ALWaveTable wave = {0};
  wave.base = (u8 *)0x102f19a0;
  ALStartParam start = {0};
  start.type = AL_FILTER_START_VOICE;
  start.wave = &wave;
  alEnvmixerParam(&e, AL_FILTER_ADD_UPDATE, &start);
  s16 out = 0;
  Acmd dummy;
  if (alEnvmixerPull(&e, &out, 128, 0, &dummy) != &dummy || e.delta != 128 ||
      e.first || !native_direct_candidate(&e))
    return 0;
  alEnvmixerParam(&e, AL_FILTER_RESET, 0);
  if(native_direct_candidate(&e))return 0;
  ALStartParamAlt note={0};
  note.type=AL_FILTER_START_VOICE_ALT;
  note.wave=&wave;
  wave.base=(u8*)0x103b87f0;
  note.pitch=0.5f;
  note.volume=30000;
  note.pan=64;
  note.samples=128;
  alEnvmixerParam(&e,AL_FILTER_ADD_UPDATE,&note);
  if(alEnvmixerPull(&e,&out,128,0,&dummy)!=&dummy || !native_direct_candidate(&e))return 0;
  alEnvmixerParam(&e,AL_FILTER_RESET,0);
  return !native_direct_candidate(&e);
}
