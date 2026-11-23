// display_cfg.h — backlight levels, standby (dim) level and screen-off timeout. Pure constants and
// helpers (no Arduino): shared by settings, the UI power logic and test_native_display_cfg.
//
// T-RGB 2.1": the backlight is an AW9364 constant-current driver on one GPIO, dimmed by pulse
// counting (16 steps, each low pulse steps down one level, >3 ms low = off). It has no PWM input,
// so a level is a whole step: St7701Rgb::setBrightness(v) maps 0..255 to ceil(v * 16 / 255) steps.
// Levels here are chosen in steps and converted with toBrightness() so the round trip is exact.
// (The 1.75" AMOLED takes the same 0..255 value as its brightness register.)
#pragma once
#include <stdint.h>

namespace dispcfg {

constexpr uint8_t kSteps = 16;    // AW9364 levels
constexpr uint8_t kLevels = 5;    // UI levels 1..5
// Active use: roughly even perceived steps, top level = full current.
constexpr uint8_t kActiveSteps[kLevels] = {3, 6, 9, 12, 16};
// Standby (dimmed while idle): low but readable; always clamped to <= the active level.
constexpr uint8_t kStandbySteps[kLevels] = {1, 2, 3, 5, 8};
// Screen off after this long without input; 0 = never.
constexpr uint16_t kTimeoutsS[] = {30, 60, 120, 300, 600, 0};
constexpr uint8_t kTimeouts = sizeof(kTimeoutsS) / sizeof(kTimeoutsS[0]);

constexpr uint8_t kDefaultActive = 4;     // 12/16
constexpr uint8_t kDefaultStandby = 2;    // 2/16
constexpr uint16_t kDefaultTimeoutS = 120;
constexpr uint32_t kMaxDimAfterMs = 30000;  // standby starts after 30 s idle (sooner for short timeouts)

constexpr uint8_t clampLevel(int l) { return l < 1 ? 1 : l > kLevels ? kLevels : uint8_t(l); }
// Steps -> the 0..255 value whose ceil(v * 16 / 255) is exactly `steps`.
constexpr uint8_t toBrightness(uint8_t steps) { return uint8_t(unsigned(steps) * 255u / kSteps); }
constexpr uint8_t stepsOf(uint8_t v) { return uint8_t((unsigned(v) * kSteps + 254u) / 255u); }  // driver formula
constexpr uint8_t activeSteps(uint8_t level) { return kActiveSteps[clampLevel(level) - 1]; }
constexpr uint8_t standbySteps(uint8_t standby, uint8_t active) {
  return kStandbySteps[clampLevel(standby) - 1] < activeSteps(active) ? kStandbySteps[clampLevel(standby) - 1]
                                                                       : activeSteps(active);
}
constexpr uint8_t activeBrightness(uint8_t level) { return toBrightness(activeSteps(level)); }
constexpr uint8_t standbyBrightness(uint8_t standby, uint8_t active) {
  return toBrightness(standbySteps(standby, active));
}
inline bool validTimeout(uint16_t s) {
  for (uint8_t i = 0; i < kTimeouts; ++i)
    if (kTimeoutsS[i] == s) return true;
  return false;
}
inline uint8_t timeoutIndex(uint16_t s) {
  for (uint8_t i = 0; i < kTimeouts; ++i)
    if (kTimeoutsS[i] == s) return i;
  return 2;
}
// Idle time before standby: half of a short timeout, at most 30 s; with "never" it still dims.
constexpr uint32_t dimAfterMs(uint16_t timeoutS) {
  return timeoutS == 0 ? kMaxDimAfterMs : (timeoutS * 500u < kMaxDimAfterMs ? timeoutS * 500u : kMaxDimAfterMs);
}

// What the screen should be doing after `idleMs` without input.
enum class Power : uint8_t { Active, Standby, Off };
constexpr Power powerFor(uint32_t idleMs, uint16_t timeoutS, bool keepAwake) {
  return keepAwake ? Power::Active
         : (timeoutS && idleMs >= uint32_t(timeoutS) * 1000u) ? Power::Off
         : idleMs >= dimAfterMs(timeoutS)                     ? Power::Standby
                                                              : Power::Active;
}

}  // namespace dispcfg
