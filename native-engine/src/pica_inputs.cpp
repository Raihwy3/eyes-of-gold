#include "pica_color_plan.h"
#include <cmath>
static bool near(float a, float b) { return std::fabs(a - b) < .00001f; }
bool pica_plan_inputs_view(const float *data, size_t stride, size_t offset,
                      size_t count, unsigned inputs, bool alpha,
                      PicaInputPlan *plan,const float *const *refs) {
  auto row=[&](size_t v){return pica_vertex_at(data,stride,v,refs)+offset;};
  return pica_choose_inputs(row,count,inputs,alpha,plan,1.f,near);
}

bool pica_plan_inputs(const float *data,size_t stride,size_t offset,size_t count,unsigned inputs,bool alpha,PicaInputPlan *plan) {
 return pica_plan_inputs_view(data,stride,offset,count,inputs,alpha,plan,nullptr);
}
