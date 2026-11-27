#include "xb_txgate.h"

#include "forbidden_codes.h"
#include "xb_codes.h"

namespace xb {

namespace {
constexpr uint8_t S = phaseBit(GatePhase::Session);
constexpr uint8_t L = phaseBit(GatePhase::Loading);
constexpr uint8_t G = phaseBit(GatePhase::Staging);
constexpr uint8_t A = phaseBit(GatePhase::Armed);
constexpr uint8_t C = phaseBit(GatePhase::Cancelling);

// PLAN.md §0 table. constexpr so the static_assert below can inspect it.
constexpr AllowRule kRules[] = {
    // code               phases   needIdle needNotActive needToken needKnown
    {CMD_HANDSHAKE,      S | L,    false,   true,         false,    false},  // 8100
    {CMD_INFO_REQUEST,   S | L,    false,   true,         false,    false},  // 40521
    {CMD_STATUS_QUERY,   S | L | C, false,  false,        false,    false},  // 8022 (idle rule below)
    // Staging frames require a known state: an RX loss or reconnect (forgetState) blocks them.
    {CMD_BYPASS_DOSE,    G,        false,   false,        false,    true},   // 8102 staging
    {CMD_SET_CUP,        G,        false,   false,        false,    true},   // 8104 staging
    {CMD_POURS_GRIND,    G,        false,   false,        false,    true},   // 8001 staging
    {CMD_POURS_NO_GRIND, G,        false,   false,        false,    true},   // 8004 staging
    {CMD_TEA_UPLOAD,     G,        false,   false,        false,    true},   // 4513 staging (tea upload only)
    {CMD_CANCEL,         A | C,    false,   false,        true,     false},  // 40519 user-initiated
};

constexpr bool listContains(uint16_t code) {
  for (const auto& r : kRules)
    if (r.code == code) return true;
  return false;
}
constexpr bool noForbiddenInAllowlist() {
  for (uint16_t f : forbidden::ALL)
    if (listContains(f)) return false;
  return true;
}
static_assert(noForbiddenInAllowlist(), "a forbidden code is in the TX allowlist");
static_assert(!listContains(forbidden::COMMIT), "commit must never be allowlisted");
static_assert(!listContains(forbidden::PAUSE), "pause must never be allowlisted");
static_assert(!listContains(forbidden::RESUME), "resume must never be allowlisted");
static_assert(!listContains(forbidden::TEA_EXECUTE), "tea execute (start) must never be allowlisted");
static_assert(sizeof(kRules) / sizeof(kRules[0]) == 9, "allowlist must equal the §4.3 command set");

bool isForbidden(uint16_t code) {
  for (uint16_t f : forbidden::ALL)
    if (f == code) return true;
  return false;
}
}  // namespace

const AllowRule kAllowlist[] = {kRules[0], kRules[1], kRules[2], kRules[3], kRules[4],
                                kRules[5], kRules[6], kRules[7], kRules[8]};
const size_t kAllowlistSize = sizeof(kRules) / sizeof(kRules[0]);

bool stateIsActive(uint8_t s) {
  switch (s) {
    case ST_LOADING: case ST_AWAIT_CONFIRM: case ST_ARMED: case ST_PREBREW: case ST_STARTING:
    case ST_BREWING_10: case ST_BREWING_23: case ST_BREWING_3B: case ST_READY_DONE:
    case ST_NO_BEANS:
      return true;
    default:
      return false;
  }
}

const char* txResultName(TxResult r) {
  switch (r) {
    case TxResult::Sent: return "sent";
    case TxResult::Malformed: return "malformed";
    case TxResult::Forbidden: return "FORBIDDEN";
    case TxResult::NotAllowed: return "not-allowed";
    case TxResult::WrongPhase: return "wrong-phase";
    case TxResult::NoToken: return "no-token";
    case TxResult::TooLong: return "too-long";
    case TxResult::TransportFail: return "transport-fail";
  }
  return "?";
}

TxResult TxGate::check(const uint8_t* data, size_t len, uint16_t& code) {
  code = 0;
  if (!txFrameWellFormed(data, len, &code)) return TxResult::Malformed;
  if (isForbidden(code)) return TxResult::Forbidden;
  const AllowRule* rule = nullptr;
  for (const auto& r : kRules)
    if (r.code == code) rule = &r;
  if (!rule) return TxResult::NotAllowed;
  if (!(rule->phases & phaseBit(phase_))) return TxResult::WrongPhase;
  if (rule->needNotActive && stateKnown_ && stateIsActive(lastState_)) return TxResult::WrongPhase;
  // 8022 means "back to home": outside a cancel it is sent only into an observed idle machine.
  if (code == CMD_STATUS_QUERY && phase_ != GatePhase::Cancelling &&
      !(stateKnown_ && isIdleState(lastState_)))
    return TxResult::WrongPhase;
  if (rule->needKnown && !stateKnown_ && !(unknownStagingOk_ && phase_ == GatePhase::Staging))
    return TxResult::WrongPhase;
  if (rule->needIdle && !(stateKnown_ && isIdleState(lastState_))) return TxResult::WrongPhase;
  if (rule->needToken && !cancelToken_) return TxResult::NoToken;
  if (len + 3 > mtu_) return TxResult::TooLong;
  return TxResult::Sent;
}

TxResult TxGate::write(const uint8_t* data, size_t len) {
  uint16_t code = 0;
  TxResult r = check(data, len, code);
  if (r == TxResult::Sent) {
    if (code == CMD_CANCEL) cancelToken_ = false;  // one-shot
    const bool requireDrainedRx = phase_ == GatePhase::Staging ||
        (code == CMD_STATUS_QUERY && phase_ != GatePhase::Cancelling) ||
        (code == CMD_INFO_REQUEST && phase_ == GatePhase::Loading);
    if (!t_.send(data, len, requireDrainedRx)) r = TxResult::TransportFail;
  }
  if (r == TxResult::Sent) {
    ++sent_;
  } else if (r != TxResult::TransportFail) {
    ++rejected_;
    lastRejected_ = code;
  }
  if (log_) log_(logCtx_, data, len, r);
  return r;
}

}  // namespace xb
