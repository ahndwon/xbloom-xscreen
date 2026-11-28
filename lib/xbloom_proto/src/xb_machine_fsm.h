// xb_machine_fsm.h — session start, fail-closed load, passive observation and user-initiated
// cancel (PLAN.md §4.5), as one ordered consumer of every received frame. Pure C++, time
// injected, writes only through TxGate. Port of the *sequence* of xbloom-ble
// client.py XBloomClient.load_recipe (MIT) with the plan's fail-closed changes:
// fresh observed idle, ACK pacing, arming evidence, no automatic replay.
//
// There is no start / commit / pause / resume path in this class.
#pragma once
#include <cstddef>
#include <cstdint>

#include "xb_blob.h"
#include "xb_notify.h"
#include "xb_recipe.h"
#include "xb_tracker.h"
#include "xb_codes.h"
#include "xb_txgate.h"

namespace xb {

enum class LinkState : uint8_t { Down, Unsupported, SessionStart, Ready };

enum class LoadState : uint8_t {
  None,
  Handshake,    // step 1 (A4, 500 ms)
  Settle,       // step 2-3 (8022, 2000 ms, fresh idle required)
  InfoWait,     // step 4 (40521, <= 2 s, preflight)
  StageDose,    // step 5 (A6)
  StageCup,     // step 6 (A8)
  ArmWait,      // step 7-8 (blob sent, <= 10 s for ACK + 0x1F)
  Armed,        // step 9: "approve on the machine" — we write nothing
  Ambiguous,    // outcome unknown: listen only
  Brewing,      // the machine is brewing (tracker owns the view)
};

enum class LoadFail : uint8_t {
  None, NotReady, Busy, MtuTooSmall, TooLong, Unsendable, NotIdle, Preflight, NoWater,
  StageDose, StageCup, LinkLost, NotLoaded,
  RxLost,   // a notification was lost before any staging frame: nothing staged, try again
  NoResponse,  // XS-5: the link / a woken machine did not come back before a SEND (nothing sent)
  OverrideFailed,  // XS-6: the armed recipe was not cleared (no idle after the cancel): nothing staged
};
const char* loadFailText(LoadFail f);

enum class CancelState : uint8_t { None, Requested, Retrying, Confirmed, NotConfirmed, LinkLost };

enum class FsmEvt : uint8_t {
  LinkReady, LinkUnsupported, LinkDown, StateChanged, InfoUpdated,
  LoadStep, LoadArmed, LoadFailed, LoadAmbiguous, LoadNotLoaded,
  BrewStarted, BrewTerminal, CancelConfirmed, CancelNotConfirmed, CancelLinkLost,
  OverrideStaging,  // XS-6: the armed recipe was cleared (idle seen); the new load starts now
};

struct FsmEvent {
  FsmEvt type;
  uint8_t arg;   // LoadFail, BrewPhase, step number, state byte
};

// Immutable record of the latest brew outcome, captured when the tracker reports it. `seq`
// increments per outcome (0 = none yet) so a consumer can reconcile even if the event is lost.
struct TerminalResult {
  uint32_t seq = 0;
  BrewPhase phase = BrewPhase::Idle;
  BrewView view;
};

struct FsmTimings {
  uint32_t sessionStateWaitMs = 1000;
  uint32_t handshakeWaitMs = 500;
  uint32_t settleMs = 2000;
  uint32_t infoWaitMs = 3000;      // load preflight: one resend at infoResendMs (XBRW INFO_ATTEMPTS)
  uint32_t infoResendMs = 1200;
  uint32_t sessionInfoGapMs = 1500;   // connect: gap between info requests (XBRW FRAME_GAP_MS-ish)
  uint8_t sessionInfoAttempts = 3;    // XBRW INFO_ATTEMPTS
  uint8_t sessionRounds = 2;          // a silent machine gets one more handshake (beeps), XBRW BREW_INFO_ROUNDS
  uint32_t ackFloorMs = 400;      // PLAN §4.5; set floor = ceiling = 2000 for the fixed-gap remedy
  uint32_t ackCeilMs = 2000;
  uint32_t armWaitMs = 10000;
  uint32_t overrideIdleMs = 15000;
  uint32_t leaveArmWaitMs = 12000;   // leave during the blob: wait this long for 0x1F, then cancel  // cancel -> idle before a replacing load (cancel retry is at 5 s)
  uint32_t interCmdMs = 400;
  uint32_t cancelAckMs = 1000;
  uint32_t cancelConfirmMs = 5000;
  uint32_t handshakeFreshMs = 20000;
  uint32_t infoStaleMs = 20000;
};

class MachineFsm {
 public:
  explicit MachineFsm(TxGate& gate, const FsmTimings& t = FsmTimings()) : gate_(gate), t_(t) {}

  // Optional human-readable trace of protocol decisions (serial log on the device).
  using TraceFn = void (*)(void* ctx, const char* msg);
  void setTrace(TraceFn fn, void* ctx) { trace_ = fn; traceCtx_ = ctx; }
  uint32_t framesSinceHandshake() const { return rxSinceA4_; }

