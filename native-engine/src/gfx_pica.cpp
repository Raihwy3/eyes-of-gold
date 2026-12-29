#include "native_stereo_options.h"
/* First PICA backend for the original Fast3D interpreter. No recreation code.
 * Unsupported material/framebuffer features fail explicitly during bring-up.
 */
#include "gfx_cc.h"
#include "gfx_rendering_api.h"
#include "gfx_window_manager_api.h"
#include "native_clip_shbin.h"
#include "native_world_shbin.h"
#include "native_world_lit_shbin.h"
#include "native_gpu_world.h"
#include "native_display.h"
#include "native_graphics.h"
#include "native_weapon_stereo.h"
#include "native_dynamic_stereo.h"
#include "native_work_profile.h"
#include "pica_depth.h"
#include "pica_fog.h"
#include "pica_inputs.h"
#include "pica_lod_inputs.h"
#include "pica_proven_inputs.h"
#include "pica_batch.h"
#include "pica_alpha_product.h"
#include "pica_tev_cache.h"
#include "pica_texcoord.h"
#include "pica_texture_format.h"
#include "pica_vram_cache.h"
#include "pica_deferred_frame.h"
#include "pica_noise.h"
#include "pica_decal_depth.h"
#include "native_cart.h"
#include "native_settings.h"
extern "C" {
#include "native_input.h"
}
#include "native_bottom.h"
#include "native_watch_mirror.h"
#include "native_theme.h"
#include "pica_combiner.h"
#include <3ds.h>
#include "native_rsp_profile.h"
#ifdef __3DS__
static_assert(native_rsp_profile::tick_frequency==SYSCLOCK_ARM11,"RSP timing clock must match this SDK");
#endif
#include <algorithm>
#include <citro3d.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
extern "C" void sysFatalError(const char *, ...) __attribute__((noreturn));
extern "C" void native_graphics_destroy_interpreter(void);
extern "C" void native_platform_log_batch_begin(void) __attribute__((weak));
extern "C" void native_platform_log_batch_end(void) __attribute__((weak));
extern "C" void sysLogPrintf(int, const char *, ...);
#ifdef __3DS__
extern "C" void C3Di_UpdateContext(void);
extern "C" bool C3Di_SplitFrame(u32 **pBuf, u32 *pSize);
#endif
struct ShaderProgram {
  uint64_t id0;
  uint32_t id1;
  CCFeatures cc;
  bool colors_logged;
};
struct Texture {
  C3D_Tex gpu;
  C3D_Tex vram;
  unsigned width, height, levels, lod_extra_bytes;
  unsigned vram_bytes, last_used_frame;
  bool ready, linear, requested_mips, lod_failed;
  bool in_vram, vram_queued;
  unsigned cms, cmt;
};
#include "arm11/arm11_fast3d.h"
static inline int16_t s16_uv2(float v) {
  return arm11_s16_round_sat_asm(v * 4096.f);
}
static inline int16_t s16_pos(float v) {
  return arm11_s16_round_sat_asm(v);
}
struct Vertex {
  float pos[4];
  uint8_t color[4];
  float uv[2][2];
  int16_t uv2[2];
};
static_assert(sizeof(Vertex) == 40, "Vertex must be 40 bytes");
#include "pica_room_vbo.h"
#include "pica_color_plan.h"
#include "native_unorm.h"
// IDs are valid only during the synchronous producer draw. They identify
// complete packed vertices, not model addresses or approximate attributes.
static const float *source_vertex_base;
static const uint64_t *source_vertex_ids;
static size_t source_vertex_count;
static const float *reference_vertex_base;
static const float *const *reference_vertices;
static size_t reference_vertex_count;
extern "C" void native_pica_vertex_refs(const float *base,const float *const *refs,size_t count) {
 reference_vertex_base=base;reference_vertices=refs;reference_vertex_count=count;
}

extern "C" void native_pica_vertex_ids(const float *base,const uint64_t *ids,size_t count) {
  source_vertex_base=base;source_vertex_ids=ids;source_vertex_count=count;
}
static struct ConvertedVertexSlot {uint64_t id;size_t index;} converted_slots[128];
static unsigned converted_reused,converted_built;
#include "pica_static_attributes.h"
static PicaStaticAttributes<Vertex> static_attributes;
static const float *attribute_source_base;
static const uint64_t *attribute_source_ids;
static size_t attribute_source_count;
extern "C" void native_pica_attribute_ids(const float *base,const uint64_t *ids,size_t count) {
 attribute_source_base=base;attribute_source_ids=ids;attribute_source_count=count;
}
#include "pica_mesh_cache.h"
static PicaMeshCache mesh_cache;
#include "pica_retained_mesh.h"
static PicaRetainedMesh retained_meshes;
static uint64_t retained_token;
static bool retained_stream_enabled(){static const bool enabled=getenv("EOG_DISABLE_RETAINED_STREAMING")==nullptr;return enabled;}
extern "C" void native_pica_retained_hint(uint64_t token){retained_token=token;}
extern "C" int native_pica_retained_supported(void){
  static const bool disabled=getenv("EOG_DISABLE_RETAINED_MESHES")!=nullptr;
  return !disabled && retained_meshes.available();
}
static C3D_RenderTarget *target,*watch_target,*right_target;
static float stereo_slider;
static bool stereo_active,ui_rect_scope,frontend_ui,viewmodel_scope;
static int top_sample_scale=1;
static bool top_wide_mode=false;
static int scene_edge(int v){return top_wide_mode?v*2:v;}
static int scene_x(int y){return y*top_sample_scale;}
static void scene_view(int x,int y,int w,int h){
  int l=scene_x(y),b=scene_edge(400-x-w);
  C3D_SetViewport(l,b,std::max(1,scene_x(y+h)-l),std::max(1,scene_edge(400-x)-b));
}
static void scene_clip(int x,int y,int w,int h){
  C3D_SetScissor(GPU_SCISSOR_NORMAL,scene_x(std::clamp(y,0,240)),scene_edge(std::clamp(400-x-w,0,400)),
                 scene_x(std::clamp(y+h,0,240)),scene_edge(std::clamp(400-x,0,400)));
}
static bool top_fast_color=false;
static inline u32 top_clear_color(){return top_fast_color?0x00000000u:0x000000ffu;}
static unsigned top_output_flags;
static C3D_Mtx stereo_tilt[11]; // flat, UI, first-person and world left/right
static void flush_draw();
static native_stereo::Convergence auto_convergence;
static native_stereo::AimDepth aim_depth;
static void queue_stereo_depth();
static uint32_t *depth_copy;
static bool depth_copied,depth_copy_failed,sky_scope;
static constexpr unsigned DEPTH_COPY_CAPACITY=512*512*4;
static native_stereo::Projection stereo_projection;
static float world_convergence=native_stereo::manual_convergence,reticle_shift;
static bool reticle_scope,reticle_seen;
static float reticle_x,reticle_y;
struct StereoDepthFrame {
 C3D_RenderTarget *target=nullptr;native_stereo::Projection projection;
 float scale=-1,bias=0,convergence=native_stereo::manual_convergence,slider=0;int viewport[4]={};
 C3D_Mtx tilt={};unsigned triangles=0,bytes=0;bool usable=false;
 const uint32_t *pixels=nullptr;unsigned width=0,height=0;int samples=1;
};
static StereoDepthFrame depth_frame;
extern "C" void native_pica_projection(float a,float b,float c,float d){
 auto next=native_stereo::Projection::from(a,b,c,d);
 if(next.valid!=stereo_projection.valid || next.ratio!=stereo_projection.ratio || next.b!=stereo_projection.b)flush_draw();
 stereo_projection=next;
}

extern "C" void native_pica_frontend_ui(int enabled){frontend_ui=enabled!=0;}
extern "C" int native_pica_ui_rect(int enabled);
static Vertex *watch_vertices;
static C3D_BufInfo top_buffer,watch_buffer,world_buffer;
static C3D_AttrInfo clip_attr_info,world_attr_info;
static bool watch_scope,watch_tabs,watch_body,watch_seen,watch_attached;
static unsigned watch_tab_triangles;
static bool watch_rect_active;
static unsigned watch_rect_vertices;
static float watch_rect_xy[4],watch_canvas_scale=1.f,watch_canvas_offset;
static int watch_tab_bounds[5][4];
static void mirror_draw(int first,int count);
static DVLB_s *shader;
static shaderProgram_s program;
static int tilt_uniform,clip_tilt_uniform,world_tilt_uniform,world_matrix_uniform;
static int clip_stereo_uniform,world_stereo_uniform;
static int clip_eye_uniform=5,world_eye_uniform=5;
struct StereoReplayOp { u32 *list; u32 words; C3D_ClearBits clear_bits; };
static constexpr unsigned MAX_STEREO_REPLAY_OPS=12;
static StereoReplayOp stereo_replay_ops[MAX_STEREO_REPLAY_OPS];
static unsigned stereo_replay_count;
static bool stereo_replay_active;
static size_t flushed_vertices,flushed_world_vertices,flushed_indices;
static bool depth_state_valid,depth_range_valid,viewport_valid,scissor_valid,blend_valid;
static bool last_depth_write,last_depth_compare,last_depth_prim;
static uint16_t last_depth_mode;
static float last_depth_near,last_depth_far;
static void *bound_tex_data[3];
static u32 bound_tex_param[3];
static unsigned bound_tex_levels[3];
static inline void invalidate_bound_tex() {
  bound_tex_data[0]=bound_tex_data[1]=bound_tex_data[2]=nullptr;
  bound_tex_param[0]=bound_tex_param[1]=bound_tex_param[2]=0;
  bound_tex_levels[0]=bound_tex_levels[1]=bound_tex_levels[2]=~0u;
}
static inline void bind_tex(int unit,C3D_Tex *tex) {
  unsigned levels=(unsigned(tex->minLevel)<<8)|unsigned(tex->maxLevel);
  if(bound_tex_data[unit]==tex->data && bound_tex_param[unit]==tex->param && bound_tex_levels[unit]==levels)return;
  bound_tex_data[unit]=tex->data;bound_tex_param[unit]=tex->param;bound_tex_levels[unit]=levels;
  C3D_TexBind(unit,tex);
}
static DVLB_s *world_shader,*world_lit_shader;
static shaderProgram_s world_program,world_lit_program;
static int world_lit_tilt_uniform,world_lit_stereo_uniform,world_lit_eye_uniform=5;
static int world_lit_matrix_uniform,world_lit_color_uniform,world_lit_color1_uniform,world_lit_ambient_uniform;
static bool gpu_world,world_lit_active;
static unsigned gpu_world_draws,gpu_world_lit_draws;
static constexpr unsigned WORLD_PALETTE_SIZE=20,WORLD_LIT_PALETTE_SIZE=13;
static bool world_palette_active;
static unsigned world_palette_count,world_palette_row,world_palette_cull,clip_cull;
static unsigned world_palette_switches,world_palette_continued,world_palette_rollovers;
static float world_lit_color[3],world_lit_color1[3],world_lit_ambient[3];
static std::vector<ShaderProgram *> shaders;
static std::vector<Texture *> textures(1, nullptr);
static std::vector<C3D_Tex> retired[2];
static ShaderProgram *active;
static unsigned upload_tile;
static unsigned selected[2], next_fb = 1, frame_count, triangle_count,
                             upload_count;
static bool in_frame;
static Vertex *vertices_buf[2];
static WorldVertex *world_vertices_buf[2];
static uint16_t *world_indices_buf[2];
static u32 *deferred_cmdbuf[2];
static u32 deferred_cmdbuf_words;
static PicaSlotRing frame_ring;
static PicaDeferredQueue deferred_queue;
static u32 deferred_words_used;
static bool deferred_supported, deferred_recording, deferred_used_this_frame, in_gpu_frame;
static bool last_frame_stereo_active, last_frame_frontend_ui;
static u64 frame_wait_ticks;
struct StereoDepthSnapshot {
  StereoDepthFrame frame;
  bool copied = false, reticle_seen = false, watch_seen = false;
  bool stereo_active = false, frontend_ui = false;
  float reticle_x = 0.f, reticle_y = 0.f;
  bool pending = false;
};
static StereoDepthSnapshot prev_depth_snapshot;
static bool gpu_may_be_busy() { return in_frame || (deferred_supported && frame_count > 0); }
static void drain_retired_slot(unsigned slot) {
  for (auto &t : retired[slot])
    C3D_TexDelete(&t);
  retired[slot].clear();
}
static void drain_all_retired() {
  drain_retired_slot(0);
  drain_retired_slot(1);
}
static unsigned gpu_phase;
extern "C" unsigned native_graphics_phase(void) {return __atomic_load_n(&gpu_phase,__ATOMIC_ACQUIRE); }
static unsigned bright_vertices,clip_vertices,draw_calls,near_vertices,far_vertices,behind_vertices;
static int last_viewport[4],last_scissor[4];
static bool last_depth,last_blend;
static PicaDepthPlan sharp_depth={false,false,false,0};
static float sharp_depth_scale=-1,sharp_depth_bias;
static void restore_top_view() {
  scene_view(last_viewport[0],last_viewport[1],last_viewport[2],last_viewport[3]);
  scene_clip(last_scissor[0],last_scissor[1],last_scissor[2],last_scissor[3]);
}


static Vertex *vertices;
static size_t vertex_count;
static WorldVertex *world_vertices;
static size_t world_vertex_count;
static uint16_t *world_indices;
static size_t world_index_count;
static bool pending_indexed;
static const uint16_t *pending_elements;
static unsigned indexed_draws,indexed_saved;
static unsigned retained_streamed_parts;
static unsigned cpu_array_draws;
static bool cpu_world_hint;
extern "C" void native_pica_cpu_world_hint(int enabled){cpu_world_hint=enabled!=0;}
static constexpr unsigned MAX_VERTICES = 32768;
static FilteringMode filtering = FILTER_NONE;
static MipmapFilteringMode mip_filter = MIPMAP_DISABLED;
static C3D_Tex scalar_ramp;
static C3D_Tex scalar_ramp_vram;
static bool scalar_ramp_in_vram;
static inline C3D_Tex *scalar_ramp_tex() {
  return scalar_ramp_in_vram ? &scalar_ramp_vram : &scalar_ramp;
}
static inline C3D_Tex *active_tex(Texture *t) {
  return t->in_vram ? &t->vram : &t->gpu;
}
static C3D_Tex noise_samples[2];
static PicaInputPlan inputs;
static bool tev_valid;
static PicaTevKey tev_key;
struct MaterialSetup {C3D_TexEnv env[6];unsigned rgb[2],alpha[3];bool signed_alpha;};
static PicaTevCache<MaterialSetup> material_cache;
static unsigned tev_configs,tev_reuses,material_hits,material_builds;
static PicaOrderedDraw pending_draw;
static unsigned gpu_draws,merged_draws;
static inline void invalidate_render_state_caches() {
  tev_valid=false;
  depth_state_valid=depth_range_valid=viewport_valid=scissor_valid=blend_valid=false;
  invalidate_bound_tex();
}
static void flush_pending_buffers() {
  mesh_cache.flush();
  if(!retained_stream_enabled())retained_meshes.flush();
  if(vertex_count>flushed_vertices) {
    GSPGPU_FlushDataCache(vertices+flushed_vertices,(vertex_count-flushed_vertices)*sizeof(Vertex));
    flushed_vertices=vertex_count;
  }
  if(world_vertex_count>flushed_world_vertices) {
    GSPGPU_FlushDataCache(world_vertices+flushed_world_vertices,(world_vertex_count-flushed_world_vertices)*sizeof(WorldVertex));
    flushed_world_vertices=world_vertex_count;
  }
  if(world_index_count>flushed_indices) {
    GSPGPU_FlushDataCache(world_indices+flushed_indices,(world_index_count-flushed_indices)*sizeof(uint16_t));
    flushed_indices=world_index_count;
  }
}
#ifdef __3DS__
static void close_stereo_segment(bool record) {
  flush_pending_buffers();
  C3Di_UpdateContext();
  u32 *list=nullptr;u32 words=0;
  if(!C3Di_SplitFrame(&list,&words) || !list || !words)return;
  GSPGPU_FlushDataCache(list,words*4);
  GX_ProcessCommandList(list,words*4,0);
  if(record && stereo_replay_count<MAX_STEREO_REPLAY_OPS)
    stereo_replay_ops[stereo_replay_count++]={list,words,(C3D_ClearBits)0};
}
#endif
extern "C" int native_pica_gpu_world(const NativeGpuWorld *world);
static void finish_stereo_replay() {
#ifdef __3DS__
  if(!stereo_replay_active)return;
  flush_draw();
  if(world_palette_active)native_pica_gpu_world(nullptr);
  close_stereo_segment(true);
  stereo_replay_active=false;
  if(right_target)right_target->used=true;
  if(stereo_replay_count>0) {
    C3D_FrameDrawOn(right_target);
    C3D_SetViewport(0,0,scene_x(240),scene_edge(400));
    C3D_SetScissor(GPU_SCISSOR_NORMAL,0,0,scene_x(240),scene_edge(400));
    C3D_BindProgram(&program);
    C3D_SetAttrInfo(&clip_attr_info);
    C3D_SetBufInfo(&top_buffer);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_COLOR);
    C3D_DepthMap(true,-1,0);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ONE_MINUS_SRC_ALPHA);
    C3D_AlphaTest(false,GPU_ALWAYS,0);
    C3D_TexEnvBufUpdate(C3D_Both,0);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,clip_tilt_uniform,&stereo_tilt[0]);
    C3D_FVUnifSet(GPU_VERTEX_SHADER,clip_stereo_uniform,0,0,0,0);
    C3D_FVUnifSet(GPU_VERTEX_SHADER,clip_eye_uniform,-1.f,0,0,0);
    C3Di_UpdateContext();
    u32 *slist=nullptr;u32 swords=0;
    if(C3Di_SplitFrame(&slist,&swords) && slist && swords) {
      GSPGPU_FlushDataCache(slist,swords*4);
      GX_ProcessCommandList(slist,swords*4,0);
    }
    for(unsigned i=0;i<stereo_replay_count;i++) {
      const auto &op=stereo_replay_ops[i];
      if(op.clear_bits)C3D_RenderTargetClear(right_target,op.clear_bits,top_clear_color(),0);
      else GX_ProcessCommandList(op.list,op.words*4,0);
    }
    C3D_FrameDrawOn(target);
    if(viewport_valid && scissor_valid)restore_top_view();
    else {
      C3D_SetViewport(0,0,scene_x(240),scene_edge(400));
      C3D_SetScissor(GPU_SCISSOR_NORMAL,0,0,scene_x(240),scene_edge(400));
    }
    C3D_BindProgram(&program);tilt_uniform=clip_tilt_uniform;
    C3D_SetAttrInfo(&clip_attr_info);
    C3D_SetBufInfo(&top_buffer);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,clip_tilt_uniform,&stereo_tilt[0]);
    C3D_FVUnifSet(GPU_VERTEX_SHADER,clip_stereo_uniform,0,0,0,0);
    C3D_FVUnifSet(GPU_VERTEX_SHADER,clip_eye_uniform,1.f,0,0,0);
    C3D_CullFace(GPU_CULL_NONE);
    C3D_DepthTest(sharp_depth.test,sharp_depth.compare?(sharp_depth.inclusive?GPU_GEQUAL:GPU_GREATER):GPU_ALWAYS,sharp_depth.write?GPU_WRITE_ALL:GPU_WRITE_COLOR);
    C3D_DepthMap(true,sharp_depth_scale,sharp_depth_bias);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,last_blend?GPU_SRC_ALPHA:GPU_ONE,last_blend?GPU_ONE_MINUS_SRC_ALPHA:GPU_ZERO,GPU_ONE,GPU_ONE_MINUS_SRC_ALPHA);
    C3D_AlphaTest(false,GPU_ALWAYS,0);
    invalidate_render_state_caches();
  }
  stereo_replay_count=0;
