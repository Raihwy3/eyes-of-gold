"""Keep model-space batch templates and GPU meshes across frames.

Exact material/position/UV/shade/topology proofs own a monotonic token. View
matrices, fog factors and camera LOD are deliberately dynamic. Unknown cases
keep the reference packing path.
"""
def apply(text):
    signature='static void native_pack_triangles(LoadedVertex **emit_v,unsigned n_out_tris,bool is_rect) {'
    count='    const int n_emit_verts = n_out_tris * 3;'
    assert text.count(signature)==1 and text.count(count)==1
    text=text.replace(signature,signature.replace('bool is_rect)', 'bool is_rect,unsigned distinct=0)'))
    text=text.replace(count,'    const int n_emit_verts = distinct ? distinct : n_out_tris * 3;')
    needle='static unsigned native_run_scenery_batch(Gfx *cmd) {'
    helper=r'''
extern "C" void native_pica_retained_hint(uint64_t) __attribute__((weak));
#include "native_retained_index.h"
#include "pica_triangle_stream.h"
using NativeGpuStream=PicaTriangleStream<NativeSceneryBatches::max_triangles>;
struct NativeRetainedBatch {
    struct Input {float xyz[3],u,v;};
    NativeSceneryContext material;
    Input inputs[32];uint8_t indices[192];
    float data[32][40];uint64_t attributes[32];
    uint64_t token=0,last_used=0;unsigned vertices=0,corners=0,stride=0,hash=0;
};
static NativeRetainedBatch native_retained_batches[256];
static NativeRetainedIndex<256,64> native_retained_index;
static uint64_t native_retained_serial,native_retained_clock;
static unsigned native_retained_hits,native_retained_builds,native_retained_corners;
static unsigned native_retained_lookups,native_retained_misses,native_retained_evictions;
extern "C" int native_pica_room_draw(const PicaRoomDraw *) __attribute__((weak));
static unsigned native_room_draws,native_room_corners;
static bool native_room_vbo_enabled() {
    static const bool enabled=getenv("EOG_DISABLE_ROOM_VBO")==nullptr &&
        getenv("EOG_DISABLE_UV_PREP")==nullptr;
    return enabled && native_pica_room_draw;
}
static bool native_compact_batch(const uint8_t *slots,const uint8_t *indices,unsigned vertices,unsigned corners,
                                 LoadedVertex **clip=nullptr,bool rect=false) {
    const auto &s=native_triangle_setup;
    if(!native_room_vbo_enabled() || s.use_grayscale || s.num_inputs>3)return false;
    static PicaRoomDraw draw;
    draw.clip_space=clip!=nullptr;
    draw.input_count=s.num_inputs;
    draw.lit=!clip && native_gpu_current.lit!=0;
    draw.texture_mask=0;
    for(unsigned t=0;t<2;t++)if(s.used_textures[t]) {
        if(!s.tex_width[t] || !s.tex_height[t] || (s.wrap_s[t] && !(s.wrap_tw[t]>0)) ||
           (s.wrap_t[t] && !(s.wrap_th[t]>0)))return false;
        draw.texture_mask|=1u<<t;
    }
    if(!clip) {
        bool cached=(native_scenery_kind==1 || native_scenery_kind==7) &&
            native_room_vbo.gather(native_gpu_vertices,slots,vertices,draw.vertices);
        if(!cached && !PicaRoomVbo::rebuild(native_gpu_vertices,slots,vertices,draw.vertices))return false;
        memcpy(draw.indices,indices,corners);
    }
    draw.count=corners;draw.vertices_used=vertices;
    draw.use_fog=s.use_fog;draw.use_alpha=s.use_alpha;
    for(unsigned i=0;i<vertices;i++) {
        auto &v=clip?*clip[i]:rsp.loaded_vertices[slots[i]];
        if(clip) {
            draw.indices[i]=i;
            draw.clip[i][0]=v.x;
            draw.clip[i][1]=s.clip_parameters.invert_y?-v.y:v.y;
            draw.clip[i][2]=s.clip_parameters.z_is_from_0_to_1?(v.z+v.w)*.5f:v.z;
            draw.clip[i][3]=v.w;
        }
        auto &out=draw.vertices[i];
        // Fog, modified UVs and vertex shade are live even for static rooms.
        native_room_colors(&v,draw.colors[i]);
        draw.fog[i]=s.use_fog?v.fog_n/255.f:0.f;
        for(unsigned t=0;t<2;t++) {
            out.uv[t][0]=out.uv[t][1]=0;
            if(!s.used_textures[t])continue;
            out.uv[t][0]=PicaRoomVbo::coordinate(s,t,0,v.u,rect);
            out.uv[t][1]=PicaRoomVbo::coordinate(s,t,1,v.v,rect);
        }
    }
    gfx_flush();
    native_batch_metadata(draw.fog_color);
    draw.uniform_mask=native_batch_uniform;
    draw.uniform_alpha=native_batch_alpha_uniform;
    draw.lod_rgb=native_batch_lod_rgb;
    draw.lod_alpha=native_batch_lod_alpha;
    if(!native_pica_room_draw(&draw))return false;
    if(native_rsp_profile::enabled){native_room_draws++;native_room_corners+=corners;}
    return true;
}
static void native_submit_clip(LoadedVertex **emit,unsigned triangles,bool rect) {
    if(!native_gpu_world_active && native_room_vbo_enabled() && !tri_dbg()) {
        while(triangles) {
            unsigned span=std::min(triangles,10u);
            if(!native_compact_batch(nullptr,nullptr,span*3,span*3,emit,rect))break;
            triangles-=span;emit+=span*3;
        }
    }
    if(triangles)native_pack_triangles(emit,triangles,rect);
}
static bool native_replay_gpu(const uint8_t *stream,unsigned triangles,LoadedVertex **scratch) {
    static const bool disabled=getenv("EOG_DISABLE_RETAINED_MESHES")!=nullptr;
    if(!native_gpu_world_active || !triangles || triangles>64 || native_triangle_setup.use_grayscale)return false;
    uint8_t indices[192],slots[32],remap[32];
    memset(remap,255,sizeof remap);unsigned vertices=0,corners=triangles*3;
    for(unsigned i=0;i<corners;i++) {
        unsigned slot=stream[i];
        if(slot>=32)return false;
        unsigned j=remap[slot];
        if(j==255) {
            if(vertices==32)return false;j=vertices++;remap[slot]=j;slots[j]=slot;
            if(!native_gpu_vertices[slot].valid)return false;
        }
        indices[i]=j;
    }
    if(native_compact_batch(slots,indices,vertices,corners))return true;
    if(disabled || !native_pica_retained_hint || !native_pica_retained_supported ||
       !native_pica_retained_supported() || !native_reference_enabled() || !native_scenery_context)return false;
    // Only the retained fallback hashes a second copy of positions and UVs.
    NativeRetainedBatch::Input inputs[32];
    for(unsigned j=0;j<vertices;j++) {
        unsigned slot=slots[j];
        const auto &v=rsp.loaded_vertices[slot];const auto &g=native_gpu_vertices[slot];
        memcpy(inputs[j].xyz,g.xyz,sizeof g.xyz);inputs[j].u=v.u;inputs[j].v=v.v;
    }
    const auto &material=*native_scenery_cache.current_context;
    unsigned hash=native_scenery_cache.current_hash;
    auto mix=[&](const void *p,unsigned bytes) {
        const auto *b=(const uint8_t *)p;for(unsigned i=0;i<bytes;i++)hash=(hash^b[i])*16777619u;
    };
    mix(inputs,vertices*sizeof inputs[0]);mix(indices,corners);hash^=hash>>16;
    if(native_rsp_profile::enabled)native_retained_lookups++;
    int found_index=native_retained_index.find(hash,[&](unsigned i) {
        const auto &candidate=native_retained_batches[i];
        return candidate.token && candidate.hash==hash && candidate.vertices==vertices && candidate.corners==corners &&
           !memcmp(&candidate.material,&material,sizeof material) && !memcmp(candidate.inputs,inputs,vertices*sizeof inputs[0]) &&
           !memcmp(candidate.indices,indices,corners);
    });
    bool found=found_index>=0;
    if(!found && native_rsp_profile::enabled)native_retained_misses++;
    if(!found && native_retained_builds>=16)return false;
    // A dedicated synchronous producer draw gives the backend an unambiguous
    // token/span and consumes all template references before they can change.
    gfx_flush();
    unsigned entry_index=found?unsigned(found_index):native_retained_index.victim();
    auto &entry=native_retained_batches[entry_index];
    if(!found) {
        // A synchronous retained draw starts empty. Pack one vertex per
        // slot, then expand only references and IDs to logical draw order.
        for(unsigned j=0;j<vertices;j++)scratch[j]=&rsp.loaded_vertices[slots[j]];
        native_pack_triangles(scratch,triangles,false,vertices);
        unsigned stride=buf_vbo_len/vertices;
        assert(stride*vertices==buf_vbo_len);
        NativeGpuStream::scatter(native_vertex_refs,indices,corners);
        NativeGpuStream::scatter(native_vertex_ids,indices,corners);
        NativeGpuStream::scatter(native_attribute_ids,indices,corners);
        buf_vbo_len=stride*corners;
        if(stride>40){gfx_flush();return true;}
        entry.material=material;entry.vertices=vertices;entry.corners=corners;entry.hash=hash;entry.stride=stride;
        if(entry.token && native_rsp_profile::enabled)native_retained_evictions++;
        memcpy(entry.inputs,inputs,vertices*sizeof inputs[0]);memcpy(entry.indices,indices,corners);
        bool copied[32]={};
        for(unsigned i=0;i<corners;i++) {
            unsigned j=indices[i];if(copied[j])continue;copied[j]=true;
            memcpy(entry.data[j],native_vertex_refs[i],stride*sizeof(float));entry.attributes[j]=native_attribute_ids[i];
        }
        // Tokens are never recycled across stages or cache replacement.
        entry.token=++native_retained_serial;if(!entry.token)abort();native_retained_builds++;
        native_retained_index.install(entry_index,hash);
    }else {
        const auto &setup=native_triangle_setup;
        unsigned texture_floats=0;
        for(unsigned t=0;t<2;t++)if(setup.used_textures[t])texture_floats+=2+((setup.tm>>(2*t))&1)+((setup.tm>>(2*t+1))&1);
        unsigned fog_offset=4+texture_floats,channels=setup.use_alpha?4:3;
        unsigned input_offset=fog_offset+(setup.use_fog?4:0);
        for(unsigned i=0;i<vertices;i++) {
            const auto &v=rsp.loaded_vertices[slots[i]];float *p=entry.data[i];
            if(setup.use_fog)p[fog_offset+3]=v.fog_n/255.f;
            // Geometry/UVs survive pose and damage-colour changes. Refresh
            // only shade inputs, once per unique vertex rather than corner.
            for(unsigned j=0;j<setup.num_inputs;j++) {
                unsigned at=input_offset+j*channels;
                unsigned rgb=setup.comb->shader_input_mapping[0][j];
                if(rgb==G_CCMUX_SHADE){p[at]=native_unorm8(v.color.r);p[at+1]=native_unorm8(v.color.g);p[at+2]=native_unorm8(v.color.b);}
                if(rgb==G_CCMUX_SHADE_ALPHA)for(unsigned k=0;k<3;k++)p[at+k]=native_unorm8(v.color.a);
                if(setup.use_alpha && setup.comb->shader_input_mapping[1][j]==G_CCMUX_SHADE)p[at+3]=native_unorm8(v.color.a);
            }
            if(rdp.other_mode_h&G_TL_LOD) {
                float fraction=std::max(0.f,std::min(v.w/1024.f,1.f));
                float value=native_unorm8(uint8_t((.7f+fraction*.3f)*255.f));
                for(unsigned j=0;j<setup.num_inputs;j++) {
                    if(setup.comb->shader_input_mapping[0][j]==G_CCMUX_LOD_FRACTION)
                        for(unsigned k=0;k<3;k++)p[input_offset+j*channels+k]=value;
                    if(setup.use_alpha && setup.comb->shader_input_mapping[1][j]==G_CCMUX_LOD_FRACTION)p[input_offset+j*channels+3]=value;
                }
            }
        }
        float fog[3]={};native_batch_metadata(fog);
        for(unsigned i=0;i<corners;i++) {
            unsigned j=indices[i];native_vertex_refs[i]=entry.data[j];
            native_vertex_ids[i]=(uint64_t(native_packed_generation)<<8)|(slots[j]+1);
            native_attribute_ids[i]=0; // Shade is dynamic; old static-attribute IDs do not apply.
        }
        buf_vbo_len=corners*entry.stride;buf_vbo_num_tris=triangles;
        native_retained_hits++;native_retained_corners+=corners;
    }
    entry.last_used=++native_retained_clock;
    native_retained_index.touch(entry_index);
    native_pica_retained_hint(entry.token);gfx_flush();native_pica_retained_hint(0);
    return true;
}
'''
    # Reuse the game's live combiner sources, including byte rounding of
    # camera LOD, without serializing vertices into the float staging buffer.
    start=text.index('        for (int j = 0; j < num_inputs; j++) {',text.index('    const size_t native_pack_start='))
    end=text.index('        if(native_scenery_store) {',start)
    colors=text[start:end]
    for component in ('r','g','b','color->a'):
        source='buf_vbo[buf_vbo_len++] = native_unorm8('+component+');'
        assert colors.count(source)==1
        colors=colors.replace(source,'*out++ = uint8_t('+component+');')
    assert 'buf_vbo' not in colors
    helper="""static void native_room_colors(LoadedVertex *vi,uint8_t *out) {
    const auto &s=native_triangle_setup;
    const auto *comb=s.comb;
    int num_inputs=s.num_inputs;
    bool use_alpha=s.use_alpha;
    float w=vi->w;
"""+colors+"}\n"+helper
    assert text.count(needle)==1
    text=text.replace(needle,helper+'\n'+needle)
    needle='            native_pack_triangles(emit+done*3,span,false);done+=span;'
    # The earlier prepared CPU helper has a similarly named loop. Only change
    # the common submit lambda after the new helper.
    # Keep CPU submissions pointer-based. GPU submissions use slot IDs
    # until an actual pack is needed (miss, disabled replay or large span).
    declaration='    LoadedVertex *emit[NativeSceneryBatches::max_triangles*3];unsigned pending=0;'
    assert text.count(declaration)==1
    text=text.replace(declaration,declaration+'\n    NativeGpuStream gpu_stream;bool indexed_emit=false;')
    push='            emit[pending*3]=a;emit[pending*3+1]=b;emit[pending*3+2]=c;pending++;'
    assert text.count(push)==1
    text=text.replace(push,'            indexed_emit=true;gpu_stream.put(pending++,t.a,t.b,t.c);')
    at=text.index('    auto submit=[&]() {',text.index('static unsigned native_run_scenery_batch'))
    end=text.index('    bool gpu=',at)
    body=text[at:end];assert body.count(needle)==1
    body=body.replace(needle,'''            if(indexed_emit) {
                span=std::min(span,64u);
                const auto *stream=gpu_stream.slots+done*3;
                if(!native_gpu_world_active || !native_replay_gpu(stream,span,emit)) {
                    NativeGpuStream::expand(stream,span,rsp.loaded_vertices,emit);
                    native_pack_triangles(emit,span,false);
                }
            }else native_pack_triangles(emit+done*3,span,false);
            done+=span;''')
    text=text[:at]+body+text[end:]
    needle='    gfx_rapi->start_frame();'
    text=text.replace(needle,needle+'\n    native_room_draws=native_room_corners=native_retained_hits=native_retained_builds=native_retained_corners=0;native_retained_lookups=native_retained_misses=native_retained_evictions=0;')
    needle='    const uint64_t perf_t1 = perf_t0 ? gfx_perf_now_ns() : 0;'
    text=text.replace(needle,'''    if(native_rsp_profile::enabled)sysLogPrintf(LOG_NOTE,"Room VBO: draws=%u corners=%u",native_room_draws,native_room_corners);
    if(native_rsp_profile::enabled)sysLogPrintf(LOG_NOTE,"Retained mesh producer: hits=%u builds=%u reusedCorners=%u bytes=%u",native_retained_hits,native_retained_builds,native_retained_corners,(unsigned)sizeof native_retained_batches);
    if(native_rsp_profile::enabled)sysLogPrintf(LOG_NOTE,"Retained mesh index: lookups=%u misses=%u capacityEvictions=%u bytes=%u",native_retained_lookups,native_retained_misses,native_retained_evictions,(unsigned)sizeof native_retained_index);
'''+needle)
    return text
