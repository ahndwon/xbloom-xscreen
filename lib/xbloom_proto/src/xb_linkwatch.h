// xb_linkwatch.h — link freshness and the pre-send decision (XS-5). Pure, time injected.
//
// Why: a BLE link can stay "connected" while nothing arrives any more, and the machine can fall
// asleep (8009) with its last state cached; Home then kept showing a stale word and a SEND met a
// machine that did not answer. The machine streams the cup weight (0x5015) about ten times a
// second whenever the link is alive, asleep or not (our log xs5: ~66-70 frames per 7 s summary,
// before and after 8009; XBRW ble-protocol.md "Streams during brew AND at idle"). So:
//  - kQuietMs (5 s, ~50 missed frames) without any frame -> probe once with 40521 (info request,
//    already allowlisted, silent - unlike 8100, which beeps);
//  - kQuietMs + kProbeMs (8 s) still nothing -> the link is stale: force a disconnect and let the
//    normal reconnect (scan, connect, 8100, state) run.
#pragma once
#include <cstdint>

#include "xb_codes.h"
#include "xb_machine_fsm.h"

namespace xb {

class LinkWatch {
 public:
  static constexpr uint32_t kQuietMs = 5000;
  static constexpr uint32_t kProbeMs = 3000;
  enum class Action : uint8_t { None, Probe, Stale };

  // lastRxAt: arrival time of the latest frame (MachineFsm::lastRxAt), 0 = none.
  Action tick(uint32_t now, bool linkReady, uint32_t lastRxAt) {
    if (!linkReady) {
      probed_ = false;
      stale_ = false;
      return Action::None;
    }
    if (lastRxAt != seenRx_) {  // something arrived since the last look
      seenRx_ = lastRxAt;
      probed_ = false;
      stale_ = false;
    }
    // a frame's arrival time can be a little after `now` (stamped in the BLE callback): no silence
    const uint32_t silent = lastRxAt && int32_t(now - lastRxAt) > 0 ? now - lastRxAt : 0;
    if (stale_) return Action::None;  // reported once; the caller reconnects
    if (silent >= kQuietMs + kProbeMs && probed_) {
      stale_ = true;
      return Action::Stale;
    }
    if (silent >= kQuietMs && !probed_) {
      probed_ = true;
      return Action::Probe;
    }
    return Action::None;
  }
  bool stale() const { return stale_; }
  void reset() { probed_ = stale_ = false; seenRx_ = 0; }

 private:
  uint32_t seenRx_ = 0;
  bool probed_ = false, stale_ = false;
};

// What a SEND does first. The load itself (MachineFsm::requestLoad) is unchanged; this only
// decides whether the link / machine must be brought back before it may start.
enum class PreSend : uint8_t {
  Load,       // link ready, machine awake, idle, frames arriving: start the load now
  Connect,    // no link: connect (scan, connect, 8100 handshake, state)
  Reconnect,  // link up but stale: force a disconnect, then connect
  Wake,       // link up, but asleep / state unknown: 8100 handshake + 40521 (requestRefreshInfo)
  Wait,       // the link is coming up (session still starting): keep waiting
  GiveUp,     // not back within kPreSendMs: "machine not responding"
};
constexpr uint32_t kPreSendMs = 20000;

struct PreSendView {
  bool linkUp;         // BLE connected
  bool linkReady;      // session complete (MachineFsm::link() == Ready)
  bool freshIdle;      // MachineFsm::freshIdle(now, LinkWatch::kQuietMs)
  bool stale;          // LinkWatch says stale
  bool asleepOrUnknown;// 8009 seen, or no state known
  bool recoverable;    // XS-7: a known non-idle state that is not busy / fault / armed (0x0A ...)
  bool busyNotIdle;    // a known, awake state the load must refuse (busy / fault / armed)
  uint32_t waitedMs;   // since the SEND
};
// The caller issues Connect / Reconnect / Wake once and repeats the same step at most every
// kPreSendRetryMs (XBRW Machine.ts brewAttempt: a dozing machine "loses the question rather than
// refusing it", so it is asked again - each 8100 beeps, so the rounds are few).
constexpr uint32_t kPreSendRetryMs = 6000;

inline PreSend preSend(const PreSendView& v) {
  if (v.freshIdle) return PreSend::Load;
  if (v.waitedMs >= kPreSendMs) return PreSend::GiveUp;
  if (v.linkReady && v.busyNotIdle && !v.recoverable && !v.asleepOrUnknown && !v.stale)
    return PreSend::Load;  // let the load refuse it with its precise reason (MACHINE NOT IDLE ...)
  if (!v.linkUp) return PreSend::Connect;
  if (v.stale) return PreSend::Reconnect;
  if (v.linkReady && (v.asleepOrUnknown || v.recoverable)) return PreSend::Wake;
  return PreSend::Wait;  // link up, session still starting
}

// XS-7: may SEND start (and recover) although MachineFsm::canLoad said no? Link down / session
// starting (NotReady), a sleeping machine's hint, and a Recoverable state (standby 0x0A ...) are
// brought back by the SEND itself. Busy / Fault / Armed and any brew in progress are not.
inline bool sendRecoverable(LoadFail why, bool stateKnown, uint8_t state, bool asleep, bool brewActive) {
  if (brewActive) return false;
  if (why == LoadFail::NotReady) return true;
  if (why != LoadFail::NotIdle || !stateKnown) return false;
  return asleep ? classifyState(state) != StateClass::Busy : classifyState(state) == StateClass::Recoverable;
}

}  // namespace xb