#endif
}
static void flush_draw() {
  if(!pending_draw.count)return;
#ifdef __3DS__
  u32 *cmd_buf = nullptr;
  u32 cmd_size = 0, cmd_offset = 0;
  GPUCMD_GetBuffer(&cmd_buf, &cmd_size, &cmd_offset);
  if(cmd_size && cmd_offset + 2048 >= cmd_size) {
    pending_draw.clear();
    pending_indexed = false;
    pending_elements = nullptr;
    return;
  }
#endif
  const bool flat_overlay=watch_body; // physical watch and screen-space gauges
  const bool raised=(frontend_ui && !gpu_world) || watch_scope || ui_rect_scope || reticle_scope;
  const unsigned left_eye=flat_overlay?0:sky_scope?9:reticle_scope?7:viewmodel_scope?3:raised?1:5;
  const unsigned right_eye=flat_overlay?0:sky_scope?10:reticle_scope?8:viewmodel_scope?4:raised?2:6;
  const float eye_translation=stereo_active && !flat_overlay && !raised && !sky_scope?native_stereo_eye_translation(stereo_slider,false,viewmodel_scope,world_convergence):0.f;
  const int stereo_uniform=world_palette_active?(world_lit_active?world_lit_stereo_uniform:world_stereo_uniform):clip_stereo_uniform;
  // World geometry must retain the full off-axis eye projection. Clamping
  // each vertex separately collapses all close surfaces onto one depth plane.
  const float full_world_depth=stereo_active && !flat_overlay && !raised && !viewmodel_scope && !sky_scope?1.f:0.f;
  const float shader_full_depth=sky_scope?1.f:full_world_depth;
  // Choose the dominant depth-writing world projection. Menus, weapons and
  // the watch have separate cameras and cannot supply scene depth.
  if(full_world_depth && !frontend_ui && !depth_copied && stereo_projection.valid && sharp_depth.test && sharp_depth.write &&
     last_viewport[2]>=280 && last_viewport[3]>=180 &&
     pending_draw.count>depth_frame.triangles){
    depth_frame.target=target;depth_frame.projection=stereo_projection;
    depth_frame.scale=sharp_depth_scale;depth_frame.bias=sharp_depth_bias;
    depth_frame.convergence=world_convergence;depth_frame.slider=stereo_slider;
    depth_frame.triangles=pending_draw.count;depth_frame.usable=true;
    memcpy(depth_frame.viewport,last_viewport,sizeof last_viewport);depth_frame.tilt=stereo_tilt[0];
    depth_frame.samples=top_sample_scale;depth_frame.width=target->frameBuf.width;depth_frame.height=target->frameBuf.height;
  }
  const float shift_limit=reticle_scope?.30f:stereo_slider*.03f;
  if(!world_palette_active) {
    const unsigned effective_cull=full_world_depth?clip_cull:0;
    C3D_CullFace(!effective_cull?GPU_CULL_NONE:effective_cull==1?GPU_CULL_FRONT_CCW:GPU_CULL_BACK_CCW);
  }
  C3D_FVUnifSet(GPU_VERTEX_SHADER,stereo_uniform,stereo_active?shift_limit:0.f,eye_translation,shader_full_depth,0);
  if(stereo_active)C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,tilt_uniform,&stereo_tilt[left_eye]);
  if(pending_indexed)C3D_DrawElements(GPU_TRIANGLES,pending_draw.count,C3D_UNSIGNED_SHORT,(pending_elements?pending_elements:world_indices)+pending_draw.first);
  else C3D_DrawArrays(GPU_TRIANGLES,pending_draw.first,pending_draw.count);
  if(stereo_active && right_target && !stereo_replay_active && !deferred_recording) {
    C3D_FrameDrawOn(right_target);restore_top_view();
    C3D_FVUnifSet(GPU_VERTEX_SHADER,stereo_uniform,shift_limit,-eye_translation,shader_full_depth,0);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,tilt_uniform,&stereo_tilt[right_eye]);
    if(pending_indexed)C3D_DrawElements(GPU_TRIANGLES,pending_draw.count,C3D_UNSIGNED_SHORT,(pending_elements?pending_elements:world_indices)+pending_draw.first);
    else C3D_DrawArrays(GPU_TRIANGLES,pending_draw.first,pending_draw.count);
    C3D_FrameDrawOn(target);restore_top_view();
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,tilt_uniform,&stereo_tilt[0]);
    // Direct bottom-screen and postprocess draws use the restored flat camera.
    C3D_FVUnifSet(GPU_VERTEX_SHADER,stereo_uniform,0,0,0,0);
    if(!world_palette_active && clip_cull)C3D_CullFace(GPU_CULL_NONE);
  }
  if(!pending_indexed)mirror_draw(pending_draw.first,pending_draw.count);
  ++gpu_draws;pending_draw.clear();pending_indexed=false;pending_elements=nullptr;
}
extern "C" void native_pica_reticle(int enabled){
 if(reticle_scope==(enabled!=0))return;
 flush_draw();reticle_scope=enabled!=0;
}
extern "C" void native_pica_sky(int enabled){
 if(sky_scope==(enabled!=0))return;
 flush_draw();sky_scope=enabled!=0;
}
extern "C" void native_pica_clip_cull(unsigned mode){
 if(mode>2)mode=0;
 if(clip_cull==mode)return;
 if(!world_palette_active)flush_draw();
 clip_cull=mode;
}
#include "pica_portal.h"
static uint32_t portal_eyes;
extern "C" uint32_t native_pica_portal_eyes(void) {
  return __atomic_load_n(&portal_eyes,__ATOMIC_ACQUIRE);
}
static void publish_portal_eyes(float slider) {
  uint32_t eyes=pica_portal_pack(native_stereo_profile::separation*std::clamp(slider,0.f,2.f),world_convergence);
  __atomic_store_n(&portal_eyes,eyes,__ATOMIC_RELEASE);
}
extern "C" void native_pica_stereo_cull(float *out_s,float *out_m){
 if(!stereo_active || frontend_ui){
  if(out_s)*out_s=0.f;
  if(out_m)*out_m=0.f;
  return;
 }
 const float s=native_stereo_profile::separation*std::clamp(stereo_slider,0.f,2.f);
 if(out_s)*out_s=s;
 if(out_m)*out_m=s*world_convergence;
}
extern "C" int native_pica_gpu_world_supported(void){
  static const bool disabled=getenv("EOG_DISABLE_GPU_WORLD")!=nullptr;
  return world_vertices && world_indices && !disabled;
}
extern "C" int native_pica_gpu_world_lit_supported(void){
  static const bool disabled=getenv("EOG_DISABLE_VS_LIGHTING")!=nullptr;
  return world_vertices && world_indices && !disabled && world_lit_shader!=nullptr;
}
extern "C" int native_pica_gpu_world(const NativeGpuWorld *world) {
  // Producers frequently end an already inactive model scope. Keep clip draws
  // queued instead of flushing and rebinding the same shader for these no-ops.
  if(!world && !world_palette_active)return 1;
  const bool want_lit=world && world->lit && world_lit_shader!=nullptr;
  // Appending immutable matrix rows cannot affect vertices already pending.
  // Only changes to shader/culling/light colors or recycling a full palette are barriers.
  bool entering=world && !world_palette_active;
  bool shader_change=world && world_palette_active && want_lit!=world_lit_active;
  bool cull_change=world && world_palette_active && world->cull!=world_palette_cull;
  bool light_col_change=want_lit && world_lit_active &&
    (memcmp(world->light_col,world_lit_color,sizeof world_lit_color)!=0 ||
     memcmp(world->light1_col,world_lit_color1,sizeof world_lit_color1)!=0 ||
     memcmp(world->ambient_col,world_lit_ambient,sizeof world_lit_ambient)!=0);
  static const bool single_matrix=getenv("EOG_DISABLE_MATRIX_PALETTE")!=nullptr;
  const unsigned palette_cap=want_lit?WORLD_LIT_PALETTE_SIZE:WORLD_PALETTE_SIZE;
  bool full=world && world_palette_active && !shader_change && (world_palette_count==palette_cap || single_matrix);
  bool barrier=!world || entering || shader_change || cull_change || light_col_change || full;
  if(barrier)flush_draw();
  if(full)++world_palette_rollovers;
  if(world){++world_palette_switches;if(!barrier && pending_draw.count)++world_palette_continued;}
  if(!world || entering || shader_change) {
    C3D_BindProgram(!world?&program:want_lit?&world_lit_program:&world_program);
    tilt_uniform=!world?clip_tilt_uniform:want_lit?world_lit_tilt_uniform:world_tilt_uniform;
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,tilt_uniform,&stereo_tilt[0]);
  }
  if(!world || entering) {
    C3D_SetAttrInfo(world?&world_attr_info:&clip_attr_info);
    C3D_SetBufInfo(world?&world_buffer:&top_buffer);
  }
  if(want_lit && (entering || shader_change || light_col_change)) {
    memcpy(world_lit_color,world->light_col,sizeof world_lit_color);
    memcpy(world_lit_color1,world->light1_col,sizeof world_lit_color1);
    memcpy(world_lit_ambient,world->ambient_col,sizeof world_lit_ambient);
    C3D_FVUnifSet(GPU_VERTEX_SHADER,world_lit_color_uniform,
                  world_lit_color[0],world_lit_color[1],world_lit_color[2],0.f);
    C3D_FVUnifSet(GPU_VERTEX_SHADER,world_lit_color1_uniform,
                  world_lit_color1[0],world_lit_color1[1],world_lit_color1[2],0.f);
    C3D_FVUnifSet(GPU_VERTEX_SHADER,world_lit_ambient_uniform,
                  world_lit_ambient[0],world_lit_ambient[1],world_lit_ambient[2],0.f);
  }
  if(barrier)world_palette_count=0;
  const unsigned stride_regs=want_lit?6u:4u;
  world_palette_row=world_palette_count*stride_regs;
  const int matrix_base=want_lit?world_lit_matrix_uniform:world_matrix_uniform;
  // Form PICA depth BEFORE the shader's float24 matrix multiply. Subtracting
  // separately transformed clip Z/W loses the small depth difference at
  // world-scale distances and makes GPU meshes fight CPU-clipped surfaces.
  float rows[4][4];
  if(world) {
    memcpy(rows,world->rows,sizeof rows);
    for(unsigned col=0;col<4;col++)rows[2][col]=float((double(world->rows[2][col])-world->rows[3][col])*.5);
  }
  if(world)for(unsigned row=0;row<4;row++)
    C3D_FVUnifSet(GPU_VERTEX_SHADER,matrix_base+world_palette_row+row,
      rows[row][0],rows[row][1],rows[row][2],rows[row][3]);
  if(want_lit) {
    C3D_FVUnifSet(GPU_VERTEX_SHADER,matrix_base+world_palette_row+4,
      world->light_dir[0],world->light_dir[1],world->light_dir[2],0.f);
    C3D_FVUnifSet(GPU_VERTEX_SHADER,matrix_base+world_palette_row+5,
      world->light1_dir[0],world->light1_dir[1],world->light1_dir[2],0.f);
  }
  if(world){++world_palette_count;world_palette_cull=world->cull;}
  if(!world || entering || cull_change)
    C3D_CullFace(!world || !world->cull?GPU_CULL_NONE:world->cull==1?GPU_CULL_FRONT_CCW:GPU_CULL_BACK_CCW);
  world_lit_active=want_lit;
  gpu_world=world_palette_active=world!=nullptr;
  return 1;
}
extern "C" int native_pica_ui_rect(int enabled) {
  if(!stereo_active)return 0;
  if(enabled<0)return 1;
  if(ui_rect_scope==(enabled!=0))return 1;
  flush_draw();ui_rect_scope=enabled!=0;return 1;
}
#ifdef __3DS__
static void exit_deferred_to_sync();
#endif
#include "pica_watch_mirror.h"
static unsigned texture_lod_level,texture_lod_draws[4],texture_lod_promotions,texture_lod_extra_live;
static constexpr unsigned texture_lod_budget=512*1024;
extern "C" void native_pica_texture_lod(unsigned level) {
  level=std::min(level,3u);if(level==texture_lod_level)return;
  flush_draw();texture_lod_level=level;
}
extern "C" void native_pica_set_viewmodel(int enabled) {
  if(viewmodel_scope==(enabled!=0))return;
  flush_draw();
  if(enabled)queue_stereo_depth();
  viewmodel_scope=enabled!=0;
}
static u64 gpu_wait_start,cpu_frame_start;
static double gpu_wait_ms;
static u64 draw_ticks,upload_ticks,planning_ticks;
static unsigned draw_depth;
static bool measure_frame;
struct DrawCost {
  u64 start;bool outer;
  DrawCost():start(measure_frame?svcGetSystemTick():0),outer(draw_depth++==0) {}
  ~DrawCost(){--draw_depth;if(outer && measure_frame){u64 ticks=svcGetSystemTick()-start;draw_ticks+=ticks;native_rsp_profile::note_backend(ticks);}}
};
struct UploadCost {
  u64 start=measure_frame?svcGetSystemTick():0;
  ~UploadCost(){if(measure_frame){u64 ticks=svcGetSystemTick()-start;upload_ticks+=ticks;if(!draw_depth)native_rsp_profile::note_backend(ticks);}}
};

[[noreturn]] static void unsupported(const char *what) {
  if (active)
    sysLogPrintf(0,
                 "Unsupported PICA material %llx/%x: inputs=%u fog=%u noise=%u "
                 "grayscale=%u blur=%u",
                 (unsigned long long)active->id0, active->id1,
                 active->cc.num_inputs, active->cc.opt_fog,
                 active->cc.opt_noise, active->cc.opt_grayscale,
                 active->cc.opt_blur);
  sysFatalError("Native PICA: unsupported %s", what);
}
static const char *name() { return "PICA200 / native Fast3D"; }
static int max_texture() { return 1024; }
static GfxClipParameters clip() { return {false, false}; }
static void unload(ShaderProgram *) { active = nullptr; }
static void load(ShaderProgram *s) { active = s; }
static ShaderProgram *lookup(uint64_t a, uint32_t b) {
  for (auto *s : shaders)
    if (s->id0 == a && s->id1 == b)
      return s;
  return nullptr;
}
static ShaderProgram *create(uint64_t a, uint32_t b) {
  auto *s = new ShaderProgram{};
  s->id0 = a;
  s->id1 = b;
  gfx_cc_get_features(a, b, &s->cc);
  shaders.push_back(s);
  active = s;
  return s;
}
static void info(ShaderProgram *s, uint8_t *n, bool used[2]) {
  *n = s->cc.num_inputs;
  used[0] = s->cc.used_textures[0];
  used[1] = s->cc.used_textures[1];
}
static void clear_shaders() {
  for (auto *s : shaders)
    delete s;
  shaders.clear();
  active = nullptr;
}
static uint32_t new_texture() {
  textures.push_back(new Texture{});
  return textures.size() - 1;
}
static Texture *texture(int tile) {
  unsigned id = selected[tile];
  if (!id || id >= textures.size() || !textures[id])
    sysFatalError("Native PICA: invalid texture %u", id);
  return textures[id];
}
static void select_texture(int tile, uint32_t id, bool) {
  if (tile < 0 || tile > 1 || id >= textures.size())
    sysFatalError("Native PICA: bad texture binding");
  selected[tile] = id;
  upload_tile = tile;
}
static void dispose(C3D_Tex gpu) {
  if (gpu_may_be_busy())
    retired[frame_ring.current()].push_back(gpu);
  else
    C3D_TexDelete(&gpu);
}
#ifdef __3DS__
static std::vector<void *> retired_vram[2];
static PicaVramQueue pending_vram_queue;
static PicaVramStats vram_stats;
static bool vram_cache_enabled() {
  static const bool on = getenv("EOG_DISABLE_VRAM_TEXTURES") == nullptr;
  return on;
}
static void vram_retire_ptr(void *ptr, bool immediate = false) {
  if (!ptr)
    return;
  if (!immediate && gpu_may_be_busy())
    retired_vram[frame_ring.current()].push_back(ptr);
  else
    vramFree(ptr);
}
static void vram_demote_texture(Texture *t, bool immediate = false) {
  if (!t || !t->in_vram)
    return;
  vram_retire_ptr(t->vram.data, immediate);
  vram_stats.live_bytes -= t->vram_bytes;
  vram_stats.live_count--;
  vram_stats.evictions++;
  t->vram = {};
  t->vram_bytes = 0;
  t->in_vram = false;
  invalidate_bound_tex();
}
static void vram_drain_retired_slot(unsigned slot) {
  for (void *p : retired_vram[slot])
    vramFree(p);
  retired_vram[slot].clear();
}
static void vram_drain_all_retired() {
  vram_drain_retired_slot(0);
  vram_drain_retired_slot(1);
}
static void vram_evict_all() {
  if (scalar_ramp_in_vram) {
    vramFree(scalar_ramp_vram.data);
    vram_stats.live_bytes -= scalar_ramp_vram.size;
    vram_stats.live_count--;
    vram_stats.evictions++;
    scalar_ramp_vram = {};
    scalar_ramp_in_vram = false;
  }
  for (Texture *t : textures) {
    if (!t)
      continue;
    if (t->in_vram) {
      vramFree(t->vram.data);
      vram_stats.live_bytes -= t->vram_bytes;
      vram_stats.live_count--;
      vram_stats.evictions++;
      t->vram = {};
      t->vram_bytes = 0;
      t->in_vram = false;
    }
    t->vram_queued = false;
  }
  pending_vram_queue.clear();
  vram_drain_all_retired();
  invalidate_bound_tex();
}
static void vram_sweep_idle() {
  for (Texture *t : textures) {
    if (t && t->in_vram && pica_vram_is_idle(frame_count, t->last_used_frame))
      vram_demote_texture(t, true);
  }
}
static void vram_process_uploads(bool drain_all = false) {
  if (drain_all)
    vram_drain_all_retired();
  else
    vram_drain_retired_slot(frame_ring.previous());
  if (!vram_cache_enabled())
    return;
  bool any_promoted = false;
  if (!scalar_ramp_in_vram && scalar_ramp.data &&
      pica_vram_can_fit(vramSpaceFree(), scalar_ramp.size)) {
    void *dst = vramAlloc(scalar_ramp.size);
    if (dst) {
      C3D_SyncTextureCopy(static_cast<u32 *>(scalar_ramp.data), 0,
                          static_cast<u32 *>(dst), 0, scalar_ramp.size, 8);
      scalar_ramp_vram = scalar_ramp;
      scalar_ramp_vram.data = dst;
      scalar_ramp_in_vram = true;
      vram_stats.live_bytes += scalar_ramp.size;
      vram_stats.live_count++;
      vram_stats.promotions++;
      any_promoted = true;
    }
  }
  bool swept = false;
  unsigned promoted = 0;
  size_t consumed = 0;
  while (consumed < pending_vram_queue.size() &&
         promoted < PICA_VRAM_MAX_PROMOTIONS) {
    uint32_t id = pending_vram_queue.at(consumed++);
    if (!id || id >= textures.size() || !textures[id])
      continue;
    Texture *t = textures[id];
    t->vram_queued = false;
    if (!t->ready || t->in_vram || !t->gpu.data)
      continue;
    unsigned total = C3D_TexCalcTotalSize(t->gpu.size, t->levels);
    if (!pica_vram_can_promote(vramSpaceFree(), total, promoted)) {
      if (!swept) {
        vram_sweep_idle();
        swept = true;
      }
      if (!pica_vram_can_promote(vramSpaceFree(), total, promoted))
        continue;
    }
    void *dst = vramAlloc(total);
    if (!dst)
      continue;
    C3D_SyncTextureCopy(static_cast<u32 *>(t->gpu.data), 0,
                        static_cast<u32 *>(dst), 0, total, 8);
    t->vram = t->gpu;
    t->vram.data = dst;
    t->vram_bytes = total;
    t->in_vram = true;
    vram_stats.live_bytes += total;
    vram_stats.live_count++;
    vram_stats.promotions++;
    promoted++;
    any_promoted = true;
  }
  pending_vram_queue.consume(consumed);
  if (any_promoted)
    invalidate_bound_tex();
}
#else
static inline void vram_demote_texture(Texture *, bool = false) {}
static inline void vram_evict_all() {}
static inline void vram_process_uploads(bool = false) {}
#endif
static unsigned power2(unsigned n) {
  unsigned p = 8;
  while (p < n)
    p *= 2;
  return p;
}
static unsigned morton(unsigned x, unsigned y) {
  return (x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) |
         ((x & 4) << 2) | ((y & 4) << 3);
}
static void apply_sampler(Texture *tex);
static void init_noise_samples() {
  // Immutable random fields; alpha is evaluated by TEV after texture sampling.
  for(int variant=0;variant<2;++variant) {
    C3D_Tex *tex=&noise_samples[variant];
    if(!C3D_TexInit(tex,256,256,GPU_A8))
      sysFatalError("Native PICA: noise lookup allocation");
    auto *data=static_cast<unsigned char*>(tex->data);
    for(unsigned y=0;y<256;++y) for(unsigned x=0;x<256;++x)
      data[((y/8)*32+x/8)*64+morton(x&7,y&7)]=pica_noise_sample(x,y,variant+2);
    C3D_TexSetWrap(tex,GPU_REPEAT,GPU_REPEAT);
    C3D_TexSetFilter(tex,GPU_NEAREST,GPU_NEAREST);
    C3D_TexFlush(tex);
  }
}
static void release_texture_lod_budget(Texture *tex) {
  texture_lod_extra_live-=tex->lod_extra_bytes;tex->lod_extra_bytes=0;
}
static void upload(const uint8_t *rgba, uint32_t w, uint32_t h, bool mipmaps) {
  flush_draw();
  UploadCost cost;
  if (!w || !h || w > 1024 || h > 1024)
    sysFatalError("Native PICA: texture size %ux%u", w, h);
  Texture *t = texture(upload_tile);
  vram_demote_texture(t);
  t->vram_queued = false;
  if (t->ready){release_texture_lod_budget(t);dispose(t->gpu);}
  unsigned pw = power2(w), ph = power2(h);
  GPU_TEXCOLOR fmt = pica_choose_texture_format(rgba, w, h);
  if (!(mipmaps ? C3D_TexInitMipmap(&t->gpu, pw, ph, fmt)
                : C3D_TexInit(&t->gpu, pw, ph, fmt)))
    sysFatalError("Native PICA: texture allocation failed");
  t->lod_failed=false;
  t->levels = t->gpu.maxLevel;
  t->width = w;
  t->height = h;
  t->ready = true;
  pica_swizzle_texture(rgba, w, h, static_cast<uint8_t *>(t->gpu.data), pw, ph, fmt);
  if (mipmaps && t->levels > 0)
    pica_generate_mipmaps(static_cast<uint8_t *>(t->gpu.data), pw, ph, t->levels, fmt);
  invalidate_bound_tex();
  apply_sampler(t);
  C3D_TexFlush(&t->gpu);
  ++upload_count;
}
static void ensure_texture_lods(Texture *tex) {
  if(!texture_lod_level || !tex->ready || tex->lod_failed)return;
  int available=std::min(3,C3D_TexCalcMaxLevel(tex->gpu.width,tex->gpu.height));
  if(available<=0 || tex->levels>=unsigned(available))return;
  unsigned extra=C3D_TexCalcTotalSize(tex->gpu.size,available)-C3D_TexCalcTotalSize(tex->gpu.size,tex->levels);
  if(texture_lod_promotions>=4 || extra>texture_lod_budget-texture_lod_extra_live)return;
  C3D_Tex replacement={};
  C3D_TexInitParams params={tex->gpu.width,tex->gpu.height,(u8)available,tex->gpu.fmt,GPU_TEX_2D,false};
  if(!C3D_TexInitWithParams(&replacement,nullptr,params)){tex->lod_failed=true;return;}
  flush_draw();
  memcpy(replacement.data,tex->gpu.data,tex->gpu.size);
  replacement.param=tex->gpu.param;replacement.border=tex->gpu.border;
  pica_generate_mipmaps(static_cast<uint8_t *>(replacement.data),replacement.width,replacement.height,available,replacement.fmt);
  C3D_TexFlush(&replacement);
  invalidate_bound_tex();
  vram_demote_texture(tex);
  dispose(tex->gpu);tex->gpu=replacement;tex->levels=available;++texture_lod_promotions;
  texture_lod_extra_live+=extra;tex->lod_extra_bytes+=extra;
}
static void apply_sampler(Texture *tex) {
  if (!tex->ready)
    return;
  auto wrap = [](unsigned value) {
    return (value & 2)   ? GPU_CLAMP_TO_EDGE
           : (value & 1) ? GPU_MIRRORED_REPEAT
                         : GPU_REPEAT;
  };
  C3D_TexSetFilter(&tex->gpu, tex->linear ? GPU_LINEAR : GPU_NEAREST,
                   tex->linear ? GPU_LINEAR : GPU_NEAREST);
  unsigned forced=std::min(texture_lod_level,tex->levels);
  tex->gpu.minLevel=forced;
  tex->gpu.maxLevel = forced ? forced :
      tex->requested_mips && mip_filter != MIPMAP_DISABLED ? tex->levels : 0;
  C3D_TexSetFilterMipmap(&tex->gpu, mip_filter == MIPMAP_LINEAR ? GPU_LINEAR
                                                                : GPU_NEAREST);
  C3D_TexSetWrap(&tex->gpu, wrap(tex->cms), wrap(tex->cmt));
  if (tex->in_vram) {
    tex->vram.param = tex->gpu.param;
    tex->vram.minLevel = tex->gpu.minLevel;
    tex->vram.maxLevel = tex->gpu.maxLevel;
    tex->vram.border = tex->gpu.border;
  }
  invalidate_bound_tex();
}
static void sampler(int tile, bool linear, uint32_t s, uint32_t t, bool mip) {
  Texture *tex = texture(tile);
  if (tex->ready && tex->linear == linear && tex->cms == s && tex->cmt == t &&
      tex->requested_mips == mip)
    return;
  flush_draw();
  tex->linear = linear;
  tex->cms = s;
  tex->cmt = t;
  tex->requested_mips = mip;
  apply_sampler(tex);
}

