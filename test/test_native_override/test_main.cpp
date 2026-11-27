// XS-6: replacing a recipe that is loaded on the machine but not started.
// Allowed only in the armed state 0x1F with no brew activity / pause seen; the sequence is the
// cancel of XBRW Machine.ts cancelBrew/sendHome (40519, then 8022) - the 40519 frame byte-exact
// with the official app's capture quoted by HomoLand xbloom-studio-brew protocol.py build_cancel
// ("580101479e0c00000001553e") - then an observed idle, then the unchanged load. Brewing,
// starting, tea and fault states never get a cancel from this path. Never 8002 / 4512.
#include <unity.h>

#include "../fixtures/fsm_harness.h"
#include "xb_commands.h"

using namespace xb;

void setUp() {}
void tearDown() {}

static Recipe second() {  // a different recipe: grinder off -> 8004
  RecipeInput in = baseInput();
  in.id = 99;
  in.grinder = GrinderInput::Off;
  Recipe r;
  TEST_ASSERT_TRUE(buildRecipe(in, r));
  return r;
}

// our own load, through to armed (0x1F)
static void armOurs(Harness& h) {
  h.connectIdle();
  LoadFail why;
  TEST_ASSERT_TRUE(h.fsm.requestLoad(sendable(), h.now, why));
  h.state(0x01); h.advance(550); h.state(0x01); h.advance(2000); h.info(); h.advance(50);
  h.ack(CMD_BYPASS_DOSE); h.advance(400);
  h.ack(CMD_SET_CUP); h.advance(400);
  h.ack(CMD_POURS_GRIND);
  h.state(0x1D);
  h.state(0x1F);
  h.advance(100);
  TEST_ASSERT_EQUAL(int(LoadState::Armed), int(h.fsm.loadState()));
}

static void test_cancel_frame_is_the_app_capture() {
  TxFrame f;
  buildCancel(f);
  TEST_ASSERT_EQUAL_STRING("580101479e0c00000001553e", tohex(f).c_str());
}

// armed -> REPLACE: 40519, 8022, idle, then the new load (A4 .. 8004) to armed; nothing forbidden
static void test_override_sequence() {
  Harness h;
  armOurs(h);
  TEST_ASSERT_TRUE(h.fsm.canOverride());
  const size_t before = h.t.codes().size();
  LoadFail why;
  TEST_ASSERT_TRUE(h.fsm.requestOverride(second(), h.now, why));
  TEST_ASSERT_TRUE(h.fsm.overriding());
  TEST_ASSERT_EQUAL_HEX16(CMD_CANCEL, h.t.codes()[before]);
  TEST_ASSERT_EQUAL_STRING("580101479e0c00000001553e", tohex(h.t.sent[before].data(), h.t.sent[before].size()).c_str());
  h.ack(CMD_CANCEL);
  h.advance(100);
  TEST_ASSERT_EQUAL_HEX16(CMD_STATUS_QUERY, h.t.codes()[before + 1]);  // XBRW sendHome: 40519 then 8022
  // no staging frame while the machine has not reported idle
  h.advance(1000);
  TEST_ASSERT_EQUAL(before + 2, h.t.codes().size());
  h.state(0x01);  // the armed recipe is gone
  h.advance(50);
  TEST_ASSERT_FALSE(h.fsm.overriding());
  TEST_ASSERT_TRUE(h.popUntil(FsmEvt::OverrideStaging));
  TEST_ASSERT_EQUAL_HEX16(CMD_HANDSHAKE, h.t.codes()[before + 2]);  // the new load's A4
  h.state(0x01); h.advance(550); h.state(0x01); h.advance(2000); h.info(); h.advance(50);
  h.ack(CMD_BYPASS_DOSE); h.advance(400);
  h.ack(CMD_SET_CUP); h.advance(400);
  h.ack(CMD_POURS_NO_GRIND);
  h.state(0x1D);
  h.state(0x1F);
  h.advance(100);
  TEST_ASSERT_EQUAL(int(LoadState::Armed), int(h.fsm.loadState()));
  TEST_ASSERT_EQUAL(1u, h.countCode(CMD_POURS_NO_GRIND));
  TEST_ASSERT_EQUAL(1u, h.countCode(CMD_CANCEL));
  TEST_ASSERT_FALSE(h.anyForbiddenSent());
  // armed again with the new recipe: it may be replaced again
  TEST_ASSERT_TRUE(h.fsm.canOverride());
}

