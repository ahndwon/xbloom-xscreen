// XS-5: link freshness (LinkWatch), the pre-send decision (preSend), the asleep flag (8009 /
// 8011), disconnect clearing the machine state, and the order of a SEND that first brings the
// machine back: connect -> 8100 -> state -> load frames, or 8100 wake -> awake/state -> load.
// Never a forbidden code (8002, 4512, ...).
#include <unity.h>

#include "../fixtures/fsm_harness.h"
#include "xb_commands.h"
#include "xb_linkwatch.h"

using namespace xb;

void setUp() {}
void tearDown() {}

static void cup(Harness& h) { h.feed(rxFrame(EVT_CUP, f32le(0.0f))); }

// 5 s without any frame -> one 40521 probe; 3 s more -> stale (once). Any frame resets it.
static void test_link_watch_timing() {
  LinkWatch w;
  TEST_ASSERT_EQUAL(int(LinkWatch::Action::None), int(w.tick(1000, true, 1000)));
  TEST_ASSERT_EQUAL(int(LinkWatch::Action::None), int(w.tick(5999, true, 1000)));
  TEST_ASSERT_EQUAL(int(LinkWatch::Action::Probe), int(w.tick(6000, true, 1000)));
  TEST_ASSERT_EQUAL(int(LinkWatch::Action::None), int(w.tick(7000, true, 1000)));  // probed once only
  TEST_ASSERT_FALSE(w.stale());
  TEST_ASSERT_EQUAL(int(LinkWatch::Action::Stale), int(w.tick(9000, true, 1000)));
  TEST_ASSERT_TRUE(w.stale());
  TEST_ASSERT_EQUAL(int(LinkWatch::Action::None), int(w.tick(9500, true, 1000)));  // reported once
  // a frame (even after the probe) clears it
  TEST_ASSERT_EQUAL(int(LinkWatch::Action::None), int(w.tick(9600, true, 9550)));
  TEST_ASSERT_FALSE(w.stale());
  TEST_ASSERT_EQUAL(int(LinkWatch::Action::Probe), int(w.tick(14550, true, 9550)));
  // no link: nothing to watch, state reset
  TEST_ASSERT_EQUAL(int(LinkWatch::Action::None), int(w.tick(30000, false, 9550)));
  TEST_ASSERT_FALSE(w.stale());
  // the cup stream (~10 Hz in our log, asleep or not) keeps it quiet forever
  LinkWatch q;
  for (uint32_t t = 100; t < 60000; t += 100) TEST_ASSERT_EQUAL(int(LinkWatch::Action::None), int(q.tick(t, true, t)));
  // a frame stamped just after `now` is not silence
  TEST_ASSERT_EQUAL(int(LinkWatch::Action::None), int(q.tick(70000, true, 70005)));
}

static PreSendView view() {
  PreSendView v{};
  v.linkUp = v.linkReady = true;
  return v;
}
static void test_pre_send_decisions() {
  PreSendView v = view();
  v.freshIdle = true;
  TEST_ASSERT_EQUAL(int(PreSend::Load), int(preSend(v)));
  v = view(); v.linkUp = v.linkReady = false;
  TEST_ASSERT_EQUAL(int(PreSend::Connect), int(preSend(v)));
  v = view(); v.stale = true;
  TEST_ASSERT_EQUAL(int(PreSend::Reconnect), int(preSend(v)));
  v = view(); v.asleepOrUnknown = true;
  TEST_ASSERT_EQUAL(int(PreSend::Wake), int(preSend(v)));
  v = view(); v.linkReady = false;  // connected, session still starting
  TEST_ASSERT_EQUAL(int(PreSend::Wait), int(preSend(v)));
  v = view(); v.busyNotIdle = true;  // awake, known, not idle: the load refuses it precisely
  TEST_ASSERT_EQUAL(int(PreSend::Load), int(preSend(v)));
  v = view(); v.asleepOrUnknown = true; v.waitedMs = kPreSendMs;
  TEST_ASSERT_EQUAL(int(PreSend::GiveUp), int(preSend(v)));
}

