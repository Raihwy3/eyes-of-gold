#ifndef EOG_NATIVE_SCENERY_BATCHES_H
#define EOG_NATIVE_SCENERY_BATCHES_H
#include <cstdint>
#include <cstring>
/* Compile bounded consecutive TRI1/TRI4 runs. Copy command content: no pointers
 * into unloadable room data or assumptions that an address stays unchanged. */
struct NativeSceneryBatches {
    static constexpr unsigned max_commands=32,max_triangles=128;
    struct Word {uint32_t w0,w1;};
    struct Triangle {uint8_t a,b,c;};
    struct Entry {unsigned hash,words,count;Word commands[max_commands];Triangle triangles[max_triangles];};
    // TRI4 encodes four-bit indices. TRI1 encodes byte indices scaled
    // by ten. Keep the serialized Entry layout unchanged for older caches.
    static uint32_t vertex_mask(const Entry &e) {return vertex_mask(e.triangles,e.count);}
    static uint32_t vertex_mask(const Triangle *triangles,unsigned count) {
        uint32_t mask=0;
        for(unsigned i=0;i<count;++i) {
            const auto &t=triangles[i];
            if((t.a|t.b|t.c)>=32)return 0;
            mask|=(1u<<t.a)|(1u<<t.b)|(1u<<t.c);
        }
        return mask;
    }
    static constexpr unsigned cache_slots=512;
    Entry entries[cache_slots]{};
    uint32_t masks[cache_slots]{};
    unsigned hits=0,builds=0;
    void begin_frame(){hits=builds=0;}
    const Entry &get(const Word *words,unsigned count,uint8_t tri1,uint8_t tri4,uint32_t *mask=nullptr) {
        uint32_t hash=count;
        for(unsigned i=0;i<count;i++) {
            hash=(hash^words[i].w0)*16777619u;
            hash=(hash^words[i].w1)*16777619u;
        }
        hash^=hash>>16;
        const unsigned idx=hash&(cache_slots-1u);
        auto &entry=entries[idx];
        if(entry.words==count && entry.hash==hash && !memcmp(entry.commands,words,count*sizeof(Word))) {if(mask)*mask=masks[idx];hits++;return entry;}
        entry.hash=hash;entry.words=count;entry.count=0;memcpy(entry.commands,words,count*sizeof(Word));
        for(unsigned i=0;i<count;i++) {
            const auto &w=words[i];unsigned op=w.w0>>24;
            if(op==tri1)entry.triangles[entry.count++]={uint8_t(((w.w1>>16)&255)/10),uint8_t(((w.w1>>8)&255)/10),uint8_t((w.w1&255)/10)};
            else if(op==tri4)for(unsigned t=0;t<4;t++) {
                uint8_t a=(w.w1>>(8*t))&15,b=(w.w1>>(8*t+4))&15,c=(w.w0>>(4*t))&15;
                if(a || b || c)entry.triangles[entry.count++]={a,b,c};
            }
        }
        masks[idx]=vertex_mask(entry);
        if(mask)*mask=masks[idx];
        builds++;return entry;
    }
};
static_assert(sizeof(NativeSceneryBatches)<=512*1024,"Compiled scenery batch budget");
#endif