// Every state that is not "loaded, not started" refuses, and no cancel frame is written.
static void test_override_refused_unless_armed_and_unstarted() {
  const uint8_t states[] = {0x01, 0x41, 0x03, 0x0C, 0x0F, 0x10, 0x1D, 0x1E, 0x20, 0x22, 0x23, 0x24, 0x3B, 0x45, 0x0A};
  for (uint8_t s : states) {
    Harness h;
    armOurs(h);
    h.state(s);
    h.advance(50);
    LoadFail why;
    char msg[48];
    std::snprintf(msg, sizeof msg, "state 0x%02X", unsigned(s));
    const size_t cancels = h.countCode(CMD_CANCEL);
    TEST_ASSERT_FALSE_MESSAGE(h.fsm.canOverride(), msg);
    TEST_ASSERT_FALSE_MESSAGE(h.fsm.requestOverride(second(), h.now, why), msg);
    TEST_ASSERT_EQUAL_MESSAGE(cancels, h.countCode(CMD_CANCEL), msg);
    TEST_ASSERT_FALSE(h.anyForbiddenSent());
  }
  // 0x1F after the brew started = a PAUSED brew (XBRW Machine.ts onState): refused
  {
    Harness h;
    armOurs(h);
    h.state(0x1E); h.state(0x22);
    h.evt(EVT_BREW_START);
    h.evt(EVT_POUR_START, 0);
    h.state(0x1F);
    h.advance(50);
    LoadFail why;
    TEST_ASSERT_FALSE(h.fsm.canOverride());
    TEST_ASSERT_FALSE(h.fsm.requestOverride(second(), h.now, why));
    TEST_ASSERT_EQUAL(0u, h.countCode(CMD_CANCEL));
  }
  // 0x1F with the machine's pause event (40515): refused
  {
    Harness h;
    armOurs(h);
    h.evt(EVT_PAUSED, 0);
    h.advance(50);
    TEST_ASSERT_FALSE(h.fsm.canOverride());
  }
  // asleep (8009): the 0x1F is only a hint - refused
  {
    Harness h;
    armOurs(h);
    h.evt(0x1F49);
    TEST_ASSERT_FALSE(h.fsm.canOverride());
  }
  // link down: refused
  {
    Harness h;
    armOurs(h);
    h.fsm.onLinkDown(h.now);
    TEST_ASSERT_FALSE(h.fsm.canOverride());
  }
}

// armed by someone else (dial / phone): 0x1F, no load of ours, no brew activity -> allowed
static void test_override_of_a_foreign_armed_recipe() {
  Harness h;
  h.connectIdle();
  h.state(0x1D);
  h.state(0x1F);
  h.advance(50);
  TEST_ASSERT_TRUE(h.fsm.canOverride());
}

// No idle after the cancel: give up after overrideIdleMs, nothing staged. Leaving: never staged.
static void test_override_timeout_and_abandon() {
  Harness h;
  armOurs(h);
  LoadFail why;
  TEST_ASSERT_TRUE(h.fsm.requestOverride(second(), h.now, why));
  const size_t dose = h.countCode(CMD_BYPASS_DOSE);
  h.advance(16000, 200);
  TEST_ASSERT_FALSE(h.fsm.overriding());
  FsmEvent e;
  TEST_ASSERT_TRUE(h.popUntil(FsmEvt::LoadFailed, &e));
  TEST_ASSERT_EQUAL(int(LoadFail::OverrideFailed), int(e.arg));
  h.state(0x01);
  h.advance(2000);
  TEST_ASSERT_EQUAL(dose, h.countCode(CMD_BYPASS_DOSE));
  TEST_ASSERT_EQUAL(0u, h.countCode(CMD_POURS_NO_GRIND));
  Harness g;
  armOurs(g);
  TEST_ASSERT_TRUE(g.fsm.requestOverride(second(), g.now, why));
  g.fsm.abortOverride();
  g.ack(CMD_CANCEL);
  g.advance(100);
  g.state(0x01);
  g.advance(3000);
  TEST_ASSERT_EQUAL(0u, g.countCode(CMD_POURS_NO_GRIND));
  TEST_ASSERT_FALSE(g.anyForbiddenSent());
  TEST_ASSERT_EQUAL_STRING("COULD NOT REPLACE THE LOADED RECIPE", loadFailText(LoadFail::OverrideFailed));
}

