"""Pass the original aiming sprite scope to the PICA backend."""
def interpreter(text):
    text='#include "native_reticle.h"\nextern "C" void native_pica_reticle(int) __attribute__((weak));\nextern "C" void native_pica_sky(int) __attribute__((weak));\n'+text
    old='static void gfx_sp_extra_geometry_mode(uint32_t clear, uint32_t set) {'
    assert text.count(old)==1
    text=text.replace(old,old+'\n    if((((rsp.extra_geometry_mode & ~clear)|set)^rsp.extra_geometry_mode)&NATIVE_RETICLE_SCOPE) {\n        gfx_flush();if(native_pica_reticle)native_pica_reticle((((rsp.extra_geometry_mode & ~clear)|set)&NATIVE_RETICLE_SCOPE)!=0);\n    }')
    text=text.replace(old,old+'\n    if((((rsp.extra_geometry_mode & ~clear)|set)^rsp.extra_geometry_mode)&NATIVE_SKY_SCOPE) {\n        gfx_flush();if(native_pica_sky)native_pica_sky((((rsp.extra_geometry_mode & ~clear)|set)&NATIVE_SKY_SCOPE)!=0);\n    }')
    # Capture pure perspective matrices from this display list, rather than a
    # mutable game global that may already describe the next queued frame.
    text='#include "native_dynamic_stereo.h"\nextern "C" void native_pica_projection(float,float,float,float) __attribute__((weak));\nstatic bool native_projection_valid;\nstatic float native_projection_coeffs[4];\n'+text
    old='    if (parameters & G_MTX_PROJECTION) {'
    assert text.count(old)==1
    text=text.replace(old,old+'''\n        if(parameters & G_MTX_LOAD){
            float coeffs[]={matrix[2][2],matrix[2][3],matrix[3][2],matrix[3][3]};
            if(native_stereo::Projection::from(coeffs[0],coeffs[1],coeffs[2],coeffs[3]).valid &&
               fabsf(matrix[0][3])+fabsf(matrix[1][3])+fabsf(matrix[3][0])+fabsf(matrix[3][1])<.000001f &&
               (!native_projection_valid || memcmp(coeffs,native_projection_coeffs,sizeof coeffs))){
                gfx_flush();
                if(native_pica_projection)native_pica_projection(coeffs[0],coeffs[1],coeffs[2],coeffs[3]);
                memcpy(native_projection_coeffs,coeffs,sizeof coeffs);native_projection_valid=true;
            }
        }''')
    old='    gfx_rapi->start_frame();'
    assert text.count(old)==1
    text=text.replace(old,old+'\n    native_projection_valid=false;')
    return text

def gun(text):
    text='#include "native_reticle.h"\n'+text
    a='        Gfx *envCommand = sp54;'
    b='        portCrosshairApplyTintCombine(envCommand);'
    assert text.count(a)==1 and text.count(b)==1
    text=text.replace(a,'        gDma0p(sp54++,0x3a,NATIVE_RETICLE_SCOPE,0xffffffu);\n'+a)
    text=text.replace(b,b+'\n        gDma0p(sp54++,0x3a,0,(~NATIVE_RETICLE_SCOPE)&0xffffffu);')
    return text

def level(text):
    text='#include "native_reticle.h"\n'+text
    old='            DL=native_distance_fog_current(&native_fog)?native_distance_fog_backdrop(DL):skyRender(DL);'
    assert text.count(old)==1
    text=text.replace(old,'            gDma0p(DL++,0x3a,NATIVE_SKY_SCOPE,0xffffffu);\n'+old+'\n            gDma0p(DL++,0x3a,0,(~NATIVE_SKY_SCOPE)&0xffffffu);')
    return text

