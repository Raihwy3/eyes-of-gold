#ifndef NATIVE_GPU_WORLD_H
#define NATIVE_GPU_WORLD_H
/* Rows map model-space position to the same homogeneous clip coordinates
 * used by the reference renderer. Backend consumes/copies before return.
 * When lit != 0, light_dir is model-space direction pre-divided by 127.0f
 * and light_col / ambient_col are normalized [0,1] RGB colors. */
struct NativeGpuWorld {
  float rows[4][4];
  unsigned cull;
  unsigned lit;
  float light_dir[3];
  float light_col[3];
  float light1_dir[3];
  float light1_col[3];
  float ambient_col[3];
};
#endif
