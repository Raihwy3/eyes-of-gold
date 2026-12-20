#ifndef NATIVE_DIRECT_SFX_H
#define NATIVE_DIRECT_SFX_H
#include <stdint.h>
#define DIRECT_VOICES 23
#define DIRECT_STEP 64
struct DirectControl {
  uint32_t serial;
  unsigned row;
  float rate, left, right, send_left, send_right;
};
struct DirectBlock {
  struct DirectControl tick[1024 / DIRECT_STEP][DIRECT_VOICES];
};
int native_audio_direct_active(void);
int native_direct_candidate(const void *env);
void native_direct_start(const void *env, uintptr_t address);
int native_direct_pull(const void *env, unsigned offset, unsigned samples,
                       int dry, int wet, float ratio, float left, float right);
#endif
