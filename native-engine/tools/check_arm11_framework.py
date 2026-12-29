#!/usr/bin/env python3
"""Equivalence checks for the reusable ARM11 framework kernels.

Two layers:
1. Host checks: every optimized C variant must match the original C reference
   bit-for-bit (integer) or within a tight tolerance (VFP).
2. Emulated ARM checks (Unicorn): integer DSP and scheduled scalar VFPv2 paths
   run on the compiled ARMv6K object. Guard bytes, SP, r4-r11, s16-s31 and the
   full FPSCR value are checked around every call.

VFPv2 short-vector instructions are not implemented by Unicorn; those
functions are only checked for compilation, instruction encodings and FPSCR
save/restore here. The on-console benchmark verifies their results and timing
on physical hardware before reporting them.

Needs devkitARM and the `unicorn` Python package (e.g. /tmp/eog-venv/bin/python).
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
        UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_FPEXC, UC_ARM_REG_FPSCR,
    )
except ImportError:
    sys.exit('unicorn is missing; install it (e.g. pip install unicorn) to run this check')

ROOT = Path(__file__).resolve().parents[2]
NE = ROOT / 'native-engine'
DK = Path('/opt/devkitpro/devkitARM/bin')
SRC = NE / 'tests/arm11_framework'
OUT = NE / 'build/arm11-framework'
OUT.mkdir(parents=True, exist_ok=True)

CC = str(DK / 'arm-none-eabi-gcc')
OBJDUMP = str(DK / 'arm-none-eabi-objdump')
LD = str(DK / 'arm-none-eabi-ld')
obj = OUT / 'arm_entry.o'
lib = OUT / 'libref.so'

subprocess.run([CC, '-march=armv6k', '-mtune=mpcore', '-marm', '-O2',
                '-mfloat-abi=hard', '-D__3DS__', '-ffreestanding',
                '-Wall', '-Wextra', '-Werror',
                '-I' + str(NE / 'include'),
                '-c', str(SRC / 'arm_entry.c'), '-o', str(obj)], check=True)
subprocess.run(['gcc', '-O2', '-Wall', '-Wextra', '-Werror', '-shared', '-fPIC',
                '-I' + str(NE / 'include'),
                str(SRC / 'ref_entry.c'), '-o', str(lib)], check=True)

# Link the ARM object to a fixed address so rodata (Morton tables, switch
# tables) and literal pools contain their final absolute addresses.
ldscript = OUT / 'link.ld'
ldscript.write_text('''SECTIONS {
  . = 0x10000;
  .text : { *(.text*) }
  .rodata : { *(.rodata*) }
  .data : { *(.data*) }
  .bss : { *(.bss*) *(COMMON) }
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.attributes*) *(.comment) }
}''')
linked = OUT / 'arm_entry.elf'
subprocess.run([LD, '-T', str(ldscript), str(obj), '-o', str(linked)], check=True)

# --------------------------------------------------------------------------
# Disassembly checks
# --------------------------------------------------------------------------
dis = subprocess.run([OBJDUMP, '-d', str(obj)], check=True,
                     capture_output=True, text=True).stdout
sections = {}
current = None
for line in dis.splitlines():
    if line.endswith('>:') and '<' in line:
        current = line.split('<', 1)[1].split('>', 1)[0]
        sections[current] = []
    elif current and '\t' in line:
        parts = line.split('\t')
        if len(parts) >= 3:
            sections[current].append((parts[2].strip().split()[0], line))

INTEGER_ONLY = ('t_mix', 't_interleave', 't_resample', 't_envmix',
                't_tex_swizzle', 't_memcpy')
SCALAR_VFP = ('t_mtx4_scalar', 't_vtx_scalar', 't_mtx4_vec_scalar', 't_collision')
VECTOR_VFP = ('t_mtx4_vector', 't_vtx_vector')
for name in INTEGER_ONLY:
    assert name in sections, f'{name} missing from object'
    for mnemonic, line in sections[name]:
        assert not mnemonic.startswith('v'), f'VFP instruction in {name}: {line.strip()}'
        assert 'fpscr' not in line.lower(), f'FPSCR access in {name}: {line.strip()}'
for name in SCALAR_VFP + VECTOR_VFP:
    assert name in sections, f'{name} missing from object'
    lines = sections[name]
    assert any(x[0].startswith('v') for x in lines), f'{name} has no VFP code'
    assert any('vmrs' in x[1] and 'fpscr' in x[1].lower() for x in lines), \
        f'{name} does not save FPSCR'
    assert any('vmsr' in x[1] and 'fpscr' in x[1].lower() for x in lines), \
        f'{name} does not restore FPSCR'

with open(linked, 'rb') as f:
    elf = ELFFile(f)
    symtab = elf.get_section_by_name('.symtab')
    entries = {s.name: s['st_value'] for s in symtab.iter_symbols() if s.name}
    segments = []
    for seg in elf.iter_segments():
        if seg['p_type'] == 'PT_LOAD' and seg['p_filesz']:
            segments.append((seg['p_vaddr'], bytes(seg.data())))
text_size = sum(len(d) for _, d in segments)
print(f'linked image: {text_size} bytes loaded; integer kernels contain no VFP/FPSCR; '
      f'scalar VFP kernels set/restore FPSCR; vector kernels present')

# --------------------------------------------------------------------------
# Host ctypes setup
# --------------------------------------------------------------------------
ref = ctypes.CDLL(str(lib))

class EnvArgs(ctypes.Structure):
    _fields_ = [
        ('inp', ctypes.c_void_p),
        ('dry', ctypes.c_void_p * 2),
        ('wet', ctypes.c_void_p * 2),
        ('count', ctypes.c_uint32),
        ('t', ctypes.c_int32 * 2),
        ('rate', ctypes.c_int32 * 2),
        ('tgt', ctypes.c_int32 * 2),
        ('voldry', ctypes.c_int32),
        ('volwet', ctypes.c_int32),
    ]

# Host ctypes matches the host's pointer size; the ARM layout is packed separately.
ref.r_mix_ref.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_int32]
ref.r_mix_c.argtypes = ref.r_mix_ref.argtypes
ref.r_interleave_ref.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32]
ref.r_interleave_c.argtypes = ref.r_interleave_ref.argtypes
RES_ARGS = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32,
            ctypes.c_void_p, ctypes.c_void_p]
for n in ('r_resample_ref', 'r_resample_c'):
    fn = getattr(ref, n); fn.argtypes = RES_ARGS; fn.restype = ctypes.c_void_p
ref.r_envmix_ref.argtypes = [ctypes.POINTER(EnvArgs)]
ref.r_envmix_c.argtypes = [ctypes.POINTER(EnvArgs)]
for n in ('r_mtx4_ref', 'r_mtx4_c'):
    getattr(ref, n).argtypes = [ctypes.c_void_p] * 3
for n in ('r_vtx_ref', 'r_vtx_c'):
    getattr(ref, n).argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint]
for n in ('r_mtx4_vec_ref', 'r_mtx4_vec_c'):
    getattr(ref, n).argtypes = [ctypes.c_void_p] * 3
for n in ('r_tex_swizzle_ref', 'r_tex_swizzle_c'):
    getattr(ref, n).argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_uint,
                                ctypes.c_void_p, ctypes.c_uint, ctypes.c_uint, ctypes.c_uint]
for n in ('r_tex_choose_ref', 'r_tex_choose_c'):
    getattr(ref, n).argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_uint]
    getattr(ref, n).restype = ctypes.c_uint
for n in ('r_collision_ref', 'r_collision_c'):
    getattr(ref, n).argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_void_p]
for n in ('r_memcpy_ref', 'r_memcpy_c'):
    getattr(ref, n).argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint]

# --------------------------------------------------------------------------
# Unicorn setup
# --------------------------------------------------------------------------
CODE, STACK, DATA, SENTINEL = 0x10000, 0x100000, 0x200000, 0x5000
mu = uc.Uc(uc.UC_ARCH_ARM, uc.UC_MODE_ARM)
mu.mem_map(CODE, 0x40000)
mu.mem_map(STACK, 0x20000)
mu.mem_map(DATA, 0x100000)
mu.mem_map(SENTINEL, 0x1000)
for vaddr, data in segments:
    mu.mem_write(vaddr, data)
mu.mem_write(SENTINEL, struct.pack('<I', 0xe12fff1e))  # bx lr
mu.reg_write(UC_ARM_REG_FPEXC, 0x40000000)

CALLEE_SAVED = [UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
                UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11]
S_REG = [getattr(uc.arm_const, f'UC_ARM_REG_S{i}') for i in range(16, 32)]
S_SENT = [0x3f800000 + 0x100 * k for k in range(len(S_REG))]
INT_SENT = [0x11110000 + k for k in range(len(CALLEE_SAVED))]
GUARD = 0x5A
REGION = 0x4000
_next_region = [0]

def alloc_region():
    base = DATA + _next_region[0] * REGION
    _next_region[0] += 1
    if base + REGION > DATA + 0x100000:
        raise RuntimeError('out of test data regions')
    return base

def run_arm(name, args, regions, fpscr=0):
    """regions: list of (addr, off, allowed_len, init_bytes)."""
    for addr, off, allowed, init in regions:
        mu.mem_write(addr, bytes([GUARD]) * REGION)
        if init:
            mu.mem_write(addr + off, init)
    for reg, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), args[:4]):
        mu.reg_write(reg, value)
    for i, value in enumerate(args[4:]):
        mu.mem_write(STACK + 0xF000 + i * 4, struct.pack('<I', value & 0xffffffff))
    mu.reg_write(UC_ARM_REG_SP, STACK + 0xF000)
    mu.reg_write(UC_ARM_REG_LR, SENTINEL)
    mu.reg_write(UC_ARM_REG_FPSCR, fpscr)
    for reg, value in zip(CALLEE_SAVED, INT_SENT):
        mu.reg_write(reg, value)
    for reg, value in zip(S_REG, S_SENT):
        mu.reg_write(reg, value)
    mu.emu_start(entries[name], SENTINEL)
    for reg, value in zip(CALLEE_SAVED, INT_SENT):
        assert mu.reg_read(reg) == value, f'{name} changed callee-saved integer register'
    for reg, value in zip(S_REG, S_SENT):
        got = mu.reg_read(reg)
        assert got == value, f'{name} changed callee-saved VFP register (s) {got:#x} != {value:#x}'
    assert mu.reg_read(UC_ARM_REG_SP) == STACK + 0xF000, f'{name} changed SP'
    assert mu.reg_read(UC_ARM_REG_FPSCR) == fpscr, \
        f'{name} changed FPSCR: {mu.reg_read(UC_ARM_REG_FPSCR):#x} != {fpscr:#x}'
    for ri, (addr, off, allowed, init) in enumerate(regions):
        region = bytes(mu.mem_read(addr, REGION))
        assert region[:off] == bytes([GUARD]) * off, f'{name} wrote before a buffer'
        end = off + allowed
        if region[end:] != bytes([GUARD]) * (REGION - end):
            bad = next(i for i in range(end, REGION) if region[i] != GUARD)
            raise AssertionError(f'{name} wrote past a buffer: ri={ri} off={off} allowed={allowed} first bad={bad} val={region[bad]:#x} tail={region[max(0,bad-4):bad+8].hex()} args={args}')
    _next_region[0] = 0
    return mu.reg_read(UC_ARM_REG_R0)

rng = random.Random(0xA11F00D)

def int16_samples(n):
    out = []
    for _ in range(n):
        if rng.randrange(8) < 2:
            out.append(rng.choice([-32768, 32767, -1, 0, 1]))
        else:
            out.append(rng.randrange(-32768, 32768))
    return out

def f32(x):
    return struct.unpack('<f', struct.pack('<f', x))[0]

def fbytes(vals):
    return b''.join(struct.pack('<f', v) for v in vals)

def funpack(buf, n):
    return list(struct.unpack(f'<{n}f', bytes(buf)))

# --------------------------------------------------------------------------
# Host C-vs-reference checks
# --------------------------------------------------------------------------
def check_host_all():
    # mix / interleave
    for _ in range(300):
        n = rng.randrange(0, 80)
        gain = rng.randrange(-32768, 32768)
        ins, outs = int16_samples(n), int16_samples(n)
        a = (ctypes.c_int16 * max(n, 1))(*ins); b = (ctypes.c_int16 * max(n, 1))(*outs)
        c = (ctypes.c_int16 * max(n, 1))(*outs)
        ref.r_mix_ref(ctypes.addressof(a), ctypes.addressof(b), n, gain)
        ref.r_mix_c(ctypes.addressof(a), ctypes.addressof(c), n, gain)
        assert list(b[:n]) == list(c[:n]), 'mix C mismatch'
        l = (ctypes.c_int16 * max(n, 1))(*ins); r = (ctypes.c_int16 * max(n, 1))(*outs)
        o1 = (ctypes.c_int16 * max(2 * n, 1))(); o2 = (ctypes.c_int16 * max(2 * n, 1))()
        ref.r_interleave_ref(ctypes.addressof(l), ctypes.addressof(r), ctypes.addressof(o1), n)
        ref.r_interleave_c(ctypes.addressof(l), ctypes.addressof(r), ctypes.addressof(o2), n)
        assert list(o1[:2 * n]) == list(o2[:2 * n]), 'interleave C mismatch'
    # resample
    table = [int16_samples(4) for _ in range(64)]
    table_bytes = struct.pack('<256h', *[v for row in table for v in row])
    tbl = (ctypes.c_int16 * 256)(*[v for row in table for v in row])
    for _ in range(300):
        n = rng.randrange(0, 40)
        pitch = rng.randrange(0, 65536)
        acc0 = rng.randrange(0, 65536)
        ins = int16_samples(300)
        src = (ctypes.c_int16 * 300)(*ins)
        o1 = (ctypes.c_int16 * max(n, 1))(); o2 = (ctypes.c_int16 * max(n, 1))()
        a1 = ctypes.c_uint32(acc0); a2 = ctypes.c_uint32(acc0)
        p1 = ref.r_resample_ref(ctypes.addressof(src), ctypes.addressof(o1), n, pitch,
                                ctypes.byref(a1), ctypes.addressof(tbl))
        p2 = ref.r_resample_c(ctypes.addressof(src), ctypes.addressof(o2), n, pitch,
                              ctypes.byref(a2), ctypes.addressof(tbl))
        assert list(o1[:n]) == list(o2[:n]), 'resample C output mismatch'
        assert a1.value == a2.value and p1 == p2, 'resample C state mismatch'
        # also compare C variant with loop of reference semantics via one-sample chunks
    # envmix
    for _ in range(200):
        n = rng.randrange(0, 40)
        ins = int16_samples(n)
        d0, d1, w0, w1 = (int16_samples(n) for _ in range(4))
        ib = (ctypes.c_int16 * max(n, 1))(*ins)
        db0 = (ctypes.c_int16 * max(n, 1))(*d0); db1 = (ctypes.c_int16 * max(n, 1))(*d1)
        wb0 = (ctypes.c_int16 * max(n, 1))(*w0); wb1 = (ctypes.c_int16 * max(n, 1))(*w1)
        def mkargs():
            ar = EnvArgs()
            ar.inp = ctypes.addressof(ib)
            ar.dry[0] = ctypes.addressof(db0); ar.dry[1] = ctypes.addressof(db1)
            ar.wet[0] = ctypes.addressof(wb0); ar.wet[1] = ctypes.addressof(wb1)
            ar.count = n
            ar.t[0] = rng.randrange(-100 << 16, 100 << 16)
            ar.t[1] = rng.randrange(-100 << 16, 100 << 16)
            ar.rate[0] = rng.randrange(-20000, 20000)
            ar.rate[1] = rng.randrange(-20000, 20000)
            ar.tgt[0] = rng.randrange(-100 << 16, 100 << 16)
            ar.tgt[1] = rng.randrange(-100 << 16, 100 << 16)
            ar.voldry = rng.randrange(-32768, 32768)
            ar.volwet = rng.randrange(-32768, 32768)
            return ar
        ar = mkargs()
        ar2 = EnvArgs.from_buffer_copy(bytes(ar))
        # copy buffers for the optimized run
        ins2 = list(ins)
        db0c = (ctypes.c_int16 * max(n, 1))(*d0); db1c = (ctypes.c_int16 * max(n, 1))(*d1)
        wb0c = (ctypes.c_int16 * max(n, 1))(*w0); wb1c = (ctypes.c_int16 * max(n, 1))(*w1)
        ar2.inp = ctypes.addressof(ib)
        ar2.dry[0] = ctypes.addressof(db0c); ar2.dry[1] = ctypes.addressof(db1c)
        ar2.wet[0] = ctypes.addressof(wb0c); ar2.wet[1] = ctypes.addressof(wb1c)
        ref.r_envmix_ref(ctypes.byref(ar))
        ref.r_envmix_c(ctypes.byref(ar2))
        assert list(db0[:n]) == list(db0c[:n]) and list(db1[:n]) == list(db1c[:n])
        assert list(wb0[:n]) == list(wb0c[:n]) and list(wb1[:n]) == list(wb1c[:n])
        assert list(ar.t) == list(ar2.t) and list(ar.rate) == list(ar2.rate)
    # mtx4 / vtx / vec
    for _ in range(200):
        a = [rng.uniform(-10, 10) for _ in range(16)]
        b = [rng.uniform(-10, 10) for _ in range(16)]
        aa = (ctypes.c_float * 16)(*a); bb = (ctypes.c_float * 16)(*b)
        r1 = (ctypes.c_float * 16)(); r2 = (ctypes.c_float * 16)()
        ref.r_mtx4_ref(ctypes.addressof(r1), ctypes.addressof(aa), ctypes.addressof(bb))
        ref.r_mtx4_c(ctypes.addressof(r2), ctypes.addressof(aa), ctypes.addressof(bb))
        for x, y in zip(r1, r2):
            assert abs(x - y) <= 1e-6 * (1 + abs(x)), 'mtx4 C mismatch'
        cnt = rng.randrange(0, 40)
        xyz = [rng.uniform(-500, 500) for _ in range(cnt * 3)]
        xa = (ctypes.c_float * max(cnt * 3, 1))(*(xyz or [0]))
        o1 = (ctypes.c_float * max(cnt * 4, 1))(); o2 = (ctypes.c_float * max(cnt * 4, 1))()
        ref.r_vtx_ref(ctypes.addressof(aa), ctypes.addressof(xa), ctypes.addressof(o1), cnt)
        ref.r_vtx_c(ctypes.addressof(aa), ctypes.addressof(xa), ctypes.addressof(o2), cnt)
        for x, y in zip(o1[:cnt * 4], o2[:cnt * 4]):
            assert abs(x - y) <= 1e-6 * (1 + abs(x)), 'vtx C mismatch'
        v = [rng.uniform(-500, 500) for _ in range(3)]
        va = (ctypes.c_float * 3)(*v); ro1 = (ctypes.c_float * 3)(); ro2 = (ctypes.c_float * 3)()
        ref.r_mtx4_vec_ref(ctypes.addressof(aa), ctypes.addressof(va), ctypes.addressof(ro1))
        ref.r_mtx4_vec_c(ctypes.addressof(aa), ctypes.addressof(va), ctypes.addressof(ro2))
        for x, y in zip(ro1, ro2):
            assert abs(x - y) <= 1e-6 * (1 + abs(x)), 'mtx4 vec C mismatch'
    # texture choose / swizzle across formats and padded shapes
    for _ in range(300):
        w = rng.choice([1, 3, 7, 8, 9, 16, 17, 24])
        h = rng.choice([1, 2, 8, 9, 16])
        mode = rng.randrange(7)
        rgba = []
        for _p in range(w * h):
            if mode == 0:
                v = rng.randrange(256); rgba += [v, v, v, 255]
            elif mode == 1:
                v = rng.randrange(256); rgba += [v, v, v, rng.choice([0, 255])]
            elif mode == 2:
                r = rng.randrange(16) * 17; g = rng.randrange(16) * 17
                b = rng.randrange(16) * 17; a = rng.randrange(16) * 17
                rgba += [r, g, b, a]
            elif mode == 3:
                r5 = rng.randrange(32); g5 = rng.randrange(32); b5 = rng.randrange(32)
                rgba += [(r5 << 3) | (r5 >> 2), (g5 << 3) | (g5 >> 2),
                         (b5 << 3) | (b5 >> 2), rng.choice([0, 255])]
            elif mode == 4:
                rgba += [rng.randrange(256) for _ in range(3)] + [255]
            else:
                rgba += [rng.randrange(256) for _ in range(4)]
        arr = (ctypes.c_uint8 * len(rgba))(*rgba)
        f1 = ref.r_tex_choose_ref(ctypes.addressof(arr), w, h)
        f2 = ref.r_tex_choose_c(ctypes.addressof(arr), w, h)
        assert f1 == f2, f'choose format mismatch {f1} {f2}'
        for fmt in (0, 2, 3, 4, 5, 7, 8):
            bpp = 1 if fmt in (7, 8) else (4 if fmt == 0 else 2)
            pw = ((w + 7) // 8) * 8 + rng.choice([0, 8])
            ph = ((h + 7) // 8) * 8 + rng.choice([0, 8])
            size = pw * ph * bpp
            o1 = (ctypes.c_uint8 * size)(); o2 = (ctypes.c_uint8 * size)()
            ref.r_tex_swizzle_ref(ctypes.addressof(arr), w, h, ctypes.addressof(o1), pw, ph, fmt)
            ref.r_tex_swizzle_c(ctypes.addressof(arr), w, h, ctypes.addressof(o2), pw, ph, fmt)
            assert bytes(o1) == bytes(o2), f'swizzle C mismatch fmt={fmt} {w}x{h}'
    # collision / memcpy C vs ref
    for _ in range(300):
        tri = [f32(rng.uniform(-50, 50)) for _ in range(6)]
        n = rng.randrange(0, 60)
        pts = [f32(rng.uniform(-60, 60)) for _ in range(n * 2)]
        ta = (ctypes.c_float * 6)(*tri)
        pa = (ctypes.c_float * max(n * 2, 1))(*(pts or [0]))
        o1 = (ctypes.c_uint8 * max(n, 1))(); o2 = (ctypes.c_uint8 * max(n, 1))()
        ref.r_collision_ref(ctypes.addressof(ta), ctypes.addressof(pa), n, ctypes.addressof(o1))
        ref.r_collision_c(ctypes.addressof(ta), ctypes.addressof(pa), n, ctypes.addressof(o2))
        assert list(o1[:n]) == list(o2[:n]), 'collision C mismatch'
        nb = rng.randrange(0, 200)
        s = [rng.randrange(256) for _ in range(max(nb, 1))]
        sa = (ctypes.c_uint8 * max(nb, 1))(*s)
        d1 = (ctypes.c_uint8 * max(nb, 1))(); d2 = (ctypes.c_uint8 * max(nb, 1))()
        ref.r_memcpy_ref(ctypes.addressof(d1), ctypes.addressof(sa), nb)
        ref.r_memcpy_c(ctypes.addressof(d2), ctypes.addressof(sa), nb)
        assert bytes(d1[:nb]) == bytes(d2[:nb]), 'memcpy C mismatch'
    print('host C variants: PASS (bit-exact integer, float within 1e-6, texture all formats)')

# --------------------------------------------------------------------------
# Emulated ARM checks
# --------------------------------------------------------------------------
def check_mix():
    for k in range(300):
        n = rng.choice([0, 1, 2, 3, 4, 5, 7, 8, 15, 16, 37, 63]) if k < 120 \
            else rng.randrange(0, 100)
        gain = rng.choice([-32768, -1, 0, 1, 32767, rng.randrange(-32768, 32768)])
        ins, outs = int16_samples(n), int16_samples(n)
        in_b = alloc_region(); out_b = alloc_region()
        off_in, off_out = rng.choice([0, 2]), rng.choice([0, 2])
        run_arm('t_mix', (in_b + off_in, out_b + off_out, n, gain), [
            (in_b, off_in, max(2 * n, 1), struct.pack(f'<{n}h', *ins) if n else b''),
            (out_b, off_out, max(2 * n, 1), struct.pack(f'<{n}h', *outs) if n else b''),
        ], fpscr=0)
        got = list(struct.unpack(f'<{n}h', bytes(mu.mem_read(out_b + off_out, 2 * n)))) if n else []
        hi = (ctypes.c_int16 * max(n, 1))(*(ins or [0]))
        ho = (ctypes.c_int16 * max(n, 1))(*(outs or [0]))
        ref.r_mix_ref(ctypes.addressof(hi), ctypes.addressof(ho), n, gain)
        assert got == list(ho[:n]), f'mix mismatch n={n}'
    print('arm t_mix: PASS')

def check_interleave():
    for k in range(300):
        n = rng.choice([0, 1, 2, 3, 4, 5, 7, 8, 15, 16, 37]) if k < 120 else rng.randrange(0, 100)
        ls, rs = int16_samples(n), int16_samples(n)
        lb = alloc_region(); rb = alloc_region(); ob = alloc_region()
        phases = (0, 0, 0) if k % 3 == 0 else (2, 2, 2) if k % 3 == 1 else \
            tuple(rng.choice([0, 2]) for _ in range(3))
        run_arm('t_interleave', (lb + phases[0], rb + phases[1], ob + phases[2], n), [
            (lb, phases[0], max(2 * n, 1), struct.pack(f'<{n}h', *ls) if n else b''),
            (rb, phases[1], max(2 * n, 1), struct.pack(f'<{n}h', *rs) if n else b''),
            (ob, phases[2], max(4 * n, 1), b'\x00' * (4 * n)),
        ])
        got = list(struct.unpack(f'<{2 * n}h', bytes(mu.mem_read(ob + phases[2], 4 * n)))) if n else []
        hl = (ctypes.c_int16 * max(n, 1))(*(ls or [0]))
        hr = (ctypes.c_int16 * max(n, 1))(*(rs or [0]))
        ho = (ctypes.c_int16 * max(2 * n, 1))()
        ref.r_interleave_ref(ctypes.addressof(hl), ctypes.addressof(hr), ctypes.addressof(ho), n)
        assert got == list(ho[:2 * n]), f'interleave mismatch n={n}'
    print('arm t_interleave: PASS')

def check_resample():
    table = [int16_samples(4) for _ in range(64)]
    tbl_bytes = struct.pack('<256h', *[v for row in table for v in row])
    tbl = (ctypes.c_int16 * 256)(*[v for row in table for v in row])
    for k in range(200):
        n = rng.choice([0, 1, 2, 8, 16, 17, 32]) if k < 80 else rng.randrange(0, 40)
        pitch = rng.choice([0, 1, 32768, 65535, rng.randrange(0, 65536)])
        acc0 = rng.choice([0, 0x8000, 0xffff, rng.randrange(0, 65536)])
        ins = int16_samples(400)
        in_b = alloc_region(); out_b = alloc_region(); acc_b = alloc_region(); tab_b = alloc_region()
        off_in = rng.choice([0, 2]); off_out = rng.choice([0, 2])
        run_arm('t_resample', (in_b + off_in, out_b + off_out, n, pitch, acc_b, tab_b), [
            (in_b, off_in, max(2 * 400, 1), struct.pack('<400h', *ins)),
            (out_b, off_out, max(2 * n, 1), b'\x00' * (2 * n)),
            (acc_b, 0, 4, struct.pack('<I', acc0)),
            (tab_b, 0, len(tbl_bytes), tbl_bytes),
        ], fpscr=0)
        ret = mu.reg_read(UC_ARM_REG_R0)
        got = list(struct.unpack(f'<{n}h', bytes(mu.mem_read(out_b + off_out, 2 * n)))) if n else []
        got_acc = struct.unpack('<I', bytes(mu.mem_read(acc_b, 4)))[0]
        ho = (ctypes.c_int16 * max(n, 1))()
        ha = ctypes.c_uint32(acc0)
        hsrc = (ctypes.c_int16 * 400)(*ins)
        hp = ref.r_resample_ref(ctypes.addressof(hsrc),
                                ctypes.addressof(ho), n, pitch, ctypes.byref(ha),
                                ctypes.addressof(tbl))
        if got != list(ho[:n]):
            raise AssertionError(f'resample mismatch n={n} pitch={pitch} acc0={acc0} got={got[:8]} exp={list(ho[:n][:8])}')
        assert got_acc == ha.value, f'resample accum mismatch {got_acc} {ha.value}'
        assert ret - (in_b + off_in) == hp - ctypes.addressof(hsrc), 'resample pointer mismatch'
    print('arm t_resample: PASS')

def check_envmix():
    for k in range(150):
        n = rng.choice([0, 1, 2, 8, 16, 37]) if k < 60 else rng.randrange(0, 40)
        ins = int16_samples(n)
        d0, d1, w0, w1 = (int16_samples(n) for _ in range(4))
        ib = alloc_region(); b0 = alloc_region(); b1 = alloc_region()
        b2 = alloc_region(); b3 = alloc_region(); ab = alloc_region()
        off = (k % 2) * 2
        t0 = rng.randrange(-100 << 16, 100 << 16)
        t1 = rng.randrange(-100 << 16, 100 << 16)
        r0 = rng.randrange(-100000, 100000)
        r1 = rng.randrange(-100000, 100000)
        g0 = rng.randrange(-100 << 16, 100 << 16)
        g1 = rng.randrange(-100 << 16, 100 << 16)
        voldry = rng.randrange(-32768, 32768)
        volwet = rng.randrange(-32768, 32768)
        # 32-bit ARM layout: 56 bytes, offsets from arm11_envmix_args.
        args_bytes = struct.pack('<I4II2i2i2iii'.replace('4I', 'IIII'),
                                 ib + off, b0, b1, b2, b3, n,
                                 t0, t1, r0, r1, g0, g1, voldry, volwet)
        run_arm('t_envmix', (ab,), [
            (ib, off, max(2 * n, 1), struct.pack(f'<{n}h', *ins) if n else b''),
            (b0, 0, max(2 * n, 1), struct.pack(f'<{n}h', *d0) if n else b''),
            (b1, 0, max(2 * n, 1), struct.pack(f'<{n}h', *d1) if n else b''),
            (b2, 0, max(2 * n, 1), struct.pack(f'<{n}h', *w0) if n else b''),
            (b3, 0, max(2 * n, 1), struct.pack(f'<{n}h', *w1) if n else b''),
            (ab, 0, 56, args_bytes),
        ], fpscr=0)
        # Host reference
        hi = (ctypes.c_int16 * max(n, 1))(*(ins or [0]))
        hd0 = (ctypes.c_int16 * max(n, 1))(*(d0 or [0]))
        hd1 = (ctypes.c_int16 * max(n, 1))(*(d1 or [0]))
        hw0 = (ctypes.c_int16 * max(n, 1))(*(w0 or [0]))
        hw1 = (ctypes.c_int16 * max(n, 1))(*(w1 or [0]))
        ha = EnvArgs()
        ha.inp = ctypes.addressof(hi)
        ha.dry[0] = ctypes.addressof(hd0); ha.dry[1] = ctypes.addressof(hd1)
        ha.wet[0] = ctypes.addressof(hw0); ha.wet[1] = ctypes.addressof(hw1)
        ha.count = n
        ha.t[0] = t0; ha.t[1] = t1; ha.rate[0] = r0; ha.rate[1] = r1
        ha.tgt[0] = g0; ha.tgt[1] = g1
        ha.voldry = voldry; ha.volwet = volwet
        ref.r_envmix_ref(ctypes.byref(ha))
        assert list(struct.unpack(f'<{n}h', bytes(mu.mem_read(b0, 2 * n)))) == list(hd0[:n])
        assert list(struct.unpack(f'<{n}h', bytes(mu.mem_read(b1, 2 * n)))) == list(hd1[:n])
        assert list(struct.unpack(f'<{n}h', bytes(mu.mem_read(b2, 2 * n)))) == list(hw0[:n])
        assert list(struct.unpack(f'<{n}h', bytes(mu.mem_read(b3, 2 * n)))) == list(hw1[:n])
        got = bytes(mu.mem_read(ab, 56))
        gt0, gt1, gr0, gr1 = struct.unpack_from('<4i', got, 24)
        assert (gt0, gt1, gr0, gr1) == (ha.t[0], ha.t[1], ha.rate[0], ha.rate[1])
    print('arm t_envmix: PASS')

def approx_equal(got, exp, tol=1e-4):
    return all(abs(g - e) <= tol * (1.0 + abs(e)) for g, e in zip(got, exp))

# Use several initial FPSCR values, including vector-mode LEN/STRIDE bits, to
# prove every VFP kernel forces the mode it needs and restores the caller state.
FPSCR_TESTS = [0x00000000, 0x00050000, 0x00030000, 0x00170000]

def check_matrix():
    for k in range(150):
        a = [f32(rng.uniform(-10, 10)) for _ in range(16)]
        b = [f32(rng.uniform(-10, 10)) for _ in range(16)]
        fps = FPSCR_TESTS[k % len(FPSCR_TESTS)]
        rb = alloc_region(); ab = alloc_region(); bb = alloc_region()
        ob = alloc_region(); xb = alloc_region(); vb = alloc_region(); tb = alloc_region()
        aa = (ctypes.c_float * 16)(*a); ba = (ctypes.c_float * 16)(*b)
        ro = (ctypes.c_float * 16)()
        ref.r_mtx4_ref(ctypes.addressof(ro), ctypes.addressof(aa), ctypes.addressof(ba))
        run_arm('t_mtx4_scalar', (rb, ab, bb), [
            (ab, 0, 64, fbytes(a)), (bb, 0, 64, fbytes(b)), (rb, 0, 64, b'\x00' * 64)
        ], fpscr=fps)
        got = funpack(mu.mem_read(rb, 64), 16)
        assert approx_equal(got, list(ro)), f'mtx4 scalar mismatch k={k}'

        cnt = rng.choice([0, 1, 2, 3, 4, 5, 16, 31]) if k < 80 else rng.randrange(0, 40)
        xyz = [rng.uniform(-500, 500) for _ in range(cnt * 3)]
        xa = (ctypes.c_float * max(cnt * 3, 1))(*(xyz or [0]))
        vo = (ctypes.c_float * max(cnt * 4, 1))()
        ref.r_vtx_ref(ctypes.addressof(aa), ctypes.addressof(xa), ctypes.addressof(vo), cnt)
        run_arm('t_vtx_scalar', (ab, xb, ob, cnt), [
            (ab, 0, 64, fbytes(a)),
            (xb, 0, max(cnt * 12, 1), fbytes(xyz) if cnt else b''),
            (ob, 0, max(cnt * 16, 1), b'\x00' * (cnt * 16)),
        ], fpscr=FPSCR_TESTS[k % len(FPSCR_TESTS)])
        got = funpack(mu.mem_read(ob, cnt * 16), cnt * 4) if cnt else []
        assert approx_equal(got, list(vo[:cnt * 4])), f'vtx scalar mismatch k={k}'

        v = [f32(rng.uniform(-500, 500)) for _ in range(3)]
        va = (ctypes.c_float * 3)(*v)
        to = (ctypes.c_float * 3)()
        ref.r_mtx4_vec_ref(ctypes.addressof(aa), ctypes.addressof(va), ctypes.addressof(to))
        run_arm('t_mtx4_vec_scalar', (ab, vb, tb), [
            (ab, 0, 64, fbytes(a)), (vb, 0, 12, fbytes(v)), (tb, 0, 12, b'\x00' * 12)
        ], fpscr=FPSCR_TESTS[k % len(FPSCR_TESTS)])
        got = funpack(mu.mem_read(tb, 12), 3)
        assert approx_equal(got, list(to)), f'mtx4 vec scalar mismatch k={k}'
    print('arm scalar VFP math (mtx4, vtx batch, vec transform): PASS')

def check_texture():
    # RGBA8 full aligned exercises the REV assembly path.
    for k in range(40):
        w = rng.choice([8, 16, 24, 32])
        h = rng.choice([8, 16, 24])
        rgba = bytes(rng.randrange(256) for _ in range(w * h * 4))
        rb = alloc_region(); ob = alloc_region()
        ro = (ctypes.c_uint8 * (w * h * 4)).from_buffer_copy(rgba)
        exp = (ctypes.c_uint8 * (w * h * 4))()
        ref.r_tex_swizzle_ref(ctypes.addressof(ro), w, h, ctypes.addressof(exp),
                              w, h, 0)
        run_arm('t_tex_swizzle', (rb, w, h, ob, w, h, 0), [
            (rb, 0, w * h * 4, rgba),
            (ob, 0, w * h * 4, b'\x00' * (w * h * 4)),
        ])
        assert bytes(mu.mem_read(ob, w * h * 4)) == bytes(exp), f'tex RGBA8 asm mismatch {w}x{h}'
    # Fallback paths (padding and other formats) must still match reference.
    for k in range(60):
        w = rng.choice([1, 3, 7, 8, 9, 16])
        h = rng.choice([1, 2, 8, 9, 16])
        fmt = rng.choice([0, 2, 3, 4, 5, 7, 8])
        bpp = 1 if fmt in (7, 8) else (4 if fmt == 0 else 2)
        pw = ((w + 7) // 8) * 8 + rng.choice([0, 8])
        ph = ((h + 7) // 8) * 8 + rng.choice([0, 8])
        rgba = bytes(rng.randrange(256) for _ in range(w * h * 4))
        rb = alloc_region(); ob = alloc_region()
        ro = (ctypes.c_uint8 * len(rgba)).from_buffer_copy(rgba)
        exp = (ctypes.c_uint8 * (pw * ph * bpp))()
        ref.r_tex_swizzle_ref(ctypes.addressof(ro), w, h, ctypes.addressof(exp), pw, ph, fmt)
        run_arm('t_tex_swizzle', (rb, w, h, ob, pw, ph, fmt), [
            (rb, 0, len(rgba), rgba),
            (ob, 0, pw * ph * bpp, b'\x00' * (pw * ph * bpp)),
        ])
        assert bytes(mu.mem_read(ob, pw * ph * bpp)) == bytes(exp), \
            f'tex fallback mismatch fmt={fmt} {w}x{h}'
    print('arm t_tex_swizzle (REV fast path + fallbacks): PASS')

def check_collision():
    for k in range(150):
        n = rng.choice([0, 1, 2, 8, 16, 63]) if k < 60 else rng.randrange(0, 80)
        tri = [f32(rng.uniform(-50, 50)) for _ in range(6)]
        # Mix interior, exterior, and near-edge points.
        pts = []
        for _ in range(n):
            if rng.randrange(4) == 0:
                pts += [tri[2 * rng.randrange(3)] + f32(rng.uniform(-0.01, 0.01)),
                        tri[2 * rng.randrange(3) + 1] + f32(rng.uniform(-0.01, 0.01))]
            else:
                pts += [f32(rng.uniform(-60, 60)), f32(rng.uniform(-60, 60))]
        ta = (ctypes.c_float * 6)(*tri)
        pa = (ctypes.c_float * max(n * 2, 1))(*(pts or [0]))
        exp = (ctypes.c_uint8 * max(n, 1))()
        ref.r_collision_ref(ctypes.addressof(ta), ctypes.addressof(pa), n, ctypes.addressof(exp))
        tb = alloc_region(); pb = alloc_region(); ob = alloc_region()
        run_arm('t_collision', (tb, pb, n, ob), [
            (tb, 0, 24, fbytes(tri)),
            (pb, 0, max(n * 8, 1), fbytes(pts) if n else b''),
            (ob, 0, max(n, 1), b'\x00' * n),
        ], fpscr=FPSCR_TESTS[k % len(FPSCR_TESTS)])
        got = list(mu.mem_read(ob, n)) if n else []
        if got != list(exp[:n]):
            # Report the first differing point for debugging.
            for i, (g, e) in enumerate(zip(got, exp[:n])):
                if g != e:
                    raise AssertionError(f'collision mismatch k={k} i={i} pt={pts[2*i:2*i+2]} tri={tri}')
    print('arm t_collision (scalar VFP, FPSCR preserved): PASS')

def check_memory():
    for k in range(200):
        n = rng.choice([0, 1, 2, 3, 4, 7, 8, 15, 31, 32, 33, 63, 64]) if k < 100 else rng.randrange(0, 300)
        src = bytes(rng.randrange(256) for _ in range(n))
        sb = alloc_region(); db = alloc_region()
        off_s, off_d = rng.choice([0, 1, 2, 3]), rng.choice([0, 1, 2, 3])
        run_arm('t_memcpy', (db + off_d, sb + off_s, n), [
            (sb, off_s, max(n, 1), src),
            (db, off_d, max(n, 1), b'\x00' * n),
        ], fpscr=0)
        assert bytes(mu.mem_read(db + off_d, n)) == src, f'memcpy mismatch n={n}'
    print('arm t_memcpy: PASS')

check_host_all()
check_mix()
check_interleave()
check_resample()
check_envmix()
check_matrix()
check_texture()
check_collision()
check_memory()
print('PASS: all emulated ARM kernels match host reference; '
      'guards, SP, callee-saved registers, VFP registers and FPSCR intact')
print('NOTE: VFPv2 short-vector kernels (t_mtx4_vector, t_vtx_vector) compiled and '
      'encode FPSCR save/restore but Unicorn does not emulate VFP short vectors; '
      'the 3DS benchmark checks them on console.')
