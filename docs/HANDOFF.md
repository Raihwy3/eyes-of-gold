# Eyes of Gold (Nintendo 3DS) — Engineering Handoff

## 1. Repository & Environment

- **Project:** `Eyes of Gold` (`https://github.com/Raihwy3/eyes-of-gold`) — native Nintendo 3DS port of *GoldenEye 007* (upstream `goldeneye-pc` pinned at `fda76b69837e6c5aae436e0d3e798989e49b06d2`).
- **Local repo:** `/home/r/eyes-of-gold` (all changes below are currently uncommitted in the working tree).
- **US ROM:** `/home/r/eyes-of-gold/local/roms/GoldenEye.n64`
- **Python venv:** `/home/r/eyes-of-gold/.venv/bin/python3` (`pyelftools` installed)
- **Toolchain:** devkitARM at `/opt/devkitpro/devkitARM/bin/`, `picasso` at `/opt/devkitpro/tools/bin/picasso`, libctru/citro3d at `/opt/devkitpro/libctru/`.
- **Reference 3DS repos on this machine:**
  - `/home/r/Conker3DSRecomp/` (`rt64-3ds` — useful reference for Phase 3.2 Direct GBI → PICA200)
  - `/home/r/P4BrassCTR/`
- **Latest packaged 3DS build:** `/home/r/eyes-of-gold/local/releases/eyes-of-gold-launcher.zip`
- **Performance roadmap:** `/home/r/eyes-of-gold/docs/performance-roadmap.txt`

---

## 2. Completed Work

### A. 3D Stereo Wall-Opening Fix (Hardware-Verified)
- Fixed walls opening to reveal the skybox at corners/junctions in 3D stereo mode by widening stereo horizontal frustum/AABB culling slack (`native_stereo_x_bound` / `native_pica_stereo_cull`) and grazing backface reach across `native_cull.h`, `native_cpu_room_bounds.h`, `native_gpu_bounds.h`, `dynamic_stereo.py`, `cpu_clip.py`, `deferred_cpu_rooms.py`, `model_face_cull.py`, `prepared_batches.py`, `scenery_batches.py`, and `tests/dynamic_stereo.cpp`.

### B. Milestone 1 — Phase 0 + Phase 1.1 + Phase 1.3 (Hardware-Verified)
- **Single-pass 3D stereo replay:** Uses `C3Di_SplitFrame` + vertex-shader `eye` sign uniform (`c5`) to record one command stream and replay for the right eye, eliminating per-draw `C3D_FrameDrawOn` stalls.
- **No full-linear-heap cache flush:** Passes `GX_CMDLIST_FLUSH` to `C3D_FrameEnd` / `C3D_FrameSplit` (all CPU-written linear buffers are explicitly flushed).
- **Compact 8/16-bit Morton textures + mipmaps (`native-engine/include/pica_texture_format.h`):** Lossless `GPU_L8`, `GPU_LA8`, `GPU_RGBA4`, `GPU_RGBA5551`, `GPU_RGB565` selection, fast Morton swizzle, custom Morton-tiled mipmaps, and `GPU_LA8` `scalar_ramp` (256 KiB → 128 KiB).
- **GPU state & texture-bind deduplication:** Deduplicates `sampler`, `depth`, `depth_range`, `viewport`, `scissor`, `alpha`, and `C3D_TexBind` in `gfx_pica.cpp`.
- **Compiler flags (`build.py`, `build_graphics.py`):** `-fno-math-errno` (emits single-instruction hardware `vsqrt.f32`) + `-O3` on hot renderer/audio/math units.
- **Phase 1.1 — LRU VRAM Texture Pool (`native-engine/include/pica_vram_cache.h`):** Promotes hot stage textures + `scalar_ramp` from FCRAM to VRAM via `C3D_SyncTextureCopy` with a 256 KiB VRAM safety reserve, lossless FCRAM backing copies, idle sweep, and clean eviction before 2× AA / post-process target reallocation.
- **Phase 1.3 — Post-Process TEV Fusion (`native-engine/include/pica_sharpness.h`):** Fuses Sharpness/Smoothing Pass 0+1 into one write-only pass + 4-strip border copy; fuses Copy + Vignette + Ghost into one write-only pass; fuses Vignette + Ghost into one RMW blend pass when grain is off.

