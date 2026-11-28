#include "xb_machine_fsm.h"

#include <cstdarg>
#include <cstdio>

#include "xb_codes.h"
#include "xb_commands.h"

namespace xb {

const char* loadFailText(LoadFail f) {
  switch (f) {
    case LoadFail::None: return "";
    case LoadFail::NotReady: return "MACHINE NOT READY";
    case LoadFail::Busy: return "BUSY";
    case LoadFail::MtuTooSmall: return "LINK NOT SUPPORTED";
    case LoadFail::TooLong: return "RECIPE TOO LONG FOR THIS LINK";
    case LoadFail::Unsendable: return "RECIPE CANNOT BE SENT";
    case LoadFail::NotIdle: return "MACHINE NOT IDLE";
    case LoadFail::Preflight: return "MACHINE INFO UNAVAILABLE";
    case LoadFail::NoWater: return "NO WATER";
    case LoadFail::StageDose: return "NO REPLY (DOSE)";
    case LoadFail::StageCup: return "NO REPLY (CUP)";
    case LoadFail::LinkLost: return "LINK LOST";
    case LoadFail::NotLoaded: return "NOT LOADED";
    case LoadFail::RxLost: return "DATA LOST - TRY AGAIN";
    case LoadFail::NoResponse: return "MACHINE NOT RESPONDING";
    case LoadFail::OverrideFailed: return "COULD NOT REPLACE THE LOADED RECIPE";
  }
  return "?";
}

void MachineFsm::push(FsmEvt t, uint8_t arg) {
  constexpr uint8_t cap = sizeof(evq_) / sizeof(evq_[0]);
  if (evCount_ == cap) {  // UI is behind: drop the oldest *UI notification* (never a frame)
    evHead_ = uint8_t((evHead_ + 1) % cap);
    --evCount_;
  }
  evq_[(evHead_ + evCount_) % cap] = FsmEvent{t, arg};
  ++evCount_;
}

bool MachineFsm::popEvent(FsmEvent& e) {
  constexpr uint8_t cap = sizeof(evq_) / sizeof(evq_[0]);
  if (!evCount_) return false;
  e = evq_[evHead_];
  evHead_ = uint8_t((evHead_ + 1) % cap);
  --evCount_;
  return true;
}

void MachineFsm::updateGate() {
  GatePhase p;
  if (link_ == LinkState::Down) {
    p = GatePhase::Down;
  } else if (cancel_ == CancelState::Requested || cancel_ == CancelState::Retrying) {
    p = GatePhase::Cancelling;
  } else if (load_ == LoadState::Handshake || load_ == LoadState::Settle || load_ == LoadState::InfoWait) {
    p = GatePhase::Loading;
  } else if (load_ == LoadState::StageDose || load_ == LoadState::StageCup) {
    p = GatePhase::Staging;
  } else if (load_ != LoadState::None || tracker_.view(0).active ||
             tracker_.view(0).phase == BrewPhase::Armed || (stateKnown_ && stateIsActive(state_))) {
    p = GatePhase::Armed;
  } else {
    p = GatePhase::Session;
  }
  gate_.setPhase(p);
}

bool MachineFsm::send(const TxFrame& f) {
  const bool ok = gate_.write(f) == TxResult::Sent;
  if (ok && f.code() == CMD_HANDSHAKE) {
    handshakeEver_ = true;
    lastHandshakeAt_ = stepAt_;
    rxSinceA4_ = 0;
  }
  return ok;
}

void MachineFsm::tr(const char* fmt, ...) {
  if (!trace_) return;
  char b[120];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(b, sizeof b, fmt, ap);
  va_end(ap);
  trace_(traceCtx_, b);
}

void MachineFsm::markReady() {
  if (link_ == LinkState::SessionStart) link_ = LinkState::Ready;
  if (readyPushed_) return;
  readyPushed_ = true;
  push(link_ == LinkState::Ready ? FsmEvt::LinkReady : FsmEvt::LinkUnsupported);
}

// Connect-time "how are you" (XBRW Machine.connect: handshake, gap, askInfo with retries). The
// machine has no status-query command: state (0x57 / 8023) is pushed by the machine after the
// 8100 handshake; 40521 is the only thing that can be asked for, and its answer carries the
// water level and mode. The link counts as ready while this runs; a load cancels it.
void MachineFsm::startSessionInfo(uint32_t now) {
  markReady();
  updateGate();
  sess_ = Sess::Info;
  sessAt_ = now;
  sessInfoTries_ = 1;
  sessInfoSeen_ = false;
  TxFrame f;
  buildInfoRequest(f);
  if (!send(f)) {
    tr("session: info request not sent (phase %u)", unsigned(gate_.phase()));
    sessionDone();
    return;
  }
  tr("session: asked info (try 1/%u, round %u)", unsigned(t_.sessionInfoAttempts), unsigned(sessRound_));
}

// ---------------------------------------------------------------- link
void MachineFsm::onLinkUp(size_t mtu, uint32_t now, uint32_t gen) {
  gen_ = gen;
  asleep_ = false;
  lastRxAt_ = now ? now : 1;  // the silence clock starts at the link
  mtu_ = mtu;
  gate_.setMtu(mtu);
  gate_.forgetState();
  waterLowReported_ = false;
  stateKnown_ = false;
  link_ = mtu < kMinUsableMtu ? LinkState::Unsupported : LinkState::SessionStart;
  readyPushed_ = false;
  rxSinceA4_ = 0;
  updateGate();
  if (gate_.phase() == GatePhase::Session) {
    TxFrame f;
    buildHandshake(f);
    stepAt_ = now;
    sessAt_ = now;
    sessRound_ = 1;
    if (send(f)) {
      sess_ = Sess::WaitState;
      tr("session: 8100 handshake sent, waiting for state");
    } else {
      tr("session: handshake NOT sent");
      sessionDone();
    }
  } else {
    // Reconnecting into an armed/brewing session we know about: observe only, no handshake.
    sess_ = Sess::Done;
    if (link_ != LinkState::Unsupported) link_ = LinkState::Ready;
    readyPushed_ = true;
    push(link_ == LinkState::Ready ? FsmEvt::LinkReady : FsmEvt::LinkUnsupported);
  }
}

void MachineFsm::onLinkDown(uint32_t now) {
  (void)now;
  link_ = LinkState::Down;
  waterLowReported_ = false;
  stateKnown_ = false;
  asleep_ = false;
  leavePending_ = false;  // a reconnect never cancels on its own
  gate_.forgetState();
  sess_ = Sess::None;
  refresh_ = Refresh::None;
  switch (load_) {
    case LoadState::Handshake:
    case LoadState::Settle:
    case LoadState::InfoWait:
      failLoad(LoadFail::LinkLost);
      break;
    case LoadState::StageDose:
    case LoadState::StageCup:
    case LoadState::ArmWait:
      toAmbiguous();  // a staging frame was written: the outcome is unknown
      break;
    default:
      break;
  }
  tracker_.onGap();
  if (cancel_ == CancelState::Requested || cancel_ == CancelState::Retrying) {
    cancel_ = CancelState::LinkLost;
    push(FsmEvt::CancelLinkLost);
  }
  updateGate();
  push(FsmEvt::LinkDown);
}

void MachineFsm::onRxOverflow(uint32_t) {
  ++rxOverflow_;
  onRxLoss();
}

void MachineFsm::onBadFrame() {
  ++rxBad_;
  onRxLoss();
}

void MachineFsm::onRxLoss() {
  waterLowReported_ = false;
  stateKnown_ = false;  // a control frame may have been lost: state Unknown until re-read
  gate_.forgetState();
  tracker_.onGap();
  // Any evidence gathered so far may be contradicted by the lost record: discard all of it.
  ackSeen_ = false;
  infoSinceRequest_ = false;
  freshIdle_ = false;
  idleSinceA4_ = false;
  armedStateSeen_ = false;
  nonIdleSinceQuery_ = true;
  switch (load_) {
    case LoadState::Handshake:
    case LoadState::Settle:
    case LoadState::InfoWait:
      failLoad(LoadFail::RxLost);  // nothing staged yet: abort before the next write
      break;
    case LoadState::StageDose:
    case LoadState::StageCup:
    case LoadState::ArmWait:
      toAmbiguous();  // partially staged: stop writing, reconcile passively
      break;
    default:
      break;
  }
  if (sess_ == Sess::WaitState || sess_ == Sess::IdleSeen || sess_ == Sess::Home) sessionDone();
  updateGate();
}

void MachineFsm::sessionDone() {
  sess_ = Sess::Done;
  markReady();
}

// ---------------------------------------------------------------- receive
void MachineFsm::onFrame(const RxFrame& f, uint32_t now) { onFrame(f, now, gen_); }

void MachineFsm::onFrame(const RxFrame& f, uint32_t now, uint32_t gen) {
  if (link_ == LinkState::Down || gen != gen_) {  // queued from a previous connection
    ++staleDropped_;
    return;
  }
  ++rxSinceA4_;
  lastRxAt_ = now ? now : 1;  // any well-formed frame on this link (the link watch reads it)
  const Notification n = parseNotification(f);
  switch (n.kind) {
    case NKind::Ack:
      if (awaitAck_ && n.code == awaitAck_ && afterStep(now) &&
          (load_ == LoadState::StageDose || load_ == LoadState::StageCup || load_ == LoadState::ArmWait)) {
        ackSeen_ = true;
        ackAt_ = now;
      }
      if (n.code == CMD_CANCEL && (cancel_ == CancelState::Requested || cancel_ == CancelState::Retrying))
        cancelAck_ = true;
      break;
    case NKind::State:
      onState(n.u8, now);
      break;
    case NKind::Info:
      if (load_ == LoadState::InfoWait && !afterStep(now)) break;
      info_ = decodeInfo(f.body, f.bodyLen);
      if (info_.tapFeed || info_.waterOk != Tri::Unknown)
        waterLowReported_ = info_.waterOk == Tri::No;
      infoAt_ = now ? now : 1;
      if (load_ == LoadState::InfoWait) infoSinceRequest_ = true;
      if (sess_ == Sess::Info) sessInfoSeen_ = true;
      push(FsmEvt::InfoUpdated);
      break;
    case NKind::InfoShort:
      if (load_ == LoadState::InfoWait && !afterStep(now)) break;
      info_ = MachineInfo();  // malformed -> Unknown, fails preflight closed
      infoAt_ = now ? now : 1;
      if (load_ == LoadState::InfoWait) infoSinceRequest_ = true;
      push(FsmEvt::InfoUpdated);
      break;
    case NKind::WaterLow:
      waterLowReported_ = true;
      break;
    case NKind::ModeEvent:
      modeEvt_ = decodeModeEvent(f.body, f.bodyLen);
      break;
    // 8009 / 8011 (XBRW ble-protocol.md, our log 2026-11 xs5: 8009 after ~25 min idle, the water
    // stream stops, the cup stream continues). Asleep is shown on Home and makes a SEND wake the
    // machine (a fresh 8100 handshake) before the load; the cached state is not trusted then.
    case NKind::Sleeping:
      if (!asleep_) tr("machine sleeping (8009): state %s0x%02X kept only as a hint", stateKnown_ ? "" : "unknown/",
                       unsigned(state_));
      asleep_ = true;
      push(FsmEvt::StateChanged, state_);
      break;
    case NKind::Awake:
      if (asleep_) tr("machine awake (8011)");
      asleep_ = false;
      push(FsmEvt::StateChanged, state_);
      break;
    case NKind::BrewStart:
    case NKind::PourStart:
    case NKind::Bypass:
    case NKind::BrewerStop:
      onBrewEvent(n, now);
      break;
    default:
      break;
  }
  tracker_.onNotification(n, now);
  checkTracker(now);
  updateGate();
}

void MachineFsm::onState(uint8_t s, uint32_t now) {
  asleep_ = false;  // a reported state is a machine that answers
  const bool wasActive = stateKnown_ && stateIsActive(state_);
  const bool wasBrewActivity = stateKnown_ && isBrewActivity(state_);
  const bool changed = !stateKnown_ || s != state_;
  // A state transition out of the fault or back to idle supersedes the old
  // warning. Repeated copies of the same idle state leave a newer report alone.
  if (stateKnown_ && changed && (state_ == ST_NO_WATER || isIdleState(s)))
    waterLowReported_ = false;
  state_ = s;
  stateKnown_ = true;
  stateAt_ = now;
  gate_.observeState(s);
  if (changed) push(FsmEvt::StateChanged, s);
  const bool idle = isIdleState(s);

  switch (load_) {
    case LoadState::Handshake:
      if (!idle) failLoad(LoadFail::NotIdle);  // nothing staged
      else if (afterStep(now)) idleSinceA4_ = true;
      break;
    case LoadState::InfoWait:
      if (!idle) failLoad(LoadFail::NotIdle);  // nothing staged
      break;
    case LoadState::Settle:
      if (idle) {
        if (!nonIdleSinceQuery_ && afterStep(now)) freshIdle_ = true;
      } else {
        nonIdleSinceQuery_ = true;
        freshIdle_ = false;
        failLoad(LoadFail::NotIdle);
      }
      break;
    case LoadState::StageDose:
    case LoadState::StageCup:
      // No blob has been written by this attempt yet, so 0x1F here is not our arming: the machine
      // was armed or paused independently. Drop the pending write and observe passively.
      if (s == ST_ARMED) toAmbiguous();
      else if (!idle && s != ST_LOADING) handover();
      break;
    case LoadState::ArmWait:
      if (s == ST_ARMED) armedStateSeen_ = armedStateSeen_ || afterStep(now);  // after t_blob (§4.5 step 8)
      else if (!idle && s != ST_LOADING) handover();
      break;
    case LoadState::Armed:
      if (s == ST_AWAIT_CONFIRM || s == ST_STARTING || s == ST_PREBREW || isBrewingState(s)) {
        load_ = LoadState::Brewing;
      } else if (idle && cancel_ == CancelState::None) {
        load_ = LoadState::None;  // cleared on the machine
        lastFail_ = LoadFail::NotLoaded;
        push(FsmEvt::LoadNotLoaded);
      }
      break;
    case LoadState::Ambiguous:
      if (s == ST_ARMED) {
        armedNow(now);
      } else if (s == ST_AWAIT_CONFIRM || s == ST_STARTING || s == ST_PREBREW || isBrewingState(s)) {
        tracker_.armed(pourCount_, now, grind_);
        load_ = LoadState::Brewing;
      } else if (idle) {
        load_ = LoadState::None;
        lastFail_ = LoadFail::NotLoaded;
        push(FsmEvt::LoadNotLoaded);
      }
      break;
    case LoadState::Brewing:
    case LoadState::None:
      break;
  }

  if (idle && (cancel_ == CancelState::Requested || cancel_ == CancelState::Retrying ||
               cancel_ == CancelState::NotConfirmed)) {
    cancel_ = CancelState::Confirmed;  // only an observed idle confirms a cancel
    if (load_ != LoadState::None) load_ = LoadState::None;
    push(FsmEvt::CancelConfirmed);
  }

  // Only real brew activity is the "someone started a brew on the machine" safety signal (it pauses
  // cloud work). LOADING (0x1D) is reported briefly while a client connects; it keeps the TX gate
  // closed (stateIsActive) but must not abort a running sync.
  if (!wasBrewActivity && isBrewActivity(s) && load_ == LoadState::None) {
    machineBrewStarted_ = true;
    brewStartedState_ = s;
  } else if (!wasActive && stateIsActive(s) && load_ == LoadState::None) {
    transientActive_ = s;  // reported to the caller, which logs that cloud work continues
  }

  // Session start: the first state after A4 decides whether 8022 may be sent. The write itself
  // is deferred to tick(), after every queued frame has been consumed.
  if (sess_ == Sess::WaitState || sess_ == Sess::IdleSeen) {
    if (idle) {
      if (sess_ == Sess::WaitState && int32_t(now - sessAt_) > 0) sess_ = Sess::IdleSeen;
    } else {
      sessionDone();  // non-idle: send nothing more, track passively
    }
  }
}

void MachineFsm::onBrewEvent(const Notification& n, uint32_t now) {
  (void)n;
  if (loadWriting() || load_ == LoadState::ArmWait) {
    handover();
  } else if (load_ == LoadState::Ambiguous) {
    tracker_.armed(pourCount_, now, grind_);
    load_ = LoadState::Brewing;
  } else if (load_ == LoadState::Armed) {
    load_ = LoadState::Brewing;
  } else if (load_ == LoadState::None && !tracker_.view(now).active) {
    machineBrewStarted_ = true;
    brewStartedState_ = 0;  // brew event, not a state
  }
}

void MachineFsm::handover() {
  // A machine-side brew during our load: stop writing at once, hand over to the tracker.
  load_ = LoadState::Brewing;
  awaitAck_ = 0;
  updateGate();
}

void MachineFsm::failLoad(LoadFail f) {
  lastFail_ = f;
  load_ = LoadState::None;
  awaitAck_ = 0;
  push(FsmEvt::LoadFailed, uint8_t(f));
  updateGate();
}

void MachineFsm::toAmbiguous() {
  load_ = LoadState::Ambiguous;
  awaitAck_ = 0;
  push(FsmEvt::LoadAmbiguous);
  updateGate();
}

void MachineFsm::armedNow(uint32_t now) {
  load_ = LoadState::Armed;
  awaitAck_ = 0;
  tracker_.armed(pourCount_, now, grind_);
  push(FsmEvt::LoadArmed);
  updateGate();
}

void MachineFsm::checkTracker(uint32_t now) {
  BrewPhase p;
  if (tracker_.takeTerminal(p)) {
    terminal_.seq++;
    if (!terminal_.seq) terminal_.seq = 1;
    terminal_.phase = p;
    terminal_.view = tracker_.view(now);  // frozen copy: later frames cannot change it
    push(FsmEvt::BrewTerminal, uint8_t(p));
    if (load_ == LoadState::Armed || load_ == LoadState::Brewing) load_ = LoadState::None;
    brewReported_ = false;
  }
  const bool active = tracker_.view(now).active;
  if (active && !brewReported_) {
    brewReported_ = true;
    push(FsmEvt::BrewStarted);
  }
}

// ---------------------------------------------------------------- requests
bool MachineFsm::canLoad(LoadFail* why) const {
  auto no = [&](LoadFail f) {
    if (why) *why = f;
    return false;
  };
  if (link_ == LinkState::Unsupported) return no(LoadFail::MtuTooSmall);
  if (link_ != LinkState::Ready || sess_ == Sess::WaitState || sess_ == Sess::IdleSeen || sess_ == Sess::Home)
    return no(LoadFail::NotReady);
  if (load_ != LoadState::None || refresh_ != Refresh::None) return no(LoadFail::Busy);
  if (cancel_ == CancelState::Requested || cancel_ == CancelState::Retrying) return no(LoadFail::Busy);
  // Unknown is allowed: the load re-handshakes and re-verifies (fresh info, no activity seen).
  if (stateKnown_ && !isIdleState(state_)) return no(LoadFail::NotIdle);
  if (tracker_.view(0).active) return no(LoadFail::NotIdle);
  if (why) *why = LoadFail::None;
  return true;
}

bool MachineFsm::requestLoad(const Recipe& r, uint32_t now, LoadFail& why) {
  if (!recipeSendable(r)) { why = LoadFail::Unsendable; return false; }
  if (!canLoad(&why)) return false;
  if (buildLoadFrames(r, frames_) != BlobErr::Ok) { why = LoadFail::Unsendable; return false; }
  if (frames_.maxLen() + 3 > mtu_) { why = LoadFail::TooLong; return false; }  // never fragmented
  if (sess_ == Sess::Info) sess_ = Sess::Done;  // the load asks for info itself
  pourCount_ = r.pourCount;
  grind_ = r.grinderOn;
  unknownLoad_ = false;
  infoResent_ = false;
  nonIdleSinceQuery_ = false;
  lastFail_ = LoadFail::None;
  cancel_ = CancelState::None;  // a previous (finished) cancel outcome does not carry over
  doseWritten_ = false;
  tracker_.reset();
  brewReported_ = false;
  load_ = LoadState::Handshake;
  idleSinceA4_ = false;
  freshIdle_ = false;
  ackSeen_ = false;
  infoSinceRequest_ = false;
  armedStateSeen_ = false;
  step_ = 1;
  push(FsmEvt::LoadStep, 1);
  updateGate();
  stepAt_ = now;
  if (!send(frames_.frames[0])) {
    failLoad(LoadFail::NotReady);
    why = LoadFail::NotReady;
    return false;
  }
  why = LoadFail::None;
  return true;
}

bool MachineFsm::canCancel() const {
  if (link_ == LinkState::Down) return false;
  if (cancel_ == CancelState::Requested || cancel_ == CancelState::Retrying) return false;
  if (loadWriting()) return false;
  return load_ == LoadState::ArmWait || load_ == LoadState::Armed || load_ == LoadState::Ambiguous ||
         load_ == LoadState::Brewing || tracker_.view(0).active ||
         tracker_.view(0).phase == BrewPhase::Armed || (stateKnown_ && stateIsActive(state_));
}

bool MachineFsm::requestCancel(uint32_t now) {
  if (!canCancel()) return false;
  if (load_ == LoadState::ArmWait) load_ = LoadState::Ambiguous;
  cancel_ = CancelState::Requested;
  cancelStep_ = 1;
  cancelAck_ = false;
  cancelAt_ = cancelSubAt_ = now;
  tracker_.cancelRequested();
  updateGate();
  gate_.grantCancelToken();
  TxFrame f;
  buildCancel(f);
  if (!send(f)) {
    // Could not even write: report link loss semantics (outcome unchanged, check the machine).
    cancel_ = CancelState::NotConfirmed;
    push(FsmEvt::CancelNotConfirmed);
    updateGate();
    return false;
  }
  return true;
}

bool MachineFsm::canOverride(LoadFail* why) const {
  auto no = [&](LoadFail f) {
    if (why) *why = f;
    return false;
  };
  if (link_ != LinkState::Ready) return no(LoadFail::NotReady);
  if (overriding_ || loadWriting() || refresh_ != Refresh::None) return no(LoadFail::Busy);
  if (cancel_ == CancelState::Requested || cancel_ == CancelState::Retrying) return no(LoadFail::Busy);
  // armed = 0x1F only, nothing started, no pause (armedUnstarted). Every brewing / starting / tea
  // state (0x10, 0x1E, 0x20, 0x22, 0x23, 0x3B, ...) and LOADING (0x1D) stay blocked.
  if (!armedUnstarted()) return no(LoadFail::NotIdle);
  if (!(load_ == LoadState::None || load_ == LoadState::Armed || load_ == LoadState::Ambiguous))
    return no(LoadFail::Busy);
  if (why) *why = LoadFail::None;
  return true;
}

bool MachineFsm::armedUnstarted() const {
  if (!stateKnown_ || asleep_ || state_ != ST_ARMED) return false;
  // 0x1F is also what a PAUSED brew reports (XBRW Machine.ts onState): only with no brew activity
  // and no pause seen is it a loaded, unstarted recipe.
  const BrewView v = tracker_.view(0);
  return !(v.active || v.paused || (v.phase != BrewPhase::Idle && v.phase != BrewPhase::Armed));
}

MachineFsm::Leave MachineFsm::requestLeaveCancel(uint32_t now) {
  if (overriding_) abortOverride();  // a replace in progress: its cancel stands, nothing staged
  switch (load_) {
    case LoadState::None:
      return Leave::NotOurs;  // nothing loaded by us (a foreign armed recipe stays replaceable)
    case LoadState::Brewing:
      return Leave::SkippedActive;
    case LoadState::Handshake:
    case LoadState::Settle:
    case LoadState::InfoWait:
    case LoadState::StageDose:
    case LoadState::StageCup:
      // the blob (the frame that arms) is not written yet: stop here, nothing will arm
      tr("leave-cancel: load aborted at step %d (no blob written, nothing armed)", step_);
      load_ = LoadState::None;
      step_ = 0;
      ackSeen_ = false;
      awaitAck_ = 0;
      tracker_.reset();
      updateGate();
      return Leave::AbortedBeforeArm;
    case LoadState::ArmWait:
    case LoadState::Ambiguous:
      if (armedUnstarted() && (load_ != LoadState::ArmWait || armedStateSeen_)) break;  // armed: cancel now
      if (tracker_.view(0).active || (stateKnown_ && isBrewActivity(state_) && state_ != ST_ARMED))
        return Leave::SkippedActive;
      leavePending_ = true;  // the blob is out: cancel when it arms, never before
      leaveAt_ = now;
      tr("leave-cancel: blob sent, waiting for 0x1F (<= %u ms) to cancel", unsigned(t_.leaveArmWaitMs));
      return Leave::PendingArm;
    case LoadState::Armed:
      break;
  }
  if (!armedUnstarted()) return Leave::SkippedActive;  // started / paused: the brew goes on
  if (cancel_ == CancelState::Requested || cancel_ == CancelState::Retrying) return Leave::Cancelled;
  tr("leave-cancel: armed (0x1F, nothing started) -> 40519 + 8022");
  return requestCancel(now) ? Leave::Cancelled : Leave::Failed;
}

bool MachineFsm::requestOverride(const Recipe& r, uint32_t now, LoadFail& why) {
  if (!recipeSendable(r)) { why = LoadFail::Unsendable; return false; }
  LoadFrames probe;
  if (buildLoadFrames(r, probe) != BlobErr::Ok) { why = LoadFail::Unsendable; return false; }
  if (probe.maxLen() + 3 > mtu_) { why = LoadFail::TooLong; return false; }
  if (!canOverride(&why)) return false;
  tr("override: cancel armed recipe (state 0x%02X), then stage %u", unsigned(state_), unsigned(r.id));
  overrideRecipe_ = r;
  overrideAt_ = now;
  overriding_ = true;
  if (!requestCancel(now)) {
    overriding_ = false;
    why = LoadFail::OverrideFailed;
    return false;
  }
  return true;
}

void MachineFsm::abortOverride() {
  if (!overriding_) return;
  overriding_ = false;
  tr("override: abandoned (user left) - %u not staged", unsigned(overrideRecipe_.id));
}

bool MachineFsm::requestRefreshInfo(uint32_t now, bool forceHandshake) {
  if (link_ == LinkState::Down || loadWriting() || refresh_ != Refresh::None) return false;
  if (sess_ == Sess::WaitState || sess_ == Sess::IdleSeen || sess_ == Sess::Home || sess_ == Sess::Info)
    return false;
  updateGate();
  if (gate_.phase() != GatePhase::Session) return false;
  TxFrame f;
  if (forceHandshake || !handshakeEver_ || now - lastHandshakeAt_ > t_.handshakeFreshMs) {
    buildHandshake(f);
    stepAt_ = now;
    if (!send(f)) return false;
    refresh_ = Refresh::Handshake;
    refreshAt_ = now;
    return true;
  }
  buildInfoRequest(f);
  return send(f);
}

bool MachineFsm::requestInfoProbe(uint32_t now) {
  (void)now;
  if (link_ == LinkState::Down || loadWriting()) return false;
  updateGate();
  if (gate_.phase() != GatePhase::Session) return false;
  TxFrame f;
  buildInfoRequest(f);
  return send(f);
}

void MachineFsm::acknowledgeOutcome() {
  if (cancel_ == CancelState::Confirmed || cancel_ == CancelState::NotConfirmed ||
      cancel_ == CancelState::LinkLost)
    cancel_ = CancelState::None;
  lastFail_ = LoadFail::None;
  const BrewPhase p = tracker_.view(0).phase;
  if (p == BrewPhase::Done || p == BrewPhase::Failed || p == BrewPhase::Cancelled ||
      p == BrewPhase::EndedUnobserved)
    tracker_.reset();
  updateGate();
}

// ---------------------------------------------------------------- time
void MachineFsm::tick(uint32_t now) {
  if (leavePending_) {
    // XS-6 follow-up 2: the user left while the blob was out; cancel the moment it arms.
    // during ArmWait only a 0x1F seen after the blob write counts (armedStateSeen_)
    if (armedUnstarted() && (load_ != LoadState::ArmWait || armedStateSeen_)) {
      leavePending_ = false;
      tr("leave-cancel: armed after %u ms -> 40519 + 8022", unsigned(now - leaveAt_));
      requestCancel(now);
    } else if (tracker_.view(0).active || (stateKnown_ && isBrewActivity(state_) && state_ != ST_ARMED)) {
      leavePending_ = false;
      tr("leave-cancel: skipped (state 0x%02X, the brew started)", unsigned(state_));
    } else if (load_ == LoadState::None || link_ == LinkState::Down) {
      leavePending_ = false;
      tr("leave-cancel: load ended without arming - nothing to cancel");
    } else if (now - leaveAt_ >= t_.leaveArmWaitMs) {
      leavePending_ = false;
      tr("leave-cancel: not armed within %u ms - nothing sent", unsigned(t_.leaveArmWaitMs));
    }
  }
  if (overriding_) {
    // XS-6: the cancel of the armed recipe is confirmed only by an observed idle; then the new
    // recipe is loaded by the unchanged path (handshake, fresh idle, info, staging).
    if (cancel_ == CancelState::Confirmed && stateKnown_ && isIdleState(state_)) {
      overriding_ = false;
      cancel_ = CancelState::None;
      load_ = LoadState::None;
      tracker_.reset();
      tr("override: idle 0x%02X after %u ms - staging %u", unsigned(state_), unsigned(now - overrideAt_),
         unsigned(overrideRecipe_.id));
      push(FsmEvt::OverrideStaging);
      updateGate();
      LoadFail w;
      if (!requestLoad(overrideRecipe_, now, w)) {
        lastFail_ = w;
        push(FsmEvt::LoadFailed, uint8_t(w));
      }
    } else if (cancel_ == CancelState::NotConfirmed || cancel_ == CancelState::LinkLost || link_ == LinkState::Down ||
               now - overrideAt_ >= t_.overrideIdleMs) {
      overriding_ = false;
      tr("override: no idle after the cancel (%u ms) - nothing staged", unsigned(now - overrideAt_));
      lastFail_ = LoadFail::OverrideFailed;
      push(FsmEvt::LoadFailed, uint8_t(LoadFail::OverrideFailed));
    }
  }
  if (link_ != LinkState::Down) {
    if (sess_ == Sess::IdleSeen) {
      // Every frame queued so far has been consumed and the latest state is still idle.
      updateGate();
      if (now - sessAt_ <= t_.sessionStateWaitMs && stateKnown_ && isIdleState(state_)) {
        TxFrame f;
        buildStatusQuery(f);
        if (send(f)) {
          tr("session: idle 0x%02X seen, 8022 back-to-home sent", unsigned(state_));
          sess_ = Sess::Home;
          sessAt_ = now;
        } else {
          startSessionInfo(now);
        }
      } else {
        startSessionInfo(now);
      }
    } else if (sess_ == Sess::WaitState && now - sessAt_ >= t_.sessionStateWaitMs) {
      // No state seen: state stays Unknown and 8022 is not sent (R15), but 40521 is still asked.
      tr("session: no state in %u ms (%u frames since 8100)", unsigned(t_.sessionStateWaitMs),
         unsigned(rxSinceA4_));
      startSessionInfo(now);
    } else if (sess_ == Sess::Home && now - sessAt_ >= t_.interCmdMs) {
      startSessionInfo(now);
    } else if (sess_ == Sess::Info) {
      if (sessInfoSeen_) {
        tr("session: info received (%u frames since 8100)", unsigned(rxSinceA4_));
        sessionDone();
      } else if (now - sessAt_ >= t_.sessionInfoGapMs) {
        updateGate();
        TxFrame f;
        if (sessInfoTries_ < t_.sessionInfoAttempts) {
          ++sessInfoTries_;
          sessAt_ = now;
          buildInfoRequest(f);
          if (send(f)) tr("session: asked info (try %u/%u)", unsigned(sessInfoTries_), unsigned(t_.sessionInfoAttempts));
          else sessionDone();
        } else if (rxSinceA4_ == 0 && sessRound_ < t_.sessionRounds && gate_.phase() == GatePhase::Session) {
          // Silence is evidence the session never opened (XBRW: a stale/missed handshake is
          // answered with silence). One more 8100; it beeps, so it is bounded.
          ++sessRound_;
          buildHandshake(f);
          stepAt_ = now;
          sessAt_ = now;
          if (send(f)) {
            sess_ = Sess::WaitState;
            tr("session: machine silent, 8100 again (round %u)", unsigned(sessRound_));
          } else {
            sessionDone();
          }
        } else {
          if (stateKnown_)
            tr("session: no info answer (%u frames since 8100); state known 0x%02X %s", unsigned(rxSinceA4_),
               unsigned(state_), isIdleState(state_) ? "(idle - sends allowed)" : "(not idle)");
          else
            tr("session: no info answer (%u frames since 8100) - state unknown", unsigned(rxSinceA4_));
          sessionDone();
        }
      }
    }
    if (refresh_ == Refresh::Handshake && now - refreshAt_ >= t_.handshakeWaitMs) {
      refresh_ = Refresh::None;
      updateGate();
      if (gate_.phase() == GatePhase::Session) {
        TxFrame f;
        buildInfoRequest(f);
        send(f);
      }
    }
    loadTick(now);
    cancelTick(now);
  }
  tracker_.tick(now);
  checkTracker(now);
  updateGate();
}

bool MachineFsm::idleStillValid(uint32_t now) const {
  return stateKnown_ && isIdleState(state_) && !nonIdleSinceQuery_ && !tracker_.view(now).active;
}

// Step 7: the pours blob (8001 / 8004) or the tea upload (4513); the gate is still Staging here.
void MachineFsm::sendBlob(uint32_t now) {
  awaitAck_ = frames_.frames[3].code();
  ackSeen_ = false;
  armedStateSeen_ = false;
  stepAt_ = now;
  const bool ok = send(frames_.frames[3]);
  load_ = LoadState::ArmWait;
  step_ = 4;
  push(FsmEvt::LoadStep, 4);
  updateGate();
  if (!ok) toAmbiguous();
}

void MachineFsm::beginStaging(uint32_t now) {
  load_ = LoadState::StageDose;
  step_ = 3;
  push(FsmEvt::LoadStep, 3);
  updateGate();
  if (!stateKnown_) {
    gate_.allowUnknownStaging();
    tr("load: state unknown, info ok - staging (recipe only; brew needs the machine button)");
  }
  awaitAck_ = CMD_BYPASS_DOSE;
  ackSeen_ = false;
  stepAt_ = now;
  doseWritten_ = true;
  if (!send(frames_.frames[1])) toAmbiguous();
}

void MachineFsm::loadTick(uint32_t now) {
  const uint32_t dt = now - stepAt_;
  switch (load_) {
    case LoadState::Handshake: {
      // 8022 means "back to home": send it only on an idle report that arrived after this
      // load's own A4 (never on cached, arbitrarily old evidence). No such report -> stop, unwritten.
      const uint32_t limit = t_.sessionStateWaitMs > t_.handshakeWaitMs ? t_.sessionStateWaitMs : t_.handshakeWaitMs;
      if (dt > limit || !(idleSinceA4_ && stateKnown_ && isIdleState(state_))) {
        if (dt < limit) break;
        // No idle report after this load's own 8100. A reported non-idle state already failed
        // the load in onState. Machine firmware that does not stream state: skip 8022 (sent only
        // into an observed idle) and decide on a fresh 40521 answer plus no sign of activity.
        if ((stateKnown_ && !isIdleState(state_)) || tracker_.view(now).active || nonIdleSinceQuery_) {
          failLoad(LoadFail::NotIdle);
          break;
        }
        tr("load: no state after 8100 (%u frames) - asking info, no 8022", unsigned(rxSinceA4_));
        unknownLoad_ = true;
        TxFrame f;
        buildInfoRequest(f);
        infoSinceRequest_ = false;
        infoResent_ = false;
        stepAt_ = now;
        load_ = LoadState::InfoWait;
        step_ = 2;
        push(FsmEvt::LoadStep, 2);
        updateGate();
        if (!send(f)) { failLoad(LoadFail::Preflight); return; }
        break;
      }
      if (dt >= t_.handshakeWaitMs) {
        TxFrame f;
        buildStatusQuery(f);
        freshIdle_ = false;
        nonIdleSinceQuery_ = false;
        stepAt_ = now;
        if (!send(f)) { failLoad(LoadFail::NotIdle); return; }
        load_ = LoadState::Settle;
      }
      break;
    }
    case LoadState::Settle:
      if (dt >= t_.settleMs) {
        // The machine pushes 8023 on change only: no new report after 8022 while the last one was
        // idle (and nothing non-idle or lost since) still means idle.
        if (!freshIdle_ && !idleStillValid(now)) { failLoad(LoadFail::NotIdle); return; }
        if (!freshIdle_) tr("load: no new state after 8022; last state 0x%02X idle still valid", unsigned(state_));
        TxFrame f;
        buildInfoRequest(f);
        infoSinceRequest_ = false;
        stepAt_ = now;
        load_ = LoadState::InfoWait;
        step_ = 2;
        push(FsmEvt::LoadStep, 2);
        updateGate();
        if (!send(f)) { failLoad(LoadFail::Preflight); return; }
      }
      break;
    case LoadState::InfoWait:
      if (dt >= t_.infoWaitMs && !infoSinceRequest_) {
        tr("load: no info answer in %u ms (%u frames since 8100)", unsigned(t_.infoWaitMs), unsigned(rxSinceA4_));
        // Some firmware never answers 40521. A known idle state (pushed by the machine, nothing
        // non-idle or lost since) is enough to stage: the recipe only arms, the machine button
        // starts the brew, and the machine itself reports no-water (0x0C) as a state.
        if (!idleStillValid(now)) { failLoad(LoadFail::Preflight); return; }
        tr("load: state 0x%02X idle - staging without info", unsigned(state_));
        beginStaging(now);
      } else if (!infoSinceRequest_ && !infoResent_ && dt >= t_.infoResendMs) {
        infoResent_ = true;  // the question can be lost (XBRW INFO_ATTEMPTS); asking again is inert
        TxFrame f;
        buildInfoRequest(f);
        send(f);
        tr("load: info asked again");
      } else if (infoSinceRequest_) {
        if (stateKnown_ && !isIdleState(state_)) { failLoad(LoadFail::NotIdle); return; }
        if (!stateKnown_ && (!unknownLoad_ || tracker_.view(now).active || nonIdleSinceQuery_)) {
          failLoad(LoadFail::NotIdle);
          return;
        }
        if (!info_.valid || info_.mode == Mode::Unknown) { failLoad(LoadFail::Preflight); return; }
        if (!info_.tapFeed && info_.waterOk == Tri::No) { failLoad(LoadFail::NoWater); return; }
        if (!info_.tapFeed && info_.waterOk == Tri::Unknown) { failLoad(LoadFail::Preflight); return; }
        // Fresh idle observed and preflight passed: staging may begin.
        beginStaging(now);
      }
      break;
    case LoadState::StageDose:
      if (ackSeen_ && dt >= t_.ackFloorMs && frames_.frames[2].len == 0) {
        // tea: no cup frame (xb_blob.h buildLoadFrames) - the blob follows the dose directly
        if (!stateKnown_ && !(unknownLoad_ && gate_.unknownStagingOk())) { toAmbiguous(); return; }
        sendBlob(now);
      } else if (ackSeen_ && dt >= t_.ackFloorMs) {
        if (!stateKnown_ && !(unknownLoad_ && gate_.unknownStagingOk())) { toAmbiguous(); return; }
        awaitAck_ = CMD_SET_CUP;
        ackSeen_ = false;
        stepAt_ = now;
        load_ = LoadState::StageCup;
        if (!send(frames_.frames[2])) { toAmbiguous(); return; }
      } else if (!ackSeen_ && dt >= t_.ackCeilMs) {
        failLoad(LoadFail::StageDose);  // blob not sent: nothing armed by us
      }
      break;
    case LoadState::StageCup:
      if (ackSeen_ && dt >= t_.ackFloorMs) {
        if (!stateKnown_ && !(unknownLoad_ && gate_.unknownStagingOk())) { toAmbiguous(); return; }
        sendBlob(now);
      } else if (!ackSeen_ && dt >= t_.ackCeilMs) {
        failLoad(LoadFail::StageCup);
      }
      break;
    case LoadState::ArmWait:
      // A tea upload is complete on its acknowledgement: HomoLand xbloom-studio-brew client.py
      // load_tea_recipe waits for the 4513 command echo only (its coffee load waits for ARMED),
      // the machine then holds the tea on its pre-start screen. Coffee still needs ack + ARMED.
      if (ackSeen_ && (armedStateSeen_ || frames_.frames[3].code() == CMD_TEA_UPLOAD)) armedNow(now);
      else if (dt >= t_.armWaitMs) toAmbiguous();
      break;
    default:
      break;
  }
}

void MachineFsm::cancelTick(uint32_t now) {
  if (cancel_ != CancelState::Requested && cancel_ != CancelState::Retrying) return;
  TxFrame f;
  switch (cancelStep_) {
    case 1:
    case 3:
      if (cancelAck_ || now - cancelSubAt_ >= t_.cancelAckMs) {
        buildStatusQuery(f);  // "back to home" after the cancel, as both refs describe
        send(f);
        cancelStep_++;
        cancelSubAt_ = now;
      }
      break;
    case 2:
      if (now - cancelAt_ >= t_.cancelConfirmMs) {
        cancel_ = CancelState::Retrying;
        cancelStep_ = 3;
        cancelAck_ = false;
        cancelAt_ = cancelSubAt_ = now;
        gate_.grantCancelToken();
        buildCancelAlt(f);
        send(f);
      }
      break;
    case 4:
      if (now - cancelAt_ >= t_.cancelConfirmMs) {
        cancel_ = CancelState::NotConfirmed;
        push(FsmEvt::CancelNotConfirmed);
        updateGate();
      }
      break;
    default:
      break;
  }
}

}  // namespace xb
