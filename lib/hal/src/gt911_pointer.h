#pragma once
#include <stdint.h>

namespace hal {

enum class Gt911Report { Missing, Released, Pressed };

struct Gt911Pointer {
  bool pressed = false;
  bool missedPoll = false;
  int16_t x = 0;
  int16_t y = 0;
};

inline Gt911Pointer updateGt911Pointer(Gt911Pointer state, Gt911Report report,
                                       int16_t x = 0, int16_t y = 0) {
  if (report == Gt911Report::Pressed) return {true, false, x, y};
  if (report == Gt911Report::Released) return {};
  // Bridge one LVGL read period without leaving a stale press held on a bus fault.
  if (!state.pressed || state.missedPoll) return {};
  state.missedPoll = true;
  return state;
}

}  // namespace hal
