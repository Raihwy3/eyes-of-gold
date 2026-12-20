#include "pica_triangle_stream.h"
#include "native_scenery_batches.h"
#include <native_room_packets_data.h>
#include <algorithm>
#include <cassert>
#include <cstdio>

int main() {
    using Stream=PicaTriangleStream<NativeSceneryBatches::max_triangles>;
    unsigned vertices[128]{},*expected[384],*expanded[384];
    unsigned runs=0,corners=0;
    for(const auto &packet:native_room_packets) {
        for(unsigned skip:{0u,3u}) {
            Stream stream;
            unsigned n=0;
            for(unsigned i=0;i<packet.count;i++) {
                if(skip && i%skip==0)continue;
                const auto t=packet.triangles[i];
                stream.put(n,t.a,t.b,t.c);
                expected[3*n]=vertices+t.a;
                expected[3*n+1]=vertices+t.b;
                expected[3*n+2]=vertices+t.c;
                ++n;
            }
            // Simulate a partially filled VBO, followed by a fresh span.
            for(unsigned done=0;done<n;) {
                unsigned span=std::min(n-done,done?128u:5u);
                auto *ids=stream.slots+3*done;
                Stream::expand(ids,span,vertices,expanded);
                unsigned *refs[384],unique=0;
                uint8_t indices[384],remap[128];
                std::fill_n(remap,128,255);
                for(unsigned j=0;j<span*3;j++) {
                    auto &id=remap[ids[j]];
                    if(id==255){id=unique;refs[unique++]=vertices+ids[j];}
                    indices[j]=id;
                }
                Stream::scatter(refs,indices,span*3);
                for(unsigned j=0;j<span*3;j++) {
                    assert(refs[j]==expanded[j]);
                    assert(expanded[j]==expected[done*3+j]);
                    assert(ids[j]==expected[done*3+j]-vertices);
                }
                done+=span;corners+=span*3;
            }
            ++runs;
        }
    }
    Stream full;
    for(unsigned i=0;i<128;i++)full.put(i,31,0,31);
    Stream::expand(full.slots,128,vertices,expanded);
    assert(expanded[381]==vertices+31 && expanded[382]==vertices && expanded[383]==vertices+31);
    printf("PASS %u full/filtered runs, %u corners, split spans and maximum batch\n",runs,corners);
}
