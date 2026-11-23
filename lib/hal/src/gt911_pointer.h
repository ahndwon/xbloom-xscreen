#pragma once
#include <stdint.h>

namespace hal {

enum class Gt911Report { NoData, Error, Released, Pressed };

struct Gt911Pointer {
  bool pressed = false;
  int16_t x = 0;
  int16_t y = 0;
  uint32_t lastPressReportMs = 0;
};

inline Gt911Pointer updateGt911Pointer(Gt911Pointer state, Gt911Report report, uint32_t nowMs,
                                       int16_t x = 0, int16_t y = 0) {
  constexpr uint32_t kStaleAfterMs = 150;
  if (report == Gt911Report::Pressed) return {true, x, y, nowMs};
  if (report == Gt911Report::Released) return {};
  // Empty polls and errors preserve the last press until its report goes stale.
  if (state.pressed && nowMs - state.lastPressReportMs >= kStaleAfterMs) return {};
  return state;
}

}  // namespace hal
