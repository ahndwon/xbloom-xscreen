// xb_tracker.h — BrewTracker: what the live brew screen may honestly show (PLAN.md §4.7).
// Pure C++, timing injected. Events first, state byte second; gaps make stage/time unknown.
#pragma once
#include <cstdint>

#include "xb_notify.h"

namespace xb {

enum class BrewPhase : uint8_t {
  Idle, Armed, AwaitingConfirm, Grinding, Pouring, Bypass, Drawdown,
  Done, Failed, Cancelled, EndedUnobserved,
};
const char* brewPhaseName(BrewPhase p);
struct BrewView;
const char* brewPhaseName(const BrewView& v);

enum class BrewFail : uint8_t { None, NoWater, NoBeans, Gear, DoseWater };
enum class Blocked : uint8_t { None, NoWater, NoBeans };

struct BrewView {
  BrewPhase phase = BrewPhase::Idle;
  bool active = false;        // a brew is being tracked (Armed excluded)
  bool gap = false;           // stage/time/phase unknown until re-established
  int pourIndex = -1;         // zero-based, -1 unknown
  int pourCount = 0;          // from the recipe (0 for a dial-started brew)
  bool waterValid = false, cupValid = false;
  float waterG = 0, cupG = 0;
  bool timeValid = false;
  uint32_t elapsedMs = 0;
  bool paused = false;        // only when the machine reports it
  bool waterLowWarn = false;
  bool idlingWarn = false;
  Blocked blocked = Blocked::None;
  BrewFail fail = BrewFail::None;
  bool ourRecipe = false;
  bool grind = true;          // false: our recipe was sent with the grinder off (no grinding step)
};

class BrewTracker {
 public:
  // A recipe we loaded is armed (pour count known). pourCount 0 = unknown.
  void armed(int pourCount, uint32_t nowMs, bool grind = true);
  void reset();
  void cancelRequested() { cancelRequested_ = true; }
  // Feed every decoded notification, in order.
  void onNotification(const Notification& n, uint32_t nowMs);
  // rxOverflow, link drop, reconnect mid-brew.
  void onGap();
  void tick(uint32_t nowMs);

  BrewView view(uint32_t nowMs) const;
  // Returns true exactly once per terminal outcome (Done/Failed/Cancelled/EndedUnobserved).
  bool takeTerminal(BrewPhase& p);

 private:
  void enter(BrewPhase p);
  void startTimer(uint32_t nowMs);
  void terminal(BrewPhase p);
  bool waterRunning() const {
    return phase_ == BrewPhase::Pouring || phase_ == BrewPhase::Bypass || phase_ == BrewPhase::Drawdown;
  }
  bool brewing() const {
    return phase_ == BrewPhase::AwaitingConfirm || phase_ == BrewPhase::Grinding || waterRunning();
  }

  BrewPhase phase_ = BrewPhase::Idle;
  bool gap_ = false, everGap_ = false;
  bool stageKnown_ = false;
  int pourIndex_ = -1, pourCount_ = 0;
  bool waterValid_ = false, cupValid_ = false;
  float water_ = 0, cup_ = 0;
  bool startSeen_ = false;
  uint32_t startMs_ = 0, lastFrameMs_ = 0;
  bool paused_ = false, waterLow_ = false, idling_ = false;
  Blocked blocked_ = Blocked::None;
  BrewFail fail_ = BrewFail::None;
  bool brewerStopSeen_ = false;
  bool cancelRequested_ = false;
  bool ourRecipe_ = false;
  bool grind_ = true;
  bool terminalPending_ = false;
  bool terminalReported_ = false;
  bool frozen_ = false;
  uint32_t frozenElapsed_ = 0;
};

}  // namespace xb
