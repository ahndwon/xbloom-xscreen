// Load FSM scripts (PLAN.md §4.5, §9.1 "Safety" / "Cancel"). Each asserts the written frames.
#include <unity.h>

#include "../fixtures/fsm_harness.h"

using namespace xb;
using C = std::vector<uint16_t>;

void setUp() {}
void tearDown() {}

static void assertCodes(const Harness& h, const C& expect) {
  auto got = h.t.codes();
  TEST_ASSERT_EQUAL_MESSAGE(expect.size(), got.size(), "number of written frames");
  for (size_t i = 0; i < expect.size(); ++i) TEST_ASSERT_EQUAL_HEX16(expect[i], got[i]);
  TEST_ASSERT_FALSE(h.anyForbiddenSent());
}

static const C kSession = {CMD_HANDSHAKE, CMD_STATUS_QUERY, CMD_INFO_REQUEST};

// Runs steps 1-4 of a load up to the A6 write.
static void loadToDose(Harness& h) {
  LoadFail why;
  TEST_ASSERT_TRUE(h.fsm.requestLoad(sendable(), h.now, why));
  h.advance(550);          // A4 wait -> 8022
  h.state(0x01);           // fresh idle after the query
  h.advance(2000);         // settle -> info request
  h.info();
  h.advance(50);           // preflight -> A6
}

static void test_session_start_idle() {
  Harness h;
  h.connectIdle();
  assertCodes(h, kSession);
  TEST_ASSERT_EQUAL(int(LinkState::Ready), int(h.fsm.link()));
  TEST_ASSERT_TRUE(h.fsm.canLoad());
}

static void test_session_start_non_idle_sends_nothing_more() {
  Harness h;
  h.fsm.onLinkUp(247, h.now);
  h.state(0x22);  // someone is brewing from the dial
  h.advance(3000);
  assertCodes(h, {CMD_HANDSHAKE});
  TEST_ASSERT_FALSE(h.fsm.canLoad());
}

static void test_session_start_no_state_never_sends_home() {
  Harness h;
  h.fsm.onLinkUp(247, h.now);
  h.advance(3000);
  assertCodes(h, {CMD_HANDSHAKE});
  TEST_ASSERT_FALSE(h.fsm.canLoad());  // state unknown
}

static void test_mtu_below_78_unsupported() {
  for (size_t mtu : {23u, 77u}) {
    Harness h;
    h.fsm.onLinkUp(mtu, h.now);
    h.state(0x01);
    h.advance(1000);
    LoadFail why;
    TEST_ASSERT_FALSE(h.fsm.canLoad(&why));
    TEST_ASSERT_EQUAL(int(LoadFail::MtuTooSmall), int(why));
  }
}

static void test_happy_path_arms_and_writes_nothing_more() {
  Harness h;
  h.connectIdle();
  loadToDose(h);
  h.ack(CMD_BYPASS_DOSE);
  h.advance(400);
  h.ack(CMD_SET_CUP);
  h.advance(400);
  h.ack(CMD_POURS_GRIND);
  h.state(0x1D);
  h.state(0x1F);
  h.advance(100);
  TEST_ASSERT_EQUAL(int(LoadState::Armed), int(h.fsm.loadState()));
  TEST_ASSERT_TRUE(h.popUntil(FsmEvt::LoadArmed));
  C expect = kSession;
  expect.insert(expect.end(), {CMD_HANDSHAKE, CMD_STATUS_QUERY, CMD_INFO_REQUEST, CMD_BYPASS_DOSE,
                               CMD_SET_CUP, CMD_POURS_GRIND});
  assertCodes(h, expect);
  // Armed: 10 minutes unattended, nothing is written.
  h.advance(600000, 1000);
  assertCodes(h, expect);
  // The user presses the machine: tracker takes over, still no writes.
  h.state(0x1E);
  h.state(0x22);
  h.evt(EVT_BREW_START);
  h.advance(20000, 500);  // silent grinding
  h.evt(EVT_POUR_START, 0);
  h.water(30);
  assertCodes(h, expect);
  TEST_ASSERT_EQUAL(int(LoadState::Brewing), int(h.fsm.loadState()));
  TEST_ASSERT_EQUAL(0, h.fsm.tracker().view(h.now).pourIndex);
}

static void test_ack_pacing_floor() {
  Harness h;
  h.connectIdle();
  loadToDose(h);
  size_t before = h.t.sent.size();
  h.ack(CMD_BYPASS_DOSE);  // immediate ACK: still waits for the 400 ms floor
  h.advance(300);
  TEST_ASSERT_EQUAL(before, h.t.sent.size());
  h.advance(150);
  TEST_ASSERT_EQUAL(before + 1, h.t.sent.size());
}