// 8009 marks the machine asleep (its cached state is only a hint); 8011 or a state clears it.
// Silence makes the idle state not fresh; a disconnect forgets the state.
static void test_asleep_fresh_and_disconnect() {
  Harness h;
  h.connectIdle();
  TEST_ASSERT_TRUE(h.fsm.freshIdle(h.now, LinkWatch::kQuietMs));
  h.evt(0x1F49);  // 8009 machine sleeping (our log line 159)
  TEST_ASSERT_TRUE(h.fsm.asleep());
  TEST_ASSERT_TRUE(h.fsm.stateKnown());  // kept as a hint ...
  TEST_ASSERT_FALSE(h.fsm.freshIdle(h.now, LinkWatch::kQuietMs));  // ... never a sendable IDLE
  h.evt(0x1F4B);  // 8011 awake
  TEST_ASSERT_FALSE(h.fsm.asleep());
  h.evt(0x1F49);
  h.state(0x01);
  TEST_ASSERT_FALSE(h.fsm.asleep());
  TEST_ASSERT_TRUE(h.fsm.freshIdle(h.now, LinkWatch::kQuietMs));
  h.advance(LinkWatch::kQuietMs + 100);  // silence
  TEST_ASSERT_FALSE(h.fsm.freshIdle(h.now, LinkWatch::kQuietMs));
  cup(h);
  TEST_ASSERT_TRUE(h.fsm.freshIdle(h.now, LinkWatch::kQuietMs));
  h.evt(0x1F49);
  h.fsm.onLinkDown(h.now);  // NimBLE disconnect
  TEST_ASSERT_FALSE(h.fsm.stateKnown());
  TEST_ASSERT_FALSE(h.fsm.asleep());
  TEST_ASSERT_FALSE(h.fsm.freshIdle(h.now, LinkWatch::kQuietMs));
  TEST_ASSERT_FALSE(h.anyForbiddenSent());
}

static PreSendView live(Harness& h, bool linkUp, uint32_t since) {
  PreSendView v{};
  v.linkUp = linkUp;
  v.linkReady = linkUp && h.fsm.link() == LinkState::Ready;
  v.freshIdle = h.fsm.freshIdle(h.now, LinkWatch::kQuietMs);
  v.asleepOrUnknown = h.fsm.asleep() || !h.fsm.stateKnown();
  v.busyNotIdle = h.fsm.stateKnown() && !isIdleState(h.fsm.state());
  v.waitedMs = h.now - since;
  return v;
}

// SEND with the link down: connect, the session's 8100 handshake, the machine's state, then the
// unchanged load (A4 8100, 8022, 40521, A6 ...). Nothing is staged before the fresh idle.
static void test_send_after_link_loss_reconnects_first() {
  Harness h;
  h.connectIdle();
  h.fsm.onLinkDown(h.now);  // dropped while idle
  const size_t before = h.t.codes().size();
  const uint32_t sentAt = h.now;
  TEST_ASSERT_EQUAL(int(PreSend::Connect), int(preSend(live(h, false, sentAt))));
  h.fsm.onLinkUp(247, h.now, 7);  // the task reconnects
  h.advance(100);
  TEST_ASSERT_EQUAL(int(PreSend::Wait), int(preSend(live(h, true, sentAt))));  // session starting
  h.stateGen(0x01, 7);
  h.advance(500);
  h.feedGen(rxFrame(EVT_CUP, f32le(0.0f)), 7, h.now);
  h.advance(2000);
  // the session asks info; answer it on this generation
  {
    std::vector<uint8_t> b(59, 0);
    b[33] = 1;
    std::memcpy(b.data() + 51, "91327856", 8);
    h.feedGen(rxFrame(EVT_INFO, b), 7, h.now);
  }
  h.advance(100);
  h.feedGen(rxFrame(EVT_CUP, f32le(0.0f)), 7, h.now);
  TEST_ASSERT_EQUAL(int(PreSend::Load), int(preSend(live(h, true, sentAt))));
  LoadFail why;
  TEST_ASSERT_TRUE(h.fsm.requestLoad(sendable(), h.now, why));
  const auto c = h.t.codes();
  TEST_ASSERT_TRUE(c.size() > before + 1);
  TEST_ASSERT_EQUAL_HEX16(CMD_HANDSHAKE, c[before]);  // the reconnect's session handshake first
  TEST_ASSERT_EQUAL_HEX16(CMD_HANDSHAKE, c.back());   // then the load's own A4
  for (size_t i = before; i < c.size(); ++i)          // no staging frame before the load starts
    TEST_ASSERT_TRUE(c[i] != CMD_BYPASS_DOSE && c[i] != CMD_POURS_GRIND && c[i] != CMD_POURS_NO_GRIND);
  TEST_ASSERT_FALSE(h.anyForbiddenSent());
}

