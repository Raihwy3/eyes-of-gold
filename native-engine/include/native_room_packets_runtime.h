#ifndef EOG_NATIVE_ROOM_PACKETS_RUNTIME_H
#define EOG_NATIVE_ROOM_PACKETS_RUNTIME_H
#include <algorithm>
#include "pica_room_program.h"
#include "native_scenery_batches.h"
#include "native_room_packet_scope.h"
// Generated data deliberately has a different include path from the scope ABI.
#ifdef __3DS__
#include "native_derived.h"
#else
#include <native_room_packets_data.h>
#endif
struct NativeRoomPackets {
    struct Binding {uintptr_t address=0,base=0;unsigned room=0,generation=0,bytes=0;uint32_t mask=0;const NativeSceneryBatches::Entry *entry=nullptr;};
    Binding bindings[2048]{};
    NativeRoomPacketScope current{};
    unsigned hits=0,binds=0,misses=0,compiled=0;
    const PicaRoomProgram *program=nullptr;
    using Entry=NativeSceneryBatches::Entry;
    // One-based chains keep zero as the empty link. The mounted catalog
    // stays immutable for the game session. Larger catalogs remain usable.
    static constexpr unsigned buckets=2048,capacity=7680;
    uint16_t heads[buckets]{},links[capacity]{};
    const Entry *catalog=nullptr;
    unsigned size=0;
    static uint32_t mix(uint32_t hash,uint32_t a,uint32_t b) {
        return (((hash^a)*16777619u)^b)*16777619u;
    }
    static unsigned bucket(uint32_t hash) {
        hash^=hash>>16;
        hash*=0x7feb352du;
        return (hash^(hash>>15))%buckets;
    }
    void prepare(const Entry *data,unsigned length) {
        if(catalog==data && size==length)return;
        catalog=data;
        size=length;
        for(auto &binding:bindings)binding={};
        if(size>capacity)return;
        memset(heads,0,sizeof(heads));
        for(unsigned i=0;i<size;i++) {
            const auto &e=data[i];
            uint32_t hash=0;
            for(unsigned j=0;j<e.words;j++)
                hash=mix(hash,e.commands[j].w0,e.commands[j].w1);
            auto &head=heads[bucket(hash)];
            links[i]=head;
            head=i+1;
        }
    }
    const Entry *lookup(const Gfx *g,unsigned n,uint32_t hash) const {
        if(!n)return nullptr;
        // A hash only selects candidates. Check both halves of every command.
        auto compare=[&](const Entry &e){return PicaRoomProgram::compare(g,n,e);};
        if(size<=capacity) {
            for(unsigned id=heads[bucket(hash)];id;id=links[id-1]) {
                const auto &e=catalog[id-1];
                if(n==e.words && !compare(e))return &e;
            }
            return nullptr;
        }
        unsigned lo=0,hi=size;
        while(lo<hi){unsigned mid=(lo+hi)/2;if(compare(catalog[mid])>0)lo=mid+1;else hi=mid;}
        return lo<size && !compare(catalog[lo])?&catalog[lo]:nullptr;
    }
    void scope(const NativeRoomPacketScope *p){current=p?*p:NativeRoomPacketScope{};}
    void begin_frame(){prepare(native_room_packets,native_room_packet_count);scope(nullptr);hits=binds=misses=compiled=0;}
    const NativeSceneryBatches::Entry *get(const void *command,unsigned &count,uint32_t *mask=nullptr) {
        if(mask)*mask=0;
        const uintptr_t at=(uintptr_t)command,base=(uintptr_t)current.base;
        if(!base || !current.generation || at<base || at-base>=current.bytes || (at-base)%sizeof(Gfx)){misses++;return nullptr;}
        const unsigned remaining=(current.bytes-(at-base))/sizeof(Gfx);
        auto &binding=bindings[(at>>3)%2048];
        if(binding.address==at && binding.base==base && binding.room==current.room && binding.generation==current.generation && binding.bytes==current.bytes) {
            if(binding.entry){if(mask)*mask=binding.mask;count=binding.entry->words;hits++;return binding.entry;}
            misses++;return nullptr;
        }
        prepare(native_room_packets,native_room_packet_count);
        const auto *g=(const Gfx *)command;
        const Entry *entry=program?program->resolve(g,remaining,catalog,size):nullptr;
        if(entry)compiled++;
        else {
            unsigned n=0;
            uint32_t hash=0;
            while(n<32 && n<remaining && PicaRoomProgram::triangle(g[n])) {
                hash=mix(hash,g[n].words.w0,g[n].words.w1);
                n++;
            }
            entry=lookup(g,n,hash);
        }
        binding={at,base,current.room,current.generation,current.bytes,entry?NativeSceneryBatches::vertex_mask(*entry):0u,entry};
        if(mask)*mask=binding.mask;
        if(entry){count=entry->words;binds++;return entry;}
        misses++;return nullptr;
    }
};
static_assert(sizeof(NativeRoomPackets)<100*1024,"Room packet binding memory budget");
#endif