static void depth(bool test, bool write, bool compare, bool prim,
                  uint16_t mode) {
  if(depth_state_valid && last_depth==test && last_depth_write==write &&
     last_depth_compare==compare && last_depth_prim==prim && last_depth_mode==mode)return;
  flush_draw();
  last_depth=test;last_depth_write=write;last_depth_compare=compare;
  last_depth_prim=prim;last_depth_mode=mode;depth_state_valid=true;
  PicaDepthPlan plan;
  if (!pica_plan_depth(test, write, compare, prim, mode, &plan))
    unsupported("depth mode");
  sharp_depth=plan;sharp_depth_scale=-1;sharp_depth_bias=plan.bias;
  depth_range_valid=true;last_depth_near=0.f;last_depth_far=plan.bias;
  C3D_DepthTest(plan.test, plan.compare ? (plan.inclusive?GPU_GEQUAL:GPU_GREATER) : GPU_ALWAYS,
                plan.write ? GPU_WRITE_ALL : GPU_WRITE_COLOR);
  C3D_DepthMap(true, -1.f, plan.bias);
}

static void depth_range(float near, float far) {
  if(depth_range_valid && sharp_depth_scale==near-far && sharp_depth_bias==far)return;
  flush_draw();
  sharp_depth_scale=near-far;sharp_depth_bias=far;
  depth_range_valid=true;last_depth_near=near;last_depth_far=far;
  C3D_DepthMap(true, near - far, far);
}
static void viewport(int x, int y, int w, int h) {
  if(viewport_valid && last_viewport[0]==x && last_viewport[1]==y &&
     last_viewport[2]==w && last_viewport[3]==h)return;
  flush_draw();
  last_viewport[0]=x;last_viewport[1]=y;last_viewport[2]=w;last_viewport[3]=h;
  viewport_valid=true;
  // The LCD is physically rotated. Logical GL viewport axes exchange places.
  scene_view(x,y,w,h);
}
static void scissor(int x, int y, int w, int h) {
  if(scissor_valid && last_scissor[0]==x && last_scissor[1]==y &&
     last_scissor[2]==w && last_scissor[3]==h)return;
  flush_draw();
  last_scissor[0]=x;last_scissor[1]=y;last_scissor[2]=w;last_scissor[3]=h;
  scissor_valid=true;
  scene_clip(x,y,w,h);
}
static void alpha(bool use, bool modulate) {
  (void)modulate;
  if(blend_valid && last_blend==use)return;
  flush_draw();
  last_blend=use;blend_valid=true;
  C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, use ? GPU_SRC_ALPHA : GPU_ONE,
                 use ? GPU_ONE_MINUS_SRC_ALPHA : GPU_ZERO, GPU_ONE,
                 GPU_ONE_MINUS_SRC_ALPHA);
}
struct Source {
  GPU_TEVSRC src;
  bool alpha;
  unsigned constant;
};
static Source source(unsigned id, unsigned channel) {
  if (id >= SHADER_INPUT_1 && id <= SHADER_INPUT_3) {
    int slot = id - SHADER_INPUT_1;
    if(slot==2 && inputs.zero_third)return {GPU_CONSTANT,false,0};
    if (slot == inputs.primary && channel && inputs.primary_fixed_alpha>=0)
      return {GPU_CONSTANT,false,(unsigned)inputs.primary_fixed_alpha};
    if (slot == inputs.primary)
      return {GPU_PRIMARY_COLOR, false, 0};
    if (slot == inputs.scalar) {
      if (channel && inputs.scalar_alpha==3)
        return {GPU_CONSTANT,false,2};
      if (channel && inputs.scalar_alpha==2)
        return {GPU_PRIMARY_COLOR,false,0};
      if (channel && inputs.scalar_alpha >= 0)
        return {GPU_CONSTANT, false, (unsigned)inputs.scalar_alpha};
      return {GPU_TEXTURE2, false, 0};
    }
    if (slot == inputs.constant)
      return {GPU_CONSTANT, false, 2};
  }
  switch (id) {
  case SHADER_0:
    return {GPU_CONSTANT, false, 0};
  case SHADER_1:
    return {GPU_CONSTANT, false, 1};
  case SHADER_INPUT_1:
    return {GPU_PRIMARY_COLOR, false, 0};
  case SHADER_INPUT_2:
    return {GPU_CONSTANT, false, 2};
  case SHADER_TEXEL0:
    return {GPU_TEXTURE0, false, 0};
  case SHADER_TEXEL0A:
    return {GPU_TEXTURE0, true, 0};
  case SHADER_TEXEL1:
    return {GPU_TEXTURE1, false, 0};
  case SHADER_TEXEL1A:
    return {GPU_TEXTURE1, true, 0};
  case SHADER_COMBINED:
    return {GPU_PREVIOUS, false, 0};
  default:
    unsupported("combiner input");
    return {};
  }
}
static void combiner_channel(C3D_TexEnv *env, unsigned cycle, unsigned channel,
                             const float constant[4], unsigned &constant_kind) {
  const auto &c = active->cc;
  // Debris alpha: (A-B)*tex0, then 1*zero+combined. The zero may
  // occupy a real uniform input slot or come from the reduced input plan.
  // Use the two alpha stages for subtract then multiply; early clamping
  // is equivalent because the texture factor is nonnegative.
  const auto *first=c.c[0][1],*last=c.c[1][1];
  if(channel && c.opt_2cyc &&
     first[0]==SHADER_INPUT_1 && first[1]==SHADER_INPUT_2 && first[2]==SHADER_TEXEL0 && first[3]==SHADER_0 &&
     last[0]==SHADER_1 && last[1]==SHADER_0 && last[2]==SHADER_INPUT_3 && last[3]==SHADER_COMBINED) {
    Source a=source(SHADER_INPUT_1,1),b=source(SHADER_INPUT_2,1),third=source(SHADER_INPUT_3,1);
    bool zero=third.src==GPU_CONSTANT && pica_constant_kind(third.constant,1,constant)==0;
    bool identity=a.src==GPU_CONSTANT && pica_constant_kind(a.constant,1,constant)==1;
    // The literal-one case uses the existing one-minus operand below.
    if(zero && !identity) {
      if(cycle==0) {
        for(Source value:{a,b})if(value.src==GPU_CONSTANT) {
          unsigned kind=pica_constant_kind(value.constant,1,constant);
          if(constant_kind!=99 && constant_kind!=kind)unsupported("multiple debris alpha constants");
          constant_kind=kind;
        }
        C3D_TexEnvSrc(env,C3D_Alpha,a.src,b.src);
        C3D_TexEnvFunc(env,C3D_Alpha,GPU_SUBTRACT);
        auto operand=[](Source value){return value.src==GPU_TEXTURE2?GPU_TEVOP_A_SRC_R:GPU_TEVOP_A_SRC_ALPHA;};
        C3D_TexEnvOpAlpha(env,operand(a),operand(b));
      } else {
        C3D_TexEnvSrc(env,C3D_Alpha,GPU_PREVIOUS,GPU_TEXTURE0);
        C3D_TexEnvFunc(env,C3D_Alpha,GPU_MODULATE);
        C3D_TexEnvOpAlpha(env,GPU_TEVOP_A_SRC_ALPHA,GPU_TEVOP_A_SRC_ALPHA);
      }
      return;
    }
  }
  PicaEquation equation;
  bool inverse_alpha=false;
  if (!pica_plan_equation(c,cycle,channel,&equation)) {
    const auto *t=c.c[cycle][channel];
    Source a=source(t[0],channel);
    if(channel && t[3]==SHADER_0 && a.src==GPU_CONSTANT &&
       pica_constant_kind(a.constant,channel,constant)==1) {
      equation={PICA_MULTIPLY,{t[1],t[2],t[2]}};
      inverse_alpha=true;
    } else unsupported("general combiner equation");
  }
  const unsigned *ids=equation.ids;
  const GPU_COMBINEFUNC functions[]={GPU_REPLACE,GPU_MODULATE,GPU_INTERPOLATE,GPU_MULTIPLY_ADD,GPU_ADD};
  GPU_COMBINEFUNC func=functions[equation.kind];
  Source s[3];
  for (unsigned i = 0; i < 3; ++i) {
    s[i] = source(ids[i], channel);
    if (s[i].src == GPU_CONSTANT) {
      s[i].constant=pica_constant_kind(s[i].constant,channel,constant);
      if (constant_kind != 99 && constant_kind != s[i].constant)
        unsupported("multiple TEV constants");
      constant_kind = s[i].constant;
    }
  }
  auto mode = channel ? C3D_Alpha : C3D_RGB;
  C3D_TexEnvSrc(env, mode, s[0].src, s[1].src, s[2].src);
  C3D_TexEnvFunc(env, mode, func);
  if (!channel)
    C3D_TexEnvOpRgb(
        env, s[0].alpha ? GPU_TEVOP_RGB_SRC_ALPHA : GPU_TEVOP_RGB_SRC_COLOR,
        s[1].alpha ? GPU_TEVOP_RGB_SRC_ALPHA : GPU_TEVOP_RGB_SRC_COLOR,
        s[2].alpha ? GPU_TEVOP_RGB_SRC_ALPHA : GPU_TEVOP_RGB_SRC_COLOR);
  else {
    auto op = [](Source value) {
      return value.src == GPU_TEXTURE2 ? GPU_TEVOP_A_SRC_R
                                       : GPU_TEVOP_A_SRC_ALPHA;
    };
    C3D_TexEnvOpAlpha(env, inverse_alpha?(s[0].src==GPU_TEXTURE2?GPU_TEVOP_A_ONE_MINUS_SRC_R:GPU_TEVOP_A_ONE_MINUS_SRC_ALPHA):op(s[0]), op(s[1]), op(s[2]));
  }
  (void)constant;
}
// The wreckage combiner adds C after (A-B)*texture alpha. Preserve both signs
// using positive/negative parts; a plain SUBTRACT would clamp away B-A.
static bool signed_debris_alpha(const float constant[4]) {
  const auto &c=active->cc;
  const auto *first=c.c[0][1],*last=c.c[1][1];
  if(!c.opt_alpha || !c.opt_2cyc ||
     first[0]!=SHADER_INPUT_1 || first[1]!=SHADER_INPUT_2 || first[2]!=SHADER_TEXEL0 || first[3]!=SHADER_0 ||
     last[0]!=SHADER_1 || last[1]!=SHADER_0 || last[2]!=SHADER_INPUT_3 || last[3]!=SHADER_COMBINED)return false;
  Source third=source(SHADER_INPUT_3,1);
  Source a=source(SHADER_INPUT_1,1);
  // The existing one-minus path already handles literal A=1 in two stages.
  if(a.src==GPU_CONSTANT && pica_constant_kind(a.constant,1,constant)==1)return false;
  return third.src!=GPU_CONSTANT || pica_constant_kind(third.constant,1,constant)!=0;
}
static void configure_signed_debris(MaterialSetup &built,const float constant[4]) {
  if(active->cc.opt_noise)unsupported("signed debris alpha with noise");
  Source a=source(SHADER_INPUT_1,1),b=source(SHADER_INPUT_2,1),add=source(SHADER_INPUT_3,1);
  Source previous={GPU_PREVIOUS,false,0},tex={GPU_TEXTURE0,false,0},buffer={GPU_PREVIOUS_BUFFER,false,0};
  auto stage=[&](unsigned index,GPU_COMBINEFUNC function,Source x,Source y,Source z) {
    auto *env=&built.env[index];
    unsigned kind=99;
    for(Source value:{x,y,z})if(value.src==GPU_CONSTANT) {
      unsigned next=pica_constant_kind(value.constant,1,constant);
      if(kind!=99 && kind!=next)unsupported("multiple signed debris constants");
      kind=next;
    }
    if(index<3)built.alpha[index]=kind;
    else if(kind!=99)unsupported("late signed debris constant");
    C3D_TexEnvSrc(env,C3D_Alpha,x.src,y.src,z.src);
    C3D_TexEnvFunc(env,C3D_Alpha,function);
    auto operand=[](Source s){return s.src==GPU_TEXTURE2?GPU_TEVOP_A_SRC_R:GPU_TEVOP_A_SRC_ALPHA;};
    C3D_TexEnvOpAlpha(env,operand(x),operand(y),operand(z));
  };
  auto difference=[&](unsigned index,Source x,Source y) {
    auto literal=[&](Source value,unsigned kind) {
      return value.src==GPU_CONSTANT && pica_constant_kind(value.constant,1,constant)==kind;
    };
    if(literal(x,1)) {
      stage(index,GPU_REPLACE,y,previous,previous);
      C3D_TexEnvOpAlpha(&built.env[index],y.src==GPU_TEXTURE2?GPU_TEVOP_A_ONE_MINUS_SRC_R:GPU_TEVOP_A_ONE_MINUS_SRC_ALPHA);
    } else if(literal(x,0) || literal(y,1))
      stage(index,GPU_REPLACE,{GPU_CONSTANT,false,0},previous,previous);
    else if(literal(y,0))stage(index,GPU_REPLACE,x,previous,previous);
    else stage(index,GPU_SUBTRACT,x,y,previous);
  };
  difference(0,a,b);                                // positive part
  stage(1,GPU_MULTIPLY_ADD,previous,tex,add);          // save positive*T+C
  difference(2,b,a);                                // negative part
  stage(3,GPU_MODULATE,previous,tex,previous);
  stage(4,GPU_SUBTRACT,buffer,previous,previous);      // saved - negative*T
  built.signed_alpha=true;
}
static unsigned byte(float v) {
  return unsigned(arm11_unorm_to_u8_asm(v));
}
static inline uint8_t u8_color(float v) {
  return static_cast<uint8_t>(byte(v));
}
// A proof from the Fast3D packer, valid only during its synchronous draw.
static bool uniform_fog_hint;
static float uniform_fog_colour[3];
extern "C" void native_pica_fog_hint(int valid,const float *colour) {
  static const bool disabled=std::getenv("EOG_DISABLE_FOG_BATCH_HINT")!=nullptr;
  uniform_fog_hint=valid && !disabled;
  if(uniform_fog_hint)memcpy(uniform_fog_colour,colour,sizeof uniform_fog_colour);
}
static bool plan_batch_fog(const float *buf,size_t stride,size_t offset,size_t count,float *colour,const float *const *refs=nullptr) {
  if(!uniform_fog_hint)return pica_plan_fog(buf,stride,offset,count,colour,refs);
  if(!count || offset+4>stride)return false;
  memcpy(colour,uniform_fog_colour,sizeof uniform_fog_colour);
  // RGB was proven by the producer; per-vertex fog factors still need checking.
  for(size_t v=0;v<count;v++)if(!__builtin_isfinite(pica_vertex_at(buf,stride,v,refs)[offset+3]))return false;
  return true;
}
static unsigned lod_rgb_hint,lod_alpha_hint,mesh_camera_lod_draws,mesh_camera_lod_hits;
static unsigned uniform_input_hint,alpha_uniform_hint,proven_input_draws,scanned_input_draws;
extern "C" void native_pica_input_hint(unsigned uniform,unsigned alpha){uniform_input_hint=uniform;alpha_uniform_hint=alpha;}

