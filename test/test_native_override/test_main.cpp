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

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_cancel_frame_is_the_app_capture);
  RUN_TEST(test_override_sequence);
  RUN_TEST(test_override_refused_unless_armed_and_unstarted);
  RUN_TEST(test_override_of_a_foreign_armed_recipe);
  RUN_TEST(test_override_timeout_and_abandon);
  return UNITY_END();
}
