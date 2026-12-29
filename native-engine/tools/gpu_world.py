"""GPU model transforms/culling for scoped opaque world geometry.

Retain CPU Z/W for original fog/LOD, and lazy XY for exact special-case
fallback. Never change the UI/viewmodel projection or vertex attributes.
"""
def apply(text):
    def replace(a,b):
        nonlocal text
        assert text.count(a)==1,a
        text=text.replace(a,b)
    replace('static bool native_scenery_active;','')
    replace('static unsigned native_scenery_kind;','')
    replace('struct LoadedVertex {','''#include "native_gpu_world.h"
#include "native_gpu_bounds.h"
extern "C" int native_pica_gpu_world(const NativeGpuWorld *) __attribute__((weak));
extern "C" int native_pica_gpu_world_supported(void) __attribute__((weak));
extern "C" int native_pica_gpu_world_lit_supported(void) __attribute__((weak));
extern "C" int native_pica_retained_supported(void) __attribute__((weak));
extern "C" int native_setting_gpu_rooms(void) __attribute__((weak));
static bool native_gpu_world_active;
static bool native_scenery_active;
static unsigned native_scenery_kind;
static NativeGpuWorld native_gpu_current;
static unsigned native_gpu_matrix_tag;
static float native_gpu_matrix_rows[4][4];
static float native_gpu_matrices[512][4][4];
struct NativeGpuLight {
    float dir[3],col[3],dir1[3],col1[3],amb[3],coeffs[3],coeffs1[3];
    uint8_t col_u8[3],col1_u8[3],amb_u8[3];
    uint8_t num_dir;
};
static NativeGpuLight native_gpu_lights[256];
static unsigned native_gpu_light_tag;
static unsigned native_gpu_world_triangles,native_gpu_world_loads,native_gpu_world_resolves;
static unsigned native_gpu_bounds_tested,native_gpu_bounds_rejected;
#include "pica_room_vbo.h"
static PicaRoomVbo native_room_vbo;
struct NativeGpuVertex {
    uintptr_t room_address;
    float xyz[3];
    unsigned matrix_tag,light_tag;
    int8_t nx,ny,nz;
    bool valid,deferred,lit_deferred;
};
static NativeGpuVertex native_gpu_vertices[MAX_VERTICES];
static bool native_reference_background,native_reference_background_forced;
extern "C" void native_graphics_reference_background(int enabled){native_reference_background=enabled!=0;}
extern "C" void native_graphics_reference_background_forced(int enabled){native_reference_background_forced=enabled!=0;}
static bool native_gpu_world_available() {
    if(native_scenery_kind==6)return false; // Faded actors preserve the CPU transparency path.
    if(native_scenery_kind==1 && (native_reference_background_forced || (native_reference_background && !(native_setting_gpu_rooms && native_setting_gpu_rooms()))))return false;
    static bool disabled=getenv("EOG_DISABLE_GPU_WORLD")!=nullptr;
    static bool wide=getenv("EOG_ENABLE_GPU_WORLD")!=nullptr;
    bool retained=native_pica_retained_supported && native_pica_retained_supported();
    bool enabled=!disabled && (wide || retained || native_scenery_kind==3 || native_scenery_kind==4);
    return enabled && native_pica_gpu_world && native_pica_gpu_world_supported && native_pica_gpu_world_supported();
}
struct LoadedVertex {''')
    pos=text.index('static void gfx_sp_vertex(size_t')
    text=text[:pos]+'''static void native_gpu_resolve_light(unsigned index) {
    if(index>=MAX_VERTICES)return;
    auto &g=native_gpu_vertices[index];
    if(!g.lit_deferred)return;
    auto &v=rsp.loaded_vertices[index];
    const auto &L=native_gpu_lights[g.light_tag];
    int r=L.amb_u8[0],gg=L.amb_u8[1],b=L.amb_u8[2];
    float intensity=(g.nx*L.coeffs[0]+g.ny*L.coeffs[1]+g.nz*L.coeffs[2])*(1.0f/127.0f);
    if(intensity>0.0f) {
        r+=intensity*L.col_u8[0];
        gg+=intensity*L.col_u8[1];
        b+=intensity*L.col_u8[2];
    }
    if(L.num_dir>1) {
        float i1=(g.nx*L.coeffs1[0]+g.ny*L.coeffs1[1]+g.nz*L.coeffs1[2])*(1.0f/127.0f);
        if(i1>0.0f) {
            r+=i1*L.col1_u8[0];
            gg+=i1*L.col1_u8[1];
            b+=i1*L.col1_u8[2];
        }
    }
    v.color.r=r>255?255:r;
    v.color.g=gg>255?255:gg;
    v.color.b=b>255?255:b;
    g.lit_deferred=false;
}
static void native_gpu_resolve(unsigned index) {
    if(index>=MAX_VERTICES)return;
    native_gpu_resolve_light(index);
    auto &g=native_gpu_vertices[index];
    if(!g.deferred)return;
    auto &v=rsp.loaded_vertices[index];
    const auto &rows=native_gpu_matrices[g.matrix_tag];
    v.x=g.xyz[0]*rows[0][0]+g.xyz[1]*rows[0][1]+g.xyz[2]*rows[0][2]+rows[0][3];
    v.y=g.xyz[0]*rows[1][0]+g.xyz[1]*rows[1][1]+g.xyz[2]*rows[1][2]+rows[1][3];
    v.clip_rej &= ~15;
    const float native_x_bound=native_stereo_x_bound(v.w,native_stereo_cull_s,native_stereo_cull_m);
    if(v.x<-native_x_bound)v.clip_rej|=1;if(v.x>native_x_bound)v.clip_rej|=2;
    if(v.y<-v.w)v.clip_rej|=4;if(v.y>v.w)v.clip_rej|=8;
    g.deferred=false;
    if(native_rsp_profile::enabled)native_gpu_world_resolves++;
}
'''+text[pos:]
    replace('    const size_t d75_di0 = dest_index; /* D75 probe: loop below mutates dest_index */', '''    bool gpu_load=native_scenery_active && native_gpu_world_available() && !tri_dbg() &&
        !(rsp.extra_geometry_mode & (NATIVE_WATCH_SCOPE|NATIVE_VIEWMODEL_SCOPE|NATIVE_GLASS_SCOPE|G_NO_CLIPPING_EXT));
    float gpu_rows[4][4];
    if(gpu_load)for(unsigned col=0;col<4;col++)for(unsigned row=0;row<4;row++)
        gpu_rows[row][col]=row==0?gfx_adjust_x_for_aspect_ratio(rsp.MP_matrix[col][0],rsp.MP_matrix[col][3]):rsp.MP_matrix[col][row];
    if(gpu_load && (!native_gpu_matrix_tag || memcmp(gpu_rows,native_gpu_matrix_rows,sizeof gpu_rows))) {
        if(native_gpu_matrix_tag+1<512) {
            memcpy(native_gpu_matrix_rows,gpu_rows,sizeof gpu_rows);native_gpu_matrix_tag++;
            memcpy(native_gpu_matrices[native_gpu_matrix_tag],gpu_rows,sizeof gpu_rows);
        }else gpu_load=false;
    }
    bool gpu_lit_load=gpu_load && (rsp.geometry_mode & G_LIGHTING) && !(rsp.geometry_mode & G_TEXTURE_GEN) &&
        (rsp.current_num_lights==2 || rsp.current_num_lights==3) && native_pica_gpu_world_lit_supported && native_pica_gpu_world_lit_supported();
    unsigned cur_light_tag=0;
    if(gpu_lit_load) {
        if(rsp.lights_changed) {
            for(int i=0;i<rsp.current_num_lights-1;i++)
                calculate_normal_dir(&rsp.current_lights[i],rsp.current_lights_coeffs[i]);
            if(rsp.lookat_enabled) {
                calculate_normal_dir(&rsp.lookat[0],rsp.current_lookat_coeffs[0]);
                calculate_normal_dir(&rsp.lookat[1],rsp.current_lookat_coeffs[1]);
            }
            rsp.lights_changed=false;
        }
        NativeGpuLight L={};
        const int ndir=rsp.current_num_lights-1;
        L.num_dir=(uint8_t)ndir;
        for(unsigned k=0;k<3;k++) {
            L.coeffs[k]=rsp.current_lights_coeffs[0][k];
            L.dir[k]=L.coeffs[k]*(1.0f/127.0f);
            L.col_u8[k]=rsp.current_lights[0].col[k];
            L.col[k]=L.col_u8[k]*(1.0f/255.0f);
            if(ndir>1) {
                L.coeffs1[k]=rsp.current_lights_coeffs[1][k];
                L.dir1[k]=L.coeffs1[k]*(1.0f/127.0f);
                L.col1_u8[k]=rsp.current_lights[1].col[k];
                L.col1[k]=L.col1_u8[k]*(1.0f/255.0f);
            }
            L.amb_u8[k]=rsp.current_lights[ndir].col[k];
            L.amb[k]=L.amb_u8[k]*(1.0f/255.0f);
        }
        if(native_gpu_light_tag && !memcmp(&L,&native_gpu_lights[native_gpu_light_tag],sizeof L))
            cur_light_tag=native_gpu_light_tag;
        else if(native_gpu_light_tag+1<256) {
            native_gpu_lights[++native_gpu_light_tag]=L;
            cur_light_tag=native_gpu_light_tag;
        } else gpu_lit_load=false;
    }
    const size_t d75_di0 = dest_index; /* D75 probe: loop below mutates dest_index */''')
    start=text.index('        float x = v->v.ob[0]');end=text.index('\n        short U =',start)
    old=text[start:end]
    # Only XY is deferred. Z/W remains exact for distance fog, LOD and shade.
    text=text[:start]+'''        auto &gpu=native_gpu_vertices[dest_index];
        gpu.room_address=gpu_load && native_scenery_kind==1 && !native_baked_packet ?
            uintptr_t(&vertices[i]) : 0;
        gpu.valid=gpu_load;
        gpu.deferred=gpu.valid;
        gpu.lit_deferred=false;
        if(gpu.valid) {
            for(unsigned axis=0;axis<3;axis++)gpu.xyz[axis]=v->v.ob[axis];
            gpu.matrix_tag=native_gpu_matrix_tag;
            if(native_rsp_profile::enabled)native_gpu_world_loads++;
        }
'''+old.replace('float x = ','float x = gpu.valid?0.f:').replace('float y = ','float y = gpu.valid?0.f:').replace('        x = gfx_adjust_x_for_aspect_ratio(x, w);','        if(!gpu.valid)x = gfx_adjust_x_for_aspect_ratio(x, w);')+text[end:]
    replace('''            int r = rsp.current_lights[rsp.current_num_lights - 1].col[0];
            int g = rsp.current_lights[rsp.current_num_lights - 1].col[1];
            int b = rsp.current_lights[rsp.current_num_lights - 1].col[2];

            for (int i = 0; i < rsp.current_num_lights - 1; i++) {
                float intensity = 0;
                intensity += vcn->x * rsp.current_lights_coeffs[i][0];
                intensity += vcn->y * rsp.current_lights_coeffs[i][1];
                intensity += vcn->z * rsp.current_lights_coeffs[i][2];
                intensity /= 127.0f;
                if (intensity > 0.0f) {
                    r += intensity * rsp.current_lights[i].col[0];
                    g += intensity * rsp.current_lights[i].col[1];
                    b += intensity * rsp.current_lights[i].col[2];
                }
            }

            d->color.r = r > 255 ? 255 : r;
            d->color.g = g > 255 ? 255 : g;
            d->color.b = b > 255 ? 255 : b;''','''            if (gpu_lit_load) {
                gpu.lit_deferred = true;
                gpu.light_tag = cur_light_tag;
                gpu.nx = vcn->x;
                gpu.ny = vcn->y;
                gpu.nz = vcn->z;
                d->color.r = (uint8_t)((int)vcn->x + 128);
                d->color.g = (uint8_t)((int)vcn->y + 128);
                d->color.b = (uint8_t)((int)vcn->z + 128);
            } else {
                int r = rsp.current_lights[rsp.current_num_lights - 1].col[0];
                int g = rsp.current_lights[rsp.current_num_lights - 1].col[1];
                int b = rsp.current_lights[rsp.current_num_lights - 1].col[2];

                for (int i = 0; i < rsp.current_num_lights - 1; i++) {
                    float intensity = 0;
                    intensity += vcn->x * rsp.current_lights_coeffs[i][0];
                    intensity += vcn->y * rsp.current_lights_coeffs[i][1];
                    intensity += vcn->z * rsp.current_lights_coeffs[i][2];
                    intensity /= 127.0f;
                    if (intensity > 0.0f) {
                        r += intensity * rsp.current_lights[i].col[0];
                        g += intensity * rsp.current_lights[i].col[1];
                        b += intensity * rsp.current_lights[i].col[2];
                    }
                }

                d->color.r = r > 255 ? 255 : r;
                d->color.g = g > 255 ? 255 : g;
                d->color.b = b > 255 ? 255 : b;
            }''')
    replace('static void gfx_sp_vertex_float(size_t n_vertices, size_t dest_index, const PortFloatVtx* vertices) {','''static void gfx_sp_vertex_float(size_t n_vertices, size_t dest_index, const PortFloatVtx* vertices) {
    for(size_t i=dest_index;i<MAX_VERTICES && i<dest_index+n_vertices;i++)native_gpu_vertices[i].valid=native_gpu_vertices[i].deferred=false;
    for(size_t i=dest_index;i<MAX_VERTICES && i<dest_index+n_vertices;i++)native_gpu_vertices[i].lit_deferred=false;''')
    # Reference path needs the original clip coordinates, including mixed matrices.
    replace('static void gfx_sp_tri1(uint8_t vtx1_idx, uint8_t vtx2_idx, uint8_t vtx3_idx, bool is_rect) {','''static void gfx_sp_tri1(uint8_t vtx1_idx, uint8_t vtx2_idx, uint8_t vtx3_idx, bool is_rect) {
    if(native_gpu_world_active)native_set_gpu_world(nullptr);
    native_gpu_resolve(vtx1_idx);native_gpu_resolve(vtx2_idx);native_gpu_resolve(vtx3_idx);''')
    # No altered packed-vertex cache entries leak across GPU/reference mode.
    pos=text.index('static void native_set_texture_lod(unsigned tier)')
    text=text[:pos]+'''static void native_set_gpu_world(const NativeGpuWorld *world) {
    if(!world && !native_gpu_world_active)return;
    if(world && native_gpu_world_active && !memcmp(world,&native_gpu_current,sizeof *world))return;
    gfx_flush();
    if(world)native_gpu_current=*world;
    if(native_pica_gpu_world)native_pica_gpu_world(world);
    native_gpu_world_active=world!=nullptr;
    native_invalidate_packed_vertices();
}
'''+text[pos:]
    replace('        buf_vbo[buf_vbo_len++] = vi->x;\n        buf_vbo[buf_vbo_len++] = clip_parameters.invert_y ? -vi->y : vi->y;\n        buf_vbo[buf_vbo_len++] = z;\n        buf_vbo[buf_vbo_len++] = w;','''        if(native_gpu_world_active) {
            const auto &g=native_gpu_vertices[vi-rsp.loaded_vertices];
            buf_vbo[buf_vbo_len++]=g.xyz[0];buf_vbo[buf_vbo_len++]=g.xyz[1];
            buf_vbo[buf_vbo_len++]=g.xyz[2];buf_vbo[buf_vbo_len++]=1.f;
        }else {
            buf_vbo[buf_vbo_len++] = vi->x;
            buf_vbo[buf_vbo_len++] = clip_parameters.invert_y ? -vi->y : vi->y;
            buf_vbo[buf_vbo_len++] = z;
            buf_vbo[buf_vbo_len++] = w;
        }''')
    # LOD visibility must be conservative until XY is resolved.
    replace('bool hidden=(a.clip_rej & b.clip_rej & c.clip_rej)!=0;','bool hidden=(a.clip_rej & b.clip_rej & c.clip_rej & ~15)!=0;')
    # GPU block before existing per-triangle batch loop.
    needle='    for(unsigned i=0;i<triangle_count;i++) {'
    replace(needle,'''    bool gpu=native_gpu_world_available() && triangle_count &&
        (rdp.other_mode_l & Z_UPD) && !(rdp.other_mode_l & CVG_X_ALPHA) &&
        (rdp.other_mode_l & ZMODE_DEC)!=ZMODE_DEC && !(rdp.other_mode_l & G_ZS_PRIM) &&
        !(rsp.geometry_mode & G_TEXTURE_GEN);
    NativeGpuWorld world={};
    bool gpu_lit=false;
    unsigned gpu_light_tag=0;
    uint32_t gpu_slots=0;
    if(gpu) {
        // A simplified mesh may use only a subset of the source vertices.
        gpu_slots=triangles==entry.triangles?vertex_mask:
            NativeSceneryBatches::vertex_mask(triangles,triangle_count);
        gpu=gpu_slots!=0;
    }
    if(gpu) {
        const auto &first=native_gpu_vertices[triangles[0].a];
        gpu=first.valid;if(first.valid)memcpy(world.rows,native_gpu_matrices[first.matrix_tag],sizeof world.rows);
        gpu_lit=first.lit_deferred;gpu_light_tag=first.light_tag;
        for(uint32_t bits=gpu_slots;gpu && bits;bits&=bits-1) {
            const auto &v=native_gpu_vertices[__builtin_ctz(bits)];
            if(!v.valid || v.matrix_tag!=first.matrix_tag)gpu=false;
            if(!v.lit_deferred || v.light_tag!=gpu_light_tag)gpu_lit=false;
        }
    }
    if(gpu) {
        native_prepare_triangles(false);
        // Screen-space noise and nonstandard depth conventions keep the reference.
        gpu=!(native_triangle_setup.comb->shader_id1 & 8) &&
            !native_triangle_setup.clip_parameters.z_is_from_0_to_1;
    }
    if(gpu) {
        gpu_lit=gpu_lit && native_triangle_setup.num_inputs==1 &&
            native_triangle_setup.comb->shader_input_mapping[0][0]==G_CCMUX_SHADE;
        if(gpu_lit) {
            const auto &L=native_gpu_lights[gpu_light_tag];
            world.lit=1;
            memcpy(world.light_dir,L.dir,sizeof world.light_dir);
            memcpy(world.light_col,L.col,sizeof world.light_col);
            memcpy(world.light1_dir,L.dir1,sizeof world.light1_dir);
            memcpy(world.light1_col,L.col1,sizeof world.light1_col);
            memcpy(world.ambient_col,L.amb,sizeof world.ambient_col);
        } else {
            for(uint32_t bits=gpu_slots;bits;bits&=bits-1)
                native_gpu_resolve_light(__builtin_ctz(bits));
        }
        world.cull=(rsp.geometry_mode&G_CULL_BOTH)==G_CULL_FRONT?1:
                   (rsp.geometry_mode&G_CULL_BOTH)==G_CULL_BACK?2:0;
        if((rsp.geometry_mode&G_CULL_BOTH)==G_CULL_BOTH)return count;
        if(native_triangle_setup.clip_parameters.invert_y) {
            for(float &v:world.rows[1])v=-v;
            if(world.cull)world.cull=3-world.cull;
        }
        bool active=false;
        for(unsigned i=0;i<triangle_count;i++) {
            const auto &t=triangles[i];
            auto *a=&rsp.loaded_vertices[t.a],*b=&rsp.loaded_vertices[t.b],*c=&rsp.loaded_vertices[t.c];
            // Near-plane interpolation must use the reference clipper even
            // with View distance=Original (no custom distance-fog scope).
            bool boundary=a->w<=0 || b->w<=0 || c->w<=0 ||
                a->z+a->w<=1e-4f || b->z+b->w<=1e-4f || c->z+c->w<=1e-4f;
            bool hidden=false;
            if(native_distance_fog_active) {
                float end=native_distance_fog.end_ndc;
                float da=end*a->w-a->z,db=end*b->w-b->z,dc=end*c->w-c->z;
                hidden=da<=0 && db<=0 && dc<=0;
                boundary=boundary || da<=0 || db<=0 || dc<=0;
            }
            if(native_baked_packet) {
                const auto &ga=native_gpu_vertices[t.a],&gb=native_gpu_vertices[t.b],&gc=native_gpu_vertices[t.c];
                if(!memcmp(ga.xyz,gb.xyz,sizeof ga.xyz) || !memcmp(ga.xyz,gc.xyz,sizeof ga.xyz) || !memcmp(gb.xyz,gc.xyz,sizeof ga.xyz)) {
                    if(native_rsp_profile::enabled){native_baked_removed++;if(native_mesh_output)native_mesh_output--;}
                    continue;
                }
            }
            if(hidden)continue;
            if(boundary) {
                submit();native_set_gpu_world(nullptr);active=false;
                unsigned saved_idx[3]={t.a,t.b,t.c};
                bool saved_lit[3]={};
                uint8_t saved_rgb[3][3]={};
                if(world.lit)for(unsigned k=0;k<3;k++) {
                    saved_lit[k]=native_gpu_vertices[saved_idx[k]].lit_deferred;
                    saved_rgb[k][0]=rsp.loaded_vertices[saved_idx[k]].color.r;
                    saved_rgb[k][1]=rsp.loaded_vertices[saved_idx[k]].color.g;
                    saved_rgb[k][2]=rsp.loaded_vertices[saved_idx[k]].color.b;
                }
                gfx_sp_tri1(t.a,t.b,t.c,false);prepared=false;
                if(world.lit)for(unsigned k=0;k<3;k++)if(saved_lit[k]) {
                    native_gpu_vertices[saved_idx[k]].lit_deferred=true;
                    rsp.loaded_vertices[saved_idx[k]].color.r=saved_rgb[k][0];
                    rsp.loaded_vertices[saved_idx[k]].color.g=saved_rgb[k][1];
                    rsp.loaded_vertices[saved_idx[k]].color.b=saved_rgb[k][2];
                }
                if(native_rsp_profile::enabled)native_batch_fallback++;
                continue;
            }
            if(!active) {
                if(!prepared){native_prepare_triangles(false);prepared=true;}
                native_set_gpu_world(&world);active=true;
            }
            emit[pending*3]=a;emit[pending*3+1]=b;emit[pending*3+2]=c;pending++;
            if(native_rsp_profile::enabled){native_gpu_world_triangles++;native_batch_triangles++;if(native_scenery_kind==2 || native_scenery_kind==4)native_object_fast++;}
        }
        submit();
        return count;
    }
    native_set_gpu_world(nullptr);
    for(unsigned i=0;i<triangle_count;i++) {
        native_gpu_resolve(triangles[i].a);native_gpu_resolve(triangles[i].b);native_gpu_resolve(triangles[i].c);''')
    replace('    gfx_rapi->start_frame();','''    gfx_rapi->start_frame();
    native_gpu_matrix_tag=0;native_gpu_light_tag=0;native_gpu_world_active=false;native_gpu_world_triangles=native_gpu_world_loads=native_gpu_world_resolves=0;
    native_gpu_bounds_tested=native_gpu_bounds_rejected=0;native_cull_precise=0;
    memset(native_gpu_vertices,0,sizeof native_gpu_vertices);''')
    needle='    const uint64_t perf_t1 = perf_t0 ? gfx_perf_now_ns() : 0;'
    replace(needle,'''    if(native_rsp_profile::enabled)sysLogPrintf(LOG_NOTE,"GPU world: triangles=%u deferredXY=%u cpuResolved=%u",native_gpu_world_triangles,native_gpu_world_loads,native_gpu_world_resolves);
    if(native_rsp_profile::enabled)sysLogPrintf(LOG_NOTE,"GPU batch visibility: tested=%u rejectedBeforeMaterial=%u",native_gpu_bounds_tested,native_gpu_bounds_rejected);
    if(native_rsp_profile::enabled)sysLogPrintf(LOG_NOTE,"World winding: preciseFallbacks=%u",native_cull_precise);
'''+needle)
    return text