extern "C" void native_pica_lod_hint(unsigned rgb,unsigned alpha){lod_rgb_hint=rgb;lod_alpha_hint=alpha;}
static bool mesh_cache_enabled=getenv("EOG_DISABLE_GPU_MESH_CACHE")==nullptr;
struct PicaRoomRoute {
  PicaInputPlan plan{};
  bool product=false;
};
static bool room_route(const CCFeatures &c,const PicaRoomDraw &room,PicaRoomRoute &route) {
  route={};
  auto row=[&](size_t i){return room.colors[i];};
  if(c.num_inputs>=2 && (room.uniform_mask || room.lod_rgb)) {
    float first[12]{};
    for(unsigned i=0;i<room.input_count*(room.use_alpha?4u:3u);i++)
      first[i]=native_unorm8(row(0)[i]);
    if(pica_proven_inputs(c,first,0,room.uniform_mask,room.uniform_alpha,
                          room.lod_rgb,room.lod_alpha,&route.plan))return true;
  }
  // Repeated corners cannot change a uniform or scalar proof. Work on
  // unique slots, except for alpha products which are triangle-dependent.
  if(pica_choose_inputs(row,room.vertices_used,c.num_inputs,c.opt_alpha,
                        &route.plan,255,[](auto x,auto y){return x==y;}))return true;
  if(!c.opt_alpha || !c.opt_2cyc || c.num_inputs!=2)return false;
  for(unsigned i=0;i<room.count;i+=3) {
    float triangle[24];
    for(unsigned j=0;j<3;j++)for(unsigned k=0;k<8;k++)
      triangle[j*8+k]=native_unorm8(row(room.indices[i+j])[k]);
    if(!pica_alpha_product_plan(c,triangle,8,0,3,&route.plan))return false;
  }
  route.product=true;
  return true;
}
static void draw(float *buf, size_t floats, size_t triangles);
static void draw_batch(float *buf, size_t floats, size_t triangles,const PicaRoomDraw *room,const PicaRoomRoute *route) {
  DrawCost cost;
  if (!active || !in_frame)
    sysFatalError("Native PICA: draw outside frame/shader");
  const auto &c = active->cc;
  if (c.num_inputs > 3 || c.opt_grayscale || c.opt_blur)
    unsupported("material features (see graphics log)");
  size_t count = triangles * 3;
  size_t stride =
      4 + (c.opt_fog ? 4 : 0) + (c.opt_alpha ? 4 : 3) * c.num_inputs;
  for (unsigned t = 0; t < 2; ++t)
    if (c.used_textures[t])
      stride += 2 + c.clamp[t][0] + c.clamp[t][1];
  const size_t active_vcount = world_palette_active ? world_vertex_count : vertex_count;
  if ((!room && floats != stride * count) || active_vcount + count > MAX_VERTICES)
    sysFatalError("Native PICA: vertex layout/capacity");
  const float *const *refs=nullptr;
  if(!room && reference_vertices && reference_vertex_base) {
    uintptr_t begin=reinterpret_cast<uintptr_t>(reference_vertex_base),at=reinterpret_cast<uintptr_t>(buf);
    if(at>=begin && (at-begin)%(stride*sizeof(float))==0) {
      size_t offset=(at-begin)/(stride*sizeof(float));
      if(offset<=reference_vertex_count && count<=reference_vertex_count-offset)refs=reference_vertices+offset;
    }
  }
  auto vertex=[&](size_t i){return pica_vertex_at(buf,stride,i,refs);};
  if(reticle_scope && stereo_active && count){
   float x0=1.e9f,x1=-1.e9f,y0=1.e9f,y1=-1.e9f;
   for(size_t i=0;i<count;i++){const float *v=vertex(i);if(v[3]>0){
    x0=std::min(x0,v[0]/v[3]);x1=std::max(x1,v[0]/v[3]);
    y0=std::min(y0,v[1]/v[3]);y1=std::max(y1,v[1]/v[3]);
   }}
   if(x0<=x1 && y0<=y1){
    reticle_x=last_viewport[0]+((x0+x1)*.25f+.5f)*last_viewport[2];
    reticle_y=last_viewport[1]+(.5f-(y0+y1)*.25f)*last_viewport[3];reticle_seen=true;
   }
  }
  const unsigned channels = c.opt_alpha ? 4 : 3;
  const size_t input_offset = stride - channels * c.num_inputs;
  float fog_color[3] = {0, 0, 0};
  const size_t fog_offset = input_offset - (c.opt_fog ? 4 : 0);
  const uint64_t *draw_ids=nullptr;
  static const bool reuse_enabled=getenv("EOG_DISABLE_VERTEX_REUSE")==nullptr;
  // Split draws keep the original producer base. Integer range checks avoid
  // subtracting unrelated pointers for callers that do not provide IDs.
  if(!room && reuse_enabled && source_vertex_ids && source_vertex_base) {
    uintptr_t begin=reinterpret_cast<uintptr_t>(source_vertex_base),at=reinterpret_cast<uintptr_t>(buf);
    if(at>=begin && (at-begin)%(stride*sizeof(float))==0) {
      size_t offset=(at-begin)/(stride*sizeof(float));
      if(offset<=source_vertex_count && count<=source_vertex_count-offset)draw_ids=source_vertex_ids+offset;
    }
  }
  static const bool indexed_enabled=getenv("EOG_DISABLE_GPU_INDICES")==nullptr;
  // CPU background rasterization regressed on hardware with indexed draws.
  // Keep the original ordered array path for CPU clip coordinates; sharing
  // remains enabled only for model-space GPU submissions.
  bool indexed=indexed_enabled && gpu_world && !watch_scope && !c.opt_noise && draw_ids && world_indices &&
      world_index_count+count<=MAX_VERTICES && !(sharp_depth.test && sharp_depth.bias>0);
  if(room)indexed=!room->clip_space;
  size_t first_index=world_index_count,unique_count=0;
  bool cacheable=mesh_cache_enabled && gpu_world && !world_palette_active && !refs && !indexed && !watch_scope && !c.opt_noise &&
      !(sharp_depth.test && sharp_depth.bias>0);
  PicaMeshCache::Key mesh_key={active->id0,active->id1,unsigned(count),unsigned(stride),c.opt_fog?unsigned(fog_offset):~0u,{}};
  bool retainable=retained_token && indexed && gpu_world;
  if(cacheable || retainable)for(unsigned t=0;t<2;t++)if(c.used_textures[t]) {
    auto *tex=texture(t);if(!tex->ready){cacheable=false;retainable=false;}
    mesh_key.dimensions[t*4]=tex->width;mesh_key.dimensions[t*4+1]=tex->height;
    mesh_key.dimensions[t*4+2]=tex->gpu.width;mesh_key.dimensions[t*4+3]=tex->gpu.height;
  }
  unsigned lod_at=~0u;PicaInputPlan lod_plan={};
  bool camera_lod=gpu_world && !refs && !indexed && pica_plan_lod_inputs(buf,stride,input_offset,count,c.num_inputs,c.opt_alpha,
      lod_rgb_hint,lod_alpha_hint,&lod_plan,&lod_at) &&
      pica_lod_route_supported(c,lod_plan,buf,input_offset,c.opt_alpha);
  if(camera_lod){mesh_key.lod=lod_at;mesh_key.lod_alpha=c.opt_alpha && lod_alpha_hint;}
  uint32_t mesh_hash=0;
  auto *cached=cacheable?mesh_cache.find(mesh_key,buf,mesh_hash):nullptr;
  if(camera_lod){mesh_camera_lod_draws++;if(cached)mesh_camera_lod_hits++;}
  PicaInputPlan proven_plan={};
  bool proven=!room && (!gpu_world || refs || indexed) && c.num_inputs>=2 && (uniform_input_hint || lod_rgb_hint) &&
    pica_proven_inputs(c,vertex(0),input_offset,uniform_input_hint,alpha_uniform_hint,lod_rgb_hint,lod_alpha_hint,&proven_plan);
  if(!room && c.num_inputs>=2){if(proven)proven_input_draws++;else scanned_input_draws++;}
  const u64 planning_start=measure_frame?svcGetSystemTick():0;
  bool mapped=false,alpha_product=false;
  if(room) {
    inputs=route->plan;
    alpha_product=route->product;
    if(c.opt_fog)memcpy(fog_color,room->fog_color,sizeof fog_color);
    mapped=true;
  }else if(cached) {
    inputs=cached->inputs;alpha_product=cached->alpha_product;
    memcpy(fog_color,cached->fog_colour,sizeof fog_color);mapped=true;
  }else {
    if(proven)inputs=proven_plan;else if(camera_lod)inputs=lod_plan;
    const bool colours_mapped=proven || camera_lod || pica_plan_inputs_view(buf,stride,input_offset,count,c.num_inputs,c.opt_alpha,&inputs,refs);
    const bool fog_mapped=!c.opt_fog || plan_batch_fog(buf,stride,fog_offset,count,fog_color,refs);
    mapped=colours_mapped && fog_mapped;
    if(!mapped && fog_mapped)
      mapped=alpha_product=pica_alpha_product_plan(c,buf,stride,input_offset,count,&inputs,refs);
  }
  if(measure_frame)planning_ticks+=svcGetSystemTick()-planning_start;
  if(!mapped) {
    if(triangles>1) {
      size_t consumed=0;
      while(consumed<triangles) {
        float *part=buf+consumed*3*stride;
        const u64 split_start=measure_frame?svcGetSystemTick():0;
        size_t span=pica_batch_prefix(part,stride,input_offset,triangles-consumed,c.num_inputs,c.opt_alpha,c.opt_fog,refs?refs+consumed*3:nullptr);
        if(measure_frame)planning_ticks+=svcGetSystemTick()-split_start;
        if(!span)span=1; // Single-triangle validation below reports its inputs.
        draw(part,span*3*stride,span);consumed+=span;
      }
      return;
    }
    for(unsigned input=0;input<(unsigned)c.num_inputs;++input)
      for(unsigned v=0;v<3;++v) {
        const float *p=vertex(v)+input_offset+input*channels;
        sysLogPrintf(0,"Unmapped input %u vertex%u RGBA %.6f %.6f %.6f %.6f",input,v,
                     (double)p[0],(double)p[1],(double)p[2],c.opt_alpha?(double)p[3]:1.0);
      }
    unsupported("single-triangle color/fog layout");
  }
  PicaNoisePlan noise={};
  if(c.opt_noise && !pica_plan_noise(c,inputs.scalar>=0,&noise))
    unsupported("noise texture/stage capacity");
  float constant[4] = {1, 1, 1, 1};
  if(room && inputs.constant>=0) {
    for(unsigned k=0;k<channels;k++)
      constant[k]=native_unorm8(room->colors[0][inputs.constant*channels+k]);
  }else if (inputs.constant >= 0)
    memcpy(constant, vertex(0) + input_offset + inputs.constant * channels,
           channels * sizeof(float));
  if (!room && !active->colors_logged) {
    active->colors_logged = true;
    sysLogPrintf(2,"PICA color plan %llx/%x: primary=%d constant=%d scalar=%d fogRGB=%.3f,%.3f,%.3f",
                 (unsigned long long)active->id0,active->id1,inputs.primary,
                 inputs.constant,inputs.scalar,(double)fog_color[0],
                 (double)fog_color[1],(double)fog_color[2]);
    for (unsigned input=0; input<(unsigned)c.num_inputs; ++input) {
      const float *sample=vertex(0)+input_offset+input*channels;
      sysLogPrintf(2,"  input%u RGBA=%.3f,%.3f,%.3f,%.3f",input,
                   (double)sample[0],(double)sample[1],(double)sample[2],
                   c.opt_alpha?(double)sample[3]:1.0);
    }
    if(c.opt_fog) {
      float low=1.f,high=0.f;
      for(size_t v=0;v<count;++v) {
        float factor=vertex(v)[fog_offset+3];
        low=std::min(low,factor); high=std::max(high,factor);
      }
      sysLogPrintf(2,"  fog factor range=%.3f..%.3f",(double)low,(double)high);
    }
  }
  // Bind/validate textures and their padded dimensions once per batch.
  // GPU dimensions are powers of two, so multiplication by their exact
  // reciprocal preserves the old division result without per-vertex divides.
  Texture *draw_textures[2]={nullptr,nullptr};
  float inv_width[2]={},inv_height[2]={};
  for(unsigned t=0;t<2;t++)if(c.used_textures[t]) {
    draw_textures[t]=texture(t);
    if(!draw_textures[t]->ready)sysFatalError("Native PICA: uninitialized texture");
    draw_textures[t]->last_used_frame=frame_count;
#ifdef __3DS__
    if(vram_cache_enabled() && !draw_textures[t]->in_vram)
      pending_vram_queue.enqueue(selected[t],draw_textures[t]->vram_queued);
#endif
    ensure_texture_lods(draw_textures[t]);
    unsigned forced=std::min(texture_lod_level,draw_textures[t]->levels);
    unsigned maximum=forced?forced:draw_textures[t]->requested_mips && mip_filter!=MIPMAP_DISABLED?draw_textures[t]->levels:0;
    if(draw_textures[t]->gpu.minLevel!=forced || draw_textures[t]->gpu.maxLevel!=maximum) {flush_draw();apply_sampler(draw_textures[t]);}
    inv_width[t]=1.f/draw_textures[t]->gpu.width;
    inv_height[t]=1.f/draw_textures[t]->gpu.height;
  }
  ++texture_lod_draws[texture_lod_level];
  const uint64_t *attribute_ids=nullptr;
  static const bool attribute_reuse=getenv("EOG_DISABLE_STATIC_ATTRIBUTES")==nullptr;
  if(!room && attribute_reuse && !world_palette_active && (!gpu_world || refs) && !watch_scope && !c.opt_noise && !alpha_product && attribute_source_ids && attribute_source_base) {
    uintptr_t begin=reinterpret_cast<uintptr_t>(attribute_source_base),at=reinterpret_cast<uintptr_t>(buf);
    if(at>=begin && (at-begin)%(stride*sizeof(float))==0) {
      size_t offset=(at-begin)/(stride*sizeof(float));
      if(offset<=attribute_source_count && count<=attribute_source_count-offset)attribute_ids=attribute_source_ids+offset;
    }
  }
  uint32_t attribute_context=0;
  if(attribute_ids) {
    PicaStaticAttributes<Vertex>::Context key;memset(&key,0,sizeof key);
    key.shader=active->id0;key.flags=active->id1;
    int plan[]={inputs.primary,inputs.constant,inputs.scalar,inputs.scalar_alpha,inputs.primary_alpha,inputs.primary_fixed_alpha,int(inputs.zero_third)};
    for(unsigned i=0;i<7;i++)key.plan[i]=plan[i];
    key.lod_rgb=lod_rgb_hint;key.lod_alpha=lod_alpha_hint;
    for(unsigned t=0;t<2;t++)if(draw_textures[t]) {
      auto *tex=draw_textures[t];key.dimensions[t*4]=tex->width;key.dimensions[t*4+1]=tex->height;
      key.dimensions[t*4+2]=tex->gpu.width;key.dimensions[t*4+3]=tex->gpu.height;
    }
    attribute_context=static_attributes.context(key);
  }
  PicaRetainedMesh::Key retained_key={retained_token,draw_ids?unsigned(draw_ids-source_vertex_ids):0,mesh_key,inputs,alpha_product,world_lit_active};
  retainable=retainable && !alpha_product;
  auto *retained=retainable?retained_meshes.find(retained_key,retained_stream_enabled()):nullptr;
  if(retained) {
    for(unsigned i=0;i<retained->vertices;i++) {
      const float *p=vertex(retained->corners[i]);auto &v=retained->gpu[i];
      v.pos[3]=int16_t(world_palette_row);
      if(c.opt_fog)v.uv2[1]=s16_uv2(pica_lookup_t(pica_ramp_coordinate(p[fog_offset+3])));
      const float *col=p+input_offset;
      if(!world_lit_active && c.num_inputs) {
        const float *pc=col+inputs.primary*channels;
        v.color[0]=u8_color(pc[0]);v.color[1]=u8_color(pc[1]);v.color[2]=u8_color(pc[2]);
        if(c.opt_alpha)v.color[3]=u8_color(pc[3]);
      }
      if(c.opt_alpha) {
        int alpha=inputs.primary_alpha>=0?inputs.primary_alpha:inputs.primary;
        if(alpha>=0)v.color[3]=u8_color(col[alpha*channels+3]);
      }
      if(inputs.scalar>=0)v.uv2[0]=s16_uv2(pica_ramp_coordinate(col[inputs.scalar*channels]));
    }
    retained_meshes.dirty(*retained);
  }
  if(room) {
    auto attributes=[&](auto &v,unsigned i) {
      memcpy(v.uv,room->vertices[i].uv,sizeof v.uv);
      v.uv2[0]=v.uv2[1]=0;
      const uint8_t *color=room->colors[i];
      memset(v.color,255,sizeof v.color);
      if(c.num_inputs) {
        memcpy(v.color,color+inputs.primary*channels,channels);
        if(c.opt_alpha && inputs.primary_alpha>=0)
          v.color[3]=color[inputs.primary_alpha*channels+3];
        if(alpha_product)v.color[3]=u8_color(native_unorm8(color[3])*native_unorm8(color[7]));
        if(inputs.scalar>=0)
          v.uv2[0]=s16_uv2(pica_ramp_coordinate(native_unorm8(color[inputs.scalar*channels])));
      }
      for(unsigned t=0;t<2;t++)if(c.used_textures[t]) {
        const Texture *tex=draw_textures[t];
        v.uv[t][0]=pica_texture_scaled(v.uv[t][0],tex->width,inv_width[t]);
        v.uv[t][1]=1.f-pica_texture_scaled(v.uv[t][1],tex->height,inv_height[t]);
      }
      if(c.opt_fog)v.uv2[1]=s16_uv2(pica_lookup_t(pica_ramp_coordinate(room->fog[i])));
    };
    if(room->clip_space) {
      for(unsigned i=0;i<count;i++) {
        unsigned src=room->indices[i];
        auto &v=vertices[vertex_count+i];
        memcpy(v.pos,room->clip[src],sizeof v.pos);
        v.pos[2]=(v.pos[2]-v.pos[3])*.5f;
        attributes(v,src);
      }
    }else {
      unique_count=room->vertices_used;
      for(unsigned i=0;i<unique_count;i++) {
        auto &v=world_vertices[world_vertex_count+i];
        memcpy(v.pos,room->vertices[i].pos,sizeof v.pos);
        v.pos[3]=int16_t(world_palette_row);
        attributes(v,i);
      }
      for(unsigned i=0;i<count;i++)world_indices[first_index+i]=uint16_t(world_vertex_count+room->indices[i]);
      indexed_saved+=count-unique_count;
    }
  }else if(!cached && !retained) {
    if(world_palette_active) {
      for (size_t i = 0; i < count; ++i) {
        const float *p = vertex(i);
        WorldVertex &v = world_vertices[world_vertex_count + (indexed?unique_count:i)];
        uint64_t source_id=draw_ids?draw_ids[i]:0;
        ConvertedVertexSlot *slot=source_id?&converted_slots[(source_id-1)&127]:nullptr;
        if(slot && slot->id==source_id && slot->index>=world_vertex_count && slot->index<world_vertex_count+(indexed?unique_count:i)) {
          if(indexed){world_indices[first_index+i]=slot->index;indexed_saved++;}
          else v=world_vertices[slot->index];
          ++converted_reused;continue;
        }
        size_t output_vertex=world_vertex_count+(indexed?unique_count++:i);
        if(indexed)world_indices[first_index+i]=output_vertex;
        if(slot){slot->id=source_id;slot->index=output_vertex;}
        ++converted_built;
        v.pos[0]=s16_pos(p[0]);
        v.pos[1]=s16_pos(p[1]);
        v.pos[2]=s16_pos(p[2]);
        v.pos[3]=int16_t(world_palette_row);
        p += 4;
        v.uv[0][0]=v.uv[0][1]=v.uv[1][0]=v.uv[1][1]=0.f;
        v.uv2[0]=v.uv2[1]=0;
        for (unsigned t = 0; t < 2; ++t)
          if (c.used_textures[t]) {
            float u = *p++, vv = *p++;
            if (c.clamp[t][0])
              u = std::clamp(u, 0.f, *p++);
            if (c.clamp[t][1])
              vv = std::clamp(vv, 0.f, *p++);
            Texture *tex=draw_textures[t];
            v.uv[t][0] = pica_texture_scaled(u,tex->width,inv_width[t]);
            v.uv[t][1] = 1.f-pica_texture_scaled(vv,tex->height,inv_height[t]);
          }
        if (c.opt_fog) {
          v.uv2[1] = s16_uv2(pica_lookup_t(pica_ramp_coordinate(p[3])));
          p += 4;
        }
        v.color[0]=v.color[1]=v.color[2]=v.color[3]=255;
        if (c.num_inputs) {
          const float *pc=p+inputs.primary*channels;
          v.color[0]=u8_color(pc[0]);v.color[1]=u8_color(pc[1]);v.color[2]=u8_color(pc[2]);
          if(c.opt_alpha)v.color[3]=u8_color(pc[3]);
        }
        if (c.opt_alpha && inputs.primary_alpha>=0)
          v.color[3]=u8_color(p[inputs.primary_alpha*channels+3]);
        if(alpha_product)v.color[3]=u8_color(p[3]*p[7]);
        if (inputs.scalar >= 0) {
          v.uv2[0] = s16_uv2(pica_ramp_coordinate(p[inputs.scalar * channels]));
        }
      }
    } else for (size_t i = 0; i < count; ++i) {
      const float *p = vertex(i);
      Vertex &v = vertices[vertex_count + (indexed?unique_count:i)];
      uint64_t source_id=draw_ids?draw_ids[i]:0;
      ConvertedVertexSlot *slot=source_id?&converted_slots[(source_id-1)&127]:nullptr;
      if(slot && slot->id==source_id && slot->index>=vertex_count && slot->index<vertex_count+(indexed?unique_count:i)) {
        if(indexed){world_indices[first_index+i]=slot->index;indexed_saved++;}
        else v=vertices[slot->index];
        ++converted_reused;continue;
      }
      size_t output_vertex=vertex_count+(indexed?unique_count++:i);
      if(indexed)world_indices[first_index+i]=output_vertex;
      if(slot){slot->id=source_id;slot->index=output_vertex;}
      ++converted_built;
      uint64_t attribute_id=attribute_ids?attribute_ids[i]:0;
      if(attribute_id && static_attributes.read(attribute_id,attribute_context,v)) {
        memcpy(v.pos,p,16);
        if(!gpu_world)v.pos[2]=(p[2]-p[3])*.5f;
        if(c.opt_fog)v.uv2[1]=s16_uv2(pica_lookup_t(pica_ramp_coordinate(p[fog_offset+3])));
        const float *col=p+input_offset;
        if(lod_rgb_hint&(1u<<inputs.primary)) {
          const float *pc=col+inputs.primary*channels;
          v.color[0]=u8_color(pc[0]);v.color[1]=u8_color(pc[1]);v.color[2]=u8_color(pc[2]);
        }
        if(c.opt_alpha) {
          int alpha=inputs.primary_alpha>=0?inputs.primary_alpha:inputs.primary;
          if(lod_alpha_hint&(1u<<alpha))v.color[3]=u8_color(col[alpha*channels+3]);
        }
        if(inputs.scalar>=0 && (lod_rgb_hint&(1u<<inputs.scalar)))v.uv2[0]=s16_uv2(pica_ramp_coordinate(col[inputs.scalar*channels]));
        continue;
      }
      memcpy(v.pos, p, 16);
      if(!gpu_world)v.pos[2]=(p[2]-p[3])*.5f;
      p += 4;
      v.uv[0][0]=v.uv[0][1]=v.uv[1][0]=v.uv[1][1]=0.f;
      v.uv2[0]=v.uv2[1]=0;
      for (unsigned t = 0; t < 2; ++t)
        if (c.used_textures[t]) {
          float u = *p++, vv = *p++;
          if (c.clamp[t][0])
            u = std::clamp(u, 0.f, *p++);
          if (c.clamp[t][1])
            vv = std::clamp(vv, 0.f, *p++);
          Texture *tex=draw_textures[t];
          v.uv[t][0] = pica_texture_scaled(u,tex->width,inv_width[t]);
          v.uv[t][1] = 1.f-pica_texture_scaled(vv,tex->height,inv_height[t]);
        }
      if (c.opt_fog) {
        v.uv2[1] = s16_uv2(pica_lookup_t(pica_ramp_coordinate(p[3])));
        p += 4;
      }
      if(c.opt_noise) {
        if(v.pos[3]<=0) unsupported("noise overlay behind the camera");
        float x=(v.pos[0]/v.pos[3]*.5f+.5f)*400.f;
        float y=(.5f-v.pos[1]/v.pos[3]*.5f)*240.f;
        float nu=(x+float((frame_count*73u)&255u))/256.f;
        float nv=1.f-(y+float((frame_count*151u)&255u))/256.f;
        if(noise.texture==2){v.uv2[0]=s16_uv2(nu);v.uv2[1]=s16_uv2(nv);}
        else{v.uv[noise.texture][0]=nu;v.uv[noise.texture][1]=nv;}
      }
      v.color[0]=v.color[1]=v.color[2]=v.color[3]=255;
      if (c.num_inputs) {
        const float *pc=p+inputs.primary*channels;
        v.color[0]=u8_color(pc[0]);v.color[1]=u8_color(pc[1]);v.color[2]=u8_color(pc[2]);
        if(c.opt_alpha)v.color[3]=u8_color(pc[3]);
      }
      if (c.opt_alpha && inputs.primary_alpha>=0)
        v.color[3]=u8_color(p[inputs.primary_alpha*channels+3]);
      if(alpha_product)v.color[3]=u8_color(p[3]*p[7]);
      if (inputs.scalar >= 0) {
        v.uv2[0] = s16_uv2(pica_ramp_coordinate(p[inputs.scalar * channels]));
      }
      if(attribute_id)static_attributes.write(attribute_id,attribute_context,v);
    }
  }
  if(cpu_world_hint && !gpu_world)++cpu_array_draws;
  // Stage cached model parts into the common immutable frame stream. This
  // lets adjacent compatible bones share one indexed GPU draw while each
  // vertex retains its own palette selector and live shade/fog values.
  bool streamed=retained_stream_enabled() && retainable;
  bool streamed_hit=streamed && retained;
  if(streamed && retained) {
    unique_count=retained->vertices;
    memcpy(world_vertices+world_vertex_count,retained->gpu,unique_count*sizeof(WorldVertex));
    for(size_t i=0;i<count;i++)world_indices[first_index+i]=uint16_t(world_vertex_count+retained->indices[i]);
    retained=nullptr;++retained_streamed_parts;
  }
  size_t written_count=retained?0:indexed?unique_count:count;
  if(indexed && !retained){world_index_count+=count;indexed_draws++;}
  if(retainable && !retained && !streamed_hit)retained=retained_meshes.store(retained_key,world_vertices+world_vertex_count,unique_count,world_indices+first_index,world_vertex_count);
  if(streamed && retained){retained=nullptr;++retained_streamed_parts;}
  if(cacheable && !cached)cached=mesh_cache.store(mesh_key,mesh_hash,buf,vertices+vertex_count,inputs,alpha_product,fog_color);
  ++draw_calls;if(gpu_world){++gpu_world_draws;if(world_lit_active)++gpu_world_lit_draws;}
  if(!gpu_world && !retained && frame_count%120==0)for(size_t i=0;i<written_count;++i) {
    const Vertex &v=vertices[vertex_count+i];
    if(v.color[0]>25 || v.color[1]>25 || v.color[2]>25)++bright_vertices;
    near_vertices+=v.pos[2]<-v.pos[3];far_vertices+=v.pos[2]>0;behind_vertices+=v.pos[3]<=0;
    if(v.pos[3]>0 && std::fabs(v.pos[0])<=v.pos[3] && std::fabs(v.pos[1])<=v.pos[3] && v.pos[2]>=-v.pos[3] && v.pos[2]<=0)++clip_vertices;
  }
  PicaTevKey key={active->id0,active->id1,inputs,
                 pica_constant_kind(2,0,constant),pica_constant_kind(2,1,constant)};
  MaterialSetup *setup=material_cache.find(key);
  if(setup)++material_hits;
  else {
    MaterialSetup built={};++material_builds;
    bool signed_alpha=signed_debris_alpha(constant);
    built.alpha[2]=99;
    for(unsigned i=0;i<6;++i)C3D_TexEnvInit(&built.env[i]);
    for(unsigned cycle=0;cycle<(c.opt_2cyc?2u:1u);++cycle) {
      C3D_TexEnv *env=&built.env[cycle];
      built.rgb[cycle]=built.alpha[cycle]=99;
      combiner_channel(env,cycle,0,constant,built.rgb[cycle]);
      if(c.opt_alpha && !signed_alpha)combiner_channel(env,cycle,1,constant,built.alpha[cycle]);
      else {
        C3D_TexEnvSrc(env,C3D_Alpha,GPU_PRIMARY_COLOR);
        C3D_TexEnvFunc(env,C3D_Alpha,GPU_REPLACE);
      }
    }
    if(c.opt_fog) {
      C3D_TexEnv *env=&built.env[c.opt_2cyc?2:1];
      C3D_TexEnvSrc(env,C3D_RGB,GPU_CONSTANT,GPU_PREVIOUS,GPU_TEXTURE2);
      C3D_TexEnvOpRgb(env,GPU_TEVOP_RGB_SRC_COLOR,GPU_TEVOP_RGB_SRC_COLOR,GPU_TEVOP_RGB_SRC_ALPHA);
      C3D_TexEnvFunc(env,C3D_RGB,GPU_INTERPOLATE);
      C3D_TexEnvSrc(env,C3D_Alpha,GPU_PREVIOUS);
      C3D_TexEnvFunc(env,C3D_Alpha,GPU_REPLACE);
    }
    if(signed_alpha)configure_signed_debris(built,constant);
    material_cache.put(key,built);setup=material_cache.find(key);
  }
  if(sharp_depth.test && sharp_depth.bias>0)for(size_t i=0;i+2<count;i+=3) {
    Vertex *tri=vertices+vertex_count+i;
    float offset=pica_decal_slope(tri[0].pos,tri[1].pos,tri[2].pos,last_viewport[2]*(top_wide_mode?2:1),last_viewport[3],true);
    for(unsigned j=0;j<3;j++)tri[j].pos[2]-=offset*tri[j].pos[3];
  }
  PicaDrawState state={};state.tev=key;
  for(unsigned cycle=0;cycle<(c.opt_2cyc?2u:1u);++cycle) {
    unsigned kind=setup->rgb[cycle],ak=setup->alpha[cycle];
    unsigned rgb=kind==2?byte(constant[0])|(byte(constant[1])<<8)|(byte(constant[2])<<16):kind==1?0xffffff:0;
    unsigned a=ak==2?byte(constant[3]):ak==1?255:0;
    state.colours[cycle]=rgb|(a<<24);
  }
  if(c.opt_fog)state.colours[2]=byte(fog_color[0])|(byte(fog_color[1])<<8)|(byte(fog_color[2])<<16);
  if(setup->signed_alpha) {
    unsigned kind=setup->alpha[2];
    state.colours[2]|=(kind==2?byte(constant[3]):kind==1?255u:0u)<<24;
  }
  for(unsigned t=0;t<2;t++)state.textures[t]=c.used_textures[t]?selected[t]:0;
  const size_t base_vertex=world_palette_active?world_vertex_count:vertex_count;
  if(!cached && !retained && pending_indexed==indexed && pending_draw.extendable(state,indexed?first_index:base_vertex)) {
    pending_draw.count+=count;++merged_draws;
    if(world_palette_active)world_vertex_count+=written_count;
    else vertex_count+=written_count;
    triangle_count+=triangles;return;
  }
  flush_draw();
  if(!c.opt_noise && tev_valid && pica_tev_same(key,tev_key))++tev_reuses;
  else {
    ++tev_configs;C3D_TexEnvBufUpdate(C3D_Both,0);
    if(setup->signed_alpha)C3D_TexEnvBufUpdate(C3D_Alpha,1u<<1);
    for(unsigned i=0;i<6;i++)C3D_SetTexEnv(i,&setup->env[i]);
    tev_key=key;tev_valid=!c.opt_noise;
  }
  for(unsigned cycle=0;cycle<(c.opt_2cyc?2u:1u);++cycle)
    C3D_TexEnvColor(C3D_GetTexEnv(cycle),state.colours[cycle]);
  if(c.opt_fog)C3D_TexEnvColor(C3D_GetTexEnv(c.opt_2cyc?2:1),state.colours[2]);
  else if(setup->signed_alpha)C3D_TexEnvColor(C3D_GetTexEnv(2),state.colours[2]);
  if(c.opt_noise) {
    const GPU_TEVSRC samples[]={GPU_TEXTURE0,GPU_TEXTURE1,GPU_TEXTURE2};
    // Store the fully combined alpha, never merely the vertex alpha. This
    // handles watch glyph textures and fades with the same path.
    C3D_TexEnvBufUpdate(C3D_Alpha,1u<<(noise.first-1));
    for(int stage=noise.first;stage<noise.last;++stage) {
      C3D_TexEnv *env=C3D_GetTexEnv(stage);
      C3D_TexEnvSrc(env,C3D_Alpha,GPU_PREVIOUS,samples[noise.texture]);
      C3D_TexEnvFunc(env,C3D_Alpha,stage==noise.first?GPU_SUBTRACT:GPU_REPLACE);
      C3D_TexEnvScale(env,C3D_Alpha,GPU_TEVSCALE_4);
    }
    C3D_TexEnv *env=C3D_GetTexEnv(noise.last);
    C3D_TexEnvSrc(env,C3D_Alpha,GPU_PREVIOUS,GPU_PREVIOUS_BUFFER);
    C3D_TexEnvFunc(env,C3D_Alpha,GPU_MODULATE);
    bind_tex(noise.texture,&noise_samples[noise.scales-2]);
  }
  C3D_AlphaTest(c.opt_texture_edge || c.opt_alpha_threshold, GPU_GREATER,
                c.opt_texture_edge ? 127 : 0);
  for (unsigned t = 0; t < 2; ++t)
    if (c.used_textures[t])
      bind_tex(t, active_tex(texture(t)));
  if (inputs.scalar >= 0 || c.opt_fog)
    bind_tex(2, scalar_ramp_tex());
  if(retained) {
    C3D_SetBufInfo(&retained->buffer);pending_draw.begin(state,0,count);
    pending_indexed=true;pending_elements=retained->indices;flush_draw();
    C3D_SetBufInfo(world_palette_active?&world_buffer:&top_buffer);
  }else if(cached) {
    // Prior draws were flushed above before changing the GPU buffer base.
    C3D_SetBufInfo(&cached->buffer);pending_draw.begin(state,0,count);flush_draw();
    C3D_SetBufInfo(world_palette_active?&world_buffer:&top_buffer);
  }else {pending_draw.begin(state,indexed?first_index:base_vertex,count);pending_indexed=indexed;}
  if(world_palette_active)world_vertex_count += written_count;
  else vertex_count += written_count;
  triangle_count += triangles;
}
static void draw(float *buf, size_t floats, size_t triangles) {
  draw_batch(buf,floats,triangles,nullptr,nullptr);
}
extern "C" int native_pica_room_draw(const PicaRoomDraw *room) {
  static const bool enabled=getenv("EOG_DISABLE_GPU_INDICES")==nullptr &&
      getenv("EOG_DISABLE_VERTEX_REUSE")==nullptr;
  if(!enabled || !active || !in_frame || watch_scope || reticle_scope ||
     retained_token || (sharp_depth.test && sharp_depth.bias>0) ||
     !room || !room->count || room->count>192 || room->count%3 ||
     !room->vertices_used || room->vertices_used>32 || room->vertices_used>room->count)return 0;
  if(room->clip_space) {
    if(gpu_world || !vertices || vertex_count+room->count>MAX_VERTICES)return 0;
  }else if(!gpu_world || !world_palette_active || !world_vertices || !world_indices ||
           world_index_count+room->count>MAX_VERTICES || world_vertex_count+room->count>MAX_VERTICES)return 0;
  const auto &c=active->cc;
  if(c.opt_noise || c.opt_grayscale || c.opt_blur || c.num_inputs>3 ||
     unsigned(c.num_inputs)!=room->input_count || (!room->clip_space && world_lit_active!=room->lit) ||
     c.opt_alpha!=room->use_alpha || c.opt_fog!=room->use_fog ||
     (unsigned(c.used_textures[0]) | (unsigned(c.used_textures[1])<<1))!=room->texture_mask)return 0;
  for(unsigned i=0;i<room->count;i++)if(room->indices[i]>=room->vertices_used)return 0;
  PicaRoomRoute route;
  if(room_route(c,*room,route)) {
    draw_batch(nullptr,0,room->count/3,room,&route);
    return 1;
  }
  // A changing constant may force per-triangle plans. Validate every part
  // before submitting any part so a fallback never draws the same face twice.
  if(room->count<=3)return 0;
  static PicaRoomRoute routes[64];
  PicaRoomDraw part{};
  part.clip_space=room->clip_space;
  part.input_count=room->input_count;
  part.texture_mask=room->texture_mask;
  part.use_alpha=room->use_alpha;part.use_fog=room->use_fog;part.lit=room->lit;
  memcpy(part.fog_color,room->fog_color,sizeof part.fog_color);
  part.vertices_used=part.count=3;
  auto slice=[&](unsigned at){
    for(unsigned j=0;j<3;j++) {
      unsigned src=room->indices[at+j];
      part.indices[j]=j;
      part.vertices[j]=room->vertices[src];
      if(part.clip_space)memcpy(part.clip[j],room->clip[src],sizeof part.clip[j]);
      part.fog[j]=room->fog[src];
      memcpy(part.colors[j],room->colors[src],sizeof part.colors[j]);
    }
  };
  for(unsigned i=0;i<room->count;i+=3) {
    slice(i);
    if(!room_route(c,part,routes[i/3]))return 0;
  }
  for(unsigned i=0;i<room->count;i+=3) {
    slice(i);
    draw_batch(nullptr,0,1,&part,&routes[i/3]);
  }
  return 1;
}
/* This operation is always outside a C3D frame. Output replacement waits
 * for the previous GPU transfer before any old framebuffer is freed. Keep
 * both old eyes intact until both new allocations have succeeded. */