  // `gen` identifies the BLE connection. Frames tagged with another generation (queued before a
  // disconnect and drained after the reconnect) are discarded and never reach the FSM.
  void onLinkUp(size_t mtu, uint32_t now, uint32_t gen = 0);
  void onLinkDown(uint32_t now);
  void onRxOverflow(uint32_t now);
  // `now` is the frame's arrival time (it may precede the latest tick). Evidence is accepted only
  // if it arrived after the write it answers.
  void onFrame(const RxFrame& f, uint32_t now);
  void onFrame(const RxFrame& f, uint32_t now, uint32_t gen);
  void tick(uint32_t now);

  bool requestLoad(const Recipe& r, uint32_t now, LoadFail& why);
  bool requestCancel(uint32_t now);
  // XS-6 override: replace a recipe that is loaded on the machine but NOT started. Allowed only in
  // the armed state 0x1F with no brew activity and no pause seen (0x1F is also a paused brew).
  // Sequence = XBRW Machine.ts cancelBrew/sendHome (40519 then 8022; our cancel path, with its
  // 16-byte retry), then an observed idle (<= overrideIdleMs), then the unchanged requestLoad.
  bool canOverride(LoadFail* why = nullptr) const;
  // Loaded, waiting for the machine's button: state exactly 0x1F, awake, no brew activity and no
  // pause seen (0x1F is also a paused brew). The one predicate behind REPLACE and leave-cancel.
  bool armedUnstarted() const;
  // XS-6 follow-up 2: the user left the detail / progress screen. Only OUR load is affected
  // (a recipe armed by a reboot / the phone stays and is still replaceable): not staged yet ->
  // aborted silently; staging begun but no blob -> aborted (nothing arms); blob sent -> cancel when
  // 0x1F arrives (<= leaveArmWaitMs); armed + unstarted -> the user cancel (40519, 8022, retry).
  // A running or paused brew is never touched. 40519 is only ever sent in 0x1F.
  enum class Leave : uint8_t { NotOurs, AbortedBeforeArm, PendingArm, Cancelled, SkippedActive, Failed };
  Leave requestLeaveCancel(uint32_t now);
  bool leavePending() const { return leavePending_; }
  bool requestOverride(const Recipe& r, uint32_t now, LoadFail& why);
  bool overriding() const { return overriding_; }
  void abortOverride();  // the user left: the new recipe is never staged
  // forceHandshake (XS-7 SEND wake): always 8100 (it beeps; the user just pressed SEND), even if
  // the last handshake is recent - a standby (0x0A) machine answers a fresh session.
  bool requestRefreshInfo(uint32_t now, bool forceHandshake = false);
  // Link-silence probe (XS-5): 40521 only, never 8100 (which beeps); session phase only.
  bool requestInfoProbe(uint32_t now);
  bool canLoad(LoadFail* why = nullptr) const;  // cached view for the UI; the load re-verifies
  bool canCancel() const;
  void acknowledgeOutcome();  // UI left the result screen: clear terminal load state

  bool popEvent(FsmEvent& e);

  // ---- observable state ----
  LinkState link() const { return link_; }
  size_t mtu() const { return mtu_; }
  bool stateKnown() const { return stateKnown_; }
  // The machine reported 8009 (sleeping) and nothing since: its cached state is only a hint.
  bool asleep() const { return asleep_; }
  // Arrival time of the latest well-formed frame on this link (0 = none since boot).
  uint32_t lastRxAt() const { return lastRxAt_; }
  // Ready to send now: link ready, an idle state known, the machine awake, and frames still
  // arriving (within maxSilenceMs). The machine reports its state only on a change, so the state
  // itself can be old; the live frame stream is what proves it is still the current one.
  bool freshIdle(uint32_t now, uint32_t maxSilenceMs) const {
    return link_ == LinkState::Ready && stateKnown_ && !asleep_ && isIdleState(state_) && lastRxAt_ != 0 &&
           int32_t(now - lastRxAt_) <= int32_t(maxSilenceMs);  // a frame stamped after `now` is fresh
  }
  uint8_t state() const { return state_; }
  bool waterLowReported() const { return waterLowReported_; }
  const MachineInfo& info() const { return info_; }
  bool infoFresh(uint32_t now) const { return infoAt_ != 0 && info_.valid && now - infoAt_ <= t_.infoStaleMs; }
  Mode modeEvent() const { return modeEvt_; }
  LoadState loadState() const { return load_; }
  LoadFail lastLoadFail() const { return lastFail_; }
  int loadStep() const { return step_; }
  CancelState cancelState() const { return cancel_; }
  const TerminalResult& terminal() const { return terminal_; }
  const BrewTracker& tracker() const { return tracker_; }
  BrewTracker& tracker() { return tracker_; }
  uint32_t rxOverflows() const { return rxOverflow_; }
  uint32_t rxBadFrames() const { return rxBad_; }
  uint32_t staleFramesDropped() const { return staleDropped_; }
  uint32_t generation() const { return gen_; }
  void onBadFrame();
  bool takeMachineBrewStarted() {
    const bool started = machineBrewStarted_;
    machineBrewStarted_ = false;
    return started;
  }
  // State that raised the last brew-start signal (0 = a brew event frame).
  uint8_t brewStartedState() const { return brewStartedState_; }
  // A non-brew active state (e.g. LOADING during connect) that did NOT raise the signal; 0 = none.
  uint8_t takeTransientActive() {
    const uint8_t s = transientActive_;
    transientActive_ = 0;
    return s;
  }
  // Active states that mean a brew is really under way on the machine (everything active except
  // the connect-time LOADING state).
  static bool isBrewActivity(uint8_t s) { return stateIsActive(s) && s != ST_LOADING; }