static void test_no_fresh_idle_zero_staging_writes() {
  Harness h;
  h.connectIdle();
  LoadFail why;
  TEST_ASSERT_TRUE(h.fsm.requestLoad(sendable(), h.now, why));
  h.advance(550);
  h.advance(2100);  // no state frame after the query
  TEST_ASSERT_TRUE(h.popUntil(FsmEvt::LoadFailed));
  TEST_ASSERT_EQUAL(int(LoadFail::NotIdle), int(h.fsm.lastLoadFail()));
  TEST_ASSERT_EQUAL(0, h.countCode(CMD_BYPASS_DOSE) + h.countCode(CMD_SET_CUP) + h.countCode(CMD_POURS_GRIND));
}

static void test_non_idle_before_staging_aborts() {
  Harness h;
  h.connectIdle();
  LoadFail why;
  h.fsm.requestLoad(sendable(), h.now, why);
  h.advance(550);
  h.state(0x01);
  h.state(0x22);  // machine-side start during settle
  h.advance(3000);
  TEST_ASSERT_EQUAL(0, h.countCode(CMD_BYPASS_DOSE));
}

static void test_preflight_no_water_and_stale_info() {
  Harness h;
  h.connectIdle();
  LoadFail why;
  h.fsm.requestLoad(sendable(), h.now, why);
  h.advance(550);
  h.state(0x01);
  h.advance(2000);
  h.info(false);
  h.advance(50);
  TEST_ASSERT_EQUAL(int(LoadFail::NoWater), int(h.fsm.lastLoadFail()));
  TEST_ASSERT_EQUAL(0, h.countCode(CMD_BYPASS_DOSE));

  Harness h2;
  h2.connectIdle();
  h2.fsm.requestLoad(sendable(), h2.now, why);
  h2.advance(550);
  h2.state(0x01);
  h2.advance(2000);
  h2.advance(2100);  // no info reply
  TEST_ASSERT_EQUAL(int(LoadFail::Preflight), int(h2.fsm.lastLoadFail()));
  TEST_ASSERT_EQUAL(0, h2.countCode(CMD_BYPASS_DOSE));
}

static void test_missing_dose_ack_stops() {
  Harness h;
  h.connectIdle();
  loadToDose(h);
  h.advance(2100);
  TEST_ASSERT_EQUAL(int(LoadFail::StageDose), int(h.fsm.lastLoadFail()));
  TEST_ASSERT_EQUAL(0, h.countCode(CMD_SET_CUP) + h.countCode(CMD_POURS_GRIND));
  h.advance(60000, 1000);
  TEST_ASSERT_EQUAL(1, h.countCode(CMD_BYPASS_DOSE));  // never replayed
}

static void test_lost_blob_ack_is_ambiguous_and_silent() {
  Harness h;
  h.connectIdle();
  loadToDose(h);
  h.ack(CMD_BYPASS_DOSE); h.advance(400);
  h.ack(CMD_SET_CUP); h.advance(400);
  size_t n = h.t.sent.size();
  h.state(0x1F);          // armed state but no blob ACK
  h.advance(10100);
  TEST_ASSERT_EQUAL(int(LoadState::Ambiguous), int(h.fsm.loadState()));
  TEST_ASSERT_TRUE(h.popUntil(FsmEvt::LoadAmbiguous));
  h.advance(120000, 1000);
  TEST_ASSERT_EQUAL(n, h.t.sent.size());   // zero further writes
  TEST_ASSERT_FALSE(h.fsm.canLoad());      // no re-send offered
}

static void test_lost_final_ack_then_physical_press_zero_writes() {
  Harness h;
  h.connectIdle();
  loadToDose(h);
  h.ack(CMD_BYPASS_DOSE); h.advance(400);
  h.ack(CMD_SET_CUP); h.advance(400);
  size_t n = h.t.sent.size();
  // final ACK lost, the user presses the machine at once
  h.state(0x22);
  h.evt(EVT_BREW_START);
  h.advance(15000, 500);
  h.evt(EVT_POUR_START, 0);
  h.advance(5000, 500);
  TEST_ASSERT_EQUAL(n, h.t.sent.size());
  TEST_ASSERT_EQUAL(int(LoadState::Brewing), int(h.fsm.loadState()));
  TEST_ASSERT_TRUE(h.fsm.tracker().view(h.now).active);
}