static void invalidate_stereo_depth(){depth_frame.usable=false;prev_depth_snapshot.frame.usable=false;prev_depth_snapshot.pending=false;auto_convergence.reset();aim_depth.reset();world_convergence=native_stereo_options::convergence(native_setting_stereo_convergence());reticle_shift=0;}
static void discard_stereo_snapshot(){depth_frame.usable=false;prev_depth_snapshot.frame.usable=false;prev_depth_snapshot.pending=false;}
static bool configure_top_samples(int scale,bool fast_color=false,bool wide=false) {
  if(wide)scale=1;
  discard_stereo_snapshot();
#ifdef __3DS__
  if (vram_stats.live_count > 0 || !retired_vram[0].empty() || !retired_vram[1].empty()) {
    if (target && target->linked)
      C3D_RenderTargetSetOutput(target, target->screen, target->side, target->transferFlags);
    vram_evict_all();
  }
#endif
  const GPU_COLORBUF fmt=fast_color?GPU_RB_RGB565:GPU_RB_RGBA8;
  const GPU_DEPTHBUF depth_fmt=wide?GPU_RB_DEPTH16:GPU_RB_DEPTH24_STENCIL8;
  C3D_RenderTarget *left=C3D_RenderTargetCreate(240*scale,wide?800:400,fmt,depth_fmt);
  if(!left)return false;
  C3D_RenderTarget *right=wide?nullptr:C3D_RenderTargetCreate(240*scale,400,fmt,GPU_RB_DEPTH24_STENCIL8);
  if(!wide && !right){C3D_RenderTargetDelete(left);return false;}
#ifdef __3DS__
  gfxSetWide(wide);
  if(!wide)gfxSet3D(true);
#endif
  const unsigned flags=(top_output_flags&~GX_TRANSFER_IN_FORMAT(7))|
    GX_TRANSFER_IN_FORMAT(fast_color?GX_TRANSFER_FMT_RGB565:GX_TRANSFER_FMT_RGBA8)|
    GX_TRANSFER_SCALING(scale==2?GX_TRANSFER_SCALE_X:GX_TRANSFER_SCALE_NO);
  C3D_RenderTargetSetOutput(left,GFX_TOP,GFX_LEFT,flags);
  if(right)C3D_RenderTargetSetOutput(right,GFX_TOP,GFX_RIGHT,flags);
  if(target)C3D_RenderTargetDelete(target);
  if(right_target)C3D_RenderTargetDelete(right_target);
  target=left;right_target=right;top_sample_scale=scale;top_fast_color=fast_color;top_wide_mode=wide;
  sysLogPrintf(2,"Top output: %s (%s); renders %dx%d -> %dx240",wide?"native 800x240 wide":scale==2?"3DS 2x hardware downsample":"off",fast_color?"RGB565":"RGBA8",wide?800:400,240*scale,wide?800:400);
  return true;
}
#include "pica_sharpness.h"
static int active_edge_aa(){
  if(native_setting_aa()==NATIVE_AA_DCAA)return NATIVE_EDGE_AA_DCAA;
#ifdef __3DS__
  return 0;
#else
  return native_setting_edge_aa();
#endif
}
static void update_sharp_targets(int samples,int strength,bool fast_color=false,bool wide=false) {
  if(wide)samples=1;
  post_vignette=native_setting_vignette();post_vignette_mode=native_setting_vignette_mode();post_bloom=native_setting_bloom();post_grain=native_setting_grain();post_edge_aa=active_edge_aa();
  const bool need_edge_aa=edge_aa_needs_target(post_edge_aa);
  const bool have_edge_aa=edge_aa_mid_rt!=nullptr;
  bool wanted=strength || post_vignette || post_bloom || post_grain || post_edge_aa || native_stereo_options::ghost(native_setting_stereo_ghost_contrast(),native_setting_stereo_black_floor()).active;
  if(wanted==sharp_enabled && need_edge_aa==have_edge_aa && samples==top_sample_scale && fast_color==top_fast_color && wide==top_wide_mode){sharp_strength=strength;return;}
  if(!wanted && !sharp_enabled)return; // AA-only path remains unchanged.
  // Rebuild the small watch target last too. Keeping it in the middle of
  // either VRAM bank leaves holes too small for a padded scene surface.
  watch_end_output();
  if(watch_target){C3D_RenderTargetDelete(watch_target);watch_target=nullptr;}
  sharp_release_targets();
  vram_evict_all();
  if(wanted && sharp_create_targets(samples,fast_color,wide,need_edge_aa)) {
    watch_target=C3D_RenderTargetCreate(240,320,GPU_RB_RGBA8,GPU_RB_DEPTH16);
    if(watch_target) {
    sharp_strength=strength;sysLogPrintf(2,"Sharpness enabled: strength=%d edge_aa=%d samples=%d wide=%d (%s)",strength,post_edge_aa,samples,wide?1:0,fast_color?"RGB565":"RGB8");return;
    }
  }
  sharp_release_targets();native_setting_set_stereo_ghost_contrast(100);native_setting_set_stereo_black_floor(0);native_setting_set_sharpness(0);native_setting_set_vignette(0);native_setting_set_bloom(0);native_setting_set_grain(0);if(native_setting_aa()==NATIVE_AA_DCAA)native_setting_set_aa(NATIVE_AA_OFF);native_setting_set_edge_aa(0);sharp_strength=post_vignette=post_bloom=post_grain=post_edge_aa=0;
  if(!configure_top_samples(samples,fast_color,wide)) {
    if(!wide || !configure_top_samples(samples,fast_color,false)) {
      if(samples==1 || !configure_top_samples(1,fast_color,false)) {
        if(!fast_color || !configure_top_samples(1,false,false))sysFatalError("Native PICA: cannot restore screen targets");
        native_setting_set_fast_color(0);
      }
      if(native_setting_aa()==NATIVE_AA_SUPERSAMPLING)native_setting_set_aa(top_sample_scale==2?NATIVE_AA_SUPERSAMPLING:NATIVE_AA_OFF);
    }
    if(!top_wide_mode && wide)native_setting_set_wide_mode(0);
  }
  watch_target=C3D_RenderTargetCreate(240,320,GPU_RB_RGBA8,GPU_RB_DEPTH16);
  if(!watch_target)sysFatalError("Native PICA: cannot restore watch target");
  sysLogPrintf(2,"Sharpness off: normal output restored%s",strength?" (insufficient VRAM for filter)":"");
}
/* Flush and queue a tiled depth copy before hands/HUD can overwrite it.
 * The next normal FrameBegin completes it; no extra wait or GPU readback fence. */