def stereo_cull(text):
    """Widen CPU frustum/backface culling for stereo eyes and enable GPU culling."""
    def replace(a,b):
        nonlocal text
        assert text.count(a)==1,a
        text=text.replace(a,b)
    decls='''extern "C" void native_pica_stereo_cull(float *,float *) __attribute__((weak));
extern "C" void native_pica_clip_cull(unsigned) __attribute__((weak));
static float native_stereo_cull_s,native_stereo_cull_m;
static unsigned native_clip_cull_state;
'''
    helpers='''static inline unsigned native_cull_mode(uint32_t gm) {
    uint32_t m=gm&G_CULL_BOTH;
    return m==G_CULL_FRONT?1:m==G_CULL_BACK?2:m==G_CULL_BOTH?3:0;
}
static inline float native_active_stereo_m(bool is_rect) {
    if(!(native_stereo_cull_m>0.f) || is_rect)return 0.f;
    if(rsp.extra_geometry_mode&(NATIVE_WATCH_SCOPE|NATIVE_VIEWMODEL_SCOPE|NATIVE_SKY_SCOPE|NATIVE_RETICLE_SCOPE))return 0.f;
    return native_stereo_cull_m;
}
static inline void native_set_clip_cull(unsigned mode) {
    if(mode>2)mode=0;
    if(native_clip_cull_state==mode)return;
    gfx_flush();
    native_clip_cull_state=mode;
    if(native_pica_clip_cull)native_pica_clip_cull(mode);
}
'''
    replace('static bool native_projection_valid;', decls+'static bool native_projection_valid;')
    replace('    native_projection_valid=false;',
            '    native_projection_valid=false;\n    native_stereo_cull_s=0.f;native_stereo_cull_m=0.f;native_clip_cull_state=0;\n    if(native_pica_stereo_cull)native_pica_stereo_cull(&native_stereo_cull_s,&native_stereo_cull_m);')
    # Widen horizontal clip_rej in gfx_sp_vertex and gfx_sp_vertex_float.
    replace('''        if (x < -w) {
            d->clip_rej |= 1; // CLIP_LEFT
        }
        if (x > w) {
            d->clip_rej |= 2; // CLIP_RIGHT
        }''', '''        const float native_x_bound=native_stereo_x_bound(w,native_stereo_cull_s,native_stereo_cull_m);
        if (x < -native_x_bound) {
            d->clip_rej |= 1; // CLIP_LEFT
        }
        if (x > native_x_bound) {
            d->clip_rej |= 2; // CLIP_RIGHT
        }''')
    replace('''        if (x < -w) d->clip_rej |= 1;
        if (x > w) d->clip_rej |= 2;''', '''        const float native_x_bound=native_stereo_x_bound(w,native_stereo_cull_s,native_stereo_cull_m);
        if (x < -native_x_bound) d->clip_rej |= 1;
        if (x > native_x_bound) d->clip_rej |= 2;''')
    # Make gfx_sp_tri1 backface culling stereo-aware.
    replace('''        switch (rsp.geometry_mode & G_CULL_BOTH) {
            case G_CULL_FRONT:
                if (cross <= 0) {
                    if(native_vm_sample)native_vm_culled++;
                    if (tri_dbg()) d75d_note_rej(videoGetFrameCount(), 1);
                    return;
                }
                break;
            case G_CULL_BACK:
                if (cross >= 0) {
                    if(native_vm_sample)native_vm_culled++;
                    if (tri_dbg()) d75d_note_rej(videoGetFrameCount(), 1);
                    return;
                }
                break;
            case G_CULL_BOTH:
                // Why is this even an option?
                if (tri_dbg()) d75d_note_rej(videoGetFrameCount(), 1);
                return;
        }''', '''        const float native_cull_m=native_active_stereo_m(is_rect);
        const unsigned native_cm=native_cull_mode(rsp.geometry_mode);
        if (native_cull_m > 0.f) {
            if (native_triangle_stereo_culled(native_cm,v1->x,v1->y,v1->w,v2->x,v2->y,v2->w,v3->x,v3->y,v3->w,native_cull_m)) {
                if (tri_dbg()) d75d_note_rej(videoGetFrameCount(), 1);
                return;
            }
        } else switch (rsp.geometry_mode & G_CULL_BOTH) {
            case G_CULL_FRONT:
                if (cross <= 0) {
                    if(native_vm_sample)native_vm_culled++;
                    if (tri_dbg()) d75d_note_rej(videoGetFrameCount(), 1);
                    return;
                }
                break;
            case G_CULL_BACK:
                if (cross >= 0) {
                    if(native_vm_sample)native_vm_culled++;
                    if (tri_dbg()) d75d_note_rej(videoGetFrameCount(), 1);
                    return;
                }
                break;
            case G_CULL_BOTH:
                // Why is this even an option?
                if (tri_dbg()) d75d_note_rej(videoGetFrameCount(), 1);
                return;
        }''')
    # Apply per-eye GPU face culling for CPU clip-space world triangles.
    replace('static void native_prepare_triangles(bool is_rect) {',
            helpers+'static void native_prepare_triangles(bool is_rect) {\n    native_set_clip_cull(native_active_stereo_m(is_rect)>0.f?native_cull_mode(rsp.geometry_mode):0);')
    return text
