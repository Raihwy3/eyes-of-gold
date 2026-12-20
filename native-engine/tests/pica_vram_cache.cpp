#include "pica_vram_cache.h"
#include <cassert>
#include <cstdio>

int main() {
  // Reserve enforcement and alignment.
  assert(!pica_vram_can_fit(PICA_VRAM_RESERVE_BYTES + 1024u, 0u));
  assert(!pica_vram_can_fit(PICA_VRAM_RESERVE_BYTES + 1024u, 15u));
  assert(!pica_vram_can_fit(PICA_VRAM_RESERVE_BYTES + 1024u, 1025u));
  assert(pica_vram_can_fit(PICA_VRAM_RESERVE_BYTES + 1024u, 1024u));
  assert(!pica_vram_can_fit(PICA_VRAM_RESERVE_BYTES + 1023u, 1024u));
  assert(!pica_vram_can_fit(PICA_VRAM_RESERVE_BYTES - 16u, 16u));
  assert(!pica_vram_can_fit(0u, 16u));
  assert(!pica_vram_can_fit(100u, 16u));
  // Overflow safety when free_vram < reserve and large bytes.
  assert(!pica_vram_can_fit(PICA_VRAM_RESERVE_BYTES + 16u, 0xfffffff0u));

  // Promotion budget limit.
  assert(pica_vram_can_promote(PICA_VRAM_RESERVE_BYTES + 4096u, 4096u, 0u));
  assert(pica_vram_can_promote(PICA_VRAM_RESERVE_BYTES + 4096u, 4096u,
                               PICA_VRAM_MAX_PROMOTIONS - 1u));
  assert(!pica_vram_can_promote(PICA_VRAM_RESERVE_BYTES + 4096u, 4096u,
                                PICA_VRAM_MAX_PROMOTIONS));
  assert(!pica_vram_can_promote(PICA_VRAM_RESERVE_BYTES + 4080u, 4096u, 0u));

  // Idle frame threshold and uint32 wraparound.
  assert(!pica_vram_is_idle(10u, 10u));
  assert(!pica_vram_is_idle(100u, 70u));  // age == 30 (boundary, not idle)
  assert(pica_vram_is_idle(101u, 70u));   // age == 31 (idle)
  assert(!pica_vram_is_idle(10u, 20u));   // future/wrapped behind (age >= 2^31)
  assert(pica_vram_is_idle(20u, 0xfffffff0u));   // age == 36
  assert(!pica_vram_is_idle(10u, 0xfffffff0u));  // age == 26
  assert(pica_vram_is_idle(15u, 0xfffffff0u));   // age == 31

  // Queue deduplication, zero rejection, capacity cap, and consume/clear.
  PicaVramQueue q;
  bool f0 = false, f1 = false, f2 = false, f3 = false;
  assert(!q.enqueue(0u, f0) && !f0 && q.empty());
  assert(q.enqueue(1u, f1) && f1 && q.size() == 1);
  assert(!q.enqueue(1u, f1) && q.size() == 1);
  assert(q.enqueue(2u, f2) && f2 && q.size() == 2);
  assert(q.enqueue(3u, f3) && f3 && q.size() == 3);
  assert(q.at(0) == 1u && q.at(1) == 2u && q.at(2) == 3u);
  q.consume(2);
  assert(q.size() == 1 && q.at(0) == 3u);
  q.consume(5);
  assert(q.empty());

  bool flags[PICA_VRAM_MAX_QUEUED + 2] = {};
  for (size_t i = 0; i < PICA_VRAM_MAX_QUEUED; ++i)
    assert(q.enqueue(static_cast<uint32_t>(i + 10u), flags[i]));
  assert(!q.enqueue(999u, flags[PICA_VRAM_MAX_QUEUED]) &&
         !flags[PICA_VRAM_MAX_QUEUED]);
  assert(q.size() == PICA_VRAM_MAX_QUEUED);
  q.clear();
  assert(q.empty());

  std::puts("PASS pica-vram-cache: reserve, alignment, idle wraparound, promotion budget, queue cap");
  return 0;
}
