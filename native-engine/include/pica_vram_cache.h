#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

static constexpr unsigned PICA_VRAM_RESERVE_BYTES = 256u * 1024u;
static constexpr unsigned PICA_VRAM_MAX_PROMOTIONS = 8u;
static constexpr unsigned PICA_VRAM_IDLE_FRAMES = 30u;
static constexpr size_t PICA_VRAM_MAX_QUEUED = 64u;

struct PicaVramStats {
  unsigned live_count = 0;
  unsigned live_bytes = 0;
  unsigned promotions = 0;
  unsigned evictions = 0;
};

inline bool pica_vram_can_fit(unsigned free_vram, unsigned bytes,
                              unsigned reserve = PICA_VRAM_RESERVE_BYTES) {
  return bytes > 0u && (bytes & 15u) == 0u && free_vram >= reserve &&
         (free_vram - reserve) >= bytes;
}

inline bool pica_vram_can_promote(
    unsigned free_vram, unsigned bytes, unsigned promoted_this_frame,
    unsigned max_promotions = PICA_VRAM_MAX_PROMOTIONS,
    unsigned reserve = PICA_VRAM_RESERVE_BYTES) {
  return promoted_this_frame < max_promotions &&
         pica_vram_can_fit(free_vram, bytes, reserve);
}

inline bool pica_vram_is_idle(unsigned current_frame, unsigned last_used_frame,
                              unsigned idle_frames = PICA_VRAM_IDLE_FRAMES) {
  const unsigned age = current_frame - last_used_frame;
  return current_frame != last_used_frame && age > idle_frames &&
         age < 0x80000000u;
}

class PicaVramQueue {
public:
  bool enqueue(uint32_t id, bool &queued_flag) {
    if (!id || queued_flag || count_ >= PICA_VRAM_MAX_QUEUED)
      return false;
    queued_flag = true;
    ids_[count_++] = id;
    return true;
  }

  size_t size() const { return count_; }
  bool empty() const { return count_ == 0; }
  uint32_t at(size_t index) const { return ids_[index]; }

  void consume(size_t consumed) {
    if (consumed >= count_) {
      count_ = 0;
      return;
    }
    if (consumed > 0) {
      memmove(ids_, ids_ + consumed, (count_ - consumed) * sizeof(uint32_t));
      count_ -= consumed;
    }
  }

  void clear() { count_ = 0; }

private:
  uint32_t ids_[PICA_VRAM_MAX_QUEUED] = {};
  size_t count_ = 0;
};