static void queue_stereo_depth(){
 if((!native_setting_stereo_auto() && native_setting_stereo_crosshair_hud()) || depth_copied || !stereo_active || frontend_ui || !depth_frame.usable || !depth_copy)return;
#ifdef __3DS__
 u32 *cmd_buf = nullptr;
 u32 cmd_size = 0, cmd_offset = 0;
 GPUCMD_GetBuffer(&cmd_buf, &cmd_size, &cmd_offset);
 if(cmd_size && cmd_offset + 1024 >= cmd_size) {
  depth_frame.usable = false;
  return;
 }
#endif
 unsigned bytes=depth_frame.width*depth_frame.height*4;
 if(!bytes || bytes>DEPTH_COPY_CAPACITY){depth_frame.usable=false;return;}
#ifdef __3DS__
 if(deferred_recording) {
  if(!deferred_queue.can_push(2)) {
   exit_deferred_to_sync();
  } else {
   C3Di_UpdateContext();
   u32 *list=nullptr;u32 words=0;
   if(C3Di_SplitFrame(&list,&words) && list && words) {
    const unsigned slot=frame_ring.current();
    const u32 end_word=u32((list+words)-deferred_cmdbuf[slot]);
    if(end_word>deferred_words_used)deferred_words_used=end_word;
    deferred_queue.push_cmdlist(list,words);
   }
   deferred_queue.push_copy_depth(depth_frame.target->frameBuf.depthBuf,bytes);
   depth_frame.pixels=depth_copy;depth_frame.bytes=bytes;depth_copied=true;
   return;
  }
 }
 if(stereo_replay_active) {
  if(stereo_replay_count+2>=MAX_STEREO_REPLAY_OPS)finish_stereo_replay();
  else close_stereo_segment(true);
 } else {
  flush_pending_buffers();
  C3D_FrameSplit(GX_CMDLIST_FLUSH);
 }
#else
 flush_pending_buffers();
 C3D_FrameSplit(GX_CMDLIST_FLUSH);
#endif
 unsigned dim=GX_BUFFER_DIM(240*8*2/16,0);
 if(R_FAILED(GX_TextureCopy(static_cast<u32 *>(depth_frame.target->frameBuf.depthBuf),dim,depth_copy,dim,bytes,BIT(3)))){
  depth_frame.usable=false;return;
 }
 depth_frame.pixels=depth_copy;depth_frame.bytes=bytes;depth_copied=true;
}
static uint32_t read_stereo_packed(const StereoDepthFrame &f,float x,float y){
 if(!f.target || !f.width || !f.height || x<0 || x>1 || y<0 || y>1)return 0;
 auto *buffer=f.pixels?f.pixels:static_cast<const uint32_t *>(f.target->frameBuf.depthBuf);
 if(!buffer)return 0;
 float nx=x*2-1,ny=1-y*2;
 const auto &r0=f.tilt.r[0],&r1=f.tilt.r[1];
 float rx=r0.x*nx+r0.y*ny+r0.w,ry=r1.x*nx+r1.y*ny+r1.w;
 int px=int(f.viewport[1]*f.samples+(rx*.5f+.5f)*f.viewport[3]*f.samples);
 int py=int(400-f.viewport[0]-f.viewport[2]+(ry*.5f+.5f)*f.viewport[2]);
 py=f.height-1-py;
 if(px<0 || py<0 || unsigned(px)>=f.width || unsigned(py)>=f.height)return 0;
 return buffer[native_stereo::tiled_index(px,py,f.width)];
}
static float read_stereo_depth(const StereoDepthFrame &f,float x,float y){
 return f.projection.distance(read_stereo_packed(f,x,y),f.scale,f.bias);
}
static u64 stereo_last_tick;
static void apply_stereo_depth_snapshot(StereoDepthFrame &f,bool copied,bool r_seen,float rx,float ry,bool w_seen,bool s_active,bool ui,float seconds){
 const int automatic=native_setting_stereo_auto(),manual_percent=native_setting_stereo_convergence(),comfort=native_setting_stereo_comfort();
 static int last_auto=-1,last_manual=-1,last_comfort=999;
 if(automatic!=last_auto || manual_percent!=last_manual || comfort!=last_comfort){
  invalidate_stereo_depth();last_auto=automatic;last_manual=manual_percent;last_comfort=comfort;
 }
 const float manual=native_stereo_options::convergence(manual_percent);
 if(!automatic)world_convergence=manual;
 const bool dynamic_reticle=!native_setting_stereo_crosshair_hud();
 if(!s_active || ui || !target){invalidate_stereo_depth();return;}
 if(w_seen){f.usable=false;aim_depth.reset();reticle_shift=0;return;}
 // A missing world frame preserves convergence/aim history as in rt64-3ds.
 if(!r_seen || !dynamic_reticle)aim_depth.reset();
 if(!f.usable || f.target!=target || !copied || !f.pixels){
  reticle_shift=r_seen && dynamic_reticle?aim_depth.shift(world_convergence,stereo_slider):0;return;
 }
 if(R_FAILED(GSPGPU_InvalidateDataCache(f.pixels,f.bytes))){f.usable=false;return;}
 auto canonical=[&](float x,float y){return f.projection.canonical(read_stereo_packed(f,x,y),f.scale,f.bias);};
 if(automatic){
  float zp=native_stereo::near_depth(canonical,f.viewport[2],f.viewport[3]);
  float near=f.projection.distance_from_canonical(zp);
  world_convergence=auto_convergence.update(near,stereo_slider,seconds,f.projection.near_plane(),manual,comfort);
 }
 if(r_seen && dynamic_reticle){
  auto read=[&](float x,float y){return read_stereo_depth(f,(x-f.viewport[0])/f.viewport[2],(y-f.viewport[1])/f.viewport[3]);};
  aim_depth.sample(read,rx,ry,float(f.viewport[2]),f.slider,f.convergence,seconds);
 }
 reticle_shift=r_seen && dynamic_reticle?aim_depth.shift(world_convergence,stereo_slider):0;
 f.usable=false;
}
static void update_stereo_depth(float seconds){
 apply_stereo_depth_snapshot(depth_frame,depth_copied,reticle_seen,reticle_x,reticle_y,watch_seen,stereo_active,frontend_ui,seconds);
}
static void consume_prev_stereo_depth(float seconds){
 if(!prev_depth_snapshot.pending)return;
 auto &s=prev_depth_snapshot;
 apply_stereo_depth_snapshot(s.frame,s.copied,s.reticle_seen,s.reticle_x,s.reticle_y,s.watch_seen,s.stereo_active,s.frontend_ui,seconds);
 s.pending=false;
}
#ifdef __3DS__
static void deferred_split() {
  C3Di_UpdateContext();
  u32 *list = nullptr;
  u32 words = 0;
  if (!C3Di_SplitFrame(&list, &words) || !list || !words)
    return;
  const unsigned slot = frame_ring.current();
  const u32 end_word = u32((list + words) - deferred_cmdbuf[slot]);
  if (end_word > deferred_words_used)
    deferred_words_used = end_word;
  deferred_queue.push_cmdlist(list, words);
}
static void submit_eye_prelude(C3D_RenderTarget *rt, float eye_sign) {
  C3D_FrameDrawOn(rt);
  C3D_SetViewport(0, 0, scene_x(240), scene_edge(400));
  C3D_SetScissor(GPU_SCISSOR_NORMAL, 0, 0, scene_x(240), scene_edge(400));
  C3D_BindProgram(&program);
  C3D_SetAttrInfo(&clip_attr_info);
  C3D_SetBufInfo(&top_buffer);
  C3D_CullFace(GPU_CULL_NONE);
  C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
  C3D_DepthMap(true, -1, 0);
  C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
  C3D_AlphaTest(false, GPU_ALWAYS, 0);
  C3D_TexEnvBufUpdate(C3D_Both, 0);
  C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, clip_tilt_uniform, &stereo_tilt[0]);
  C3D_FVUnifSet(GPU_VERTEX_SHADER, clip_stereo_uniform, 0, 0, 0, 0);
  C3D_FVUnifSet(GPU_VERTEX_SHADER, clip_eye_uniform, eye_sign, 0, 0, 0);
  C3Di_UpdateContext();
  u32 *slist = nullptr;
  u32 swords = 0;
  if (C3Di_SplitFrame(&slist, &swords) && slist && swords) {
    GSPGPU_FlushDataCache(slist, swords * 4);
    GX_ProcessCommandList(slist, swords * 4, 0);
  }
}
static void close_deferred_recording() {
  flush_draw();
  if (world_palette_active)
    native_pica_gpu_world(nullptr);
  deferred_split();
  flush_pending_buffers();
  if (deferred_words_used > 0)
    GSPGPU_FlushDataCache(deferred_cmdbuf[frame_ring.current()], deferred_words_used * 4);
  GPUCMD_SetBuffer(nullptr, 0, 0);
  deferred_recording = false;
  stereo_replay_active = false;
}
static void begin_gpu_and_submit_deferred() {
  gpu_wait_start = svcGetSystemTick();
  __atomic_store_n(&gpu_phase, 1, __ATOMIC_RELEASE);
  uint64_t native_gpu_start = native_work_profile_begin();
  if (!C3D_FrameBegin(0))
    sysFatalError("Native PICA: frame begin failed");
  native_work_profile_end(NATIVE_WORK_GPU_WAIT, native_gpu_start);
  const u64 wait_done = svcGetSystemTick();
  frame_wait_ticks = wait_done - gpu_wait_start;
  gpu_wait_ms = (double)frame_wait_ticks * 1000.0 / SYSCLOCK_ARM11;
  if (gpu_wait_ms > 100.0)
    sysLogPrintf(2, "GPU wait hitch: %.2fms frame=%u", gpu_wait_ms, frame_count);
  __atomic_store_n(&gpu_phase, 2, __ATOMIC_RELEASE);
  in_gpu_frame = true;
  drain_retired_slot(frame_ring.previous());
  float stereo_dt = stereo_last_tick ? float(wait_done - stereo_last_tick) / SYSCLOCK_ARM11 : 1.f / 60.f;
  stereo_last_tick = wait_done;
  consume_prev_stereo_depth(stereo_dt);
  vram_process_uploads(false);
  if (stereo_active && right_target)
    C3D_RenderTargetClear(right_target, C3D_CLEAR_ALL, top_clear_color(), 0);
  C3D_RenderTargetClear(target, C3D_CLEAR_ALL, top_clear_color(), 0);
  if (target)
    target->used = true;
  if (stereo_active && right_target)
    right_target->used = true;
  if (!deferred_queue.empty()) {
    submit_eye_prelude(target, 1.f);
    for (unsigned i = 0; i < deferred_queue.count(); ++i) {
      const auto &op = deferred_queue.at(i);
      if (op.kind == PICA_DEFERRED_CMDLIST)
        GX_ProcessCommandList(op.list, op.words * 4, 0);
      else if (op.kind == PICA_DEFERRED_CLEAR)
        C3D_RenderTargetClear(target, (C3D_ClearBits)op.clear_bits, top_clear_color(), 0);
      else if (op.kind == PICA_DEFERRED_COPY_DEPTH) {
        unsigned dim = GX_BUFFER_DIM(240 * 8 * 2 / 16, 0);
        if (R_FAILED(GX_TextureCopy(static_cast<u32 *>(op.depth_src), dim,
                                    depth_copy, dim, op.depth_bytes, BIT(3)))) {
          depth_frame.usable = false;
          depth_copied = false;
        }
      }
    }
    if (stereo_active && right_target) {
      submit_eye_prelude(right_target, -1.f);
      for (unsigned i = 0; i < deferred_queue.count(); ++i) {
        const auto &op = deferred_queue.at(i);
        if (op.kind == PICA_DEFERRED_CMDLIST)
          GX_ProcessCommandList(op.list, op.words * 4, 0);
        else if (op.kind == PICA_DEFERRED_CLEAR)
          C3D_RenderTargetClear(right_target, (C3D_ClearBits)op.clear_bits, top_clear_color(), 0);
      }
    }
  }
  deferred_queue.clear();
  C3D_FrameDrawOn(target);
  if (viewport_valid && scissor_valid)
    restore_top_view();
  else {
    C3D_SetViewport(0, 0, scene_x(240), scene_edge(400));
    C3D_SetScissor(GPU_SCISSOR_NORMAL, 0, 0, scene_x(240), scene_edge(400));
  }
  C3D_BindProgram(&program);
  tilt_uniform = clip_tilt_uniform;
  C3D_SetAttrInfo(&clip_attr_info);
  C3D_SetBufInfo(&top_buffer);
  C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, clip_tilt_uniform, &stereo_tilt[0]);
  C3D_FVUnifSet(GPU_VERTEX_SHADER, clip_stereo_uniform, 0, 0, 0, 0);
  C3D_FVUnifSet(GPU_VERTEX_SHADER, clip_eye_uniform, 1.f, 0, 0, 0);
  C3D_CullFace(GPU_CULL_NONE);
  C3D_DepthTest(sharp_depth.test, sharp_depth.compare ? (sharp_depth.inclusive ? GPU_GEQUAL : GPU_GREATER) : GPU_ALWAYS, sharp_depth.write ? GPU_WRITE_ALL : GPU_WRITE_COLOR);
  C3D_DepthMap(true, sharp_depth_scale, sharp_depth_bias);
  C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, last_blend ? GPU_SRC_ALPHA : GPU_ONE, last_blend ? GPU_ONE_MINUS_SRC_ALPHA : GPU_ZERO, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
  C3D_AlphaTest(false, GPU_ALWAYS, 0);
  invalidate_render_state_caches();
}
static void exit_deferred_to_sync() {
  if (!deferred_recording)
    return;
  close_deferred_recording();
  begin_gpu_and_submit_deferred();
}
#endif

