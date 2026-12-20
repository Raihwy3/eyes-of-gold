#include "pica_portal.h"
#include "native_weapon_stereo.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <initializer_list>

int main() {
    assert(pica_portal_pad(0,0,400)==1);
    unsigned checked=0;
    for(float width:{160.f,320.f,400.f})
    for(float slider:{0.f,.1f,.5f,1.f,1.5f,2.f})
    for(float convergence:{500.f,3000.f,6000.f,10000.f}) {
        float s=slider*native_stereo_profile::separation;
        uint32_t eyes=pica_portal_pack(s,convergence);
        for(float nearest:{0.f,10.f,125.f,720.f,3000.f,12000.f}) {
            float pad=pica_portal_pad(eyes,nearest,width);
            assert(pad>=1 && pad<=width+1);
            for(float w:{10.f,125.f,720.f,3000.f,12000.f,1e8f}) {
                if(w<nearest)continue;
                for(bool right:{false,true}) {
                    float d=native_stereo_eye_translation(slider,right,false,convergence)/w+(right?-s:s);
                    float pixels=std::fabs(d)*width*.5f;
                    assert(pad>=std::fmin(width,pixels)+.999f);
                    ++checked;
                }
            }
        }
    }
    // A portal edge projected at x=160 with W=750 shifts 18px at full depth.
    assert(pica_portal_pad(pica_portal_pack(.03f,3000),750,400)>=19.f);
    std::printf("PASS portal coverage for %u left/right samples and mono rounding\n",checked);
}