// ---------------------------------------------------------------- leave-cancel (follow-up 2)
using Leave = MachineFsm::Leave;

// Back from the progress screen while armed: the user cancel (40519 app-capture bytes, 8022).
static void test_leave_armed_cancels() {
  Harness h;
  armOurs(h);
  const size_t before = h.t.codes().size();
  TEST_ASSERT_EQUAL(int(Leave::Cancelled), int(h.fsm.requestLeaveCancel(h.now)));
  TEST_ASSERT_EQUAL_HEX16(CMD_CANCEL, h.t.codes()[before]);
  TEST_ASSERT_EQUAL_STRING("580101479e0c00000001553e", tohex(h.t.sent[before].data(), h.t.sent[before].size()).c_str());
  h.ack(CMD_CANCEL);
  h.advance(100);
  TEST_ASSERT_EQUAL_HEX16(CMD_STATUS_QUERY, h.t.codes()[before + 1]);
  h.state(0x01);
  h.advance(50);
  TEST_ASSERT_TRUE(h.popUntil(FsmEvt::CancelConfirmed));
  TEST_ASSERT_EQUAL(int(LoadState::None), int(h.fsm.loadState()));
  TEST_ASSERT_FALSE(h.anyForbiddenSent());
}

// Back while our load is still before the blob (any step): aborted, no blob ever, no 40519.
static void test_leave_while_loading_aborts_before_arm() {
  for (int stop = 0; stop < 5; ++stop) {
    Harness h;
    h.connectIdle();
    LoadFail why;
    TEST_ASSERT_TRUE(h.fsm.requestLoad(sendable(), h.now, why));
    if (stop >= 1) { h.state(0x01); h.advance(550); }                 // Settle
    if (stop >= 2) { h.state(0x01); h.advance(2000); }               // InfoWait
    if (stop >= 3) { h.info(); h.advance(50); }                       // StageDose (A6 written)
    if (stop >= 4) { h.ack(CMD_BYPASS_DOSE); h.advance(400); }        // StageCup (A8 written)
    char msg[24];
    std::snprintf(msg, sizeof msg, "stop %d", stop);
    TEST_ASSERT_EQUAL_MESSAGE(int(Leave::AbortedBeforeArm), int(h.fsm.requestLeaveCancel(h.now)), msg);
    TEST_ASSERT_EQUAL_MESSAGE(int(LoadState::None), int(h.fsm.loadState()), msg);
    // late acknowledgements / states change nothing: no blob, no cancel
    h.ack(CMD_BYPASS_DOSE);
    h.ack(CMD_SET_CUP);
    h.state(0x01);
    h.info();
    h.advance(5000);
    TEST_ASSERT_EQUAL_MESSAGE(0u, h.countCode(CMD_POURS_GRIND), msg);
    TEST_ASSERT_EQUAL_MESSAGE(0u, h.countCode(CMD_CANCEL), msg);
    TEST_ASSERT_TRUE(h.fsm.canLoad());  // free for the next SEND
    TEST_ASSERT_FALSE(h.anyForbiddenSent());
  }
}

static void toBlob(Harness& h) {  // our load, blob just written, nothing armed yet
  h.connectIdle();
  LoadFail why;
  TEST_ASSERT_TRUE(h.fsm.requestLoad(sendable(), h.now, why));
  h.state(0x01); h.advance(550); h.state(0x01); h.advance(2000); h.info(); h.advance(50);
  h.ack(CMD_BYPASS_DOSE); h.advance(400);
  h.ack(CMD_SET_CUP); h.advance(400);
  TEST_ASSERT_EQUAL(int(LoadState::ArmWait), int(h.fsm.loadState()));
}

