#ifndef EOG_NATIVE_CULL_H
#define EOG_NATIVE_CULL_H
#include <cmath>
inline unsigned native_cull_precise=0;
inline float native_viewmodel_facing(float ax,float ay,float aw,
                                     float bx,float by,float bw,
                                     float cx,float cy,float cw);
/* Sign-equivalent to the reference winding test after its negative-W fix.
 * Work in homogeneous coordinates: division by a corner's zero/tiny W must
 * not turn a whole foreground triangle into Inf/NaN and change its winding. */
inline float native_triangle_facing(float ax,float ay,float aw,
                                    float bx,float by,float bw,
                                    float cx,float cy,float cw) {
  float p0=cy*bw,p1=by*cw,p2=bx*cw,p3=cx*bw,p4=cx*by,p5=bx*cy;
  float result=ax*(p0-p1)+ay*(p2-p3)+aw*(p4-p5);
  float error=(std::fabs(ax)*(std::fabs(p0)+std::fabs(p1))+
               std::fabs(ay)*(std::fabs(p2)+std::fabs(p3))+
               std::fabs(aw)*(std::fabs(p4)+std::fabs(p5)))*1.e-6f;
  if(std::fabs(result)>error)return result;
  // The float sign can flip while moving the camera. Only uncertain
  // determinants use double precision; never reject on a cancelled sign.
  ++native_cull_precise;
  return native_viewmodel_facing(ax,ay,aw,bx,by,bw,cx,cy,cw);
}
/* Camera-anchored weapon facets can be tiny relative to homogeneous positions.
 * This is also the adaptive world path's fallback when a float sign is
 * uncertain. Return orientation, not magnitude. */
inline float native_viewmodel_facing(float ax,float ay,float aw,
                                     float bx,float by,float bw,
                                     float cx,float cy,float cw) {
    double result=double(ax)*(double(cy)*bw-double(by)*cw)
                 +double(ay)*(double(bx)*cw-double(cx)*bw)
                 +double(aw)*(double(cx)*by-double(bx)*cy);
    return result>0?1.f:result<0?-1.f:0.f;
}
/* Stereo-aware horizontal clip bound for trivial frustum rejection.
 * World stereo shifts clip X by ±(m - s*w), bounded in magnitude by s*w + m. */
inline float native_stereo_x_bound(float w,float stereo_s,float stereo_m) {
    return stereo_s>0.f?(1.f+stereo_s)*w+stereo_m:w;
}
/* Stereo-aware homogeneous winding rejection for clip-space world triangles.
 * Shifting clip X by ±(m - s*w) leaves the s*w term's determinant contribution
 * at zero and changes the facing determinant by ±m * ((cy*bw - by*cw) +
 * (ay*cw - cy*aw) + (by*aw - ay*bw)). Reject on the CPU only when BOTH eyes
 * agree the triangle is culled; PICA hardware culling handles per-eye splits.
 * mode: 0 = none, 1 = G_CULL_FRONT, 2 = G_CULL_BACK, 3 = G_CULL_BOTH. */
inline bool native_triangle_stereo_culled(unsigned mode,
                                          float ax,float ay,float aw,
                                          float bx,float by,float bw,
                                          float cx,float cy,float cw,
                                          float stereo_m) {
    if(!mode)return false;
    if(mode==3)return true;
    if(!(stereo_m>0.f)) {
        float cross=native_triangle_facing(ax,ay,aw,bx,by,bw,cx,cy,cw);
        return mode==1?cross<=0.f:cross>=0.f;
    }
    double p0=double(cy)*bw,p1=double(by)*cw,p2=double(bx)*cw,p3=double(cx)*bw,p4=double(cx)*by,p5=double(bx)*cy;
    double det=double(ax)*(p0-p1)+double(ay)*(p2-p3)+double(aw)*(p4-p5);
    double reach=double(stereo_m)*1.02*std::fabs((p0-p1)+(double(ay)*cw-double(cy)*aw)+(double(by)*aw-double(ay)*bw));
    return mode==1?det<= -reach:det>=reach;
}
#endif
