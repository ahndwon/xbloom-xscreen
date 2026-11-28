// Load FSM scripts (PLAN.md §4.5, §9.1 "Safety" / "Cancel"). Each asserts the written frames.
#include <unity.h>

#include "../fixtures/fsm_harness.h"
#include "xb_commands.h"

using namespace xb;
using C = std::vector<uint16_t>;

void setUp() {}
void tearDown() {}

static size_t stagingWritesEarly(const Harness& h) {
  return h.countCode(CMD_BYPASS_DOSE) + h.countCode(CMD_SET_CUP) + h.countCode(CMD_POURS_GRIND) +
         h.countCode(CMD_POURS_NO_GRIND);
}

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
  h.state(0x01);           // idle reported after the load's own A4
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

static void test_passive_water_low_report_and_clear() {
  Harness h;
  h.connectIdle();
  h.info(false);
  TEST_ASSERT_TRUE(h.fsm.waterLowReported());
  h.info(true);
  TEST_ASSERT_FALSE(h.fsm.waterLowReported());

  h.feed(rxFrame(EVT_WATER_LOW, {0, 0, 0, 0}));
  TEST_ASSERT_TRUE(h.fsm.waterLowReported());
  h.info(true);
  TEST_ASSERT_FALSE(h.fsm.waterLowReported());
  for (uint8_t idle : {ST_IDLE_EASY, ST_IDLE_PRO}) {
    h.state(ST_NO_WATER);
    h.feed(rxFrame(EVT_WATER_LOW, {0, 0, 0, 0}));
    TEST_ASSERT_TRUE(h.fsm.waterLowReported());
    h.state(idle);
    TEST_ASSERT_FALSE(h.fsm.waterLowReported());
  }
  h.info(false);
  h.fsm.onLinkDown(h.now);
  TEST_ASSERT_FALSE(h.fsm.waterLowReported());
  assertCodes(h, kSession);
}

static void test_session_start_non_idle_sends_nothing_more() {
  Harness h;
  h.fsm.onLinkUp(247, h.now);
  h.state(0x22);  // someone is brewing from the dial
  h.advance(3000);
  assertCodes(h, {CMD_HANDSHAKE});
  TEST_ASSERT_FALSE(h.fsm.canLoad());
}

// A machine that streams no state: 8022 is never sent; 40521 is asked (3 tries), and a totally
// silent machine gets exactly one more handshake round (XBRW INFO_ATTEMPTS / BREW_INFO_ROUNDS).
// The machine reports LOADING (0x1D) briefly while we connect: it must not count as a machine-side
// brew (that signal aborts a running cloud sync), but a real brew state afterwards must.
static void test_connect_loading_is_not_a_brew_start() {
  Harness h;
  h.fsm.onLinkUp(247, h.now);
  h.state(ST_LOADING);
  TEST_ASSERT_FALSE(h.fsm.takeMachineBrewStarted());
  TEST_ASSERT_EQUAL_HEX8(ST_LOADING, h.fsm.takeTransientActive());
  TEST_ASSERT_EQUAL_HEX8(0, h.fsm.takeTransientActive());
  h.advance(100);
  h.state(ST_IDLE_EASY);
  TEST_ASSERT_FALSE(h.fsm.takeMachineBrewStarted());
  h.advance(100);
  h.state(ST_LOADING);
  h.state(ST_BREWING_23);  // LOADING -> brewing is a real start
  TEST_ASSERT_TRUE(h.fsm.takeMachineBrewStarted());
  TEST_ASSERT_EQUAL_HEX8(ST_BREWING_23, h.fsm.brewStartedState());
  TEST_ASSERT_FALSE(h.anyForbiddenSent());
}

static void test_session_start_no_state_never_sends_home() {
  Harness h;
  h.fsm.onLinkUp(247, h.now);
  h.advance(30000);
  TEST_ASSERT_EQUAL(0, h.countCode(CMD_STATUS_QUERY));
  TEST_ASSERT_EQUAL(2, h.countCode(CMD_HANDSHAKE));
  TEST_ASSERT_EQUAL(6, h.countCode(CMD_INFO_REQUEST));
  TEST_ASSERT_EQUAL(8, h.t.sent.size());
  TEST_ASSERT_FALSE(h.anyForbiddenSent());
  TEST_ASSERT_EQUAL(int(LinkState::Ready), int(h.fsm.link()));
  TEST_ASSERT_TRUE(h.fsm.canLoad());  // unknown is allowed; the load re-verifies
}

