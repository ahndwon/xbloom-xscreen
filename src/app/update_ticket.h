#pragma once

#include <atomic>
#include <cstdint>

namespace upd {

enum class State : uint8_t { Off, Checking, Ready, Current, Ahead, Downloading, Verifying, Done, Failed };

// One UI request at a time. Cancellation is immediate even while Net is in a read.
class Ticket {
 public:
  uint32_t start() {
    if (++next_ == kCommit) next_ = 1;
    active_.store(next_);
    return next_;
  }
  uint32_t latest() const { return next_; }  // UI task only
  bool committing() const { return (active_.load() & kCommit) != 0; }
  bool pending(uint32_t id) const { return id && active_.load() == id; }
  bool cancel(uint32_t id) {
    return active_.compare_exchange_strong(id, 0) || (id & kCommit) == 0;
  }
  bool claim(uint32_t id) { return active_.compare_exchange_strong(id, id | kCommit); }
  void unclaim(uint32_t id) {
    uint32_t claimed = id | kCommit;
    active_.compare_exchange_strong(claimed, id);
  }

 private:
  static constexpr uint32_t kCommit = 1u << 31;
  uint32_t next_ = 0;  // UI task only
  std::atomic<uint32_t> active_{0};
};

inline Ticket ticket;

}  // namespace upd