// SEND to a sleeping machine: wake (8100 handshake), wait for 8011 / a state, then the load.
static void test_send_to_sleeping_machine_wakes_first() {
  Harness h;
  h.connectIdle();
  for (int i = 0; i < 25; ++i) { h.advance(1000); cup(h); }  // the cup stream keeps flowing (> 20 s)
  h.evt(0x1F49);  // 8009
  const uint32_t sentAt = h.now;
  TEST_ASSERT_EQUAL(int(PreSend::Wake), int(preSend(live(h, true, sentAt))));
  const size_t before = h.t.codes().size();
  TEST_ASSERT_TRUE(h.fsm.requestRefreshInfo(h.now));
  TEST_ASSERT_EQUAL_HEX16(CMD_HANDSHAKE, h.t.codes()[before]);  // handshake older than 20 s: 8100
  h.advance(100);
  h.ack(CMD_HANDSHAKE);
  h.evt(0x1F4B);  // 8011 awake (as after our boot handshake, log line 59)
  h.state(0x41);  // idle
  h.advance(600);
  h.info();
  h.advance(2000);
  cup(h);
  TEST_ASSERT_EQUAL(int(PreSend::Load), int(preSend(live(h, true, sentAt))));
  LoadFail why;
  TEST_ASSERT_TRUE_MESSAGE(h.fsm.requestLoad(sendable(), h.now, why), loadFailText(why));
  TEST_ASSERT_FALSE(h.anyForbiddenSent());
  // a machine that never comes back: give up after 20 s, nothing staged
  Harness g;
  g.connectIdle();
  g.evt(0x1F49);
  const uint32_t t0 = g.now;
  g.advance(kPreSendMs);
  TEST_ASSERT_EQUAL(int(PreSend::GiveUp), int(preSend(live(g, true, t0))));
  TEST_ASSERT_EQUAL(0u, g.countCode(CMD_BYPASS_DOSE));
  TEST_ASSERT_EQUAL_STRING("MACHINE NOT RESPONDING", loadFailText(LoadFail::NoResponse));
}

// The silence probe is 40521 only: never the 8100 handshake (it beeps), never while loading.
static void test_info_probe_is_silent() {
  Harness h;
  h.connectIdle();
  for (int i = 0; i < 25; ++i) { h.advance(1000); cup(h); }  // handshake now > 20 s old
  const size_t before = h.t.codes().size();
  TEST_ASSERT_TRUE(h.fsm.requestInfoProbe(h.now));
  TEST_ASSERT_EQUAL(before + 1, h.t.codes().size());
  TEST_ASSERT_EQUAL_HEX16(CMD_INFO_REQUEST, h.t.codes().back());
  h.fsm.onLinkDown(h.now);
  TEST_ASSERT_FALSE(h.fsm.requestInfoProbe(h.now));
  TEST_ASSERT_FALSE(h.anyForbiddenSent());
}