static void init() {

  top_output_flags=native_display_prepare();
#ifdef __3DS__
  static const bool deferred_env = getenv("EOG_DISABLE_DEFERRED_SUBMIT") == nullptr;
  u32 free_linear = linearSpaceFree();
  size_t cmd_size = (deferred_env && free_linear >= 0x800000) ? 0x100000 : 0x200000;
  if(free_linear < 0x800000) {
    cmd_size = free_linear > 0x400000 ? 0x180000 : 0x100000;
  }
#else
  size_t cmd_size = 0x200000;
#endif
  while(cmd_size >= 0x80000 && !C3D_Init(cmd_size)) cmd_size -= 0x40000;
  if(cmd_size < 0x80000)sysFatalError("Native PICA: initialization failed");
  sysLogPrintf(2,"PICA command buffer: %u KB (limit %u words)",(unsigned)(cmd_size/1024),(unsigned)(cmd_size/4));
  const bool startup_aa=native_setting_aa()==NATIVE_AA_SUPERSAMPLING;
  if(!configure_top_samples(startup_aa?2:1,native_setting_fast_color()!=0)) {
    if(!startup_aa || !configure_top_samples(1,native_setting_fast_color()!=0)) {
      if(!native_setting_fast_color() || !configure_top_samples(1,false))sysFatalError("Native PICA: render target allocation failed");
      native_setting_set_fast_color(0);
    }
    native_setting_set_aa(top_sample_scale==2);sysLogPrintf(2,"AA disabled: insufficient framebuffer memory");
  }
  watch_target=C3D_RenderTargetCreate(240,320,GPU_RB_RGBA8,GPU_RB_DEPTH16);
  if(!watch_target)sysFatalError("Native PICA: watch output allocation failed");
  C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
  C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE,
                 GPU_ZERO);
  shader = DVLB_ParseFile((u32 *)native_clip_shbin, native_clip_shbin_size);
  if (!shader)
    sysFatalError("Native PICA: invalid shader");
  shaderProgramInit(&program);
  shaderProgramSetVsh(&program, &shader->DVLE[0]);
  tilt_uniform=shaderInstanceGetUniformLocation(program.vertexShader,"tilt");
  if(tilt_uniform<0)sysFatalError("Native PICA: vertex uniforms missing");
  clip_tilt_uniform=tilt_uniform;
  clip_stereo_uniform=shaderInstanceGetUniformLocation(program.vertexShader,"stereo");
  if(clip_stereo_uniform<0)sysFatalError("Native PICA: stereo uniform missing");
  clip_eye_uniform=shaderInstanceGetUniformLocation(program.vertexShader,"eye");
  world_shader=DVLB_ParseFile((u32 *)native_world_shbin,native_world_shbin_size);
  if(!world_shader)sysFatalError("Native PICA: invalid world shader");
  shaderProgramInit(&world_program);shaderProgramSetVsh(&world_program,&world_shader->DVLE[0]);
  world_tilt_uniform=shaderInstanceGetUniformLocation(world_program.vertexShader,"tilt");
  world_stereo_uniform=shaderInstanceGetUniformLocation(world_program.vertexShader,"stereo");
  if(world_stereo_uniform<0)sysFatalError("Native PICA: world stereo uniform missing");
  world_eye_uniform=shaderInstanceGetUniformLocation(world_program.vertexShader,"eye");
  if(clip_eye_uniform<0 || world_eye_uniform<0)sysFatalError("Native PICA: eye uniform missing");
  world_matrix_uniform=shaderInstanceGetUniformLocation(world_program.vertexShader,"world");
  if(world_tilt_uniform<0 || world_matrix_uniform<0 || world_matrix_uniform+WORLD_PALETTE_SIZE*4>96)
    sysFatalError("Native PICA: world uniforms missing/overflow");
  world_lit_shader=DVLB_ParseFile((u32 *)native_world_lit_shbin,native_world_lit_shbin_size);
  if(!world_lit_shader)sysFatalError("Native PICA: invalid world lit shader");
  shaderProgramInit(&world_lit_program);shaderProgramSetVsh(&world_lit_program,&world_lit_shader->DVLE[0]);
  world_lit_tilt_uniform=shaderInstanceGetUniformLocation(world_lit_program.vertexShader,"tilt");
  world_lit_stereo_uniform=shaderInstanceGetUniformLocation(world_lit_program.vertexShader,"stereo");
  world_lit_eye_uniform=shaderInstanceGetUniformLocation(world_lit_program.vertexShader,"eye");
  world_lit_matrix_uniform=shaderInstanceGetUniformLocation(world_lit_program.vertexShader,"world");
  world_lit_color_uniform=shaderInstanceGetUniformLocation(world_lit_program.vertexShader,"light_col");
  world_lit_color1_uniform=shaderInstanceGetUniformLocation(world_lit_program.vertexShader,"light1_col");
  world_lit_ambient_uniform=shaderInstanceGetUniformLocation(world_lit_program.vertexShader,"ambient_col");
  if(world_lit_tilt_uniform<0 || world_lit_stereo_uniform<0 || world_lit_eye_uniform<0 ||
     world_lit_matrix_uniform<0 || world_lit_color_uniform<0 || world_lit_color1_uniform<0 || world_lit_ambient_uniform<0 ||
     world_lit_matrix_uniform+WORLD_LIT_PALETTE_SIZE*6>96)
    sysFatalError("Native PICA: world lit uniforms missing/overflow");
  if (!C3D_TexInit(&scalar_ramp, 256, 256, GPU_LA8))
    sysFatalError("Native PICA: scalar ramp allocation");
  auto *ramp = static_cast<unsigned char *>(scalar_ramp.data);
  for (unsigned y = 0; y < 256; ++y)
    for (unsigned x = 0; x < 256; ++x) {
      unsigned off = (((y / 8) * 32 + x / 8) * 64 + morton(x & 7, y & 7)) * 2;
      ramp[off] = y;
      ramp[off + 1] = x;
    }
  C3D_TexSetWrap(&scalar_ramp, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
  C3D_TexSetFilter(&scalar_ramp, GPU_LINEAR, GPU_LINEAR);
  C3D_TexFlush(&scalar_ramp);
  init_noise_samples();
  vertices_buf[0] = static_cast<Vertex *>(linearAlloc(MAX_VERTICES * sizeof(Vertex)));
  if (!vertices_buf[0])
    sysFatalError("Native PICA: vertex allocation failed");
  world_vertices_buf[0] = static_cast<WorldVertex *>(linearAlloc(MAX_VERTICES * sizeof(WorldVertex)));
  world_indices_buf[0]=static_cast<uint16_t *>(linearAlloc(MAX_VERTICES*sizeof(uint16_t)));
  vertices = vertices_buf[0];
  world_vertices = world_vertices_buf[0];
  world_indices = world_indices_buf[0];
  watch_vertices=static_cast<Vertex *>(linearAlloc(MAX_VERTICES*sizeof(Vertex)));
  if(!watch_vertices)sysFatalError("Native PICA: watch vertex allocation failed");
  BufInfo_Init(&watch_buffer);BufInfo_Add(&watch_buffer,watch_vertices,sizeof(Vertex),5,0x43210);
#ifdef __3DS__
  if (deferred_env && world_vertices_buf[0] && world_indices_buf[0] && linearSpaceFree() >= 0x500000) {
    const size_t dbuf_bytes = linearSpaceFree() >= 0x1400000 ? 0x100000 : 0x80000;
    vertices_buf[1] = static_cast<Vertex *>(linearAlloc(MAX_VERTICES * sizeof(Vertex)));
    world_vertices_buf[1] = static_cast<WorldVertex *>(linearAlloc(MAX_VERTICES * sizeof(WorldVertex)));
    world_indices_buf[1] = static_cast<uint16_t *>(linearAlloc(MAX_VERTICES * sizeof(uint16_t)));
    deferred_cmdbuf[0] = static_cast<u32 *>(linearAlloc(dbuf_bytes));
    deferred_cmdbuf[1] = static_cast<u32 *>(linearAlloc(dbuf_bytes));
    if (vertices_buf[1] && world_vertices_buf[1] && world_indices_buf[1] && deferred_cmdbuf[0] && deferred_cmdbuf[1]) {
      deferred_cmdbuf_words = dbuf_bytes / 4;
      deferred_supported = true;
    } else {
      if (vertices_buf[1]) { linearFree(vertices_buf[1]); vertices_buf[1] = nullptr; }
      if (world_vertices_buf[1]) { linearFree(world_vertices_buf[1]); world_vertices_buf[1] = nullptr; }
      if (world_indices_buf[1]) { linearFree(world_indices_buf[1]); world_indices_buf[1] = nullptr; }
      if (deferred_cmdbuf[0]) { linearFree(deferred_cmdbuf[0]); deferred_cmdbuf[0] = nullptr; }
      if (deferred_cmdbuf[1]) { linearFree(deferred_cmdbuf[1]); deferred_cmdbuf[1] = nullptr; }
    }
  }
  sysLogPrintf(2, "Deferred double-buffered submit: %s (cmdbuf=%uKB x2)",
               deferred_supported ? "enabled" : "disabled",
               (unsigned)(deferred_cmdbuf_words * 4 / 1024));
#endif
}
static void resize() {}
static void start() {
  // Detailed counters are only printed every 120 frames. Do not pay four
  // kernel clock reads per draw on the other 119 frames.
  measure_frame=frame_count%120==0;
  texture_lod_level=0;texture_lod_draws[0]=texture_lod_draws[1]=texture_lod_draws[2]=texture_lod_draws[3]=0;texture_lod_promotions=0;
  if(measure_frame && native_platform_log_batch_begin)native_platform_log_batch_begin();
  // Reallocate only at frame boundaries, before C3D_FrameBegin. Watch/menu
  // changes are atomically sampled once here, never during an active draw.
  const bool prev_sharp=sharp_enabled;
  const bool prev_edge_aa=edge_aa_mid_rt!=nullptr;
  const int prev_samples=top_sample_scale;
  const bool prev_fast_color=top_fast_color;
  const bool prev_wide=top_wide_mode;
#ifdef __3DS__
  const bool slider_on=(osGet3DSliderState()*native_setting_stereo_strength()/100.f)>0.f;
#else
  const bool slider_on=false;
#endif
  const bool want_wide=native_setting_wide_mode()!=0 && !slider_on;
  int requested_samples=!want_wide && native_setting_aa()==NATIVE_AA_SUPERSAMPLING?2:1;
  bool requested_fast_color=native_setting_fast_color()!=0;
  const int want_edge_aa=active_edge_aa();
  const bool want_sharp=bool(native_setting_sharpness() || native_setting_vignette() || native_setting_bloom() || native_setting_grain() || want_edge_aa || native_stereo_options::ghost(native_setting_stereo_ghost_contrast(),native_setting_stereo_black_floor()).active);
  if(want_wide!=top_wide_mode || requested_samples!=top_sample_scale || requested_fast_color!=top_fast_color || want_sharp!=sharp_enabled || edge_aa_needs_target(want_edge_aa)!=prev_edge_aa)discard_stereo_snapshot();
  update_sharp_targets(requested_samples,native_setting_sharpness(),requested_fast_color,want_wide);
  requested_samples=!want_wide && native_setting_aa()==NATIVE_AA_SUPERSAMPLING?2:1;
  requested_fast_color=native_setting_fast_color()!=0;
  if(!sharp_enabled && (want_wide!=top_wide_mode || requested_samples!=top_sample_scale || requested_fast_color!=top_fast_color) && !configure_top_samples(requested_samples,requested_fast_color,want_wide)) {
    if(native_setting_aa()==NATIVE_AA_SUPERSAMPLING)native_setting_set_aa(top_sample_scale==2?NATIVE_AA_SUPERSAMPLING:NATIVE_AA_OFF);
    native_setting_set_fast_color(top_fast_color?1:0);
    if(!top_wide_mode && want_wide)native_setting_set_wide_mode(0);
    sysLogPrintf(2,"Display target change cancelled: insufficient framebuffer memory; old output retained");
  }
  const bool targets_reconfigured=(sharp_enabled!=prev_sharp) || ((edge_aa_mid_rt!=nullptr)!=prev_edge_aa) || (top_sample_scale!=prev_samples) || (top_fast_color!=prev_fast_color) || (top_wide_mode!=prev_wide);
  invalidate_render_state_caches();tev_configs=tev_reuses=0;
  flushed_vertices=flushed_world_vertices=flushed_indices=0;stereo_replay_count=0;stereo_replay_active=false;
  deferred_recording=false;deferred_used_this_frame=false;in_gpu_frame=false;
  frame_wait_ticks=0;deferred_words_used=0;deferred_queue.clear();
  material_hits=material_builds=gpu_draws=merged_draws=0;pending_draw.clear();retained_streamed_parts=0;
  vertices=vertices_buf[frame_ring.current()];
  world_vertices=world_vertices_buf[frame_ring.current()];
  world_indices=world_indices_buf[frame_ring.current()];
#ifdef __3DS__
  const bool use_deferred=deferred_supported && frame_count>0 && !targets_reconfigured &&
      clip_eye_uniform==world_eye_uniform && clip_tilt_uniform==world_tilt_uniform &&
      clip_stereo_uniform==world_stereo_uniform &&
      clip_eye_uniform==world_lit_eye_uniform && clip_tilt_uniform==world_lit_tilt_uniform &&
      clip_stereo_uniform==world_lit_stereo_uniform;
#else
  (void)targets_reconfigured;
  const bool use_deferred=false;
#endif
  if(use_deferred) {
#ifdef __3DS__
    deferred_recording=true;deferred_used_this_frame=true;
    cpu_frame_start=svcGetSystemTick();
    gpu_wait_ms=0.0;
    stereo_slider=osGet3DSliderState()*native_setting_stereo_strength()/100.f;stereo_active=stereo_slider>0.f;
    prev_depth_snapshot={depth_frame,depth_copied,reticle_seen,watch_seen,last_frame_stereo_active,last_frame_frontend_ui,reticle_x,reticle_y,true};
    if(stereo_active && !frontend_ui && (native_setting_stereo_auto() || !native_setting_stereo_crosshair_hud()) && !depth_copy && !depth_copy_failed){
      depth_copy=static_cast<uint32_t *>(linearAlloc(DEPTH_COPY_CAPACITY));
      depth_copy_failed=depth_copy==nullptr;
      if(depth_copy_failed)sysLogPrintf(2,"Adaptive stereo disabled: no depth snapshot memory");
    }
    depth_frame={};depth_copied=false;reticle_seen=reticle_scope=sky_scope=false;stereo_projection={};
    mesh_cache.begin_frame(2);mesh_camera_lod_draws=mesh_camera_lod_hits=0;proven_input_draws=scanned_input_draws=0;
    retained_meshes.begin_frame(2);retained_token=0;pending_elements=nullptr;
    draw_ticks=upload_ticks=planning_ticks=0;
    ui_rect_scope=false;
    in_frame=true;
    static_attributes.begin_frame();
    memset(converted_slots,0,sizeof converted_slots);converted_reused=converted_built=0;
    world_index_count=0;pending_indexed=false;indexed_draws=indexed_saved=cpu_array_draws=0;cpu_world_hint=false;
    vertex_count=world_vertex_count=0;viewmodel_scope=false;watch_scope=watch_tabs=watch_body=watch_seen=watch_rect_active=false;watch_canvas_scale=1.f;watch_canvas_offset=0;
    bright_vertices=clip_vertices=draw_calls=near_vertices=far_vertices=behind_vertices=0;
    GPUCMD_SetBuffer(deferred_cmdbuf[frame_ring.current()],deferred_cmdbuf_words,0);
    C3D_SetFrameBuf(&target->frameBuf);
    C3D_SetViewport(0,0,scene_x(240),scene_edge(400));
    C3D_SetScissor(GPU_SCISSOR_NORMAL,0,0,scene_x(240),scene_edge(400));
    gpu_world=world_palette_active=world_lit_active=false;world_palette_count=world_palette_row=0;
    world_palette_switches=world_palette_continued=world_palette_rollovers=0;
    gpu_world_draws=gpu_world_lit_draws=0;tilt_uniform=clip_tilt_uniform;
    C3D_BindProgram(&program);
    C3D_Mtx tilt;
    Mtx_OrthoTilt(&tilt,-1,1,-1,1,0,1,true);
    stereo_tilt[0]=tilt;
    const float disparity=native_stereo_options::hud_pixels(native_setting_stereo_hud_depth())*stereo_slider/400.f;
    Mtx_OrthoTilt(&stereo_tilt[1],-1-disparity,1-disparity,-1,1,0,1,true);
    Mtx_OrthoTilt(&stereo_tilt[2],-1+disparity,1+disparity,-1,1,0,1,true);
    const float slider=stereo_slider;
    native_weapon_stereo(stereo_tilt[3],tilt,slider,false);
    native_weapon_stereo(stereo_tilt[4],tilt,slider,true);
    publish_portal_eyes(slider);
    native_world_stereo(stereo_tilt[5],tilt,slider,false);
    native_world_stereo(stereo_tilt[6],tilt,slider,true);
    native_depth_stereo(stereo_tilt[7],tilt,1.f,false,-reticle_shift*200.f);
    native_depth_stereo(stereo_tilt[8],tilt,1.f,true,-reticle_shift*200.f);
    if(native_setting_stereo_crosshair_hud()){stereo_tilt[7]=stereo_tilt[1];stereo_tilt[8]=stereo_tilt[2];}
    native_sky_stereo(stereo_tilt[9],tilt,slider,false);
    native_sky_stereo(stereo_tilt[10],tilt,slider,true);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER,tilt_uniform,&tilt);
    C3D_FVUnifSet(GPU_VERTEX_SHADER,clip_stereo_uniform,0,0,0,0);
    C3D_FVUnifSet(GPU_VERTEX_SHADER,clip_eye_uniform,1.f,0,0,0);
    AttrInfo_Init(&clip_attr_info);
    AttrInfo_AddLoader(&clip_attr_info,0,GPU_FLOAT,4);
    AttrInfo_AddLoader(&clip_attr_info,1,GPU_UNSIGNED_BYTE,4);
    AttrInfo_AddLoader(&clip_attr_info,2,GPU_FLOAT,2);
    AttrInfo_AddLoader(&clip_attr_info,3,GPU_FLOAT,2);
    AttrInfo_AddLoader(&clip_attr_info,4,GPU_SHORT,2);
    AttrInfo_Init(&world_attr_info);
    AttrInfo_AddLoader(&world_attr_info,0,GPU_SHORT,4);
    AttrInfo_AddLoader(&world_attr_info,1,GPU_UNSIGNED_BYTE,4);
    AttrInfo_AddLoader(&world_attr_info,2,GPU_FLOAT,2);
    AttrInfo_AddLoader(&world_attr_info,3,GPU_FLOAT,2);
    AttrInfo_AddLoader(&world_attr_info,4,GPU_SHORT,2);
    C3D_SetAttrInfo(&clip_attr_info);
    BufInfo_Init(&world_buffer);
    if(world_vertices)BufInfo_Add(&world_buffer,world_vertices,sizeof(WorldVertex),5,0x43210);
    C3D_BufInfo *b=C3D_GetBufInfo();
    BufInfo_Init(b);
    BufInfo_Add(b,vertices,sizeof(Vertex),5,0x43210);top_buffer=*b;
    clip_cull=0;
    C3D_CullFace(GPU_CULL_NONE);
    C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_COLOR);
    C3D_DepthMap(true,-1,0);
    C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ONE_MINUS_SRC_ALPHA);
    C3D_AlphaTest(false,GPU_ALWAYS,0);
    C3D_TexEnvBufUpdate(C3D_Both,0);
    C3Di_UpdateContext();
    GPUCMD_SetBuffer(deferred_cmdbuf[frame_ring.current()],deferred_cmdbuf_words,0);
    stereo_replay_active=stereo_active;
    return;
