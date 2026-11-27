// Safety: the TX allowlist (PLAN.md §0). The forbidden codes are included ONLY from
// forbidden_codes.h and the negative fixtures.
#include <unity.h>

#include <vector>

#include "../fixtures/test_util.h"
#include "../fixtures/vectors.h"
#include "forbidden_codes.h"
#include "xb_codes.h"
#include "xb_commands.h"
#include "xb_txgate.h"

using namespace xb;

struct FakeTransport : Transport {
  std::vector<std::vector<uint8_t>> sent;
  bool pendingRx = false;
  bool send(const uint8_t* d, size_t n, bool requireDrainedRx) override {
    if (requireDrainedRx && pendingRx) return false;
    sent.emplace_back(d, d + n);
    return true;
  }
};

void setUp() {}
void tearDown() {}

static void test_allowlist_is_exactly_the_command_set() {
  const uint16_t expected[] = {CMD_HANDSHAKE, CMD_INFO_REQUEST, CMD_STATUS_QUERY,   CMD_BYPASS_DOSE, CMD_SET_CUP,
                               CMD_POURS_GRIND, CMD_POURS_NO_GRIND, CMD_TEA_UPLOAD, CMD_CANCEL};
  TEST_ASSERT_EQUAL(9, kAllowlistSize);
  for (uint16_t c : expected) {
    bool found = false;
    for (size_t i = 0; i < kAllowlistSize; ++i) found |= kAllowlist[i].code == c;
    TEST_ASSERT_TRUE(found);
  }
  for (uint16_t f : forbidden::ALL)
    for (size_t i = 0; i < kAllowlistSize; ++i) TEST_ASSERT_NOT_EQUAL(f, kAllowlist[i].code);
  TEST_ASSERT_EQUAL_HEX16(0x1F42, forbidden::COMMIT);
  TEST_ASSERT_EQUAL_HEX16(0x9E46, forbidden::PAUSE);
  TEST_ASSERT_EQUAL_HEX16(0x9E4C, forbidden::RESUME);
  TEST_ASSERT_EQUAL_HEX16(0x11A0, forbidden::TEA_EXECUTE);  // 4512 tea execute (start)
}

// 4513 (tea UPLOAD, XBRW brewOnce / HomoLand load_tea_recipe) is allowed only while staging a
// load, like the coffee pours frames; 4512 (tea execute = start) stays forbidden everywhere.
static void test_tea_upload_only_while_staging() {
  TxFrame f;
  const uint8_t blob[3] = {0, 0xFE, 0xFF};
  TEST_ASSERT_TRUE(buildFrame(CMD_TEA_UPLOAD, 1, blob, sizeof blob, f));
  for (int p = 0; p <= int(GatePhase::Cancelling); ++p) {
    FakeTransport t;
    TxGate g(t);
    g.setMtu(517);
    g.setPhase(GatePhase(p));
    g.observeState(0x01);
    const TxResult r = g.write(f.bytes, f.len);
    if (GatePhase(p) == GatePhase::Staging) TEST_ASSERT_EQUAL(int(TxResult::Sent), int(r));
    else TEST_ASSERT_NOT_EQUAL(int(TxResult::Sent), int(r));
  }
}

// 4512 (tea execute, XBRW Machine.ts brewOnce: the tea commit) is a start code: refused in every
// gate phase, whatever its body.
static void test_tea_execute_refused_in_every_phase() {
  TxFrame f;
  TEST_ASSERT_TRUE(buildFrame(0x11A0, 1, nullptr, 0, f));
  for (int p = 0; p <= int(GatePhase::Cancelling); ++p) {
    FakeTransport t;
    TxGate g(t);
    g.setMtu(517);
    g.setPhase(GatePhase(p));
    g.observeState(0x01);
    g.grantCancelToken();
    TEST_ASSERT_EQUAL_STRING("FORBIDDEN", txResultName(g.write(f.bytes, f.len)));
    TEST_ASSERT_EQUAL(0, t.sent.size());
  }
}

static void test_forbidden_frames_refused_in_every_phase() {
  for (const char* h : {V_NEG_COMMIT, V_NEG_PAUSE, V_NEG_RESUME, V_NEG_MODE_PRO}) {
    auto v = hx(h);
    for (int p = 0; p <= int(GatePhase::Cancelling); ++p) {
      FakeTransport t;
      TxGate g(t);
      g.setMtu(517);
      g.setPhase(GatePhase(p));
      g.observeState(0x01);
      g.grantCancelToken();
      TxResult r = g.write(v.data(), v.size());
      TEST_ASSERT_EQUAL_STRING("FORBIDDEN", txResultName(r));
      TEST_ASSERT_EQUAL(0, t.sent.size());
      TEST_ASSERT_EQUAL(1, g.rejectedCount());
    }
  }
}

