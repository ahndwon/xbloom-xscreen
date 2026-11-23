#include "xb_tracker.h"

#include "xb_codes.h"

namespace xb {

const char* brewPhaseName(const BrewView& v) {
  // Pre-water stage of a no-grind send: the machine prepares, it does not grind.
  if (v.phase == BrewPhase::Grinding && !v.grind) return "STARTING";
  return brewPhaseName(v.phase);
}

const char* brewPhaseName(BrewPhase p) {
  switch (p) {
    case BrewPhase::Idle: return "IDLE";
    case BrewPhase::Armed: return "ARMED";
    case BrewPhase::AwaitingConfirm: return "CONFIRM ON MACHINE";
    case BrewPhase::Grinding: return "GRINDING";
    case BrewPhase::Pouring: return "POURING";
    case BrewPhase::Bypass: return "BYPASS";
    case BrewPhase::Drawdown: return "DRAWDOWN";
    case BrewPhase::Done: return "ENJOY";
    case BrewPhase::Failed: return "FAILED";
    case BrewPhase::Cancelled: return "CANCELLED";
    case BrewPhase::EndedUnobserved: return "ENDED - NOT OBSERVED";
  }
  return "?";
}

static bool isTerminal(BrewPhase p) {
  return p == BrewPhase::Done || p == BrewPhase::Failed || p == BrewPhase::Cancelled ||
         p == BrewPhase::EndedUnobserved;
}

void BrewTracker::reset() { *this = BrewTracker(); }

void BrewTracker::armed(int pourCount, uint32_t nowMs, bool grind) {
  reset();
  phase_ = BrewPhase::Armed;
  pourCount_ = pourCount;
  grind_ = grind;
  ourRecipe_ = true;
  lastFrameMs_ = nowMs;
}

void BrewTracker::enter(BrewPhase p) {
  if (isTerminal(phase_)) return;
  phase_ = p;
}

void BrewTracker::startTimer(uint32_t nowMs) {
  if (startSeen_) return;
  startSeen_ = true;
  startMs_ = nowMs;
}

void BrewTracker::terminal(BrewPhase p) {
  if (isTerminal(phase_)) return;  // duplicates (40512, 40513, 0x24) -> one outcome
  phase_ = p;
  frozen_ = true;
  frozenElapsed_ = startSeen_ ? (lastFrameMs_ - startMs_) : 0;
  terminalPending_ = true;
}

bool BrewTracker::takeTerminal(BrewPhase& p) {
  if (!terminalPending_ || terminalReported_) return false;
  terminalReported_ = true;
  terminalPending_ = false;
  p = phase_;
  return true;
}

void BrewTracker::onGap() {
  if (phase_ == BrewPhase::Idle || isTerminal(phase_)) return;
  gap_ = true;
  everGap_ = true;
  stageKnown_ = false;
  pourIndex_ = -1;
}

void BrewTracker::onNotification(const Notification& n, uint32_t nowMs) {
  lastFrameMs_ = nowMs;

  // A new brew after a terminal outcome (e.g. dial-started) starts a fresh track.
  if (isTerminal(phase_)) {
    const bool newBrew =
        n.kind == NKind::BrewStart ||
        (n.kind == NKind::State && (n.u8 == ST_AWAIT_CONFIRM || n.u8 == ST_STARTING ||
                                    n.u8 == ST_PREBREW || n.u8 == ST_ARMED || isBrewingState(n.u8)));
    if (!newBrew) {
      if (n.kind == NKind::Water) { water_ = n.value; waterValid_ = true; }
      if (n.kind == NKind::Cup) { cup_ = n.value; cupValid_ = true; }
      return;
    }
    reset();
    lastFrameMs_ = nowMs;
  }

  switch (n.kind) {
    case NKind::Water: water_ = n.value; waterValid_ = true; return;
    case NKind::Cup: cup_ = n.value; cupValid_ = true; return;
    case NKind::State: {
      const uint8_t s = n.u8;
      if (s != ST_NO_BEANS && s != ST_NO_WATER) blocked_ = Blocked::None;
      if (isIdleState(s)) {
        gap_ = false;
        if (phase_ == BrewPhase::Armed && !startSeen_) {
          if (cancelRequested_) terminal(BrewPhase::Cancelled);
          else if (everGap_) terminal(BrewPhase::EndedUnobserved);
          else reset();  // cleared on the machine
        } else if (brewing()) {
          if (brewerStopSeen_) terminal(BrewPhase::Done);
          else if (cancelRequested_) terminal(BrewPhase::Cancelled);
          else terminal(BrewPhase::EndedUnobserved);
        }
        return;
      }
      gap_ = false;  // a state frame re-establishes the phase (stage needs a new 40510)
      switch (s) {
        case ST_ARMED:
          if (phase_ == BrewPhase::Idle) enter(BrewPhase::Armed);
          else if (phase_ == BrewPhase::Grinding || waterRunning()) paused_ = true;  // 0x1F = paused
          return;
        case ST_AWAIT_CONFIRM:
          if (phase_ == BrewPhase::Idle || phase_ == BrewPhase::Armed) enter(BrewPhase::AwaitingConfirm);
          return;
        case ST_PREBREW:
        case ST_STARTING:
          if (phase_ == BrewPhase::Idle || phase_ == BrewPhase::Armed || phase_ == BrewPhase::AwaitingConfirm)
            enter(BrewPhase::Grinding);
          return;
        case ST_READY_DONE:
          if (phase_ != BrewPhase::Idle) terminal(BrewPhase::Done);
          return;
        case ST_NO_BEANS:
          blocked_ = Blocked::NoBeans;  // the machine waits here
          return;
        case ST_NO_WATER:
          // By phase: before water runs it blocks; during water it is a transient level dip.
          if (waterRunning()) waterLow_ = true;
          else blocked_ = Blocked::NoWater;
          return;
        default:
          if (isBrewingState(s)) {
            paused_ = false;
            if (phase_ == BrewPhase::Idle || phase_ == BrewPhase::Armed ||
                phase_ == BrewPhase::AwaitingConfirm || phase_ == BrewPhase::Grinding)
              enter(BrewPhase::Pouring);
          }
          return;
      }
    }
    case NKind::BrewStart:
      if (phase_ == BrewPhase::Idle || phase_ == BrewPhase::Armed || phase_ == BrewPhase::AwaitingConfirm)
        enter(BrewPhase::Grinding);
      startTimer(nowMs);
      return;
    case NKind::PourStart:
      enter(BrewPhase::Pouring);
      pourIndex_ = n.u8;
      stageKnown_ = true;
      gap_ = false;
      paused_ = false;
      if (n.u8 == 0) startTimer(nowMs);
      return;
    case NKind::Bypass: enter(BrewPhase::Bypass); gap_ = false; return;
    case NKind::BrewerStop: enter(BrewPhase::Drawdown); brewerStopSeen_ = true; return;
    case NKind::Enjoy:
      if (phase_ != BrewPhase::Idle) terminal(BrewPhase::Done);
      return;
    case NKind::Paused: paused_ = true; return;
    case NKind::Resumed: paused_ = false; return;
    case NKind::WaterLow: waterLow_ = true; return;
    case NKind::ErrIdling: idling_ = true; return;
    case NKind::ErrGear:
      if (phase_ != BrewPhase::Idle) { fail_ = BrewFail::Gear; terminal(BrewPhase::Failed); }
      return;
    case NKind::ErrDoseWater:
      if (phase_ != BrewPhase::Idle) { fail_ = BrewFail::DoseWater; terminal(BrewPhase::Failed); }
      return;
    default:
      return;  // GearPos renews the silence budget via lastFrameMs_
  }
}

void BrewTracker::tick(uint32_t nowMs) {
  // Silence budget 8 s after the machine leaves Armed; never while grinding (~20 s silence).
  if (!gap_ && (phase_ == BrewPhase::AwaitingConfirm || waterRunning()) && nowMs - lastFrameMs_ > 8000) {
    gap_ = true;
    stageKnown_ = false;
    pourIndex_ = -1;
  }
}

BrewView BrewTracker::view(uint32_t nowMs) const {
  BrewView v;
  v.phase = phase_;
  v.active = brewing();
  v.gap = gap_;
  v.pourIndex = (stageKnown_ && !gap_) ? pourIndex_ : -1;
  v.pourCount = pourCount_;
  v.waterValid = waterValid_;
  v.cupValid = cupValid_;
  v.waterG = water_;
  v.cupG = cup_;
  v.timeValid = startSeen_ && !gap_;
  v.elapsedMs = frozen_ ? frozenElapsed_ : (startSeen_ ? nowMs - startMs_ : 0);
  v.paused = paused_;
  v.waterLowWarn = waterLow_;
  v.idlingWarn = idling_;
  v.blocked = blocked_;
  v.fail = fail_;
  v.ourRecipe = ourRecipe_;
  v.grind = !ourRecipe_ || grind_;
  return v;
}

}  // namespace xb
