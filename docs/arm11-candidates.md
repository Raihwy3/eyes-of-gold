# ARM11 (ARMv6K / VFPv2) Optimization Candidates

This document lists the remaining CPU-bound hot loops in **Eyes of Gold** that are good candidates for hand-tuned ARM11 (`ARMv6K` integer SIMD/DSP + `VFPv2` vector mode) assembly, following the pattern established by `native_arm11_vfp.h` and `native_arm11_envmix.h`.

---

## Already Implemented in ARM11

The reusable framework lives in **`native-engine/include/arm11/`** and has no
Eyes of Gold header dependencies. It is usable by other 3DS ports:

- **`arm11_common.h`**: assembly gates, `ARM11_RESTRICT`, integer clamps.
- **`arm11_audio.h`**:
  - `arm11_mix_{ref,c,asm}` — gain scale + saturating accumulate (`smulbb`/`smlabb`/`ssat #16`, 2× unroll).
  - `arm11_interleave_{ref,c,asm}` — L/R interleave (`pkhbt`/`pkhtb` word path + halfword fallback).
  - `arm11_resample_{ref,c,asm}` — 4-tap Q15 polyphase FIR, bit-exact per-tap `+0x4000` / `>>15`.
  - `arm11_envmix_{ref,c,asm}` — two-envelope dry/wet mixer with `smulbb`/`ssat`.
- **`arm11_math.h`**:
  - `arm11_mtx4_mul_{ref,c,vfp_scalar,vfp_vector}` — 4×4 matrix multiply.
  - `arm11_mtx4_transform_vec_{ref,c,vfp_scalar}` — single vector transform.
  - `arm11_vtx_transform_{ref,c,vfp_scalar,vfp_vector}` — batched vertex transform.
  - Every VFP kernel saves/restores full FPSCR and forces either scalar mode
    (LEN=1) or vector mode (LEN=3/4) as needed. VFP vector mode is used only
    when confirmed by the hardware correctness check.
- **`arm11_texture.h`**:
  - `arm11_tex_choose_format_{ref,c}` — lossless PICA format scan.
  - `arm11_tex_swizzle_{ref,c,asm}` — 8×8 Morton swizzle for L8/A8/LA8/RGBA4/
    RGBA5551/RGB565/RGBA8; `rev` fast path for full aligned RGBA8; optimized C
    word paths for full RGBA8 and RGB565.
