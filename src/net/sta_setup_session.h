#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace portal {

class StaSetupSession {
 public:
  static constexpr uint32_t kWindowMs = 3 * 60 * 1000;
  static constexpr uint32_t kSessionMs = 2 * 60 * 1000;
  static constexpr uint32_t kRetryMs = 1000;
  static constexpr unsigned kMaxFailures = 5;
  static constexpr size_t kTokenChars = 32;
  enum class Attempt { Granted, Wrong, Wait, Closed };

  void open(uint32_t now) {
    clear();
    open_ = true;
    openedAt_ = now;
  }

  void clear() {
    open_ = false;
    failures_ = 0;
    ip_ = 0;
    std::memset(token_, 0, sizeof token_);
  }

  bool expired(uint32_t now) const {
    return !open_ || now - openedAt_ >= kWindowMs || failures_ >= kMaxFailures ||
           (token_[0] && now - grantedAt_ >= kSessionMs);
  }

  Attempt attempt(uint32_t now, bool correctPin) {
    if (expired(now) || token_[0]) return Attempt::Closed;
    // Both successful and unsuccessful guesses wait out the same interval after a failure.
    if (failures_ && now - failedAt_ < kRetryMs) return Attempt::Wait;
    if (correctPin) return Attempt::Granted;
    ++failures_;
    failedAt_ = now;
    return Attempt::Wrong;
  }

  // Called immediately after an accepted PIN exchange on the WebServer's single task.
  void grant(uint32_t now, uint32_t ip, const char (&token)[kTokenChars + 1]) {
    ip_ = ip;
    grantedAt_ = now;
    std::memcpy(token_, token, sizeof token_);
  }

  bool accepts(uint32_t now, uint32_t ip, const char* token, size_t size) const {
    if (expired(now) || !token_[0] || ip != ip_ || !token || size != kTokenChars) return false;
    unsigned diff = 0;
    for (size_t i = 0; i < kTokenChars; ++i) diff |= uint8_t(token_[i]) ^ uint8_t(token[i]);
    return diff == 0;
  }

 private:
  bool open_ = false;
  unsigned failures_ = 0;
  uint32_t openedAt_ = 0;
  uint32_t grantedAt_ = 0;
  uint32_t failedAt_ = 0;
  uint32_t ip_ = 0;
  char token_[kTokenChars + 1]{};
};

}  // namespace portal