// Info answered at connect: no second handshake round.
static void test_session_info_answer_stops_retries() {
  Harness h;
  h.fsm.onLinkUp(247, h.now);
  h.advance(1100);  // no state -> info asked
  h.info();
  h.advance(20000);
  assertCodes(h, {CMD_HANDSHAKE, CMD_INFO_REQUEST});
  TEST_ASSERT_TRUE(h.fsm.infoFresh(h.now - 19000));
}

// Unknown state, fresh info, no activity: the recipe is staged (never 8022, never 8002), and the
// machine still needs its own button to brew.
static void test_unknown_state_load_stages_after_info() {
  Harness h;
  h.fsm.onLinkUp(247, h.now);
  h.advance(1100);
  h.info();
  h.advance(200);
  LoadFail why;
  TEST_ASSERT_TRUE(h.fsm.requestLoad(sendable(), h.now, why));
  h.advance(1050);  // no state after A4 -> info request
  h.info();
  h.advance(50);    // -> A6
  h.ack(CMD_BYPASS_DOSE);
  h.advance(400);
  h.ack(CMD_SET_CUP);
  h.advance(400);
  TEST_ASSERT_EQUAL(1, h.countCode(CMD_BYPASS_DOSE));
  TEST_ASSERT_EQUAL(1, h.countCode(CMD_SET_CUP));
  TEST_ASSERT_EQUAL(1, h.countCode(CMD_POURS_GRIND));
  TEST_ASSERT_EQUAL(0, h.countCode(CMD_STATUS_QUERY));
  TEST_ASSERT_FALSE(h.anyForbiddenSent());
  h.ack(CMD_POURS_GRIND);
  h.state(0x1F);
  h.advance(100);
  TEST_ASSERT_EQUAL(int(LoadState::Armed), int(h.fsm.loadState()));
  const size_t n = h.t.sent.size();
  h.advance(600000, 1000);
  TEST_ASSERT_EQUAL(n, h.t.sent.size());  // armed: nothing more is written
}

