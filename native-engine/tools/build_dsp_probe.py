"""Build a private hardware test from the user's ROM. Never package the bank."""
import ctypes as c
import math
import os
from package_elf import validate_3dsx
import struct
import subprocess
import shutil

import audio_pcm_assets
import build
from native_fixture import fnv

COEFS = [(0,0),(2048,0),(0,2048),(1024,1024),(4096,-2048),
         (3584,-1536),(3072,-1024),(2048,-1024)]


def decode(data, count):
    assert len(data) == (count + 13)//14*8
    pcm = [0, 0]
    for i in range(0, len(data), 8):
        header = data[i]
        a, b = COEFS[header >> 4]
        assert header & 15 <= 12
        for byte in data[i+1:i+8]:
            for q in (byte >> 4, byte & 15):
                error = (q if q < 8 else q-16) << (header & 15)
                sample = (a*pcm[-1] + b*pcm[-2] + 1024)//2048 + error
                pcm.append(min(32767, max(-32768, sample)))
    return pcm[2:2+count]


def main():
    out = build.BUILD/'dsp-probe'
    out.mkdir(parents=True, exist_ok=True)
    include = '-I'+str(build.TARGET/'include')
    flags = ['-std=gnu11','-O3','-Wall','-Wextra','-Werror',include]
    lib = out/'encode.so'
    subprocess.run(['gcc',*flags,'-shared','-fPIC',build.TARGET/'src/native_dsp_adpcm.c',
                    '-o',lib],check=True)
    encode = c.CDLL(str(lib)).native_dsp_encode
    encode.argtypes = [c.POINTER(c.c_int16), c.c_uint, c.POINTER(c.c_uint8)]
    encode.restype = None

    def compress(samples):
        raw = (c.c_int16*len(samples))(*samples)
        data = (c.c_uint8*((len(samples)+13)//14*8))()
        encode(raw,len(samples),data)
        return bytes(data)

    for n in range(32):
        assert compress([0]*n) == bytes((n+13)//14*8)
    assert compress(list(range(-8,6))) == bytes.fromhex('0089abcdef012345')
    assert decode(compress([-32768,32767]*10),20)[:2] == [-32768,28672]

    rows, payload = [], bytearray()
    reference = bytearray()
    signal = noise = loops = 0

    def stream(pcm):
        nonlocal signal, noise
        offset = len(payload)
        reference.extend(struct.pack(f"<{len(pcm)}h",*pcm))
        data = compress(pcm)
        reconstructed = decode(data,len(pcm))
        signal += sum(x*x for x in pcm)
        noise += sum((x-y)**2 for x,y in zip(pcm,reconstructed,strict=True))
        payload.extend(data)
        return offset

    def wave(address, wave_id, pcm, start, end, count, loop):
        nonlocal loops
        assert pcm and len(loop) == end-start
        loops += bool(count)
        rows.append(struct.pack('<8I',address,wave_id,stream(pcm),len(pcm),
                                start,end,count,stream(loop)))

    audio_pcm_assets.generate(wave)
    assert (len(rows),loops) == (291,75)
    snr = 10*math.log10(signal/noise)
    assert snr > 20, snr
    body = b''.join(rows)+payload
    header = struct.pack('<8sIIII8x',b'EOGDSP01',len(rows),len(body),fnv(body),fnv(reference))
    bank = out/'native-audio.dsp'
    bank.write_bytes(header+body)
    print(f'{len(rows)} waves, {loops} independent loops, {bank.stat().st_size} bytes, '
          f'aggregate reconstruction SNR {snr:.2f} dB',flush=True)

    elf = out/'probe.elf'
    subprocess.run([build.CC,*flags,'-march=armv6k','-mtune=mpcore','-mfloat-abi=hard',
                    '-mtp=soft','-D__3DS__','-specs=3dsx.specs',
                    '-isystem','/opt/devkitpro/libctru/include',
                    build.TARGET/'tests/dsp_probe_3ds.c','-L/opt/devkitpro/libctru/lib',
                    '-lctru','-lm','-o',elf],check=True)
    folder = out/'sd/3ds/eog-dsp-probe'
    folder.mkdir(parents=True,exist_ok=True)
    subprocess.run(['/opt/devkitpro/tools/bin/3dsxtool',elf,folder/'eog-dsp-probe.3dsx'],check=True)
    shutil.copyfile(bank,folder/bank.name)
    (folder/'reference.pcm').write_bytes(reference)
    print('Checked relocations:', validate_3dsx(folder/'eog-dsp-probe.3dsx'))
    host = out/'probe-host'
    subprocess.run(['gcc',include,'-std=c11','-O1','-fsanitize=address,undefined',
                    '-no-pie',build.TARGET/'tests/dsp_probe_host.c','-o',host],check=True)
    subprocess.run([host],cwd=folder,check=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
    print('Private hardware test:',folder)


if __name__ == '__main__':
    main()
