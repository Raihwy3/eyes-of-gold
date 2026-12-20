"""Generate the native GBI decoder with the port's existing RSP and RDP handlers."""

def apply(text):
    start=text.index('static void gfx_run_dl(Gfx* cmd) {')
    finish=text.index('\nstatic void gfx_sp_reset()',start)
    body=text[start:finish]
    # The cursor belongs to PicaGbiStream. The generated handler reports the
    # number of commands consumed, including rectangle payloads.
    a=body.index('        if(native_material_noop(')
    b=body.index('        switch(opcode) {',a)
    batches=body[a:b]
    assert batches.count('cmd+=taken;continue;')==2
    batches=batches.replace('cmd+=taken;continue;', 'return taken;').replace('cmd++;continue;', 'return 1;')
    a=body.index('        // gfx_print_cmd(cmd);',b)
    b=body.index('            case G_DL: {',a)
    c=body.index('            case (uint8_t)G_SETGEOMETRYMODE:',b)
    d=body.rindex('        ++cmd;')
    handlers=body[a:b]+body[c:d]
    assert handlers.count('return;')==1 and 'gfx_run_dl(' not in handlers
    handlers=handlers.replace('                (void)dListStart;','').replace('return;', 'return 0;')
    native='''#include "pica_gbi_stream.h"
static unsigned native_gbi_execute(Gfx *cmd,unsigned opcode) {
    const Gfx *first=cmd;
'''+batches+'''
    if(opcode!=(uint8_t)G_TRI1 && opcode!=(uint8_t)G_TRI4) {
        native_invalidate_packed_vertices();
        if(opcode!=G_VTX && opcode!=G_MTX && opcode!=(uint8_t)G_POPMTX)
            native_triangle_setup_dirty=true;
    }
'''+handlers+'''
    return unsigned(cmd-first)+1;
}
static void gfx_run_dl(Gfx *cmd) {
    PicaGbiStream<Gfx,(uint8_t)G_DL,(uint8_t)G_ENDDL>::run(cmd,
        [](uintptr_t address){return (Gfx *)seg_addr(address);},
        native_gbi_execute,
        [](Gfx *at){
            static unsigned warnings=0;
            if(warnings<8){warnings++;sysLogPrintf(LOG_ERROR,"Invalid GBI display list link at %p",(void *)at);}
        });
}
'''
    text=text[:start]+native+text[finish:]
    # Transparent rooms share the vertex cache and ordered submissions.
    # Do not apply opaque simplification or the opaque depth-write test.
    def replace(old,new):
        nonlocal text
        assert text.count(old)==1,old
        text=text.replace(old,new)
    replace('native_scenery_active=native_scenery_kind==1 ||',
            'native_scenery_active=native_scenery_kind==1 || native_scenery_kind==7 ||')
    replace('if(native_scenery_kind==1 && (native_reference_background_forced',
            'if((native_scenery_kind==1 || native_scenery_kind==7) && (native_reference_background_forced')
    replace('gpu.room_address=gpu_load && native_scenery_kind==1 &&',
            'gpu.room_address=gpu_load && (native_scenery_kind==1 || native_scenery_kind==7) &&')
    replace('if(native_lod_world_scale>0 && native_lod_strength>0) {',
            'if(native_scenery_kind!=7 && native_lod_world_scale>0 && native_lod_strength>0) {')
    replace('(simple_glass || ((rdp.other_mode_l & Z_UPD) &&',
            '(simple_glass || (((rdp.other_mode_l & Z_UPD) || native_scenery_kind==7) &&')
    # Preserve the float producer for prepared-cache construction and
    # diagnostic backends. Direct submissions only replace final draws.
    anchor='static void native_pack_triangles(LoadedVertex **emit_v,'
    replace(anchor,'static void native_submit_clip(LoadedVertex **,unsigned,bool);\n'+anchor)
    for args in ('emit_v,n_out_tris,is_rect','emit+done*3,span,false','emit,2,true'):
        prefix='}else ' if args.startswith('emit+') else '    '
        replace(prefix+'native_pack_triangles('+args+');',prefix+'native_submit_clip('+args+');')
    replace('if(!native_probe_disabled && i>=native_probe_until',
            'if(!native_room_vbo_enabled() && !native_probe_disabled && i>=native_probe_until')
    return text