### C. Milestone 2 — Phase 1.2 (Hardware-Verified)
- **Deferred-Submit Double-Buffered VBOs & Command Buffer (`native-engine/include/pica_deferred_frame.h`):** Ping-pongs `vertices_buf[2]`, `world_vertices_buf[2]`, `world_indices_buf[2]`, and `deferred_cmdbuf[2]` so CPU builds Frame N+1 in parallel while PICA200 renders Frame N.
- **2-frame in-flight guards:** Updated `pica_mesh_cache.h` and `pica_retained_mesh.h` (`begin_frame(2)`) so buffers referenced by an in-flight GPU frame are never mutated or recycled early.

### D. Milestone 3 — Phase 2.2 + Phase 2.3 (Hardware-Verified)
- **Phase 2.2 — ARM11 VFPv2 Short-Vector Hot Math (`native-engine/include/native_arm11_vfp.h`):**
  - Hand-tuned VFPv2 short-vector `native_mtx4_copy`, `native_mtx4_mul`, `native_mtx4_mul_homog`, and `native_vtx_transform_f32_batch`.
  - Wired into `matrixmath.c` (`-O3`), `gfx_pc.cpp`, and `deferred_cpu_rooms.py`; replaced `/ 127.0f` lighting divides with `* (1.0f / 127.0f)`.
- **Phase 2.2 — Portal-Box Frustum Plane Cache (`native-engine/include/native_frustum_cache.h`):** 16-entry per-camera portal-box frustum plane cache for `camIsPosInScreenBox` in `bondview.c`.
- **Phase 2.3 suspended after hardware freeze.** The 0.9.8 maintenance build hides option 66 and forces the standard top framebuffer for both startup and live settings. A legacy fast_color=1 is accepted and saved as 0 on the next settings change. RGB565 textures and bottom-screen output remain in use. The precise hang is unconfirmed. Keep the isolated renderer tests separate from hardware acceptance.

### E. Milestone 4 — Phase 2.1 (Built, Audited, Host-Tested — Awaiting Hardware Confirmation)
- **Compact 32-Byte `WorldVertex` + 40-Byte `Vertex` with Q3.12 `uv2`:**
  - `Vertex` (40 B): `float pos[4]`, `uint8_t color[4]`, `float uv[2][2]`, `int16_t uv2[2]` (`uv2_scale = 1/4096` in `native_clip.v.pica` and `native_world.v.pica`).
  - `WorldVertex` (32 B, exact ARM11 L1 cache line): `int16_t pos[4]` (`GPU_SHORT`, exact N64 `ob[0..2]` + palette row), `uint8_t color[4]`, `float uv[2][2]`, `int16_t uv2[2]`.
  - Dedicated double-buffered `world_vertices_buf[2]`, `clip_attr_info`, `world_attr_info`, `world_buffer` in `gfx_pica.cpp`; `PicaRetainedMesh` pool switched to `WorldVertex` (720 KiB → 524 KiB).
- **PICA200 Vertex-Shader Directional + Ambient Lighting (`native-engine/src/native_world_lit.v.pica`):**
  - GoldenEye uses `NUMLIGHTS_1` (`current_num_lights == 2`: 1 directional + 1 ambient) across gameplay.
  - Shader keeps `c0..c5` (`tilt[4]`, `stereo`, `eye`) identical to `native_clip.v.pica` and `native_world.v.pica` for deferred submit & stereo replay, `world[80]` (`c6..c85`, 16 entries × 5 regs: 4 matrix rows + model-space `light_dir / 127`), `light_col` (`c86`), `ambient_col` (`c87`).
  - Wired in `native-engine/tools/gpu_world.py`: skips CPU lighting math for eligible single-light GPU world batches, packing biased `int8_t` normals (`n + 128`) into `v.color[0..2]`, with exact lazy CPU lighting fallback (`native_gpu_resolve_light`) for near-plane boundary triangles and non-`G_CCMUX_SHADE` combiners.
- **Live `GPU rooms` Option (`gpu_rooms_v2`, row 67, GRAPHICS menu, default `On`):**
  - Added across `native_settings.h/.c`, `native_menu_options.h` (`NATIVE_MENU_OPTIONS_COUNT 68`), `native_options_bridge.h`, `native_graphics.h`, `native_game.c`, and `gpu_world.py`.
  - Allows toggling background room transforms onto the PICA200 vertex shader live from the menu (`reference-background.flag` still forces CPU rooms if present).

---

## 3. Remaining Roadmap (Phase 3)

1. **Phase 3.1 — True Hardware DSP-ADPCM Audio:**
   - Convert ROM audio banks to 3DS DSP-ADPCM and drive the 24 hardware `ndsp` voices directly, dropping software `mixer.c` CPU usage near zero and freeing Core 1 on Old 3DS.
