#include "xb_machine_fsm.h"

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
  }
  return ok;
}

// ---------------------------------------------------------------- link
void MachineFsm::onLinkUp(size_t mtu, uint32_t now, uint32_t gen) {
  gen_ = gen;
  mtu_ = mtu;
  gate_.setMtu(mtu);
  gate_.forgetState();
  stateKnown_ = false;
  link_ = mtu < kMinUsableMtu ? LinkState::Unsupported : LinkState::SessionStart;
  updateGate();
  if (gate_.phase() == GatePhase::Session) {
    TxFrame f;
    buildHandshake(f);
    stepAt_ = now;
    sessAt_ = now;
    if (send(f)) sess_ = Sess::WaitState;
    else sessionDone();
  } else {
    // Reconnecting into an armed/brewing session we know about: observe only, no handshake.
    sess_ = Sess::Done;
    if (link_ != LinkState::Unsupported) link_ = LinkState::Ready;
    push(link_ == LinkState::Ready ? FsmEvt::LinkReady : FsmEvt::LinkUnsupported);
  }
}

void MachineFsm::onLinkDown(uint32_t now) {
  (void)now;
  link_ = LinkState::Down;
  stateKnown_ = false;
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
  if (link_ == LinkState::SessionStart) link_ = LinkState::Ready;
  push(link_ == LinkState::Ready ? FsmEvt::LinkReady : FsmEvt::LinkUnsupported);
}

// ---------------------------------------------------------------- receive
void MachineFsm::onFrame(const RxFrame& f, uint32_t now) { onFrame(f, now, gen_); }

void MachineFsm::onFrame(const RxFrame& f, uint32_t now, uint32_t gen) {
  if (link_ == LinkState::Down || gen != gen_) {  // queued from a previous connection
    ++staleDropped_;
    return;
  }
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
      infoAt_ = now ? now : 1;
      if (load_ == LoadState::InfoWait) infoSinceRequest_ = true;
      push(FsmEvt::InfoUpdated);
      break;
    case NKind::InfoShort:
      if (load_ == LoadState::InfoWait && !afterStep(now)) break;
      info_ = MachineInfo();  // malformed -> Unknown, fails preflight closed
      infoAt_ = now ? now : 1;
      if (load_ == LoadState::InfoWait) infoSinceRequest_ = true;
      push(FsmEvt::InfoUpdated);
      break;
    case NKind::ModeEvent:
      modeEvt_ = decodeModeEvent(f.body, f.bodyLen);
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
  const bool wasActive = stateKnown_ && stateIsActive(state_);
  const bool changed = !stateKnown_ || s != state_;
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

  if (!wasActive && stateIsActive(s) && load_ == LoadState::None) machineBrewStarted_ = true;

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
  if (!stateKnown_ || !isIdleState(state_)) return no(LoadFail::NotIdle);
  if (tracker_.view(0).active) return no(LoadFail::NotIdle);
  if (why) *why = LoadFail::None;
  return true;
}

bool MachineFsm::requestLoad(const Recipe& r, uint32_t now, LoadFail& why) {
  if (!recipeSendable(r)) { why = LoadFail::Unsendable; return false; }
  if (!canLoad(&why)) return false;
  if (buildLoadFrames(r, frames_) != BlobErr::Ok) { why = LoadFail::Unsendable; return false; }
  if (frames_.maxLen() + 3 > mtu_) { why = LoadFail::TooLong; return false; }  // never fragmented
  pourCount_ = r.pourCount;
  grind_ = r.grinderOn;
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

bool MachineFsm::requestRefreshInfo(uint32_t now) {
  if (link_ == LinkState::Down || loadWriting() || refresh_ != Refresh::None) return false;
  if (sess_ == Sess::WaitState || sess_ == Sess::IdleSeen || sess_ == Sess::Home) return false;
  updateGate();
  if (gate_.phase() != GatePhase::Session) return false;
  TxFrame f;
  if (!handshakeEver_ || now - lastHandshakeAt_ > t_.handshakeFreshMs) {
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
  if (link_ != LinkState::Down) {
    if (sess_ == Sess::IdleSeen) {
      // Every frame queued so far has been consumed and the latest state is still idle.
      updateGate();
      if (now - sessAt_ <= t_.sessionStateWaitMs && stateKnown_ && isIdleState(state_)) {
        TxFrame f;
        buildStatusQuery(f);
        if (send(f)) {
          sess_ = Sess::Home;
          sessAt_ = now;
        } else {
          sessionDone();
        }
      } else {
        sessionDone();
      }
    } else if (sess_ == Sess::WaitState && now - sessAt_ >= t_.sessionStateWaitMs) {
      sessionDone();  // no state seen: state stays Unknown, 8022 is not sent (R15)
    } else if (sess_ == Sess::Home && now - sessAt_ >= t_.interCmdMs) {
      updateGate();
      TxFrame f;
      buildInfoRequest(f);
      send(f);
      sessionDone();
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

void MachineFsm::loadTick(uint32_t now) {
  const uint32_t dt = now - stepAt_;
  switch (load_) {
    case LoadState::Handshake: {
      // 8022 means "back to home": send it only on an idle report that arrived after this
      // load's own A4 (never on cached, arbitrarily old evidence). No such report -> stop, unwritten.
      const uint32_t limit = t_.sessionStateWaitMs > t_.handshakeWaitMs ? t_.sessionStateWaitMs : t_.handshakeWaitMs;
      if (dt > limit || !(idleSinceA4_ && stateKnown_ && isIdleState(state_))) {
        if (dt >= limit) failLoad(LoadFail::NotIdle);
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
        if (!freshIdle_) { failLoad(LoadFail::NotIdle); return; }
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
      if (dt >= t_.infoWaitMs) {
        failLoad(LoadFail::Preflight);
      } else if (infoSinceRequest_) {
        if (!stateKnown_ || !isIdleState(state_)) { failLoad(LoadFail::NotIdle); return; }
        if (!info_.valid || info_.mode == Mode::Unknown) { failLoad(LoadFail::Preflight); return; }
        if (!info_.tapFeed && info_.waterOk == Tri::No) { failLoad(LoadFail::NoWater); return; }
        if (!info_.tapFeed && info_.waterOk == Tri::Unknown) { failLoad(LoadFail::Preflight); return; }
        // Fresh idle observed and preflight passed: staging may begin.
        load_ = LoadState::StageDose;
        step_ = 3;
        push(FsmEvt::LoadStep, 3);
        updateGate();
        awaitAck_ = CMD_BYPASS_DOSE;
        ackSeen_ = false;
        stepAt_ = now;
        doseWritten_ = true;
        if (!send(frames_.frames[1])) { toAmbiguous(); return; }
      }
      break;
    case LoadState::StageDose:
      if (ackSeen_ && dt >= t_.ackFloorMs) {
        if (!stateKnown_) { toAmbiguous(); return; }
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
        if (!stateKnown_) { toAmbiguous(); return; }
        awaitAck_ = frames_.frames[3].code();
        ackSeen_ = false;
        armedStateSeen_ = false;
        stepAt_ = now;
        const bool ok = send(frames_.frames[3]);  // gate is still Staging here
        load_ = LoadState::ArmWait;
        step_ = 4;
        push(FsmEvt::LoadStep, 4);
        updateGate();
        if (!ok) toAmbiguous();
      } else if (!ackSeen_ && dt >= t_.ackCeilMs) {
        failLoad(LoadFail::StageCup);
      }
      break;
    case LoadState::ArmWait:
      if (ackSeen_ && armedStateSeen_) armedNow(now);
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