// ---------------------------------------------------------------- XS-7 non-idle states
static void test_state_classes() {
  struct C { uint8_t s; StateClass c; };
  const C table[] = {
      {0x01, StateClass::Idle},        {0x41, StateClass::Idle},        {0x1F, StateClass::Armed},
      {0x02, StateClass::Busy},        {0x03, StateClass::Busy},        {0x10, StateClass::Busy},
      {0x1D, StateClass::Busy},        {0x1E, StateClass::Busy},        {0x20, StateClass::Busy},
      {0x22, StateClass::Busy},        {0x23, StateClass::Busy},        {0x3B, StateClass::Busy},
      {0x43, StateClass::Busy},        {0x45, StateClass::Busy},        {0x0C, StateClass::Fault},
      {0x0F, StateClass::Fault},       {0x0A, StateClass::Recoverable}, {0x24, StateClass::Recoverable},
      {0x25, StateClass::Recoverable}, {0x04, StateClass::Recoverable}, {0x05, StateClass::Recoverable},
      {0x07, StateClass::Recoverable},
  };
  for (const C& c : table) {
    char msg[24];
    std::snprintf(msg, sizeof msg, "0x%02X", unsigned(c.s));
    TEST_ASSERT_EQUAL_MESSAGE(int(c.c), int(classifyState(c.s)), msg);
  }
  TEST_ASSERT_EQUAL_STRING("STANDBY", stateName(0x0A));
  // SEND stays available for: link down, a recoverable state, a sleeping hint; never for busy /
  // fault / armed / a brew in progress
  TEST_ASSERT_TRUE(sendRecoverable(LoadFail::NotReady, false, 0, false, false));
  TEST_ASSERT_TRUE(sendRecoverable(LoadFail::NotIdle, true, 0x0A, false, false));
  TEST_ASSERT_TRUE(sendRecoverable(LoadFail::NotIdle, true, 0x24, false, false));
  TEST_ASSERT_TRUE(sendRecoverable(LoadFail::NotIdle, true, 0x07, false, false));
  TEST_ASSERT_FALSE(sendRecoverable(LoadFail::NotIdle, true, 0x0A, false, true));  // brew tracked
  for (uint8_t b : {0x10, 0x1E, 0x20, 0x22, 0x23, 0x3B, 0x45, 0x03, 0x02, 0x1D, 0x43, 0x0C, 0x0F, 0x1F})
    TEST_ASSERT_FALSE(sendRecoverable(LoadFail::NotIdle, true, b, false, false));
  TEST_ASSERT_FALSE(sendRecoverable(LoadFail::NotIdle, true, 0x23, true, false));  // asleep, but brewing
  TEST_ASSERT_FALSE(sendRecoverable(LoadFail::Busy, true, 0x0A, false, false));
}

static PreSendView liveX(Harness& h, uint32_t since) {
  PreSendView v = live(h, true, since);
  v.recoverable = h.fsm.stateKnown() && classifyState(h.fsm.state()) == StateClass::Recoverable;
  v.busyNotIdle = h.fsm.stateKnown() && !isIdleState(h.fsm.state()) && !v.recoverable;
  return v;
}

// The xs7 log: IDLE, minutes later state 0x0A (line 137), no 8009. SEND: wake with a forced 8100
// (even if the last handshake is recent), 8011 / IDLE 0x41, then the unchanged load.
static void test_standby_send_wakes_then_loads() {
  Harness h;
  h.connectIdle();
  h.advance(2000);
  cup(h);
  h.state(0x0A);
  LoadFail why;
  TEST_ASSERT_FALSE(h.fsm.canLoad(&why));
  TEST_ASSERT_EQUAL(int(LoadFail::NotIdle), int(why));
  TEST_ASSERT_TRUE(sendRecoverable(why, true, h.fsm.state(), h.fsm.asleep(), false));
  const uint32_t sentAt = h.now;
  TEST_ASSERT_EQUAL(int(PreSend::Wake), int(preSend(liveX(h, sentAt))));
  const size_t before = h.t.codes().size();
  TEST_ASSERT_TRUE(h.fsm.requestRefreshInfo(h.now, /*forceHandshake=*/true));  // handshake 2 s old
  TEST_ASSERT_EQUAL_HEX16(CMD_HANDSHAKE, h.t.codes()[before]);
  h.advance(100);
  h.ack(CMD_HANDSHAKE);
  h.evt(0x1F4B);   // 8011 awake (xs7 line 64)
  h.state(0x41);   // IDLE (xs7 line 67)
  h.advance(600);
  h.info();
  h.advance(2000);
  cup(h);
  TEST_ASSERT_EQUAL(int(PreSend::Load), int(preSend(liveX(h, sentAt))));
  TEST_ASSERT_TRUE_MESSAGE(h.fsm.requestLoad(sendable(), h.now, why), loadFailText(why));
  TEST_ASSERT_FALSE(h.anyForbiddenSent());
}

// Busy states: SEND is not offered, no wake is chosen and the load refuses - nothing written.
static void test_busy_states_still_refused() {
  for (uint8_t b : {0x10, 0x1E, 0x20, 0x22, 0x23, 0x3B, 0x45, 0x03, 0x02, 0x43}) {
    Harness h;
    h.connectIdle();
    h.state(b);
    h.advance(50);
    cup(h);
    const size_t before = h.t.codes().size();
    LoadFail why;
    char msg[24];
    std::snprintf(msg, sizeof msg, "0x%02X", unsigned(b));
    TEST_ASSERT_FALSE_MESSAGE(h.fsm.canLoad(&why), msg);
    TEST_ASSERT_FALSE_MESSAGE(sendRecoverable(why, true, b, false, false), msg);
    TEST_ASSERT_NOT_EQUAL_MESSAGE(int(PreSend::Wake), int(preSend(liveX(h, h.now))), msg);
    TEST_ASSERT_FALSE_MESSAGE(h.fsm.requestLoad(sendable(), h.now, why), msg);
    TEST_ASSERT_EQUAL_MESSAGE(before, h.t.codes().size(), msg);
    TEST_ASSERT_FALSE(h.anyForbiddenSent());
  }
}

