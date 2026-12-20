#include "pica_deferred_frame.h"
#include <cassert>
#include <cstdio>

int main() {
  // Slot ring alternation and reset.
  PicaSlotRing ring;
  assert(ring.current() == 0u && ring.previous() == 1u);
  ring.advance();
  assert(ring.current() == 1u && ring.previous() == 0u);
  ring.advance();
  assert(ring.current() == 0u && ring.previous() == 1u);
  ring.advance();
  ring.reset();
  assert(ring.current() == 0u && ring.previous() == 1u);

  // In-flight window checks.
  assert(!pica_frame_in_flight(10u, 0u, 2u));
  assert(!pica_frame_in_flight(10u, 10u, 0u));
  assert(pica_frame_in_flight(10u, 10u, 1u));
  assert(!pica_frame_in_flight(10u, 9u, 1u));
  assert(pica_frame_in_flight(10u, 10u, 2u));
  assert(pica_frame_in_flight(10u, 9u, 2u));
  assert(!pica_frame_in_flight(10u, 8u, 2u));
  // Wrap-safe arithmetic when current_frame wraps past uint32 max.
  assert(pica_frame_in_flight(0u, 0xffffffffu, 2u));
  assert(!pica_frame_in_flight(1u, 0xffffffffu, 2u));

  // Deferred queue validation and capacity boundary.
  PicaDeferredQueue q;
  uint32_t dummy[4] = {};
  int depth_dummy = 0;
  assert(q.empty() && q.count() == 0u && q.can_push(PICA_MAX_DEFERRED_OPS));
  assert(!q.can_push(PICA_MAX_DEFERRED_OPS + 1u));
  assert(!q.push_cmdlist(nullptr, 4u));
  assert(!q.push_cmdlist(dummy, 0u));
  assert(!q.push_copy_depth(nullptr, 16u));
  assert(!q.push_copy_depth(&depth_dummy, 0u));
  assert(q.empty());

  assert(q.push_cmdlist(dummy, 4u));
  assert(q.push_clear(3u));
  assert(q.push_copy_depth(&depth_dummy, 64u));
  assert(q.count() == 3u);
  assert(q.at(0).kind == PICA_DEFERRED_CMDLIST && q.at(0).list == dummy &&
         q.at(0).words == 4u);
  assert(q.at(1).kind == PICA_DEFERRED_CLEAR && q.at(1).clear_bits == 3u);
  assert(q.at(2).kind == PICA_DEFERRED_COPY_DEPTH &&
         q.at(2).depth_src == &depth_dummy && q.at(2).depth_bytes == 64u);

  while (q.count() < PICA_MAX_DEFERRED_OPS)
    assert(q.push_clear(1u));
  assert(!q.can_push(1u));
  assert(!q.push_clear(1u));
  assert(!q.push_cmdlist(dummy, 1u));
  assert(!q.push_copy_depth(&depth_dummy, 4u));
  assert(q.count() == PICA_MAX_DEFERRED_OPS);

  q.clear();
  assert(q.empty() && q.count() == 0u && q.can_push(1u));

  std::puts("PASS pica-deferred-frame: slot ring, in-flight window, queue validation and capacity cap");
  return 0;
}
