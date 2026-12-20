// Run just the room path against the same CPU backend and Citro3D mocks.
static void check_room_vbo() {
    struct Source {struct {int16_t ob[3];uint16_t flag;int16_t tc[2];uint8_t cn[4];} v;};
    struct Gpu {uintptr_t room_address;float xyz[3];};
    struct Setup {
        float uv_shift[2][2],uv_origin[2][2],uv_inverse[2][2],uv_clamp[2][2];
        bool uv_half,uv_linear,uv_power2[2][2];
        bool wrap_s[2],wrap_t[2];
        float wrap_tw[2],wrap_th[2],wrap_uls[2],wrap_ult[2];
        unsigned tm,tex_width[2],tex_height[2];
    } setup{};
    for(unsigned flags=0;flags<32;flags++)for(unsigned dim:{32u,61u}) {
        setup.wrap_s[0]=setup.wrap_t[0]=flags&16;
        setup.wrap_tw[0]=48;setup.wrap_th[0]=24;
        setup.wrap_uls[0]=3;setup.wrap_ult[0]=4;
        setup.tm=flags&3;setup.uv_half=flags&4;setup.uv_linear=flags&8;
        setup.tex_width[0]=setup.tex_height[0]=dim;
        for(unsigned axis=0;axis<2;axis++) {
            setup.uv_shift[0][axis]=axis?.25f:2.f;
            setup.uv_origin[0][axis]=1.25f;
            setup.uv_inverse[0][axis]=1.f/dim;
            setup.uv_power2[0][axis]=dim==32;
            setup.uv_clamp[0][axis]=.75f;
            for(int raw:{-32768,-111,0,127,254,3210,32767}) {
                float ref=raw/32.f*(axis?.25f:2.f)-1.25f;
                if(flags&16) {
                    float period=axis?24.f:48.f;
                    ref=fmodf(ref,period);
                    if(ref<0)ref+=period;
                    ref+=axis?4.f:3.f;
                    if(ref>dim)ref=dim-.5f;
                }
                if(flags&4)ref*=.5f;
                if(flags&8)ref+=.5f;
                ref/=dim;
                if(flags&(1u<<axis))ref=std::clamp(ref,0.f,.75f);
                assert(PicaRoomVbo::coordinate(setup,0,axis,raw)==ref);
            }
        }
    }
    static PicaRoomVbo cache;
    Source src[3]{};
    Gpu gpu[3]{};
    uint8_t slots[]={0,1,2};
    for(int i=0;i<3;i++) {
        src[i].v.ob[0]=i*90-45;src[i].v.ob[1]=100;src[i].v.ob[2]=-700;
        gpu[i].room_address=uintptr_t(src+i);
        for(unsigned j=0;j<3;j++)gpu[i].xyz[j]=src[i].v.ob[j];
        src[i].v.tc[0]=i*32;src[i].v.tc[1]=32;
        src[i].v.cn[0]=10+i;src[i].v.cn[1]=90;src[i].v.cn[2]=214;src[i].v.cn[3]=190;
    }
    cache.compile(src,3);
    PicaRoomDraw room{};
    assert(cache.gather(gpu,slots,3,room.vertices));
    gpu[2].xyz[0]++;
    assert(!cache.gather(gpu,slots,3,room.vertices));
    assert(PicaRoomVbo::rebuild(gpu,slots,3,room.vertices));
    assert(room.vertices[2].pos[0]==gpu[2].xyz[0]);
    gpu[2].xyz[0]+=.5f;
    assert(!PicaRoomVbo::rebuild(gpu,slots,3,room.vertices));
    gpu[2].xyz[0]-=1.5f;
    cache.busy=true;assert(!cache.gather(gpu,slots,3,room.vertices));cache.busy=false;
    world_indices=static_cast<uint16_t *>(calloc(MAX_VERTICES,sizeof(uint16_t)));
    assert(world_indices);
    clip_tilt_uniform=0;world_tilt_uniform=4;world_matrix_uniform=8;
    NativeGpuWorld world={};for(unsigned i=0;i<4;i++)world.rows[i][i]=1;
    selected[0]=1;selected[1]=2;
    world.cull=2;native_pica_gpu_world(&world);
    for(auto material:{std::pair<uint64_t,unsigned>{0x1000,0},{0x10001000,1},{0x1000,2},{0x10001000,3},{0x1000a08,0},{0xd000020d210c818aULL,0x17},{0xd000030d12181218ULL,0x13},{0x20d020d010c818aULL,0x13}}) {
        ShaderProgram shader={};shader.id0=material.first;shader.id1=material.second;shader.colors_logged=true;
        gfx_cc_get_features(shader.id0,shader.id1,&shader.cc);active=&shader;
        auto &c=shader.cc;
        assert(c.num_inputs<=3);
        room.input_count=c.num_inputs;
        assert(cache.gather(gpu,slots,3,room.vertices));
        room.vertices_used=3;room.count=6;room.use_fog=c.opt_fog;room.use_alpha=c.opt_alpha;
        room.texture_mask=unsigned(c.used_textures[0])|(unsigned(c.used_textures[1])<<1);
        room.fog_color[0]=.1f;room.fog_color[1]=.2f;room.fog_color[2]=.3f;
        std::vector<float> wide;
        uint64_t ids[6]={101,102,103,101,102,103};
        for(unsigned i=0;i<6;i++) {
            unsigned j=i%3;room.indices[i]=j;
            auto &v=room.vertices[j];
            for(unsigned k=0;k<3;k++)wide.push_back(v.pos[k]);
            wide.push_back(1);
            for(unsigned t=0;t<2;t++) {
                v.uv[t][0]=v.uv[t][1]=0;
                if(!c.used_textures[t])continue;
                wide.push_back(v.uv[t][0]=.1f*j);wide.push_back(v.uv[t][1]=.75f);
                if(c.clamp[t][0])wide.push_back(.8f);
                if(c.clamp[t][1])wide.push_back(.8f);
            }
            if(c.opt_fog) {
                for(float f:room.fog_color)wide.push_back(f);
                wide.push_back(room.fog[j]=.25f*j);
            }
            unsigned at=0;
            for(unsigned k=0;k<room.input_count;k++) {
                for(unsigned channel=0;channel<(c.opt_alpha?4u:3u);channel++) {
                    uint8_t value=v.color[channel];
                    if(k==1)value=c.num_inputs==3?255:102;
                    if(c.num_inputs==3 && !k)value=uint8_t(36+j*9);
                    room.colors[j][at++]=value;
                    wide.push_back(value/255.f);
                }
            }
        }
        auto first=world_vertex_count;
        native_pica_vertex_ids(wide.data(),ids,6);
        draw(wide.data(),wide.size(),2);barrier();
        native_pica_vertex_ids(nullptr,nullptr,0);
        const PicaInputPlan original=inputs;
        auto second=world_vertex_count;
        assert(second==first+3);
        auto base=world_index_count;
        room.indices[5]=3;assert(!native_pica_room_draw(&room));room.indices[5]=2;
        assert(native_pica_room_draw(&room));barrier();
        assert(inputs.primary==original.primary && inputs.constant==original.constant &&
               inputs.scalar==original.scalar && inputs.scalar_alpha==original.scalar_alpha &&
               inputs.primary_alpha==original.primary_alpha && inputs.primary_fixed_alpha==original.primary_fixed_alpha &&
               inputs.zero_third==original.zero_third);
        assert(world_vertex_count==second+3 && world_index_count==base+6);
        assert(!memcmp(world_vertices+first,world_vertices+second,3*sizeof(WorldVertex)));
        for(unsigned i=0;i<6;i++)assert(world_indices[base+i]==second+i%3);
        native_pica_gpu_world(nullptr);
        room.clip_space=true;
        for(unsigned j=0;j<3;j++) {
            for(unsigned k=0;k<3;k++)room.clip[j][k]=room.vertices[j].pos[k];
            room.clip[j][3]=1;
        }
        auto start=vertex_count;
        draw(wide.data(),wide.size(),2);barrier();
        assert(vertex_count==start+6);
        assert(native_pica_room_draw(&room));barrier();
        assert(vertex_count==start+12);
        assert(!memcmp(vertices+start,vertices+start+6,6*sizeof(Vertex)));
        room.clip_space=false;
        native_pica_gpu_world(&world);
    }
    native_pica_gpu_world(nullptr);
    puts("PASS compiled room buffers, stale and busy slots, compact clip and world PICA vertices and indices vs float path");
}