- **`arm11_collision.h`**:
  - `arm11_point_in_tri2d_batch_{ref,c,vfp_scalar}` and `arm11_point_in_tri2d_vfp_scalar` — 2D point-in-triangle test (wired into `stan.c`'s `isPointInsideTriStandTileUnscaled_Maybe`, eliminating 3× `sqrtf` + 3× `fdiv` per tile).
- **`arm11_fast3d.h`**:
  - `arm11_clip_u8_asm` — exact `floor(v + 0.5f)` saturated to `[0, 255]` via VFPv2 + `usat #8` (wired into `native_clip_colour.h`).
  - `arm11_unorm_to_u8_asm` & `arm11_s16_round_sat_asm` — branchless VFPv2 + `usat #8` / `ssat #16` vertex color, UV2, and position packing (wired into `gfx_pica.cpp`).
  - `arm11_light_vertex_vfp_scalar` — scalar VFPv2 directional + ambient vertex lighting with `usat #8` clamping (wired into `gfx_pc.cpp` CPU-lit fallback).
  - `arm11_lerp4_vfp_vector` — 4-float VFPv2 vector `lerp`.
- **`arm11_memory.h`**:
  - `arm11_mem_copy_{ref,c,asm}` — aligned 8-word `ldmia`/`stmia` copy path.

Compatibility wrappers & game wiring:

- **`native_arm11_mixer.h`** → `arm11_mix_asm`, `arm11_interleave_asm`, `arm11_resample_asm` (all wired in `mixer.c`).
- **`native_arm11_envmix.h`** → `arm11_envmix_asm` (wired in `mixer.c`).
- **`native_arm11_vfp.h`** → `arm11_mtx4_mul_vfp_vector`, `arm11_vtx_transform_vfp_vector`, `arm11_mtx4_rotate_vec_vfp_scalar`, `arm11_mtx4_transform_vec_vfp_scalar`, `arm11_mtx4_scale12_vfp_vector` (all wired in `matrixmath.c` and `gfx_pc.cpp`).
- **`pica_texture_format.h`** → `arm11_tex_choose_format_c` and `arm11_tex_swizzle_asm` (`rev` fast path wired for all PICA texture uploads).

### Verification status

- **`native-engine/tools/check_arm11_framework.py`** (host + Unicorn emulator):
  - Host: every optimized C variant matches the C reference bit-for-bit
    (integer) or within 1e-6 relative (float); texture swizzle checked for all
    formats, padded and full shapes.
  - Emulated ARMv6K: all integer DSP and scheduled scalar VFPv2 kernels match
    the C reference. Guard bytes, SP, r4–r11, VFP callee-saved s16–s31 and full
    FPSCR are checked around every call. Scalar VFP kernels are tested with
    several nonzero FPSCR LEN/STRIDE values to prove they force their own mode
    and restore the caller state.
  - Known emulator limit: Unicorn does not implement VFPv2 short-vector mode.
    The vector kernels are compile-checked and disassembly-checked for FPSCR
    save/restore, but their numerical result and timing must be confirmed on
    physical 3DS hardware by the benchmark app.
- **`native-engine/tools/check_arm11_mixer.py`**: existing mixer equivalence
  check still passes after the wrapper refactor.
- Existing tests pass: `arm11_vfp_math.cpp`, `check_dsp_audio.py`,
  `check_audio_pcm.py`. The game overlay compiles for `mixer.c`,
  `matrixmath.c` and `gfx_pc.cpp` with the refactored headers.

Run the checks:

```sh
/tmp/eog-venv/bin/python native-engine/tools/check_arm11_framework.py
/tmp/eog-venv/bin/python native-engine/tools/check_arm11_mixer.py
gcc -O2 -I native-engine/include native-engine/tests/arm11_vfp_math.cpp -o /tmp/vfp && /tmp/vfp
python3 native-engine/tools/check_dsp_audio.py
```

### Standalone 3DS benchmark application

Build:

```sh
python3 native-engine/tools/build_arm11_bench.py
```

Output: `native-engine/build/arm11-bench/eog-arm11-bench.3dsx`

Copy it to `sdmc:/3ds/` and run it in Homebrew Launcher. Features:

- Detects Old/New 3DS from CFGU + APT, requests New 3DS speedup (804 MHz + L2)
  and reports the configured clock mode and tick clock.
- Menu to run the full suite or one kernel at a time.
- D-pad select, A run, START exit, hold B to cancel between kernel tests.
- For each kernel, verifies every implementation against the C reference on
  that console first; failing implementations are not timed.
- Warm benchmark: minimum and median of 7 trials after adaptive warmup.
- Cold benchmark: minimum and median of 9 single calls after
  `svcFlushProcessDataCache` on the kernel buffers plus a buffered eviction walk
  (up to 4 MiB), minus calibrated empty-call/timer overhead.
- Reports ticks and microseconds (tick clock 268.111456 MHz), and speedup ratio
  versus the C reference median.
- Export path: **`sdmc:/3ds/arm11-bench/results.txt`**. The app checks this
  path at startup and shows the exact error if it cannot create it. It writes
  through stdio first, then through a direct SDMC file handle, then tries
  `sdmc:/3ds/arm11-bench-results.txt` and `sdmc:/arm11-bench-results.txt`.
  The completion line shows the path actually written or the failure reason.

Kernel workloads: audio 160-sample frames (mix, interleave, resample, envmix),
single 4×4 matrix and vector transforms, 256-vertex batch, 128×128 RGBA8 and
RGB565 texture swizzles, 128×128 format scan, 256-point triangle test, and
4096-byte copy.

### Physical hardware verification still required

Build and emulator checks are not hardware performance measurements. Still
required on physical Old and New 3DS:

1. Run the benchmark app and confirm every implementation reports correctness
   PASS (including the two VFP short-vector kernels that Unicorn cannot run).
2. Collect warm and cold ratios on both console models.
3. Keep only implementations that beat the C reference (or optimized C) on the
   target console; remove or gate off regressing assembly. Current game overlay
   retains the existing wired mixer/envmix/VFP-vector paths pending those
   results; the new resample, texture, collision, memory and scalar-VFP kernels
   are benchmark candidates until hardware measurements select them.
4. Verify no FPSCR/ABI/alignment failures appear on console (the app's
   correctness pass covers results, but FPSCR state is checked in the emulator
   harness).

---

## Tier 1 — Highest Impact (Per-Frame Hot Loops)

### 1. Audio RSP Mixer (`upstream/goldeneye-pc/port/src/mixer.c`)
All of these run every audio frame on active voices and are pure `int16_t`/`int32_t` fixed-point math — an ideal fit for ARMv6K DSP/SIMD instructions:

- **`aResampleImpl`** *(biggest remaining audio win)*
  - 4-tap polyphase FIR filter (`resamp_table`) executed per output sample for every pitched voice.
  - **ARM11 win:** Load 2 adjacent `int16_t` samples + 2 filter taps into 32-bit registers. Note: each tap applies its own `+0x4000` and `>>15` before the sum, so a single `smlad` is not bit-exact; use `smulbb`/`smlabb` per tap or change the rounding only if a sound difference is acceptable. The sample pointer moves by a variable step (`pitchAccumulator >> 16`), so do not assume consecutive samples. Profile this one before spending time on it.
- **`aMixImpl`** *(done in `native_arm11_mixer.h`; hardware benchmark pending)*
  - Scales an input `int16_t` buffer by `gain` and saturating-adds it into an output `int16_t` buffer.
  - **ARM11 win:** Unroll 2 samples/iteration with `smulbb`/`smlabb` + `ssat #16`.
- **`aInterleaveImpl`** *(done in `native_arm11_mixer.h`; hardware benchmark pending)*
  - Interleaves separate L and R `int16_t` mono buffers into stereo `L, R, L, R`.
  - **ARM11 win:** Load 2 L + 2 R samples (`ldr`), pack with `pkhbt` + `pkhtb`, and store 2 stereo frames (`ldr`/`str` word path when 4-byte aligned).
- **`aPoleFilterImpl`** *(skip: currently a no-op passthrough stub in this repo, D199)*
  - 1-pole IIR filter used for reverb/filtering. There is no loop to optimize until the filter is implemented.
  - **ARM11 win:** `smulbb`/`smlabb` + `ssat #16` in a tight register-resident loop.
- **`aADPCMdecImpl`** *(software fallback when `native_audio_pcm_frame` misses)*
  - 8-sample ADPCM prediction frames with 2-tap history and codebook dot products.
  - **ARM11 win:** `smlabb`/`smlad` + `ssat #16` + nibble unpacking (`ubfx`/`sbfx` or shift+`asr`).
  - **Status:** investigated but not implemented in this increment. The decode
    path now mostly hits the PCM cache (`native_audio_pcm_frame`); the fallback
    has triangular prediction dependencies per sample, so a bit-exact assembly
    version needs its own frame-level test harness and hardware benchmark. Add
    it after measuring fallback frequency on console.

### 2. Direct SFX & Final Audio Mixing (`native-engine/src/direct_sfx.inc`, `native-engine/src/audio_3ds.c`)
- Software SFX voice mixing, linear resampling, and stereo accumulation into the DSP output buffer.
- **ARM11 win:** Same `smulbb`/`smlabb` + `qadd16`/`ssat #16` pattern as `native_arm11_envmix.h`, plus `pld` prefetching on long sample buffers.
- **Status:** investigated. The current direct SFX path submits prepared ADPCM
  blocks to the NDSP hardware mixer (pitch/gain/loop via `ndspWaveBuf` and
  `ndspChnSetMix`), so there is no remaining per-sample CPU mixing loop in
  `direct_sfx.inc` to assemble. The reusable resample/mix/interleave kernels in
  `arm11_audio.h` cover the CPU audio work that does remain.

### 3. Fast3D Vertex Lighting, Clipping & Packing (`upstream/goldeneye-pc/port/fast3d/gfx_pc.c`, `native-engine/src/gfx_pica.cpp`)
- **Batch vertex normal lighting** (directional light dot products + ambient/diffuse color accumulation for CPU-lit actors/props):
  - **ARM11 win:** VFPv2 vector mode (`len=3`) for transforming/dotting normals across a vertex batch, followed by `vcvt.s32.f32` + `usat #8` for 8-bit RGBA clamping without branches.
- **CPU polygon clipping** (near-plane / frustum clipping of `Vertex` attributes — `pos[4]`, `uv[2]`, `color[4]`):
  - **ARM11 win:** VFPv2 vector mode (`len=4`) for `lerp(a, b, t)` on `pos` and `uv` pairs when clipping large room/object triangles.
- **Vertex attribute packing / float-to-u8 color & fog clamping**:
  - **ARM11 win:** Replace branchy clamp helpers with `usat #8` / `ssat #16` and `pkhbt`/`orr` to pack 4 color bytes into a single 32-bit word store.

---

## Tier 2 — Medium Impact (Spikes, Loads & Camera Movement)

### 4. Texture Classification & Morton Swizzling (`native-engine/include/pica_texture_format.h`)
Runs on every newly uploaded N64 texture (causes frame hitches when entering new rooms or spawning models):

- **`pica_swizzle_texture`**
  - Converts linear `RGBA8` textures into 3DS PICA 8×8 Morton-tiled `RGBA8`, `RGB565`, `RGBA4`, `RGBA5551`, or `LA8`.
  - **ARM11 win:**
    - For `RGBA8`: ARMv6 `rev` swaps `R,G,B,A` → `A,B,G,R` in 1 cycle per pixel.
    - For `RGB565` / `RGBA4` / `RGBA5551`: register-only bit-packing + unrolled 2×2 / 4×2 Morton micro-tiles with `strd`/`stmia` to minimize bus stalls.
- **`pica_choose_texture_format`**
  - Scans all texels to check for alpha/grayscale/precision.
  - **ARM11 win:** Process 2 pixels per loop with `ldrd` + bitmask checks and early exit once a format is forced to `RGBA8`.

### 5. Remaining Matrix & Vector Math (`upstream/goldeneye-pc/src/game/matrixmath.c`)
- Functions not yet wired to `native_arm11_vfp.h`:
  - `matrix_4x4_transform_vector` / `mtx4TransformVecInPlace`
  - `matrix_4x4_rotate_vector` / `mtx4RotateVecInPlace`
  - `matrix_4x4_7F058274`
  - `matrix_scalar_multiply` / `matrix_column_*_scalar_multiply`
- **Note:** On ARM11, toggling `FPSCR` into VFPv2 vector mode (`vmrs`/`vmsr`) has a ~10–20 cycle pipeline stall. Single-vector calls (`mtx4TransformVecInPlace`) are usually faster in scalar VFP (`vmla.f32`) or when batched across a loop rather than toggling `FPSCR` per vector.

### 6. STAN Collision & Frustum Culling (`upstream/goldeneye-pc/src/game/stan.c`, `src/game/model.c`)
- **`stanFindFloorTileBelowY` / `isPointInsideTriStandTileUnscaled_Maybe`**: 2D cross-product point-in-triangle tests iterated over STAN tiles.
- **Batched AABB / bounding-sphere visibility tests** during room and actor culling.
- **ARM11 win:** Tight scalar VFPv2 (`vmls.f32`/`vmla.f32`) with early-out branch ordering and `pld` on tile/prop arrays.

---

## Tier 3 — Low Priority / Not Worth Moving to Assembly

- **Load-time decompression (`rzdecomp.c`, `native_rle.c`)**: Only runs during stage load; GCC `-O2` is already fast and bit-stream bugs are costly to debug.
- **UI / Menus / Watch / Netplay packet framing**: Negligible CPU time compared to rendering and audio.
- **Small single-element math helpers**: `FPSCR` vector-mode setup overhead outweighs any gain unless batched.

---

## ARM11 Implementation Guidelines for This Repo

1. **Gate cleanly:** Use `#if defined(__3DS__) && defined(__ARM_ARCH_6K__) && !defined(__thumb__)` (and `&& defined(__VFP_FP__) && !defined(__SOFTFP__)` for VFPv2) with an exact C fallback for host tests.
2. **Use ARMv6K's best instructions:**
   - **Audio / 16-bit:** `smulbb`, `smlabb`, `smlad`, `smuad`, `qadd16`, `qsub16`, `ssat #16`, `pkhbt`, `pkhtb`.
   - **Textures / 8-bit:** `rev`, `rev16`, `usat #8`, `uxtb16`, `ldr`/`ldrd` + `stmia`.
   - **Float batches:** VFPv2 short-vector mode (`len=3` or `len=4`) only when processing ≥ 2 vectors per `vmsr fpscr` switch; otherwise use scheduled scalar `vmul.f32`/`vmla.f32`.
3. **Always pair with a host equivalence test:** Follow `native-engine/tests/arm11_vfp_math.cpp` and `native-engine/tools/check_dsp_audio.py` so every ARM11 kernel is verified bit-for-bit (or within tight ULP bounds for VFP) against the C reference.
4. **Profile before and after:** Use the existing work profiler (`native_work_profile_*`) to confirm real frame-time savings on hardware before keeping new assembly.