// Back while the blob is out: no 40519 until 0x1F arrives, then the cancel; a brew that starts
// instead, or a load that never arms, gets nothing.
static void test_leave_during_blob_cancels_after_arm() {
  {
    Harness h;
    toBlob(h);
    TEST_ASSERT_EQUAL(int(Leave::PendingArm), int(h.fsm.requestLeaveCancel(h.now)));
    h.advance(500);
    TEST_ASSERT_EQUAL(0u, h.countCode(CMD_CANCEL));  // never before 0x1F
    h.ack(CMD_POURS_GRIND);
    h.state(0x1D);
    h.advance(100);
    TEST_ASSERT_EQUAL(0u, h.countCode(CMD_CANCEL));  // LOADING is not armed
    h.state(0x1F);
    h.advance(100);
    TEST_ASSERT_EQUAL(1u, h.countCode(CMD_CANCEL));
    TEST_ASSERT_FALSE(h.fsm.leavePending());
    TEST_ASSERT_FALSE(h.anyForbiddenSent());
  }
  {  // the user pressed the machine button before it armed: the brew goes on
    Harness h;
    toBlob(h);
    TEST_ASSERT_EQUAL(int(Leave::PendingArm), int(h.fsm.requestLeaveCancel(h.now)));
    h.ack(CMD_POURS_GRIND);
    h.state(0x1E);
    h.state(0x22);
    h.evt(EVT_BREW_START);
    h.advance(200);
    h.state(0x1F);  // a later 0x1F after brew activity = paused, not armed
    h.advance(2000);
    TEST_ASSERT_EQUAL(0u, h.countCode(CMD_CANCEL));
    TEST_ASSERT_FALSE(h.fsm.leavePending());
  }
  {  // never arms: give up, nothing sent
    Harness h;
    toBlob(h);
    TEST_ASSERT_EQUAL(int(Leave::PendingArm), int(h.fsm.requestLeaveCancel(h.now)));
    h.advance(13000, 200);
    TEST_ASSERT_FALSE(h.fsm.leavePending());
    TEST_ASSERT_EQUAL(0u, h.countCode(CMD_CANCEL));
  }
}

// Back while brewing / paused: nothing is sent, the brew goes on.
static void test_leave_while_brewing_or_paused_sends_nothing() {
  for (int paused = 0; paused < 2; ++paused) {
    Harness h;
    armOurs(h);
    h.state(0x1E); h.state(0x22);
    h.evt(EVT_BREW_START);
    h.evt(EVT_POUR_START, 0);
    h.state(0x23);
    if (paused) { h.evt(EVT_PAUSED, 0); h.state(0x1F); }
    h.advance(100);
    const size_t before = h.t.codes().size();
    TEST_ASSERT_EQUAL(int(Leave::SkippedActive), int(h.fsm.requestLeaveCancel(h.now)));
    h.advance(3000);
    TEST_ASSERT_EQUAL(before, h.t.codes().size());
    TEST_ASSERT_EQUAL(0u, h.countCode(CMD_CANCEL));
  }
}

// Back from detail when idle: nothing. A recipe armed by someone else (reboot / phone): nothing,
// and it stays replaceable (REPLACE fallback).
static void test_leave_not_ours_sends_nothing() {
  {
    Harness h;
    h.connectIdle();
    const size_t before = h.t.codes().size();
    TEST_ASSERT_EQUAL(int(Leave::NotOurs), int(h.fsm.requestLeaveCancel(h.now)));
    h.advance(1000);
    TEST_ASSERT_EQUAL(before, h.t.codes().size());
  }
  {
    Harness h;
    h.connectIdle();
    h.state(0x1D);
    h.state(0x1F);
    h.advance(50);
    TEST_ASSERT_EQUAL(int(Leave::NotOurs), int(h.fsm.requestLeaveCancel(h.now)));
    TEST_ASSERT_EQUAL(0u, h.countCode(CMD_CANCEL));
    TEST_ASSERT_TRUE(h.fsm.canOverride());
  }
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_cancel_frame_is_the_app_capture);
  RUN_TEST(test_override_sequence);
  RUN_TEST(test_override_refused_unless_armed_and_unstarted);
  RUN_TEST(test_override_of_a_foreign_armed_recipe);
  RUN_TEST(test_override_timeout_and_abandon);
  RUN_TEST(test_leave_armed_cancels);
  RUN_TEST(test_leave_while_loading_aborts_before_arm);
  RUN_TEST(test_leave_during_blob_cancels_after_arm);
  RUN_TEST(test_leave_while_brewing_or_paused_sends_nothing);
  RUN_TEST(test_leave_not_ours_sends_nothing);
  return UNITY_END();
}
