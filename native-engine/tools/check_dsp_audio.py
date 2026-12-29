"""Execute the actual DSP bridge/backend with a recording libctru boundary."""
import os,tempfile
from pathlib import Path
import build,build_probe

def main():
    out=build.BUILD/'dsp-audio';out.mkdir(exist_ok=True)
    flags=['-std=c11','-O2','-fwrapv','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-fsanitize=address,undefined','-fno-omit-frame-pointer','-no-pie','-I'+str(build.TARGET/'include')]
    env=dict(os.environ);env['ASAN_OPTIONS']='detect_leaks=0'
    common=build.TARGET/'src/native_dsp_mix.c'
    binary=out/'sidecar-check'
    build_probe.run(['gcc',*flags,common,build.TARGET/'tests/dsp_mix_host.c','-o',binary])
    print(build_probe.run([binary],env=env).stdout)
    build.prepare()
    original=(build.UP/'port/src/mixer.c').read_text()
    patched=build.source_path(Path('port/src/mixer.c')).read_text()
    def env_body(source):
        a=source.index('void aEnvMixerImpl(');b=source.index('\n/* ------------------------------------------------------------------------ */',a)
        return source[a:b]
    (out/'native-env-reference.h').write_text(env_body(original).replace('void aEnvMixerImpl(', 'void original_env('))
    (out/'native-env-dsp.h').write_text('#include "native_arm11_envmix.h"\n'+env_body(patched))
    binary=out/'envelope-check'
    build_probe.run(['gcc',*flags,'-fno-strict-aliasing','-I'+str(out),common,build.TARGET/'tests/dsp_envelope_host.c','-o',binary])
    print(build_probe.run([binary],env=env).stdout)
    producer=build.source_path(Path('src/audi.c')).read_text()
    start=producer.index('void amHandleFrameMessage(AudioInfo *info, AudioInfo *lastInfo)\n{')
    end=producer.index('\n}',start)+2
    (out/'native-audio-producer.h').write_text(producer[start:end])
    binary=out/'completion-check'
    build_probe.run(['gcc',*flags,'-Wno-pointer-to-int-cast','-I'+str(out),common,build.TARGET/'tests/audio_completion_host.c','-o',binary])
    print(build_probe.run([binary],env=env).stdout)
    obj=out/'sidecars.o';build_probe.run(['gcc',*flags,'-Dcalloc=audio_test_calloc','-c',common,'-o',obj])
    import check_dsp_cache
    bank=check_dsp_cache.generate(out,flags,env)
    extra=[]
    if bank.is_file():
        build.source_path(Path('src/libultrare/audio/env.c'))
        voice=out/'direct_voice.o'
        build_probe.run(['gcc',*build_probe.engine_args(True),'-I'+str(build.BUILD/'include'),
                         '-c',build.TARGET/'tests/direct_voice_host.c','-o',voice])
        extra=['-DDIRECT_ENV_CHECK',voice,build.TARGET/'tests/direct_mixer_traps.c']
    binary=out/'backend-check'
    build_probe.run(['gcc',*flags,'-I'+str(build.TARGET/'tests/audio_mock'),build.TARGET/'src/audio_3ds.c',build.TARGET/'tests/dsp_backend_host.c',obj,*extra,'-o',binary])
    with tempfile.TemporaryDirectory() as directory:
        (Path(directory)/'cpu-audio.flag').write_text('')
        for mode in ('missing-bank','ndsp-fail','all-linear-fail'):
            print(build_probe.run([binary,mode,directory],env=env).stdout)
        if bank.is_file():
            for mode in ('direct','direct-missing-fw','direct-open-fail','direct-fx-fail'):
                print(build_probe.run([binary,mode,bank.parent],env=env).stdout)
        (Path(directory)/'native-audio.dsp').write_bytes(b'truncated')
        print(build_probe.run([binary,'bad-bank',directory],env=env).stdout)
if __name__=='__main__':main()