static void test_unknown_and_malformed_refused() {
  FakeTransport t;
  TxGate g(t);
  g.setMtu(517);
  g.setPhase(GatePhase::Session);
  g.observeState(0x01);
  TxFrame f;
  buildFrame(0x1234, 1, nullptr, 0, f);
  TEST_ASSERT_EQUAL(int(TxResult::NotAllowed), int(g.write(f)));
  buildHandshake(f);
  f.bytes[3] = 0x42;  // patched code without fixing CRC -> malformed
  TEST_ASSERT_EQUAL(int(TxResult::Malformed), int(g.write(f)));
  TEST_ASSERT_EQUAL(0, t.sent.size());
}

static void test_phase_rules() {
  FakeTransport t;
  TxGate g(t);
  g.setMtu(517);
  TxFrame hs, sq, dose, cancel;
  buildHandshake(hs); buildStatusQuery(sq); buildBypassDose(dose, 16); buildCancel(cancel);

  g.setPhase(GatePhase::Down);
  TEST_ASSERT_EQUAL(int(TxResult::WrongPhase), int(g.write(hs)));

  g.setPhase(GatePhase::Session);  // state unknown: handshake ok, 8022 never
  TEST_ASSERT_EQUAL(int(TxResult::Sent), int(g.write(hs)));
  TEST_ASSERT_EQUAL(int(TxResult::WrongPhase), int(g.write(sq)));
  g.observeState(0x41);
  TEST_ASSERT_EQUAL(int(TxResult::Sent), int(g.write(sq)));
  TEST_ASSERT_EQUAL(int(TxResult::WrongPhase), int(g.write(dose)));  // staging needs Staging phase
  TEST_ASSERT_EQUAL(int(TxResult::WrongPhase), int(g.write(cancel)));

  g.observeState(0x22);  // machine brewing: no home / handshake even in Session
  TEST_ASSERT_EQUAL(int(TxResult::WrongPhase), int(g.write(sq)));
  TEST_ASSERT_EQUAL(int(TxResult::WrongPhase), int(g.write(hs)));

  g.setPhase(GatePhase::Armed);
  TEST_ASSERT_EQUAL(int(TxResult::WrongPhase), int(g.write(sq)));
  TEST_ASSERT_EQUAL(int(TxResult::WrongPhase), int(g.write(dose)));
  TEST_ASSERT_EQUAL(int(TxResult::NoToken), int(g.write(cancel)));  // never without the user
  g.grantCancelToken();
  TEST_ASSERT_EQUAL(int(TxResult::Sent), int(g.write(cancel)));
  TEST_ASSERT_EQUAL(int(TxResult::NoToken), int(g.write(cancel)));  // one-shot

  g.setPhase(GatePhase::Staging);
  TEST_ASSERT_EQUAL(int(TxResult::Sent), int(g.write(dose)));
}

static void test_mtu_never_fragmented() {
  FakeTransport t;
  TxGate g(t);
  g.setMtu(23);
  g.setPhase(GatePhase::Staging);
  g.observeState(0x01);  // staging frames need a known state
  TxFrame dose;
  buildBypassDose(dose, 16);  // 24 bytes > 20
  TEST_ASSERT_EQUAL(int(TxResult::TooLong), int(g.write(dose)));
  TEST_ASSERT_EQUAL(0, t.sent.size());
}

static void test_state_dependent_writes_require_drained_rx_at_transport() {
  FakeTransport t;
  TxGate g(t);
  g.setMtu(517);
  g.observeState(0x01);
  t.pendingRx = true;
  TxFrame home, info, dose, cancel;
  buildStatusQuery(home);
  buildInfoRequest(info);
  buildBypassDose(dose, 16);
  buildCancel(cancel);
  g.setPhase(GatePhase::Session);
  TEST_ASSERT_EQUAL(int(TxResult::TransportFail), int(g.write(home)));
  g.setPhase(GatePhase::Loading);
  TEST_ASSERT_EQUAL(int(TxResult::TransportFail), int(g.write(home)));
  TEST_ASSERT_EQUAL(int(TxResult::TransportFail), int(g.write(info)));
  g.setPhase(GatePhase::Staging);
  TEST_ASSERT_EQUAL(int(TxResult::TransportFail), int(g.write(dose)));
  TEST_ASSERT_EQUAL(0, t.sent.size());
  g.setPhase(GatePhase::Cancelling);
  g.grantCancelToken();
  TEST_ASSERT_EQUAL(int(TxResult::Sent), int(g.write(cancel)));
  TEST_ASSERT_EQUAL(int(TxResult::Sent), int(g.write(home)));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_tea_execute_refused_in_every_phase);
  RUN_TEST(test_tea_upload_only_while_staging);
  RUN_TEST(test_allowlist_is_exactly_the_command_set);
  RUN_TEST(test_forbidden_frames_refused_in_every_phase);
  RUN_TEST(test_unknown_and_malformed_refused);
  RUN_TEST(test_phase_rules);
  RUN_TEST(test_mtu_never_fragmented);
  RUN_TEST(test_state_dependent_writes_require_drained_rx_at_transport);
  return UNITY_END();
}