static void test_ambiguous_reconciles_passively() {
  Harness h;
  h.connectIdle();
  loadToDose(h);
  h.ack(CMD_BYPASS_DOSE); h.advance(400);
  h.ack(CMD_SET_CUP); h.advance(400);
  h.advance(10100);
  TEST_ASSERT_EQUAL(int(LoadState::Ambiguous), int(h.fsm.loadState()));
  h.state(0x1F);  // later 0x1F adopted as Armed
  TEST_ASSERT_EQUAL(int(LoadState::Armed), int(h.fsm.loadState()));

  Harness h2;
  h2.connectIdle();
  loadToDose(h2);
  h2.ack(CMD_BYPASS_DOSE); h2.advance(400);
  h2.ack(CMD_SET_CUP); h2.advance(400);
  h2.advance(10100);
  h2.state(0x01);  // idle: not loaded
  TEST_ASSERT_EQUAL(int(LoadState::None), int(h2.fsm.loadState()));
  TEST_ASSERT_EQUAL(int(LoadFail::NotLoaded), int(h2.fsm.lastLoadFail()));
}

static void test_disconnect_at_every_step() {
  for (int step = 0; step < 6; ++step) {
    Harness h;
    h.connectIdle();
    LoadFail why;
    h.fsm.requestLoad(sendable(), h.now, why);
    if (step >= 1) { h.advance(550); h.state(0x01); }
    if (step >= 2) { h.advance(2000); h.info(); h.advance(50); }
    if (step >= 3) { h.ack(CMD_BYPASS_DOSE); h.advance(400); }
    if (step >= 4) { h.ack(CMD_SET_CUP); h.advance(400); }
    if (step >= 5) { h.ack(CMD_POURS_GRIND); }
    size_t n = h.t.sent.size();
    h.t.up = false;
    h.fsm.onLinkDown(h.now);
    h.advance(30000, 500);
    TEST_ASSERT_EQUAL(n, h.t.sent.size());
    if (step <= 1) TEST_ASSERT_EQUAL(int(LoadState::None), int(h.fsm.loadState()));
    else if (step >= 2) TEST_ASSERT_TRUE(h.fsm.loadState() == LoadState::Ambiguous ||
                                         h.fsm.loadState() == LoadState::None);
    // reconnect into an ambiguous load: no handshake, listen only
    h.t.up = true;
    size_t m = h.t.sent.size();
    h.fsm.onLinkUp(247, h.now);
    h.advance(3000);
    if (h.fsm.loadState() == LoadState::Ambiguous) TEST_ASSERT_EQUAL(m, h.t.sent.size());
    TEST_ASSERT_FALSE(h.anyForbiddenSent());
  }
}

static void test_non_idle_state_mid_staging_hands_over() {
  Harness h;
  h.connectIdle();
  loadToDose(h);
  h.state(0x22);
  size_t n = h.t.sent.size();
  h.advance(5000);
  TEST_ASSERT_EQUAL(n, h.t.sent.size());
  TEST_ASSERT_EQUAL(int(LoadState::Brewing), int(h.fsm.loadState()));
}

static void armHarness(Harness& h) {
  h.connectIdle();
  loadToDose(h);
  h.ack(CMD_BYPASS_DOSE); h.advance(400);
  h.ack(CMD_SET_CUP); h.advance(400);
  h.ack(CMD_POURS_GRIND);
  h.state(0x1F);
  h.advance(100);
  TEST_ASSERT_EQUAL(int(LoadState::Armed), int(h.fsm.loadState()));
}

static void test_cancel_requested_then_confirmed() {
  Harness h;
  armHarness(h);
  size_t n = h.t.sent.size();
  TEST_ASSERT_TRUE(h.fsm.requestCancel(h.now));
  TEST_ASSERT_EQUAL(int(CancelState::Requested), int(h.fsm.cancelState()));
  h.ack(CMD_CANCEL);
  h.advance(100);
  TEST_ASSERT_EQUAL(n + 2, h.t.sent.size());
  TEST_ASSERT_EQUAL_HEX16(CMD_CANCEL, h.t.codes()[n]);
  TEST_ASSERT_EQUAL(12, h.t.sent[n].size());
  TEST_ASSERT_EQUAL_HEX16(CMD_STATUS_QUERY, h.t.codes()[n + 1]);
  TEST_ASSERT_EQUAL(int(CancelState::Requested), int(h.fsm.cancelState()));  // not yet
  h.state(0x01);
  TEST_ASSERT_EQUAL(int(CancelState::Confirmed), int(h.fsm.cancelState()));
  TEST_ASSERT_FALSE(h.anyForbiddenSent());
}

