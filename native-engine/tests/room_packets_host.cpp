#include <cstdint>
struct Gfx {struct {uintptr_t w0,w1;} words;};
#include "native_room_packets_runtime.h"
#include <cassert>
#include <cstdio>
static NativeRoomPackets packets;
int main() {
    static PicaRoomProgram plan;
    packets.program=&plan;
    packets.begin_frame();
    assert(packets.size && packets.size<=packets.capacity);
    unsigned visits=0,longest=0,entries=0;
    for(unsigned head:packets.heads) {
        unsigned depth=0;
        for(unsigned id=head;id;id=packets.links[id-1]) {
            assert(id<=packets.size && ++entries<=packets.size);
            visits+=++depth;
        }
        longest=std::max(longest,depth);
    }
    assert(entries==packets.size && longest>1);
    printf("Room index %u candidates across %u hits, longest chain %u, runtime %zu bytes\n",visits,entries,longest,sizeof(packets));
    NativeSceneryBatches original;
    Gfx commands[33]{};unsigned total=0,distinct=0;
    for(unsigned i=0;i<native_room_packet_count;i++) {
        const auto &e=native_room_packets[i];
        for(unsigned j=0;j<e.words;j++){commands[j].words.w0=e.commands[j].w0;commands[j].words.w1=e.commands[j].w1;}
        commands[e.words].words.w0=0xb8000000u;
        NativeRoomPacketScope scope{commands,unsigned((e.words+1)*sizeof(Gfx)),17,i+1};packets.scope(&scope);
        unsigned count=0;
        assert(plan.compile(commands,scope.bytes,native_room_packets,native_room_packet_count)==1);
        assert(plan.resolve(commands,e.words-1,native_room_packets,native_room_packet_count)==nullptr);
        if(e.words<32) {
            commands[e.words].words.w0=0xbf000000;
            assert(!plan.resolve(commands,e.words+1,native_room_packets,native_room_packet_count));
            commands[e.words].words.w0=0xb8000000;
        }
        commands[0].words.w1^=1;
        assert(!plan.resolve(commands,e.words,native_room_packets,native_room_packet_count));
        commands[0].words.w1^=1;
        uint32_t bound=0,decoded=0;auto *found=packets.get(commands,count,&bound);
        assert(found==&e && count==e.words && packets.compiled==i+1);
        auto &reference=original.get(e.commands,e.words,0xbf,0xb1,&decoded);
        bool seen[32]={};unsigned unique=0;
        for(unsigned j=0;j<e.count;j++){
            const auto &t=e.triangles[j];
            for(unsigned k:{t.a,t.b,t.c}){
                assert(k<32 && (bound & (1u<<k)));
                if(!seen[k]){seen[k]=true;unique++;}
            }
        }
        assert(bound==decoded && unsigned(__builtin_popcount(bound))==unique);
        distinct+=unique;
        assert(reference.count==found->count && !memcmp(reference.triangles,found->triangles,e.count*sizeof(e.triangles[0])));
        unsigned binds=packets.binds;
        for(unsigned frame=0;frame<10;frame++){bound=0;assert(packets.get(commands,count,&bound)==found && bound==decoded);assert(packets.binds==binds);}
        total+=e.count;
        // Reused room memory is not an identity: only a load generation is.
        commands[0].words.w0=0;
        scope.generation+=10000;packets.scope(&scope);
        assert(!packets.get(commands,count));
        scope.bytes=sizeof(Gfx)-1;packets.scope(&scope);assert(!packets.get(commands,count));
        packets.scope(nullptr);assert(!packets.get(commands,count));
    }
    Gfx stream[6]{};
    stream[0].words.w0=0x04030020;
    stream[1].words.w0=0xbf000000;
    stream[2].words.w0=0xb1000000;
    stream[3].words.w0=0x04000010;
    stream[4].words.w0=0xfc000000;
    unsigned loads=0,draws=0;
    auto load=[&](const Gfx &g,unsigned n,unsigned dest){
        if(!loads)assert(&g==stream && n==2 && dest==3);
        else assert(&g==stream+3 && n==1 && dest==0);
        ++loads;
    };
    auto draw=[&](unsigned i){assert(i==1);++draws;return 2u;};
    assert(plan.execute(stream,6,load,draw)==4 && loads==2 && draws==1);
    assert(plan.execute(stream+1,2,load,[](unsigned){return 0u;})==0);
    stream[0].words.w0=0x04000011;
    assert(plan.execute(stream,6,load,draw)==0);
    stream[0].words.w0=0x040f0200;
    assert(plan.execute(stream,6,load,draw)==0);
    printf("PASS %u load-time bindings and bounded direct geometry dispatch\n",packets.compiled);
    // A longer catalog uses the sorted fallback. Pad with copies of the
    // last entry and check both boundaries and a command absent from it.
    static NativeSceneryBatches::Entry large[NativeRoomPackets::capacity+1];
    std::copy_n(native_room_packets,native_room_packet_count,large);
    std::fill(large+native_room_packet_count,large+packets.capacity+1,native_room_packets[native_room_packet_count-1]);
    packets.prepare(large,packets.capacity+1);
    for(unsigned i:{0u,native_room_packet_count-1}) {
        const auto &e=large[i];
        for(unsigned j=0;j<e.words;j++)commands[j].words={e.commands[j].w0,e.commands[j].w1};
        assert(packets.lookup(commands,e.words,0)==large+i);
    }
    commands[0].words={0xbfffffff,0xffffffff};
    assert(!packets.lookup(commands,1,0));
    packets.begin_frame();
    for(unsigned i=0;i<packets.buckets;i++)
        assert(!packets.lookup(commands,1,i));
    NativeSceneryBatches::Entry malformed{};
    malformed.count=1;malformed.triangles[0].a=32;
    assert(!NativeSceneryBatches::vertex_mask(malformed));
    printf("PASS unique room slots: %u visits instead of %u corners per complete pass\n",distinct,total*3);
    printf("PASS offline room packets: %u programs / %u triangles exactly match original decoder; direct replay, reload generations, truncated buffers and unscoped fallback\n",native_room_packet_count,total);
}