// Unknown state, but a non-idle state arrives while waiting for info: nothing staged.
static void test_unknown_state_load_aborts_on_activity() {
  Harness h;
  h.fsm.onLinkUp(247, h.now);
  h.advance(12000);  // both silent session rounds are over
  LoadFail why;
  TEST_ASSERT_TRUE(h.fsm.requestLoad(sendable(), h.now, why));
  h.advance(1050);
  h.state(0x22);
  h.info();
  h.advance(3000);
  TEST_ASSERT_EQUAL(0, stagingWritesEarly(h));
  TEST_ASSERT_EQUAL(int(LoadFail::NotIdle), int(h.fsm.lastLoadFail()));
  // and no info answer at all -> Preflight, nothing staged
  Harness h2;
  h2.fsm.onLinkUp(247, h2.now);
  h2.advance(12000);
  TEST_ASSERT_TRUE(h2.fsm.requestLoad(sendable(), h2.now, why));
  h2.advance(5000);
  TEST_ASSERT_EQUAL(0, stagingWritesEarly(h2));
  TEST_ASSERT_EQUAL(int(LoadFail::Preflight), int(h2.fsm.lastLoadFail()));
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

// Tea: A4 .. A6, then 4513 straight after the dose ACK (no cup frame), loaded on the 4513 ACK
// (HomoLand client.py load_tea_recipe waits for the command echo only); nothing more is written,
// in particular no start code: the machine holds the tea on its pre-start screen.
static void test_tea_load_uploads_and_writes_nothing_more() {
  RecipeInput in = baseInput();
  in.cupType = 4;
  in.dose = 5;
  in.grinder = GrinderInput::Off;
  in.pours[1].ml = 90;
  in.pours[0].pattern = 0;
  Recipe tea;
  TEST_ASSERT_TRUE(buildRecipe(in, tea));
  Harness h;
  h.connectIdle();
  LoadFail why;
  TEST_ASSERT_TRUE(h.fsm.requestLoad(tea, h.now, why));
  h.state(0x01);
  h.advance(550);
  h.state(0x01);
  h.advance(2000);
  h.info();
  h.advance(50);
  h.ack(CMD_BYPASS_DOSE);
  h.advance(400);
  h.ack(CMD_TEA_UPLOAD);
  h.advance(100);
  TEST_ASSERT_EQUAL(int(LoadState::Armed), int(h.fsm.loadState()));
  TEST_ASSERT_TRUE(h.popUntil(FsmEvt::LoadArmed));
  C expect = kSession;
  expect.insert(expect.end(), {CMD_HANDSHAKE, CMD_STATUS_QUERY, CMD_INFO_REQUEST, CMD_BYPASS_DOSE, CMD_TEA_UPLOAD});
  assertCodes(h, expect);
  TEST_ASSERT_EQUAL(0u, h.countCode(CMD_SET_CUP));
  h.advance(600000, 1000);  // ten minutes on the pre-start screen: still nothing written
  assertCodes(h, expect);
  TEST_ASSERT_FALSE(h.anyForbiddenSent());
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
  h.state(0x01);
  h.advance(550);
  h.fsm.onRxOverflow(h.now);  // the last idle report can no longer be trusted
  h.advance(2100);  // no state frame after the query
  TEST_ASSERT_TRUE(h.popUntil(FsmEvt::LoadFailed));
  TEST_ASSERT_EQUAL(int(LoadFail::RxLost), int(h.fsm.lastLoadFail()));
  TEST_ASSERT_EQUAL(0, h.countCode(CMD_BYPASS_DOSE) + h.countCode(CMD_SET_CUP) + h.countCode(CMD_POURS_GRIND));
}

// The machine pushes 8023 on change only: no new report after 8022 while the last one was idle
// (nothing non-idle, nothing lost) still counts as idle, and the load goes on to the info step.
static void test_idle_without_new_report_after_home_continues() {
  Harness h;
  h.connectIdle();
  LoadFail why;
  TEST_ASSERT_TRUE(h.fsm.requestLoad(sendable(), h.now, why));
  h.state(0x41);
  h.advance(550);   // 8022 written
  h.advance(2100);  // silence
  TEST_ASSERT_EQUAL(int(LoadState::InfoWait), int(h.fsm.loadState()));
  TEST_ASSERT_EQUAL(int(LoadFail::None), int(h.fsm.lastLoadFail()));
}

static void test_non_idle_before_staging_aborts() {
  Harness h;
  h.connectIdle();
  LoadFail why;
  h.fsm.requestLoad(sendable(), h.now, why);
  h.state(0x01);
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
  h.state(0x01);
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
  h2.state(0x01);
  h2.advance(550);
  h2.state(0x01);
  h2.advance(2000);
  h2.advance(1000);
  TEST_ASSERT_EQUAL(0, h2.countCode(CMD_BYPASS_DOSE));  // still waiting for the info answer
  h2.advance(2100);  // no info reply (one resend at 1.2 s): the known idle state is enough
  TEST_ASSERT_EQUAL(int(LoadFail::None), int(h2.fsm.lastLoadFail()));
  TEST_ASSERT_EQUAL(1, h2.countCode(CMD_BYPASS_DOSE));

  // Same, but the state was lost (rx overflow) and never re-reported: no info -> Preflight.
  Harness h3;
  h3.connectIdle();
  h3.fsm.requestLoad(sendable(), h3.now, why);
  h3.state(0x01);
  h3.advance(550);
  h3.state(0x01);
  h3.advance(2000);
  h3.fsm.onRxOverflow(h3.now);
  h3.advance(3100);
  TEST_ASSERT_NOT_EQUAL(int(LoadFail::None), int(h3.fsm.lastLoadFail()));
  TEST_ASSERT_EQUAL(0, h3.countCode(CMD_BYPASS_DOSE));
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
    h.state(0x01);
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
  TEST_ASSERT_TRUE(h.fsm.canLoad());  // unknown: a load may start, and re-verifies before staging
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

// ---- review fixes: lost control traffic, stale idle, reconnect replay, pre-blob 0x1F ----

static size_t stagingWrites(const Harness& h) {
  return h.countCode(CMD_BYPASS_DOSE) + h.countCode(CMD_SET_CUP) + h.countCode(CMD_POURS_GRIND) +
         h.countCode(CMD_POURS_NO_GRIND);
}

// Overflow injected immediately before each write of the load: the write never happens.
static void test_overflow_before_each_write() {
  for (int k = 0; k < 5; ++k) {
    Harness h;
    h.connectIdle();
    LoadFail why;
    TEST_ASSERT_TRUE(h.fsm.requestLoad(sendable(), h.now, why));
    h.state(0x01);
    if (k >= 1) { h.advance(550); h.state(0x01); }      // 8022 written, fresh idle
    if (k >= 2) { h.advance(2000); h.info(); }            // info written and answered
    if (k >= 3) { h.advance(50); h.ack(CMD_BYPASS_DOSE); } // A6 written and ACKed
    if (k >= 4) { h.advance(400); h.ack(CMD_SET_CUP); }    // A8 written and ACKed
    const size_t n = h.t.sent.size();
    const size_t homes = h.countCode(CMD_STATUS_QUERY);
    h.fsm.onRxOverflow(h.now);
    h.advance(30000, 50);
    TEST_ASSERT_EQUAL_MESSAGE(n, h.t.sent.size(), "no write after the overflow");
    TEST_ASSERT_EQUAL(homes, h.countCode(CMD_STATUS_QUERY));
    TEST_ASSERT_EQUAL(size_t(k >= 3 ? 1 : 0) + size_t(k >= 4 ? 1 : 0), stagingWrites(h));
    if (k <= 2) {
      TEST_ASSERT_EQUAL(int(LoadState::None), int(h.fsm.loadState()));
      TEST_ASSERT_EQUAL(int(LoadFail::RxLost), int(h.fsm.lastLoadFail()));
    } else {
      TEST_ASSERT_EQUAL(int(LoadState::Ambiguous), int(h.fsm.loadState()));
    }
    TEST_ASSERT_FALSE(h.anyForbiddenSent());
  }
}

// The gate itself refuses staging frames while the state is unknown (defence in depth).
static void test_gate_rejects_staging_with_unknown_state() {
  RecTransport t;
  TxGate g(t);
  g.setMtu(247);
  g.setPhase(GatePhase::Staging);
  TxFrame f;
  RecipeInput in = baseInput();
  Recipe r;
  TEST_ASSERT_TRUE(buildRecipe(in, r));
  LoadFrames lf;
  TEST_ASSERT_TRUE(buildLoadFrames(r, lf) == BlobErr::Ok);
  for (int i = 1; i <= 3; ++i) TEST_ASSERT_EQUAL(int(TxResult::WrongPhase), int(g.write(lf.frames[i])));
  g.observeState(0x01);
  TEST_ASSERT_EQUAL(int(TxResult::Sent), int(g.write(lf.frames[1])));
  g.forgetState();
  TEST_ASSERT_EQUAL(int(TxResult::WrongPhase), int(g.write(lf.frames[2])));
  TEST_ASSERT_EQUAL(1, t.sent.size());
  // The one-load unknown-state grant: staging only, cleared by any phase change or RX loss.
  g.allowUnknownStaging();
  TEST_ASSERT_EQUAL(int(TxResult::Sent), int(g.write(lf.frames[2])));
  g.setPhase(GatePhase::Armed);
  g.setPhase(GatePhase::Staging);
  TEST_ASSERT_EQUAL(int(TxResult::WrongPhase), int(g.write(lf.frames[3])));
  g.allowUnknownStaging();
  g.forgetState();
  TEST_ASSERT_EQUAL(int(TxResult::WrongPhase), int(g.write(lf.frames[3])));
  g.allowUnknownStaging();
  g.setPhase(GatePhase::Session);  // 8022 still needs an observed idle
  TxFrame home;
  buildStatusQuery(home);
  TEST_ASSERT_EQUAL(int(TxResult::WrongPhase), int(g.write(home)));
  TEST_ASSERT_EQUAL(2, t.sent.size());
  (void)f;
}

// Ten minutes of silence: the cached idle no longer authorises Back to Home.
static void test_stale_idle_never_sends_home() {
  Harness h;
  h.connectIdle();
  h.advance(600000, 1000);
  const size_t homes = h.countCode(CMD_STATUS_QUERY);
  const size_t n = h.t.sent.size();
  LoadFail why;
  TEST_ASSERT_TRUE(h.fsm.requestLoad(sendable(), h.now, why));  // A4 only: harmless, asks for state
  TEST_ASSERT_EQUAL(n + 1, h.t.sent.size());
  h.advance(5000);  // no new state, no info: info asked twice, never 8022
  TEST_ASSERT_EQUAL(homes, h.countCode(CMD_STATUS_QUERY));
  // The last report (idle) stands - the link never dropped and nothing was lost - so staging
  // begins without info (dose only so far; the machine button is still needed to brew).
  TEST_ASSERT_EQUAL(n + 4, h.t.sent.size());
  TEST_ASSERT_EQUAL(1, stagingWrites(h));
}

// Lost records make the cached idle worthless: no new report and no info -> nothing staged.
static void test_lost_state_without_info_never_stages() {
  Harness h;
  h.connectIdle();
  h.fsm.onRxOverflow(h.now);
  LoadFail why;
  TEST_ASSERT_TRUE(h.fsm.requestLoad(sendable(), h.now, why));
  h.advance(6000, 100);
  TEST_ASSERT_EQUAL(0, stagingWrites(h));
  TEST_ASSERT_NOT_EQUAL(int(LoadFail::None), int(h.fsm.lastLoadFail()));
}

static void test_delayed_tick_cannot_send_home() {
  Harness h;
  h.connectIdle();
  const size_t homes = h.countCode(CMD_STATUS_QUERY);
  LoadFail why;
  TEST_ASSERT_TRUE(h.fsm.requestLoad(sendable(), h.now, why));
  h.now += 100;
  h.state(0x01);
  h.now += 2000;
  h.fsm.tick(h.now);
  TEST_ASSERT_EQUAL(homes, h.countCode(CMD_STATUS_QUERY));  // too late for 8022: info path instead
  TEST_ASSERT_EQUAL(int(LoadState::InfoWait), int(h.fsm.loadState()));
}

static void test_session_idle_queued_before_handshake_does_not_send_home() {
  Harness h;
  h.fsm.onLinkUp(247, h.now, 7);
  h.feedGen(rxFrame(EVT_STATE, {0x01, 0, 0, 0}), 7, h.now - 1);
  h.advance(1500);
  assertCodes(h, {CMD_HANDSHAKE, CMD_INFO_REQUEST});  // no 8022; info is inert
}

static void test_preflight_reply_queued_before_request_does_not_stage() {
  Harness h;
  h.connectIdle();
  LoadFail why;
  TEST_ASSERT_TRUE(h.fsm.requestLoad(sendable(), h.now, why));
  h.state(0x01);
  h.advance(500);
  h.state(0x01);
  h.advance(2000);  // just sent the preflight request
  const uint32_t requestAt = h.now;
  h.now -= 10;
  h.info();
  h.now = requestAt;
  h.advance(1000);
  TEST_ASSERT_EQUAL(0, stagingWrites(h));  // the stale reply did not count as the answer
  TEST_ASSERT_EQUAL(int(LoadState::InfoWait), int(h.fsm.loadState()));
}

static void test_bad_record_after_cup_ack_invalidates_staging() {
  Harness h;
  h.connectIdle();
  loadToDose(h);
  h.ack(CMD_BYPASS_DOSE);
  h.advance(400);
  h.ack(CMD_SET_CUP);
  h.fsm.onBadFrame();  // e.g. the next frame in the notification failed its CRC
  h.advance(400);
  TEST_ASSERT_EQUAL(0, h.countCode(CMD_POURS_GRIND));
  TEST_ASSERT_EQUAL(1, h.fsm.rxBadFrames());
  TEST_ASSERT_EQUAL(int(LoadState::Ambiguous), int(h.fsm.loadState()));
}

// An idle that arrived before the A4 (but is processed after it) is not fresh evidence; nor is
// an idle that arrived before the 8022 but is processed during settle.
static void test_idle_arrived_before_write_is_not_fresh() {
  Harness h;
  h.connectIdle();
  const uint32_t before = h.now - 5;
  LoadFail why;
  TEST_ASSERT_TRUE(h.fsm.requestLoad(sendable(), h.now, why));
  h.feedGen(rxFrame(EVT_STATE, {0x01, 0, 0, 0}), 0, before);
  const size_t homes = h.countCode(CMD_STATUS_QUERY);
  h.advance(1500);
  TEST_ASSERT_EQUAL(homes, h.countCode(CMD_STATUS_QUERY));  // not fresh: never 8022
  TEST_ASSERT_EQUAL(0, stagingWrites(h));

  Harness h2;
  h2.connectIdle();
  TEST_ASSERT_TRUE(h2.fsm.requestLoad(sendable(), h2.now, why));
  h2.state(0x01);
  h2.advance(550);  // 8022 written now
  h2.feedGen(rxFrame(EVT_STATE, {0x01, 0, 0, 0}), 0, h2.now - 100);
  h2.advance(1000);
  TEST_ASSERT_EQUAL(0, stagingWrites(h2));  // not counted as fresh; continues on the known idle only
}

// Idle queued just before a disconnect is drained after the reconnect, while the machine is
// now brewing from another client: it is discarded and 8022 is never sent into the brew.
static void test_reconnect_with_queued_prior_generation_idle() {
  Harness h;
  h.fsm.onLinkUp(247, h.now, 1);
  h.advance(100);
  h.stateGen(0x01, 1);
  h.advance(500);
  h.info();
  h.advance(100);
  const auto queued = rxFrame(EVT_STATE, {0x01, 0, 0, 0});  // arrived on gen 1, not yet drained
  h.fsm.onLinkDown(h.now);
  h.advance(1000);
  h.fsm.onLinkUp(247, h.now, 2);
  const size_t homes = h.countCode(CMD_STATUS_QUERY);
  h.feedGen(queued, 1, h.now - 1000);   // prior generation: dropped
  TEST_ASSERT_EQUAL(1, h.fsm.staleFramesDropped());
  h.advance(50);
  h.stateGen(0x22, 2);                  // the peer is brewing
  h.advance(3000);
  TEST_ASSERT_EQUAL(homes, h.countCode(CMD_STATUS_QUERY));
  TEST_ASSERT_FALSE(h.fsm.canLoad());
  TEST_ASSERT_FALSE(h.anyForbiddenSent());
}

// Same generation, one batch [idle, brewing]: the deferred 8022 sees the later active state.
static void test_session_home_deferred_until_batch_consumed() {
  Harness h;
  h.fsm.onLinkUp(247, h.now, 7);
  auto batch = rxFrame(EVT_STATE, {0x01, 0, 0, 0});
  auto b2 = rxFrame(EVT_STATE, {0x22, 0, 0, 0});
  batch.insert(batch.end(), b2.begin(), b2.end());
  h.feedGen(batch, 7, h.now);
  h.advance(3000);
  assertCodes(h, {CMD_HANDSHAKE});
}

// 0x1F before this attempt wrote any blob: the machine armed/paused independently.
static void test_pre_blob_armed_state_drops_pending_write() {
  // StageDose: 0x1F then the A6 ACK
  {
    Harness h;
    h.connectIdle();
    loadToDose(h);
    h.state(0x1F);
    h.ack(CMD_BYPASS_DOSE);
    h.advance(5000);
    TEST_ASSERT_EQUAL(1, stagingWrites(h));
    TEST_ASSERT_EQUAL(int(LoadState::Ambiguous), int(h.fsm.loadState()));
  }
  // StageCup, order 1: 0x1F then the A8 ACK
  {
    Harness h;
    h.connectIdle();
    loadToDose(h);
    h.ack(CMD_BYPASS_DOSE); h.advance(400);
    h.state(0x1F);
    h.ack(CMD_SET_CUP);
    h.advance(5000);
    TEST_ASSERT_EQUAL(2, stagingWrites(h));
    TEST_ASSERT_EQUAL(0, h.countCode(CMD_POURS_GRIND));
    TEST_ASSERT_EQUAL(int(LoadState::Ambiguous), int(h.fsm.loadState()));
  }
  // StageCup, order 2: the A8 ACK, then 0x1F before the pacing floor elapses
  {
    Harness h;
    h.connectIdle();
    loadToDose(h);
    h.ack(CMD_BYPASS_DOSE); h.advance(400);
    h.ack(CMD_SET_CUP);
    h.advance(100);
    h.state(0x1F);
    h.advance(5000);
    TEST_ASSERT_EQUAL(0, h.countCode(CMD_POURS_GRIND));
    TEST_ASSERT_EQUAL(int(LoadState::Ambiguous), int(h.fsm.loadState()));
    h.state(0x01);  // later idle: not loaded
    TEST_ASSERT_EQUAL(int(LoadState::None), int(h.fsm.loadState()));
  }
}

static void test_arming_state_must_be_after_blob_with_unambiguous_time() {
  Harness h;
  h.connectIdle();
  loadToDose(h);
  h.ack(CMD_BYPASS_DOSE);
  h.advance(400);
  h.ack(CMD_SET_CUP);
  h.advance(400);
  h.feedGen(rxFrame(EVT_STATE, {ST_ARMED, 0, 0, 0}), 0, h.now);
  h.ack(CMD_POURS_GRIND);
  h.advance(100);
  TEST_ASSERT_EQUAL(int(LoadState::ArmWait), int(h.fsm.loadState()));
  h.state(ST_ARMED);
  h.advance(100);
  TEST_ASSERT_EQUAL(int(LoadState::Armed), int(h.fsm.loadState()));
}

// The terminal result is frozen with the outcome; later frames/acknowledge do not change it.
static void test_terminal_result_is_frozen_with_seq() {
  Harness h;
  armHarness(h);
  TEST_ASSERT_EQUAL(0, h.fsm.terminal().seq);
  h.state(0x22);
  h.evt(EVT_BREW_START);
  h.advance(2000);
  h.evt(EVT_POUR_START, 0);
  h.water(42);
  h.advance(1000);
  h.evt(EVT_ERR_GEAR);
  TEST_ASSERT_EQUAL(1, h.fsm.terminal().seq);
  TEST_ASSERT_EQUAL(int(BrewPhase::Failed), int(h.fsm.terminal().phase));
  TEST_ASSERT_EQUAL(int(BrewFail::Gear), int(h.fsm.terminal().view.fail));
  const uint32_t el = h.fsm.terminal().view.elapsedMs;
  h.water(99);
  h.advance(5000);
  h.fsm.acknowledgeOutcome();
  TEST_ASSERT_EQUAL(1, h.fsm.terminal().seq);
  TEST_ASSERT_EQUAL(int(BrewFail::Gear), int(h.fsm.terminal().view.fail));
  TEST_ASSERT_EQUAL(el, h.fsm.terminal().view.elapsedMs);
  TEST_ASSERT_TRUE(h.fsm.terminal().view.waterG < 50);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_tea_load_uploads_and_writes_nothing_more);
  RUN_TEST(test_session_start_idle);
  RUN_TEST(test_passive_water_low_report_and_clear);
  RUN_TEST(test_session_start_non_idle_sends_nothing_more);
  RUN_TEST(test_session_start_no_state_never_sends_home);
  RUN_TEST(test_session_info_answer_stops_retries);
  RUN_TEST(test_unknown_state_load_stages_after_info);
  RUN_TEST(test_unknown_state_load_aborts_on_activity);
  RUN_TEST(test_mtu_below_78_unsupported);
  RUN_TEST(test_happy_path_arms_and_writes_nothing_more);
  RUN_TEST(test_ack_pacing_floor);
  RUN_TEST(test_no_fresh_idle_zero_staging_writes);
  RUN_TEST(test_idle_without_new_report_after_home_continues);
  RUN_TEST(test_lost_state_without_info_never_stages);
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
  RUN_TEST(test_overflow_before_each_write);
  RUN_TEST(test_gate_rejects_staging_with_unknown_state);
  RUN_TEST(test_stale_idle_never_sends_home);
  RUN_TEST(test_delayed_tick_cannot_send_home);
  RUN_TEST(test_session_idle_queued_before_handshake_does_not_send_home);
  RUN_TEST(test_preflight_reply_queued_before_request_does_not_stage);
  RUN_TEST(test_bad_record_after_cup_ack_invalidates_staging);
  RUN_TEST(test_idle_arrived_before_write_is_not_fresh);
  RUN_TEST(test_reconnect_with_queued_prior_generation_idle);
  RUN_TEST(test_session_home_deferred_until_batch_consumed);
  RUN_TEST(test_pre_blob_armed_state_drops_pending_write);
  RUN_TEST(test_arming_state_must_be_after_blob_with_unambiguous_time);
  RUN_TEST(test_terminal_result_is_frozen_with_seq);
  RUN_TEST(test_connect_loading_is_not_a_brew_start);
  return UNITY_END();
}