static void test_cancel_retry_then_not_confirmed() {
  Harness h;
  armHarness(h);
  size_t n = h.t.sent.size();
  h.fsm.requestCancel(h.now);
  h.advance(5100);
  h.advance(5100);
  TEST_ASSERT_EQUAL(int(CancelState::NotConfirmed), int(h.fsm.cancelState()));
  auto c = h.t.codes();
  TEST_ASSERT_EQUAL(n + 4, c.size());
  TEST_ASSERT_EQUAL(12, h.t.sent[n].size());
  TEST_ASSERT_EQUAL(16, h.t.sent[n + 2].size());  // alternate form, once
  h.advance(60000, 1000);
  TEST_ASSERT_EQUAL(n + 4, h.t.sent.size());   // no further automatic writes
  h.state(0x41);  // late idle still confirms
  TEST_ASSERT_EQUAL(int(CancelState::Confirmed), int(h.fsm.cancelState()));
}

static void test_cancel_link_lost_unknown() {
  Harness h;
  armHarness(h);
  h.fsm.requestCancel(h.now);
  h.fsm.onLinkDown(h.now);
  TEST_ASSERT_EQUAL(int(CancelState::LinkLost), int(h.fsm.cancelState()));
}

static void test_cancel_not_possible_when_idle() {
  Harness h;
  h.connectIdle();
  TEST_ASSERT_FALSE(h.fsm.requestCancel(h.now));
  TEST_ASSERT_EQUAL(0, h.countCode(CMD_CANCEL));
}

static void test_refresh_info_rehandshakes_when_stale() {
  Harness h;
  h.connectIdle();
  size_t n = h.t.sent.size();
  h.advance(1000);
  TEST_ASSERT_TRUE(h.fsm.requestRefreshInfo(h.now));
  TEST_ASSERT_EQUAL_HEX16(CMD_INFO_REQUEST, h.t.codes()[n]);  // handshake still fresh
  h.advance(21000, 500);
  TEST_ASSERT_TRUE(h.fsm.requestRefreshInfo(h.now));
  TEST_ASSERT_EQUAL_HEX16(CMD_HANDSHAKE, h.t.codes()[n + 1]);
  h.advance(600);
  TEST_ASSERT_EQUAL_HEX16(CMD_INFO_REQUEST, h.t.codes()[n + 2]);
}

static void test_rx_overflow_makes_state_unknown() {
  Harness h;
  h.connectIdle();
  h.fsm.onRxOverflow(h.now);
  TEST_ASSERT_FALSE(h.fsm.stateKnown());
  TEST_ASSERT_FALSE(h.fsm.canLoad());
  TEST_ASSERT_EQUAL(1, h.fsm.rxOverflows());
}

static void test_too_long_for_mtu_fails_before_staging() {
  Harness h;
  h.fsm.onLinkUp(80, h.now);   // usable, but a big blob will not fit
  h.state(0x01);
  h.advance(600);
  RecipeInput in = baseInput();
  in.dose = 18;
  in.pourCount = 12;  // 96 segment bytes -> 111-byte frame > MTU 80 - 3
  for (int i = 0; i < 12; ++i) { in.pours[i] = in.pours[1]; in.pours[i].ml = 20; }
  Recipe r;
  TEST_ASSERT_TRUE(buildRecipe(in, r));
  LoadFail why;
  size_t n = h.t.sent.size();
  TEST_ASSERT_FALSE(h.fsm.requestLoad(r, h.now, why));
  TEST_ASSERT_EQUAL(int(LoadFail::TooLong), int(why));
  TEST_ASSERT_EQUAL(n, h.t.sent.size());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_session_start_idle);
  RUN_TEST(test_session_start_non_idle_sends_nothing_more);
  RUN_TEST(test_session_start_no_state_never_sends_home);
  RUN_TEST(test_mtu_below_78_unsupported);
  RUN_TEST(test_happy_path_arms_and_writes_nothing_more);
  RUN_TEST(test_ack_pacing_floor);
  RUN_TEST(test_no_fresh_idle_zero_staging_writes);
  RUN_TEST(test_non_idle_before_staging_aborts);
  RUN_TEST(test_preflight_no_water_and_stale_info);
  RUN_TEST(test_missing_dose_ack_stops);
  RUN_TEST(test_lost_blob_ack_is_ambiguous_and_silent);
  RUN_TEST(test_lost_final_ack_then_physical_press_zero_writes);
  RUN_TEST(test_ambiguous_reconciles_passively);
  RUN_TEST(test_disconnect_at_every_step);
  RUN_TEST(test_non_idle_state_mid_staging_hands_over);
  RUN_TEST(test_cancel_requested_then_confirmed);
  RUN_TEST(test_cancel_retry_then_not_confirmed);
  RUN_TEST(test_cancel_link_lost_unknown);
  RUN_TEST(test_cancel_not_possible_when_idle);
  RUN_TEST(test_refresh_info_rehandshakes_when_stale);
  RUN_TEST(test_rx_overflow_makes_state_unknown);
  RUN_TEST(test_too_long_for_mtu_fails_before_staging);
  return UNITY_END();
}
