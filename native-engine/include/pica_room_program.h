#ifndef EOG_PICA_ROOM_PROGRAM_H
#define EOG_PICA_ROOM_PROGRAM_H
#include "native_scenery_batches.h"

// The load worker resolves TRI1/TRI4 runs against the sorted, immutable
// catalog. Only a one-based ID is shared. Never publish room pointers.
// A stale or colliding ID is harmless: the consumer checks the full run.
struct PicaRoomProgram {
    using Entry=NativeSceneryBatches::Entry;
    static constexpr unsigned capacity=8192;
    uint16_t ids[capacity]{};
    static unsigned slot(const Gfx *g) {
        uintptr_t key=(uintptr_t)g/sizeof(Gfx);
        return (key^(key>>13))&(capacity-1);
    }
    static bool triangle(const Gfx &g) {
        unsigned op=uint32_t(g.words.w0)>>24;
        return op==0xbf || op==0xb1;
    }
    // Consume only the straight-line geometry portion. Every state change,
    // branch or unsupported command returns control at its original address.
    template<class Load,class Draw>
    static unsigned execute(const Gfx *g,unsigned remaining,Load load,Draw draw) {
        unsigned i=0;
        while(i<remaining) {
            uint32_t word=g[i].words.w0;
            if((word>>24)==4) {
                unsigned bytes=word&65535u,dest=(word>>16)&15u;
                if(!bytes || bytes%16 || dest+bytes/16>32)break;
                load(g[i],bytes/16,dest);
                ++i;
            }else if(triangle(g[i])) {
                unsigned n=draw(i);
                if(!n || n>remaining-i)break;
                i+=n;
            }else break;
        }
        return i;
    }
    static int compare(const Gfx *g,unsigned n,const Entry &e) {
        for(unsigned j=0;j<n && j<e.words;j++) {
            uint32_t a=g[j].words.w0,b=g[j].words.w1;
            if(a!=e.commands[j].w0)return a<e.commands[j].w0?-1:1;
            if(b!=e.commands[j].w1)return b<e.commands[j].w1?-1:1;
        }
        return n<e.words?-1:n>e.words?1:0;
    }
    unsigned compile(const Gfx *g,unsigned bytes,const Entry *data,unsigned count) {
        if(!g || !data || !count || count>65535)return 0;
        unsigned total=bytes/sizeof(Gfx),compiled=0;
        for(unsigned at=0;at<total;) {
            if(uint32_t(g[at].words.w0)>>24==0xb8)break;
            if(!triangle(g[at])){++at;continue;}
            unsigned start=at++;
            while(at<total && at-start<32 && triangle(g[at]))++at;
            unsigned lo=0,hi=count;
            while(lo<hi) {
                unsigned mid=(lo+hi)/2;
                int order=compare(g+start,at-start,data[mid]);
                if(!order) {
                    __atomic_store_n(ids+slot(g+start),uint16_t(mid+1),__ATOMIC_RELAXED);
                    ++compiled;break;
                }
                if(order>0)lo=mid+1;else hi=mid;
            }
        }
        return compiled;
    }
    const Entry *resolve(const Gfx *g,unsigned remaining,const Entry *data,unsigned count) const {
        unsigned id=__atomic_load_n(ids+slot(g),__ATOMIC_RELAXED);
        if(!id || id>count)return nullptr;
        const auto &e=data[id-1];
        if(!e.words || e.words>remaining || e.words>32)return nullptr;
        if(e.words<32 && e.words<remaining && triangle(g[e.words]))return nullptr;
        return compare(g,e.words,e)?nullptr:&e;
    }
};
static_assert(sizeof(PicaRoomProgram)==16384);
#endif