2. **Phase 3.2 — Direct GBI → PICA200 Renderer + Pre-Compiled Static Room Meshes:**
   - Replace desktop Fast3D (`gfx_pc.cpp` + wide `buf_vbo` + `pica_plan_inputs`) with a single-pass 3DS GBI decoder modeled on `rt64-3ds` (`/home/r/Conker3DSRecomp/`), plus pre-compiled static room VBOs built at stage load.

---

## 4. Build, Test & Audit Commands

- **Fast host test suites:**
  ```bash
  /home/r/eyes-of-gold/.venv/bin/python3 /home/r/eyes-of-gold/native-engine/tools/check_pica_backend.py
  /home/r/eyes-of-gold/.venv/bin/python3 /home/r/eyes-of-gold/native-engine/tools/check_weapon_stereo.py
  /home/r/eyes-of-gold/.venv/bin/python3 /home/r/eyes-of-gold/native-engine/tools/check_display_host.py
  /home/r/eyes-of-gold/.venv/bin/python3 /home/r/eyes-of-gold/native-engine/tools/check_graphics_host.py
  ```
- **Full 3DS build, strict ROM-data audit, and release packaging:**
  ```bash
  /home/r/eyes-of-gold/.venv/bin/python3 -u /home/r/eyes-of-gold/native-engine/tools/build_game.py
  ```
  Produces `/home/r/eyes-of-gold/local/releases/eyes-of-gold-launcher.zip` (latest build: `217/217` ARM units, `1484` ROM-backed / `169` reviewed / `0` unresolved, `23448` validated 3DSX relocations).

---

## 5. Critical Constraints & Pitfalls for the Next Agent

- **Never edit `upstream/goldeneye-pc/` directly.** All changes to upstream C/C++ files are applied via Python overlays in `native-engine/tools/`.
- **Strict ROM-Data Audit:** `build_game.py` enforces `audit_original_data.require_clean_release()`.
  - Never alter `sha256` content hashes of original game data.
  - When adding a new menu option row (`options.c`), append the row ID at the END of `rows[]` in `native_menu_option_at()`, regenerate `rom-string-layout.json` via `original_string_plan.generate(units=['options.c'])`, run `native-engine/tools/review_runtime_code.py`, and update only stale `source_sha256` pins on byte-identical rows in `native-engine/rom-data-code-review.json`.
- **PICA200 `picasso` assembler rule:** In binary instructions (`add`, `mul`, `dp3`, `max`, `min`), constant/uniform registers (`cN`, `constants`, uniform arrays) MUST be in `src1`, never `src2`.
- **Uniform alignment across all `.v.pica` shaders:** `tilt=c0..c3`, `stereo=c4`, `eye=c5` must remain identical across `native_clip.v.pica`, `native_world.v.pica`, and `native_world_lit.v.pica` for deferred submit and single-pass stereo replay.
- **Citro3D `AttrInfo` restore:** Whenever resetting to `top_buffer` (`finish_stereo_replay`, `submit_eye_prelude`, `begin_gpu_and_submit_deferred`, `native_pica_gpu_world(nullptr)`), always pair `C3D_SetAttrInfo(&clip_attr_info)` with `C3D_SetBufInfo(&top_buffer)`.
- **Overlay anchor sensitivity:** `deferred_background.py` and other overlays run after `gpu_world.py` in `build.py` and assert exact string matches (`text.count(a) == 1`). Always run `check_graphics_host.py` after editing any Fast3D overlay.

## 6. Phase 3 continuation

The original remaining-roadmap list above now has partial implementations.
See the checkpoint in docs/performance-roadmap.txt. Direct ADPCM runs automatically.
GPU rooms defaults to On for both existing and new configurations. Old
gpu_rooms values are ignored. The next settings save writes gpu_rooms_v2
so a new Off choice persists. Keep the two volume controls and ignore
legacy audio_mixer and cpu-audio.flag. The launcher creates the private DSP bank
on the SD card. Never add native-audio.dsp or reference.pcm to release ZIPs.

Run native-engine/tools/check_dsp_audio.py to test the console converter
and producer/backend routing, including instrument and loop handling.
The separate build_dsp_probe.py app remains optional for isolated listening.
The software worker is still required. Use docs/direct-sfx.txt and
native-engine/tools/compare_audio.py to collect comparable console timings.

