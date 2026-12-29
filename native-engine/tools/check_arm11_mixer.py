#!/usr/bin/env python3
"""Compare the ARM11 aMixImpl / aInterleaveImpl kernels (emulated) with the
upstream C reference on the host.

Needs devkitARM and the `unicorn` Python package. The ARM objects are built
with -march=armv6k, so the assembler rejects instructions that ARMv6K lacks.
"""
import ctypes
import random
import struct
import subprocess
import sys
from pathlib import Path

from elftools.elf.elffile import ELFFile

try:
    import unicorn as uc
    from unicorn.arm_const import (
        UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
        UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
        UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
        UC_ARM_REG_SP, UC_ARM_REG_LR,
    )
except ImportError:
    sys.exit('unicorn is missing; install it (e.g. pip install unicorn) to run this check')

ROOT = Path(__file__).resolve().parents[2]
NE = ROOT / 'native-engine'
DK = Path('/opt/devkitpro/devkitARM/bin')
SRC = NE / 'tests/arm11_mixer'
OUT = NE / 'build/arm11-mixer'
OUT.mkdir(parents=True, exist_ok=True)

CC = str(DK / 'arm-none-eabi-gcc')
OBJDUMP = str(DK / 'arm-none-eabi-objdump')
obj = OUT / 'arm_entry.o'
lib = OUT / 'libref.so'

subprocess.run([CC, '-march=armv6k', '-mtune=mpcore', '-marm', '-O2', '-D__3DS__',
                '-ffreestanding', '-I' + str(NE / 'include'),
                '-c', str(SRC / 'arm_entry.c'), '-o', str(obj)], check=True)
subprocess.run(['gcc', '-O2', '-shared', '-fPIC', str(SRC / 'ref_entry.c'),
                '-o', str(lib)], check=True)

# Check the object code: only ARMv6K integer instructions, no VFP or FPSCR use.
dis = subprocess.run([OBJDUMP, '-d', str(obj)], check=True, capture_output=True, text=True).stdout
sections = {}
current = None
for line in dis.splitlines():
    if line.endswith('>:') and '<' in line:
        current = line.split('<', 1)[1].split('>', 1)[0]
        sections[current] = []
    elif current and '\t' in line:
        parts = line.split('\t')
        if len(parts) >= 3:
            mnemonic = parts[2].strip().split()[0]
            sections[current].append((mnemonic, line))
for name in ('asm_mix', 'asm_interleave'):
    assert name in sections, f'{name} missing from object'
    for mnemonic, line in sections[name]:
        assert not mnemonic.startswith('v'), f'VFP instruction in {name}: {line.strip()}'
        assert 'fpscr' not in line.lower(), f'FPSCR access in {name}: {line.strip()}'

with open(obj, 'rb') as f:
    elf = ELFFile(f)
    text = elf.get_section_by_name('.text').data()
    symtab = elf.get_section_by_name('.symtab')
    entries = {}
    for name in ('asm_mix', 'asm_interleave'):
        symbol = next(s for s in symtab.iter_symbols() if s.name == name)
        entries[name] = symbol['st_value']
print(f'object: {len(text)} bytes of .text; asm_mix+0x{entries["asm_mix"]:x}, '
      f'asm_interleave+0x{entries["asm_interleave"]:x}; no VFP/FPSCR instructions')

CODE, STACK, DATA, SENTINEL = 0x10000, 0x80000, 0x20000, 0x5000
mu = uc.Uc(uc.UC_ARCH_ARM, uc.UC_MODE_ARM)
mu.mem_map(CODE, 0x10000)
mu.mem_map(STACK, 0x10000)
mu.mem_map(DATA, 0x40000)
mu.mem_map(SENTINEL, 0x1000)
mu.mem_write(CODE, bytes(text))
mu.mem_write(SENTINEL, struct.pack('<I', 0xe12fff1e))  # bx lr

ref = ctypes.CDLL(str(lib))
ref.ref_mix.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_int32]
ref.ref_interleave.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32]

REGION = 0x4000
MIX_IN, MIX_OUT = DATA + 0x1000, DATA + 0x6000
IL_L, IL_R, IL_OUT = DATA + 0x10000, DATA + 0x15000, DATA + 0x1A000
CALLEE_SAVED = [UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
                UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11]
SENTINELS = [0x11110000 + k for k in range(len(CALLEE_SAVED))]
GUARD = 0x5A

rng = random.Random(0xA11)


def make_samples(n):
    out = []
    for _ in range(n):
        pick = rng.randrange(8)
        out.append(rng.choice([-32768, 32767, -1, 0, 1]) if pick < 2
                   else rng.randrange(-32768, 32768))
    return out