#endif
  }
  gpu_wait_start=svcGetSystemTick();
  __atomic_store_n(&gpu_phase,1,__ATOMIC_RELEASE);
  uint64_t native_gpu_start=native_work_profile_begin();
  if (!C3D_FrameBegin(0))
    sysFatalError("Native PICA: frame begin failed");
  native_work_profile_end(NATIVE_WORK_GPU_WAIT,native_gpu_start);
  in_gpu_frame=true;
  // Charge depth sampling to CPU render time, not the preceding GPU wait.
  cpu_frame_start=svcGetSystemTick();
  frame_wait_ticks=cpu_frame_start-gpu_wait_start;
  gpu_wait_ms=(double)frame_wait_ticks*1000.0/SYSCLOCK_ARM11;
  stereo_slider=osGet3DSliderState()*native_setting_stereo_strength()/100.f;stereo_active=stereo_slider>0.f;
  u64 stereo_now=svcGetSystemTick();
  float stereo_dt=stereo_last_tick?float(stereo_now-stereo_last_tick)/SYSCLOCK_ARM11:1.f/60.f;
  stereo_last_tick=stereo_now;
  if(prev_depth_snapshot.pending)consume_prev_stereo_depth(stereo_dt);
  else update_stereo_depth(stereo_dt);
  if(stereo_active && !frontend_ui && (native_setting_stereo_auto() || !native_setting_stereo_crosshair_hud()) && !depth_copy && !depth_copy_failed){
   depth_copy=static_cast<uint32_t *>(linearAlloc(DEPTH_COPY_CAPACITY));
   depth_copy_failed=depth_copy==nullptr;
   if(depth_copy_failed)sysLogPrintf(2,"Adaptive stereo disabled: no depth snapshot memory");
  }
  depth_frame={};depth_copied=false;reticle_seen=reticle_scope=sky_scope=false;stereo_projection={};

  mesh_cache.begin_frame(1);mesh_camera_lod_draws=mesh_camera_lod_hits=0;proven_input_draws=scanned_input_draws=0;
  retained_meshes.begin_frame(1);retained_token=0;pending_elements=nullptr;
  draw_ticks=upload_ticks=planning_ticks=0;
  if(gpu_wait_ms>100.0)sysLogPrintf(2,"GPU wait hitch: %.2fms frame=%u",gpu_wait_ms,frame_count);
  __atomic_store_n(&gpu_phase,2,__ATOMIC_RELEASE);
  // Blocking FrameBegin(0) still waits for prior GPU commands before reuse.
  // The original VI scheduler paces frames; do not add FrameSync/vblank here.
  drain_all_retired();
  vram_process_uploads(true);
  stereo_slider=osGet3DSliderState()*native_setting_stereo_strength()/100.f;stereo_active=stereo_slider>0.f;
  ui_rect_scope=false;
  if(stereo_active && right_target)C3D_RenderTargetClear(right_target,C3D_CLEAR_ALL,top_clear_color(),0);
  C3D_RenderTargetClear(target, C3D_CLEAR_ALL, top_clear_color(), 0);
  in_frame = true;
  static_attributes.begin_frame();
  memset(converted_slots,0,sizeof converted_slots);converted_reused=converted_built=0;
  world_index_count=0;pending_indexed=false;indexed_draws=indexed_saved=cpu_array_draws=0;cpu_world_hint=false;
  vertex_count = world_vertex_count = 0;viewmodel_scope=false;watch_scope=watch_tabs=watch_body=watch_seen=watch_rect_active=false;watch_canvas_scale=1.f;watch_canvas_offset=0;
  bright_vertices=clip_vertices=draw_calls=near_vertices=far_vertices=behind_vertices=0;
  C3D_FrameDrawOn(target);
  C3D_SetViewport(0,0,scene_x(240),scene_edge(400));
  C3D_SetScissor(GPU_SCISSOR_NORMAL,0,0,scene_x(240),scene_edge(400));
  gpu_world=world_palette_active=world_lit_active=false;world_palette_count=world_palette_row=0;
  world_palette_switches=world_palette_continued=world_palette_rollovers=0;
  gpu_world_draws=gpu_world_lit_draws=0;tilt_uniform=clip_tilt_uniform;
  C3D_BindProgram(&program);
  C3D_Mtx tilt;
  Mtx_OrthoTilt(&tilt, -1, 1, -1, 1, 0, 1, true);
  stereo_tilt[0]=tilt;
  const float disparity=native_stereo_options::hud_pixels(native_setting_stereo_hud_depth())*stereo_slider/400.f;
  Mtx_OrthoTilt(&stereo_tilt[1],-1-disparity,1-disparity,-1,1,0,1,true);
  Mtx_OrthoTilt(&stereo_tilt[2],-1+disparity,1+disparity,-1,1,0,1,true);
  const float slider=stereo_slider;
  native_weapon_stereo(stereo_tilt[3],tilt,slider,false);
  native_weapon_stereo(stereo_tilt[4],tilt,slider,true);
  publish_portal_eyes(slider);
  native_world_stereo(stereo_tilt[5],tilt,slider,false);
  native_world_stereo(stereo_tilt[6],tilt,slider,true);
  native_depth_stereo(stereo_tilt[7],tilt,1.f,false,-reticle_shift*200.f);
  native_depth_stereo(stereo_tilt[8],tilt,1.f,true,-reticle_shift*200.f);
  if(native_setting_stereo_crosshair_hud()){stereo_tilt[7]=stereo_tilt[1];stereo_tilt[8]=stereo_tilt[2];}
  native_sky_stereo(stereo_tilt[9],tilt,slider,false);
  native_sky_stereo(stereo_tilt[10],tilt,slider,true);
  C3D_FVUnifMtx4x4(
      GPU_VERTEX_SHADER,
      tilt_uniform, &tilt);
  C3D_FVUnifSet(GPU_VERTEX_SHADER,clip_stereo_uniform,0,0,0,0);
  C3D_FVUnifSet(GPU_VERTEX_SHADER,clip_eye_uniform,1.f,0,0,0);
  AttrInfo_Init(&clip_attr_info);
  AttrInfo_AddLoader(&clip_attr_info, 0, GPU_FLOAT, 4);
  AttrInfo_AddLoader(&clip_attr_info, 1, GPU_UNSIGNED_BYTE, 4);
  AttrInfo_AddLoader(&clip_attr_info, 2, GPU_FLOAT, 2);
  AttrInfo_AddLoader(&clip_attr_info, 3, GPU_FLOAT, 2);
  AttrInfo_AddLoader(&clip_attr_info, 4, GPU_SHORT, 2);
  AttrInfo_Init(&world_attr_info);
  AttrInfo_AddLoader(&world_attr_info, 0, GPU_SHORT, 4);
  AttrInfo_AddLoader(&world_attr_info, 1, GPU_UNSIGNED_BYTE, 4);
  AttrInfo_AddLoader(&world_attr_info, 2, GPU_FLOAT, 2);
  AttrInfo_AddLoader(&world_attr_info, 3, GPU_FLOAT, 2);
  AttrInfo_AddLoader(&world_attr_info, 4, GPU_SHORT, 2);
  C3D_SetAttrInfo(&clip_attr_info);
  BufInfo_Init(&world_buffer);
  if(world_vertices)BufInfo_Add(&world_buffer, world_vertices, sizeof(WorldVertex), 5, 0x43210);
  C3D_BufInfo *b = C3D_GetBufInfo();
  BufInfo_Init(b);
  BufInfo_Add(b, vertices, sizeof(Vertex), 5, 0x43210);top_buffer=*b;
  clip_cull=0;
  C3D_CullFace(GPU_CULL_NONE);
  C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_COLOR);
  C3D_DepthMap(true, -1, 0);
  C3D_AlphaBlend(GPU_BLEND_ADD,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,GPU_ONE,GPU_ONE_MINUS_SRC_ALPHA);
  C3D_AlphaTest(false,GPU_ALWAYS,0);
  C3D_TexEnvBufUpdate(C3D_Both, 0);
#ifdef __3DS__
  static const bool replay_enabled=getenv("EOG_DISABLE_STEREO_REPLAY")==nullptr;
  if(stereo_active && replay_enabled && clip_eye_uniform==world_eye_uniform &&
     clip_tilt_uniform==world_tilt_uniform && clip_stereo_uniform==world_stereo_uniform &&
     clip_eye_uniform==world_lit_eye_uniform && clip_tilt_uniform==world_lit_tilt_uniform &&
     clip_stereo_uniform==world_lit_stereo_uniform) {
    stereo_replay_active=true;
    close_stereo_segment(false);
  }
#endif
}
static void end() {
  last_frame_stereo_active=stereo_active;
  last_frame_frontend_ui=frontend_ui;
  flush_draw();
  clip_cull=0;
  C3D_CullFace(GPU_CULL_NONE);
  queue_stereo_depth();
#ifdef __3DS__
  if(deferred_recording) {
    close_deferred_recording();
    begin_gpu_and_submit_deferred();
  } else {
    finish_stereo_replay();
  }
#else
  finish_stereo_replay();
#endif
  sharp_present();
  const u64 elapsed=svcGetSystemTick()-cpu_frame_start;
  const u64 frame_cpu_ticks=elapsed>frame_wait_ticks?elapsed-frame_wait_ticks:0;
  static u64 window_cpu_ticks,window_wait_ticks,window_peak_ticks;
  static unsigned window_samples;
  if(!measure_frame) {
    window_cpu_ticks+=frame_cpu_ticks;window_wait_ticks+=frame_wait_ticks;
    window_peak_ticks=std::max(window_peak_ticks,frame_cpu_ticks);window_samples++;
  }else if(window_samples) {
    const double ms=1000.0/SYSCLOCK_ARM11;
    sysLogPrintf(2,"Render window: cpuAvg=%.2fms cpuPeak=%.2fms GPUwaitAvg=%.2fms samples=%u (excludes detailed probe frames)",
        window_cpu_ticks*ms/window_samples,window_peak_ticks*ms,window_wait_ticks*ms/window_samples,window_samples);
    window_cpu_ticks=window_wait_ticks=window_peak_ticks=0;window_samples=0;
  }

  __atomic_store_n(&gpu_phase,3,__ATOMIC_RELEASE);
  if(frame_count%120==0)
    sysLogPrintf(2,"PICA frame %u: draws=%u vertices=%u bright=%u inClip=%u viewport=%d,%d,%d,%d scissor=%d,%d,%d,%d depth=%d blend=%d",
                 frame_count,draw_calls,(unsigned)vertex_count,bright_vertices,clip_vertices,
                 last_viewport[0],last_viewport[1],last_viewport[2],last_viewport[3],
                 last_scissor[0],last_scissor[1],last_scissor[2],last_scissor[3],last_depth,last_blend);
  if(frame_count%120==0 && stereo_active)sysLogPrintf(2,"Stereo depth: convergence=%.1f reticle=%.2fpx scene=%u",double(world_convergence),double(reticle_shift*200.f),depth_frame.triangles);
  if(frame_count%120==0) {
    const double cmd_pct=deferred_used_this_frame && deferred_cmdbuf_words
        ? double(deferred_words_used)*100.0/deferred_cmdbuf_words
        : double(C3D_GetCmdBufUsage())*100.0;
    sysLogPrintf(2,"Render cost: cpuWall=%.2fms wait=%.2fms previousGPU=%.2fms cmd=%.1f%% deferred=%u TEVconfig=%u reuse=%u",
      (double)frame_cpu_ticks*1000.0/SYSCLOCK_ARM11,gpu_wait_ms,
      (double)C3D_GetDrawingTime(),cmd_pct,deferred_used_this_frame?1u:0u,tev_configs,tev_reuses);
  }
  if(frame_count%120==0) {
    sysLogPrintf(2,"GPU indexed models: draws=%u vertexCopiesAvoided=%u indices=%u",indexed_draws,indexed_saved,(unsigned)world_index_count);
    sysLogPrintf(2,"CPU room arrays: draws=%u (indexed CPU draws disabled)",cpu_array_draws);
    sysLogPrintf(2,"GPU world backend: draws=%u lit=%u worldVerts=%u",gpu_world_draws,gpu_world_lit_draws,(unsigned)world_vertex_count);
    sysLogPrintf(2,"GPU matrix palette: switches=%u pendingPreserved=%u rollovers=%u",world_palette_switches,world_palette_continued,world_palette_rollovers);
    sysLogPrintf(2,"Retained GPU meshes: hits=%u misses=%u reusedVertices=%u builtVertices=%u busy=%u bytes=%u",retained_meshes.hits,retained_meshes.misses,retained_meshes.reused,retained_meshes.built,retained_meshes.busy,(unsigned)retained_meshes.bytes());
    sysLogPrintf(2,"Input planning: provenDraws=%u scannedDraws=%u",proven_input_draws,scanned_input_draws);
    sysLogPrintf(2,"Camera LOD cache: draws=%u hits=%u",mesh_camera_lod_draws,mesh_camera_lod_hits);
    sysLogPrintf(2,"Static GPU attributes: hits=%u misses=%u previousFrame=%u bytes=%u",static_attributes.hits,static_attributes.misses,static_attributes.cross_frame,(unsigned)sizeof static_attributes);
    sysLogPrintf(2,"Vertex conversion: reused=%u built=%u",converted_reused,converted_built);
    sysLogPrintf(2,"GPU mesh cache: hits=%u misses=%u reusedVertices=%u convertedVertices=%u busy=%u bytes=%u",mesh_cache.hits,mesh_cache.misses,mesh_cache.reused,mesh_cache.converted,mesh_cache.blocked,(unsigned)mesh_cache.bytes());
    sysLogPrintf(2,"Texture LOD: full=%u mid=%u far=%u distant=%u promoted=%u (levels 1/2/3, minimum 8 texels)",texture_lod_draws[0],texture_lod_draws[1],texture_lod_draws[2],texture_lod_draws[3],texture_lod_promotions);
    uint32_t cached,file;native_cart_stats(&cached,&file);
    sysLogPrintf(2,"Cartridge DMA: cached=%lu file=%lu",(unsigned long)cached,(unsigned long)file);
    const double ms=1000.0/SYSCLOCK_ARM11;
    sysLogPrintf(2,"Clip census: near=%u far=%u behind=%u",near_vertices,far_vertices,behind_vertices);
    sysLogPrintf(2,"Material cache: hits=%u builds=%u; GPU submissions=%u merged=%u",material_hits,material_builds,gpu_draws,merged_draws);
    sysLogPrintf(2,"Retained frame stream: parts=%u",retained_streamed_parts);
    sysLogPrintf(2,"Postprocess: filter=%d edge_aa=%d vignette=%d bloom=%d grain=%d enabled=%d draws=%u",sharp_strength,post_edge_aa,post_vignette,post_bloom,post_grain,sharp_enabled,sharp_draw_count());
#ifdef __3DS__
    sysLogPrintf(2,"VRAM texture cache: live=%u bytes=%uKB free=%uKB promotions=%u evictions=%u",vram_stats.live_count,vram_stats.live_bytes/1024,(unsigned)(vramSpaceFree()/1024),vram_stats.promotions,vram_stats.evictions);
#endif
    sysLogPrintf(2,"AA: %s (3DS 2x downsample; N64 coverage filter not emulated)",top_sample_scale==2?"enabled":"disabled");
    sysLogPrintf(2,"Render breakdown: backend=%.2fms planning=%.2fms upload=%.2fms (sampled 1/120 frames)",
                 draw_ticks*ms,planning_ticks*ms,upload_ticks*ms);
  }
  flush_pending_buffers();
  if(watch_seen)GSPGPU_FlushDataCache(watch_vertices,vertex_count*sizeof(Vertex));
  if(!watch_seen && watch_attached)watch_end_output();
  uint64_t native_submit_start=native_work_profile_begin();
  C3D_FrameEnd(GX_CMDLIST_FLUSH);
  native_work_profile_end(NATIVE_WORK_SUBMIT,native_submit_start);
  if(measure_frame && native_platform_log_batch_end)native_platform_log_batch_end();
  __atomic_store_n(&gpu_phase,0,__ATOMIC_RELEASE);
  in_gpu_frame = false;
  in_frame = false;
  if(deferred_supported)frame_ring.advance();
  __atomic_add_fetch(&frame_count,1u,__ATOMIC_RELEASE);
}
static void finish() {}
static int framebuffer() { return next_fb++; }
static void update_fb(int id, uint32_t w, uint32_t h, uint32_t msaa, bool, bool,
                      bool, bool) {
  if (id || w != 400 || h != 240 || msaa != 1)
    unsupported("offscreen framebuffer / resize");
}
static bool bind_fb(int id, float) {
  if (id)
    unsupported("offscreen framebuffer");
  return true;
}
static void clear_fb(bool color, bool depth) {
  flush_draw();
  if(depth && !depth_copied)depth_frame.usable=false;
  const C3D_ClearBits bits=(C3D_ClearBits)((color?C3D_CLEAR_COLOR:0)|(depth?C3D_CLEAR_DEPTH:0));
#ifdef __3DS__
  if(deferred_recording) {
    if(world_palette_active || !deferred_queue.can_push(2)) {
      exit_deferred_to_sync();
    } else {
      deferred_split();
      deferred_queue.push_clear(bits);
      return;
    }
  }
  if(stereo_replay_active) {
    if(world_palette_active || stereo_replay_count+2>=MAX_STEREO_REPLAY_OPS) {
      finish_stereo_replay();
    } else {
      close_stereo_segment(true);
      stereo_replay_ops[stereo_replay_count++]={nullptr,0,bits};
      C3D_RenderTargetClear(target,bits,top_clear_color(),0);
      return;
    }
  }
#endif
  if(stereo_active && right_target)C3D_RenderTargetClear(right_target,bits,top_clear_color(),0);
  C3D_RenderTargetClear(target,bits,top_clear_color(),0);
}
static void copy_fb(int, int, int, int, bool, bool) {
  unsupported("framebuffer copy");
}
static void resolve(int, int) { unsupported("MSAA resolve"); }
static void *fb_texture(int) {
  unsupported("framebuffer texture");
  return nullptr;
}
static void select_fb(int) { unsupported("framebuffer texture binding"); }
static void delete_texture(uint32_t id) {
  flush_draw();
  if (id >= textures.size() || !textures[id])
    return;
  if (textures[id]->ready){release_texture_lod_budget(textures[id]);vram_demote_texture(textures[id]);dispose(textures[id]->gpu);invalidate_bound_tex();}
  delete textures[id];
  textures[id] = nullptr;
}
static void filter(FilteringMode m) {
  flush_draw();
  if (m != FILTER_NONE && m != FILTER_LINEAR)
    unsupported("advanced filtering");
  filtering = m;
}
static FilteringMode get_filter() { return filtering; }
static void mipmap(MipmapFilteringMode m) { flush_draw();mip_filter = m; }
static void anisotropy(int n) {
  if (n > 1)
    unsupported("anisotropy");
}
static int max_anisotropy() { return 1; }
GfxRenderingAPI native_pica_api = {name,
                                   max_texture,
                                   clip,
                                   unload,
                                   load,
                                   create,
                                   lookup,
                                   info,
                                   clear_shaders,
                                   new_texture,
                                   select_texture,
                                   upload,
                                   sampler,
                                   depth,
                                   depth_range,
                                   viewport,
                                   scissor,
                                   alpha,
                                   draw,
                                   init,
                                   resize,
                                   start,
                                   end,
                                   finish,
                                   framebuffer,
                                   update_fb,
                                   bind_fb,
                                   copy_fb,
                                   clear_fb,
                                   resolve,
                                   fb_texture,
                                   select_fb,
                                   delete_texture,
                                   filter,
                                   get_filter,
                                   mipmap,
                                   anisotropy,
                                   max_anisotropy};
// This adapter exposes a fixed native LCD; window-only functions are
// deliberately absent, and the interpreter's actual call sites use only the
// functions below.
static void window_init(const GfxWindowInitSettings *) {}
static void dimensions(uint32_t *w, uint32_t *h, int32_t *x, int32_t *y) {
  *w = 400;
  *h = 240;
  if (x)
    *x = 0;
  if (y)
    *y = 0;
}
static void events() {}
static bool window_start() { return true; }
static void swap() {}
static int target_fps = 60;
static int32_t get_fps() { return target_fps; }
static void set_fps(int fps) { target_fps = fps; }
GfxWindowManagerAPI native_window_api = [] {
  GfxWindowManagerAPI a = {};
  a.init = window_init;
  a.get_dimensions = dimensions;
  a.handle_events = events;
  a.start_frame = window_start;
  a.swap_buffers_begin = swap;
  a.swap_buffers_end = swap;
  a.get_target_fps = get_fps;
  a.set_target_fps = set_fps;
  return a;
}();
extern "C" unsigned native_graphics_frames() { return __atomic_load_n(&frame_count,__ATOMIC_ACQUIRE); }
extern "C" unsigned native_graphics_triangles() { return triangle_count; }
extern "C" unsigned native_graphics_uploads() { return upload_count; }
extern "C" void native_graphics_shutdown() {
  if (in_frame)
    end();
  // Detaching outside a frame waits for the GPU transfer/draw queue, before
  // texture memory used by the last room frame can be freed.
  if(sharp_enabled){for(auto *p:sharp_output)if(p)C3D_RenderTargetDetachOutput(p);}
  else {if(target)C3D_RenderTargetDetachOutput(target);if(right_target)C3D_RenderTargetDetachOutput(right_target);}
#ifdef __3DS__
  gfxSetWide(false);
#endif
  deferred_supported = false;
  vram_evict_all();
  native_graphics_destroy_interpreter();
  for (unsigned i = 1; i < textures.size(); ++i)
    delete_texture(i);
  textures.clear();
  drain_all_retired();
  clear_shaders();
  C3D_TexDelete(&scalar_ramp);
  for(auto &tex:noise_samples) C3D_TexDelete(&tex);
  linearFree(depth_copy);depth_copy=nullptr;
  linearFree(watch_vertices);watch_vertices=nullptr;
  watch_end_output();
  C3D_RenderTargetDelete(watch_target);watch_target=nullptr;
  mesh_cache.clear();
  retained_meshes.clear();
  for(unsigned i=0;i<2;i++) {
    if(world_indices_buf[i]){linearFree(world_indices_buf[i]);world_indices_buf[i]=nullptr;}
    if(world_vertices_buf[i]){linearFree(world_vertices_buf[i]);world_vertices_buf[i]=nullptr;}
    if(vertices_buf[i]){linearFree(vertices_buf[i]);vertices_buf[i]=nullptr;}
    if(deferred_cmdbuf[i]){linearFree(deferred_cmdbuf[i]);deferred_cmdbuf[i]=nullptr;}
  }
  world_indices=nullptr;
  world_vertices=nullptr;
  vertices=nullptr;
  if(world_lit_shader){shaderProgramFree(&world_lit_program);DVLB_Free(world_lit_shader);world_lit_shader=nullptr;}
  shaderProgramFree(&world_program);DVLB_Free(world_shader);
  shaderProgramFree(&program);
  DVLB_Free(shader);
  sharp_release_targets();
  if(sharp_vertices){linearFree(sharp_vertices);sharp_vertices=nullptr;}
  C3D_Fini();
}

/* Called only after engine quit and renderer idle. Keep engine-owned caches
 * allocated until process exit, but remove Citro3D GSP/APT callbacks first. */
extern "C" void native_graphics_stop_presenting(void) {
  watch_end_output();
  if(sharp_enabled){for(auto *p:sharp_output)if(p)C3D_RenderTargetDetachOutput(p);}
  else {if(target)C3D_RenderTargetDetachOutput(target);if(right_target)C3D_RenderTargetDetachOutput(right_target);}
#ifdef __3DS__
  gfxSetWide(false);
#endif
  C3D_Fini();
}
