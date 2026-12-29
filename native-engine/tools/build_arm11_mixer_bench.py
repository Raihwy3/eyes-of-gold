#!/usr/bin/env python3
"""Build the standalone 3DS benchmark for the ARM11 mixer kernels.

Output: native-engine/build/arm11-mixer/bench/eog-arm11-mixer-bench.3dsx
Copy that file to sdmc:/3ds/ and run it in Homebrew Launcher.
"""
from pathlib import Path
import subprocess

from package_elf import validate_3dsx

ROOT = Path(__file__).resolve().parents[2]
NE = ROOT / 'native-engine'
DK = Path('/opt/devkitpro/devkitARM/bin')
SRC = NE / 'tests/arm11_mixer'
OUT = NE / 'build/arm11-mixer/bench'
OUT.mkdir(parents=True, exist_ok=True)

elf = OUT / 'eog-arm11-mixer-bench.elf'
subprocess.run([
    str(DK / 'arm-none-eabi-gcc'), '-std=gnu11', '-O3', '-Wall', '-Wextra', '-Werror',
    '-march=armv6k', '-mtune=mpcore', '-mfloat-abi=hard', '-mtp=soft', '-D__3DS__',
    '-I' + str(NE / 'include'), '-isystem', '/opt/devkitpro/libctru/include',
    '-specs=3dsx.specs',
    str(SRC / 'bench_3ds.c'), str(SRC / 'ref_entry.c'),
    '-L/opt/devkitpro/libctru/lib', '-lctru', '-lm', '-o', str(elf),
], check=True)
out = OUT / 'eog-arm11-mixer-bench.3dsx'
subprocess.run(['/opt/devkitpro/tools/bin/3dsxtool', str(elf), str(out)], check=True)
print('Checked relocations:', validate_3dsx(out))
print('3DSX:', out)
