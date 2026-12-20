#ifndef EOG_PICA_TRIANGLE_STREAM_H
#define EOG_PICA_TRIANGLE_STREAM_H
#include <cstdint>

// The renderer emits a filtered subsequence of a validated batch. Keep
// its exact corner order, including repeated slots and winding.
template<unsigned MaxTriangles> struct PicaTriangleStream {
    uint8_t slots[MaxTriangles*3];
    void put(unsigned triangle,uint8_t a,uint8_t b,uint8_t c) {
        slots[3*triangle]=a;
        slots[3*triangle+1]=b;
        slots[3*triangle+2]=c;
    }
    // A first-use remap guarantees indices[i] <= i. Walk backwards so
    // repeated corners cannot overwrite a source needed by a later copy.
    template<class T>
    static void scatter(T *values,const uint8_t *indices,unsigned corners) {
        while(corners) {
            unsigned i=--corners;
            values[i]=values[indices[i]];
        }
    }
    template<class Vertex>
    static void expand(const uint8_t *src,unsigned triangles,Vertex *base,Vertex **out) {
        for(unsigned i=0;i<triangles*3;i++)out[i]=base+src[i];
    }
};
#endif
