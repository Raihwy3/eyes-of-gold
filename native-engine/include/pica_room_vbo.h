#ifndef EOG_PICA_ROOM_VBO_H
#define EOG_PICA_ROOM_VBO_H
#include <cstdint>
#include <cstring>
#include <cmath>

// The room loader owns source Vtx data. The PICA frame stream owns the
// final copy so stereo replay and in-flight frames never see replacements.
struct WorldVertex {
    int16_t pos[4];
    uint8_t color[4];
    float uv[2][2];
    int16_t uv2[2];
};
static_assert(sizeof(WorldVertex)==32);
struct PicaRoomDraw {
    WorldVertex vertices[32];
    float fog[32],fog_color[3];
    // RGB or RGBA, tightly packed per material input, once per unique slot.
    uint8_t colors[32][12];
    unsigned input_count,uniform_mask,uniform_alpha,lod_rgb,lod_alpha;
    bool lit,clip_space;
    float clip[32][4];
    uint8_t indices[192];
    unsigned count,vertices_used,texture_mask;
    bool use_alpha,use_fog;
};
struct PicaRoomVbo {
    static constexpr unsigned capacity=2048;
    struct Slot {uintptr_t address; WorldVertex vertex;};
    Slot cache[capacity]{};
    bool busy=false;
    static unsigned key(uintptr_t address) {
        return ((address>>4)^(address>>15))&(capacity-1);
    }
    template<class Vertex>
    void compile(const Vertex *src,unsigned count) {
        static_assert(sizeof(Vertex)==16);
        if(!src || !count || __atomic_test_and_set(&busy,__ATOMIC_ACQUIRE))return;
        if(count>capacity)count=capacity;
        for(unsigned i=0;i<count;i++) {
            uintptr_t address=uintptr_t(src+i);
            Slot &slot=cache[key(address)];
            slot.address=address;
            auto &out=slot.vertex;
            out={};
            memcpy(out.pos,src[i].v.ob,6);
            memcpy(out.color,src[i].v.cn,4);
            // Keep the authored UVs until the live texture scale is known.
            out.uv[0][0]=src[i].v.tc[0];
            out.uv[0][1]=src[i].v.tc[1];
        }
        __atomic_clear(&busy,__ATOMIC_RELEASE);
    }
    template<class Gpu>
    bool gather(const Gpu *gpu,const uint8_t *slots,unsigned count,WorldVertex *out) {
        if(count>32 || __atomic_test_and_set(&busy,__ATOMIC_ACQUIRE))return false;
        bool ok=true;
        for(unsigned i=0;i<count;i++) {
            const auto &g=gpu[slots[i]];
            const auto &s=cache[key(g.room_address)];
            if(!g.room_address || s.address!=g.room_address ||
               s.vertex.pos[0]!=g.xyz[0] || s.vertex.pos[1]!=g.xyz[1] ||
               s.vertex.pos[2]!=g.xyz[2]){ok=false;break;}
            out[i]=s.vertex;
        }
        __atomic_clear(&busy,__ATOMIC_RELEASE);
        return ok;
    }
    // A changed LOD or evicted template can still use the compact path.
    // Only the integer positions representable by WorldVertex are eligible.
    template<class Gpu>
    static bool rebuild(const Gpu *gpu,const uint8_t *slots,unsigned count,WorldVertex *out) {
        for(unsigned i=0;i<count;i++) {
            out[i]={};
            for(unsigned axis=0;axis<3;axis++) {
                float x=gpu[slots[i]].xyz[axis];
                if(!(x>=-32768.f && x<=32767.f) || float(int16_t(x))!=x)return false;
                out[i].pos[axis]=int16_t(x);
            }
        }
        return true;
    }
    template<class Setup>
    static float coordinate(const Setup &s,unsigned t,unsigned axis,float raw,bool rect=false) {
        float value=(raw/32.f)*s.uv_shift[t][axis]-s.uv_origin[t][axis];
        unsigned size=axis?s.tex_height[t]:s.tex_width[t];
        if(axis?s.wrap_t[t]:s.wrap_s[t]) {
            float period=axis?s.wrap_th[t]:s.wrap_tw[t];
            value=std::fmod(value,period);
            if(value<0)value+=period;
            value+=axis?s.wrap_ult[t]:s.wrap_uls[t];
            if(value>size)value=float(size)-.5f;
        }
        if(!rect && s.uv_half)value*=.5f;
        if(!rect && s.uv_linear)value+=.5f;
        value=s.uv_power2[t][axis]?value*s.uv_inverse[t][axis]:value/size;
        if(s.tm&(1u<<(2*t+axis))) {
            if(value<0)value=0;
            if(value>s.uv_clamp[t][axis])value=s.uv_clamp[t][axis];
        }
        return value;
    }
};
#endif