// Armed 0x1F: still the REPLACE flow (not recoverable, not a wake).
static void test_armed_still_replace() {
  Harness h;
  h.connectIdle();
  h.state(0x1D);
  h.state(0x1F);
  h.advance(50);
  TEST_ASSERT_TRUE(h.fsm.canOverride());
  LoadFail why;
  TEST_ASSERT_FALSE(h.fsm.canLoad(&why));
  TEST_ASSERT_FALSE(sendRecoverable(why, true, 0x1F, false, false));
  TEST_ASSERT_NOT_EQUAL(int(PreSend::Wake), int(preSend(liveX(h, h.now))));
}

// An undocumented benign state recovers the same way; 0x24 (brew done, cup on the scale): the gate
// lets nothing out (8100 needs a non-active state) - the SEND waits for the cup to be lifted (idle).
static void test_unknown_and_ready_states() {
  {
    Harness h;
    h.connectIdle();
    h.state(0x07);
    cup(h);
    TEST_ASSERT_EQUAL(int(PreSend::Wake), int(preSend(liveX(h, h.now))));
    const size_t before = h.t.codes().size();
    TEST_ASSERT_TRUE(h.fsm.requestRefreshInfo(h.now, true));
    TEST_ASSERT_EQUAL_HEX16(CMD_HANDSHAKE, h.t.codes()[before]);
  }
  {
    Harness h;
    h.connectIdle();
    h.state(0x24);
    cup(h);
    const uint32_t sentAt = h.now;
    TEST_ASSERT_EQUAL(int(PreSend::Wake), int(preSend(liveX(h, sentAt))));
    const size_t before = h.t.codes().size();
    TEST_ASSERT_FALSE(h.fsm.requestRefreshInfo(h.now, true));  // gate: 0x24 is active, nothing sent
    TEST_ASSERT_EQUAL(before, h.t.codes().size());
    h.state(0x01);  // cup lifted
    h.advance(100);
    cup(h);
    TEST_ASSERT_EQUAL(int(PreSend::Load), int(preSend(liveX(h, sentAt))));
    LoadFail why;
    TEST_ASSERT_TRUE(h.fsm.requestLoad(sendable(), h.now, why));
    TEST_ASSERT_FALSE(h.anyForbiddenSent());
  }
}

// Still 0x0A after 20 s: give up ("MACHINE NOT RESPONDING"), no staging frame ever written.
static void test_standby_timeout_gives_up() {
  Harness h;
  h.connectIdle();
  h.state(0x0A);
  const uint32_t sentAt = h.now;
  TEST_ASSERT_TRUE(h.fsm.requestRefreshInfo(h.now, true));
  for (int i = 0; i < 21; ++i) { h.advance(1000); cup(h); }
  TEST_ASSERT_EQUAL(int(PreSend::GiveUp), int(preSend(liveX(h, sentAt))));
  for (uint16_t c : {CMD_BYPASS_DOSE, CMD_SET_CUP, CMD_POURS_GRIND, CMD_POURS_NO_GRIND, CMD_TEA_UPLOAD})
    TEST_ASSERT_EQUAL(0u, h.countCode(c));
  TEST_ASSERT_FALSE(h.anyForbiddenSent());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_link_watch_timing);
  RUN_TEST(test_pre_send_decisions);
  RUN_TEST(test_asleep_fresh_and_disconnect);
  RUN_TEST(test_send_after_link_loss_reconnects_first);
  RUN_TEST(test_send_to_sleeping_machine_wakes_first);
  RUN_TEST(test_info_probe_is_silent);
  RUN_TEST(test_state_classes);
  RUN_TEST(test_standby_send_wakes_then_loads);
  RUN_TEST(test_busy_states_still_refused);
  RUN_TEST(test_armed_still_replace);
  RUN_TEST(test_unknown_and_ready_states);
  RUN_TEST(test_standby_timeout_gives_up);
  return UNITY_END();
}