For renderer work, vertex_mask is cached in NativeRoomPackets bindings and
NativeSceneryBatches side storage. Serialized room entries keep their old
layout. A changed LOD mesh computes its own subset. Keep the overlay order
and validate with check_graphics_host.py and the room packet host test.

NativeRoomPackets builds a 2,048-bucket index once per mounted catalog.
The table occupies 19 KiB and supports up to 7,680 programs. Larger sets
use sorted lookup. Both paths compare original command words in place.
The current 6,731-program host fixture visits 17,717 candidates for a full
pass of successful lookups. Console frame timings are still outstanding.

Room load and geometry dispatch checkpoint
The primary display list is scanned from native_room_packets_loaded after
the dynamic LUT updates. PicaRoomProgram publishes only atomic catalog IDs,
never pointers into unloadable room memory. EOG_DISABLE_ROOM_PACKETS also
disables the direct VTX dispatch loop. The precompiled counter counts
verified first bindings, separate from repeated direct hits.
The retained path uses reverse scatter for first-use slot remaps only.
Changing remap order requires a different scatter or a temporary array.
Room packet and triangle stream host fixtures cover these invariants.
The launcher passed the incremental ARM link and release audit. Full
graphics integration, console timing, stereo and fallback checks remain.
Static room vertex buffers and audio checkpoint

GPU rooms is enabled by default. The loader builds a bounded
WorldVertex cache with a nonblocking lock. Render code gathers matching
positions into a private batch, then updates live attributes and copies
the final compact vertices into the current frame stream. No GPU draw
retains a pointer to the loader cache. EOG_DISABLE_ROOM_VBO disables this
path. The Room VBO log reports direct batch and corner counts when RSP
profiling is enabled. Run the current PICA backend host binary with
--room-vbo for the focused comparison against the float producer format.
The streaming GBI decoder in tools/gbi_stream.py uses a bounded return
stack and the existing state handlers. Both room passes can use the
loader cache. One to three live color inputs, lighting, fog, wrapped UVs
and integer LOD positions use the compact producer. CPU-transformed
geometry, clipped triangles and rectangles can use it with GPU rooms off.
The Room VBO counters now include compact clip and model submissions.
Watch, reticle, noise, diagnostic and unsupported compact layouts retain
the prior producer. EOG_DISABLE_ROOM_VBO restores the prior producer
and prepared CPU cache for comparisons. The display-list decoder stays
active. tests/gbi_stream_host.cpp covers calls, branches and invalid links.

On console, compare GPU rooms on and off after reloading the
level. Check glass and water ordering, wall edges in stereo, near-plane
clipping, lit models, the watch, HUD and room transitions. Compare frame
times in the same scene. Device behavior and performance are unverified.

ADPCM now requests OpenDSP first for per-voice auxiliary sends. The
NDSP firmware fallback requires existing DSP firmware. Read docs/direct-sfx.txt for the
fallback behavior and Old 3DS core policy. Check sound, room transitions,
stereo and scheduling on hardware. Focused host checks and release audit
do not establish a performance improvement.

### Stereo room boundaries

The wall opening reported near Dam's first tunnel can occur when a room
scissor follows only the center camera. The portal cache now includes
horizontal displacement for both eyes before parent intersections, plus
one logical pixel around the projected rectangle for rounding. The render
worker publishes the last slider and convergence together. A fast change
in depth can therefore reach room visibility a frame late. Wider bounds
may increase overdraw. The viewport and HUD scissor remain unchanged.

Check Dam's first tunnel from the same position while strafing and turning
at the entrance, halfway through and at the exit. Compare zero, half and
full slider, watching the right eye separately. Verify that no background
appears through the walls and that the next room stays visible. The
calculation is covered by tests/portal_stereo.cpp. Hardware results pending.

## 0.9.8 optional PICA-SR

Graphics > PICA-SR (80%) defaults off, including for older configs. With it
enabled, the top scene, HUD and menus use 320x192 RGBA8 per eye. The existing
post pass outputs 400x240 with ponuno's one-pass horizontal Lite filter.
The outer pixel uses a nearest sample to avoid reading texture padding.
The bottom display stays native. AA and sharpness settings survive toggles.
Allocation failure disables upscaling and restores native targets. Keep
16-bit colour disabled following the reported hardware freeze.
See CREDITS.md for the reference. On hardware compare Dam in mono and
stereo, inspect the tunnel, HUD and screen edges, then toggle off with AA
previously enabled. No hardware speedup has been measured.