 private:
  // WaitState: A4 sent, waiting for the first state. IdleSeen: that state was idle; 8022 is sent
  // from tick(), i.e. only after every frame already queued has been consumed.
  enum class Sess : uint8_t { None, WaitState, IdleSeen, Home, Info, Done };
  enum class Refresh : uint8_t { None, Handshake, Info };

  void push(FsmEvt t, uint8_t arg = 0);
  void updateGate();
  bool send(const TxFrame& f);
  void failLoad(LoadFail f);
  void toAmbiguous();
  void handover();
  void armedNow(uint32_t now);
  void onState(uint8_t s, uint32_t now);
  void onBrewEvent(const Notification& n, uint32_t now);
  void loadTick(uint32_t now);
  void beginStaging(uint32_t now);
  void sendBlob(uint32_t now);
  bool idleStillValid(uint32_t now) const;
  void cancelTick(uint32_t now);
  void checkTracker(uint32_t now);
  void sessionDone();
  void onRxLoss();
  void startSessionInfo(uint32_t now);
  void markReady();
  void tr(const char* fmt, ...);
  bool afterStep(uint32_t now) const { return int32_t(now - stepAt_) > 0; }
  bool loadWriting() const {
    return load_ == LoadState::Handshake || load_ == LoadState::Settle || load_ == LoadState::InfoWait ||
           load_ == LoadState::StageDose || load_ == LoadState::StageCup;
  }

  TxGate& gate_;
  FsmTimings t_;
  LinkState link_ = LinkState::Down;
  size_t mtu_ = 23;
  bool stateKnown_ = false;
  bool asleep_ = false;
  bool overriding_ = false;
  bool leavePending_ = false;
  uint32_t leaveAt_ = 0;
  Recipe overrideRecipe_{};
  uint32_t overrideAt_ = 0;
  uint32_t lastRxAt_ = 0;
  bool machineBrewStarted_ = false;  // safety signal independent of the lossy UI event queue
  uint8_t brewStartedState_ = 0;
  uint8_t transientActive_ = 0;
  uint8_t state_ = 0;
  uint32_t stateAt_ = 0;
  bool waterLowReported_ = false;  // tank warning from info / 40522 on this link
  MachineInfo info_;
  uint32_t infoAt_ = 0;
  Mode modeEvt_ = Mode::Unknown;
  uint32_t lastHandshakeAt_ = 0;
  bool handshakeEver_ = false;

  Sess sess_ = Sess::None;
  uint32_t sessAt_ = 0;
  uint8_t sessRound_ = 0, sessInfoTries_ = 0;
  bool sessInfoSeen_ = false;
  bool readyPushed_ = false;
  uint32_t rxSinceA4_ = 0;
  bool infoResent_ = false;
  bool unknownLoad_ = false;   // this load proceeds without any reported machine state
  TraceFn trace_ = nullptr;
  void* traceCtx_ = nullptr;
  Refresh refresh_ = Refresh::None;
  uint32_t refreshAt_ = 0;

  LoadState load_ = LoadState::None;
  LoadFail lastFail_ = LoadFail::None;
  int step_ = 0;
  uint32_t stepAt_ = 0;
  uint32_t ackAt_ = 0;
  bool ackSeen_ = false;
  uint16_t awaitAck_ = 0;
  bool freshIdle_ = false;
  bool idleSinceA4_ = false;   // idle observed after the load's own A4 (bounded-age evidence)
  bool nonIdleSinceQuery_ = false;
  bool infoSinceRequest_ = false;
  bool armedStateSeen_ = false;
  bool doseWritten_ = false;
  LoadFrames frames_;
  int pourCount_ = 0;
  bool grind_ = true;  // the loaded recipe uses the grinder (false for a No Grind send)

  CancelState cancel_ = CancelState::None;
  uint8_t cancelStep_ = 0;   // 1 cancel sent, 2 home sent, 3 alt sent, 4 alt home sent
  uint32_t cancelAt_ = 0, cancelSubAt_ = 0;
  bool cancelAck_ = false;

  BrewTracker tracker_;
  TerminalResult terminal_;
  bool brewReported_ = false;
  uint32_t rxOverflow_ = 0, rxBad_ = 0, staleDropped_ = 0;
  uint32_t gen_ = 0;

  FsmEvent evq_[24];
  uint8_t evHead_ = 0, evCount_ = 0;
};

}  // namespace xb
