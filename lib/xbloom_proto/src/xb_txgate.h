// xb_txgate.h — the single, state-gated outbound allowlist (PLAN.md §0).
//
// Every outbound byte goes through TxGate::write(). The gate re-derives the 16-bit code from
// the bytes actually about to be sent (header, LEN and CRC are validated too), checks it
// against a constexpr allowlist and the current gate phase / last observed machine state, and
// only then hands the bytes to the Transport. On the device the Transport is BleLink, whose
// send() is the only call site of NimBLE writeValue and is private to the gate.
#pragma once
#include <cstddef>
#include <cstdint>

#include "xb_frame.h"

namespace xb {

enum class GatePhase : uint8_t {
  Down = 0,     // no link: nothing may be sent
  Session,      // link up, not loading, machine not armed/brewing
  Loading,      // load FSM steps 1-4 (handshake, status query, info)
  Staging,      // load FSM steps 5-7, entered only from a fresh observed idle + preflight
  Armed,        // Armed ... Brewing, or ambiguous: observe passively, only cancel allowed
  Cancelling,   // user-initiated cancel in progress: cancel + status query allowed
};

constexpr uint8_t phaseBit(GatePhase p) { return uint8_t(1u << uint8_t(p)); }

struct AllowRule {
  uint16_t code;
  uint8_t phases;      // bitmask of GatePhase
  bool needIdle;       // last observed state must be idle (0x01/0x41)
  bool needNotActive;  // last observed state must not be armed/brewing (unknown is ok)
  bool needToken;      // one-shot user-initiated token (cancel)
  bool needKnown;      // a machine state must have been observed since the last loss/reconnect
};

extern const AllowRule kAllowlist[];
extern const size_t kAllowlistSize;

// Machine states during which home/handshake/info must never be sent.
bool stateIsActive(uint8_t s);

class TxGate;

// The raw radio write. send() is private: only TxGate (its friend) can call it through a
// Transport reference, so holding the reference does not bypass the allowlist or the TX log.
class Transport {
 public:
  virtual ~Transport() = default;

 private:
  friend class TxGate;
  virtual bool send(const uint8_t* data, size_t len, bool requireDrainedRx) = 0;
};

enum class TxResult : uint8_t {
  Sent,
  Malformed,     // not a well-formed host->machine frame
  Forbidden,     // a code from forbidden_codes.h (never sendable)
  NotAllowed,    // code not in the allowlist
  WrongPhase,    // allowlisted, but not in this phase / machine state
  NoToken,       // cancel without a user-initiated token
  TooLong,       // longer than the negotiated MTU - 3 (never fragmented)
  TransportFail,
};
const char* txResultName(TxResult r);

class TxGate {
 public:
  using LogFn = void (*)(void* ctx, const uint8_t* data, size_t len, TxResult r);

  explicit TxGate(Transport& t) : t_(t) {}

  void setPhase(GatePhase p) {
    phase_ = p;
    if (p != GatePhase::Staging) unknownStagingOk_ = false;  // one load's staging only
  }
  GatePhase phase() const { return phase_; }
  void setMtu(size_t mtu) { mtu_ = mtu; }
  void observeState(uint8_t s) {
    lastState_ = s;
    stateKnown_ = true;
    if (stateIsActive(s)) unknownStagingOk_ = false;
  }
  void forgetState() { stateKnown_ = false; unknownStagingOk_ = false; }
  // The machine never reported a state (some firmware streams no 0x57 at idle). The FSM grants
  // this only after a fresh info answer with no sign of activity, for the staging frames of ONE
  // load (cleared when the phase leaves Staging, on RX loss, or on any active state). It never
  // affects 8022, cancel, or anything outside the allowlist; the commit code stays forbidden.
  void allowUnknownStaging() { unknownStagingOk_ = true; }
  bool unknownStagingOk() const { return unknownStagingOk_; }
  // Called only from the user-initiated cancel path; consumed by the next cancel frame.
  void grantCancelToken() { cancelToken_ = true; }
  void setLogger(LogFn fn, void* ctx) { log_ = fn; logCtx_ = ctx; }

  TxResult write(const TxFrame& f) { return write(f.bytes, f.len); }
  TxResult write(const uint8_t* data, size_t len);

  uint32_t sentCount() const { return sent_; }
  uint32_t rejectedCount() const { return rejected_; }
  uint16_t lastRejectedCode() const { return lastRejected_; }

 private:
  TxResult check(const uint8_t* data, size_t len, uint16_t& code);

  Transport& t_;
  GatePhase phase_ = GatePhase::Down;
  size_t mtu_ = 23;
  uint8_t lastState_ = 0;
  bool stateKnown_ = false;
  bool cancelToken_ = false;
  bool unknownStagingOk_ = false;
  uint32_t sent_ = 0, rejected_ = 0;
  uint16_t lastRejected_ = 0;
  LogFn log_ = nullptr;
  void* logCtx_ = nullptr;
};

}  // namespace xb
