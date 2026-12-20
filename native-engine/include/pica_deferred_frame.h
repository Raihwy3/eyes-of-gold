#pragma once
#include <cstdint>

enum PicaDeferredOpKind : uint8_t {
  PICA_DEFERRED_CMDLIST = 0,
  PICA_DEFERRED_CLEAR = 1,
  PICA_DEFERRED_COPY_DEPTH = 2,
};

struct PicaDeferredOp {
  PicaDeferredOpKind kind = PICA_DEFERRED_CMDLIST;
  uint32_t clear_bits = 0;
  uint32_t *list = nullptr;
  uint32_t words = 0;
  void *depth_src = nullptr;
  uint32_t depth_bytes = 0;
};

static constexpr unsigned PICA_MAX_DEFERRED_OPS = 32u;

inline bool pica_frame_in_flight(unsigned current_frame, unsigned entry_frame,
                                 unsigned flight_frames) {
  if (!entry_frame || !flight_frames)
    return false;
  const unsigned age = current_frame - entry_frame;
  return age < flight_frames;
}

class PicaSlotRing {
public:
  unsigned current() const { return slot_; }
  unsigned previous() const { return slot_ ^ 1u; }
  void advance() { slot_ ^= 1u; }
  void reset() { slot_ = 0u; }

private:
  unsigned slot_ = 0u;
};

class PicaDeferredQueue {
public:
  void clear() { count_ = 0u; }
  unsigned count() const { return count_; }
  bool empty() const { return count_ == 0u; }
  bool can_push(unsigned needed = 1u) const {
    return needed <= PICA_MAX_DEFERRED_OPS &&
           count_ <= PICA_MAX_DEFERRED_OPS - needed;
  }
  const PicaDeferredOp &at(unsigned index) const { return ops_[index]; }

  bool push_cmdlist(uint32_t *list, uint32_t words) {
    if (!list || !words || !can_push())
      return false;
    PicaDeferredOp op;
    op.kind = PICA_DEFERRED_CMDLIST;
    op.list = list;
    op.words = words;
    ops_[count_++] = op;
    return true;
  }

  bool push_clear(uint32_t bits) {
    if (!can_push())
      return false;
    PicaDeferredOp op;
    op.kind = PICA_DEFERRED_CLEAR;
    op.clear_bits = bits;
    ops_[count_++] = op;
    return true;
  }

  bool push_copy_depth(void *src, uint32_t bytes) {
    if (!src || !bytes || !can_push())
      return false;
    PicaDeferredOp op;
    op.kind = PICA_DEFERRED_COPY_DEPTH;
    op.depth_src = src;
    op.depth_bytes = bytes;
    ops_[count_++] = op;
    return true;
  }

private:
  PicaDeferredOp ops_[PICA_MAX_DEFERRED_OPS] = {};
  unsigned count_ = 0u;
};