def run_arm(name, args, buffers):
    """Run one wrapper; buffers is [(base, offset, payload_bytes)]. Checks
    guard bytes around every buffer, SP and the callee-saved registers."""
    for base, off, payload in buffers:
        mu.mem_write(base, bytes([GUARD]) * REGION)
        if payload:
            mu.mem_write(base + off, payload)
    for reg, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), args):
        mu.reg_write(reg, value)
    mu.reg_write(UC_ARM_REG_SP, STACK + 0xF000)
    mu.reg_write(UC_ARM_REG_LR, SENTINEL)
    for reg, value in zip(CALLEE_SAVED, SENTINELS):
        mu.reg_write(reg, value)
    mu.emu_start(CODE + entries[name], SENTINEL)
    for reg, value in zip(CALLEE_SAVED, SENTINELS):
        assert mu.reg_read(reg) == value, f'{name} modified a callee-saved register'
    assert mu.reg_read(UC_ARM_REG_SP) == STACK + 0xF000, f'{name} did not restore SP'
    for base, off, payload in buffers:
        region = bytes(mu.mem_read(base, REGION))
        assert region[:off] == bytes([GUARD]) * off, f'{name} wrote before a buffer'
        end = off + len(payload)
        assert region[end:] == bytes([GUARD]) * (REGION - end), f'{name} wrote past a buffer'


def check_mix():
    cases = 0
    for k in range(1500):
        n = rng.choice([0, 1, 2, 3, 4, 5, 7, 8, 15, 16, 37, 63, 64]) if k < 500 \
            else rng.randrange(0, 130)
        gain = rng.choice([-32768, -1, 0, 1, 32767, rng.randrange(-32768, 32768)])
        ins = make_samples(n)
        outs = make_samples(n)
        # Test both pointer phases (2-byte aligned, maybe not 4-byte aligned).
        phase_in, phase_out = rng.choice([0, 2]), rng.choice([0, 2])
        in_bytes = struct.pack(f'<{n}h', *ins) if n else b''
        out_bytes = struct.pack(f'<{n}h', *outs) if n else b''
        run_arm('asm_mix', (MIX_IN + phase_in, MIX_OUT + phase_out, n, gain),
                [(MIX_IN, phase_in, in_bytes), (MIX_OUT, phase_out, out_bytes)])
        got_bytes = bytes(mu.mem_read(MIX_OUT + phase_out, 2 * n))
        got = list(struct.unpack(f'<{n}h', got_bytes)) if n else []

        host_in = (ctypes.c_int16 * max(n, 1))(*(ins or [0]))
        host_out = (ctypes.c_int16 * max(n, 1))(*(outs or [0]))
        ref.ref_mix(ctypes.addressof(host_in), ctypes.addressof(host_out), n, gain)
        exp = list(host_out[:n])
        if got != exp:
            print('MISMATCH mix', k, 'n', n, 'gain', gain)
            print('in ', ins[:16])
            print('out', outs[:16])
            print('arm', got[:16])
            print('ref', exp[:16])
            sys.exit(1)
        cases += 1
    return cases


def check_interleave():
    cases = 0
    for k in range(1500):
        n = rng.choice([0, 1, 2, 3, 4, 5, 7, 8, 15, 16, 37, 63, 64]) if k < 500 \
            else rng.randrange(0, 130)
        ls, rs = make_samples(n), make_samples(n)
        if k % 4 == 0:
            phases = (0, 0, 0)      # word path
        elif k % 4 == 1:
            phases = (2, 2, 2)      # halfword path
        else:
            phases = tuple(rng.choice([0, 2]) for _ in range(3))  # mixed path
        l_bytes = struct.pack(f'<{n}h', *ls) if n else b''
        r_bytes = struct.pack(f'<{n}h', *rs) if n else b''
        run_arm('asm_interleave', (IL_L + phases[0], IL_R + phases[1], IL_OUT + phases[2], n),
                [(IL_L, phases[0], l_bytes), (IL_R, phases[1], r_bytes),
                 (IL_OUT, phases[2], b'\0' * (4 * n))])
        got_bytes = bytes(mu.mem_read(IL_OUT + phases[2], 4 * n))
        got = list(struct.unpack(f'<{2 * n}h', got_bytes)) if n else []

        host_l = (ctypes.c_int16 * max(n, 1))(*(ls or [0]))
        host_r = (ctypes.c_int16 * max(n, 1))(*(rs or [0]))
        host_out = (ctypes.c_int16 * max(2 * n, 1))()
        ref.ref_interleave(ctypes.addressof(host_l), ctypes.addressof(host_r),
                           ctypes.addressof(host_out), n)
        exp = list(host_out[:2 * n])
        if got != exp:
            print('MISMATCH interleave', k, 'n', n, 'phases', phases)
            print('arm', got[:16])
            print('ref', exp[:16])
            sys.exit(1)
        cases += 1
    return cases


mix_cases = check_mix()
interleave_cases = check_interleave()
print(f'PASS: asm_mix {mix_cases} cases, asm_interleave {interleave_cases} cases '
      f'match the C reference; buffers, guard bytes, SP and callee-saved registers intact')
