// BrewTracker timelines (SYNTHESIZED from the sequences documented in XBRW ble-protocol.md).
#include <unity.h>

#include "../fixtures/test_util.h"
#include "xb_codes.h"
#include "xb_tracker.h"

using namespace xb;

void setUp() {}
void tearDown() {}

struct T {
  BrewTracker tr;
  uint32_t now = 1000;
  void n(NKind k, uint8_t u8 = 0, float v = 0) {
    Notification x;
    x.kind = k; x.u8 = u8; x.value = v;
    tr.onNotification(x, now);
  }
  void st(uint8_t s) { n(NKind::State, s); }
  void adv(uint32_t ms, bool weights = true) {
    for (uint32_t t = 0; t < ms; t += 100) {
      now += 100;
      if (weights) n(NKind::Cup, 0, 0.0f);
      tr.tick(now);
    }
  }
  BrewView v() const { return tr.view(now); }
  int terminals(BrewPhase* last = nullptr) {
    int c = 0;
    BrewPhase p;
    while (tr.takeTerminal(p)) { ++c; if (last) *last = p; }
    return c;
  }
};

static void test_six_pour_brew_with_grinding_silence() {
  T t;
  t.tr.armed(6, t.now);
  t.st(ST_ARMED);
  t.st(ST_AWAIT_CONFIRM);
  TEST_ASSERT_EQUAL(int(BrewPhase::AwaitingConfirm), int(t.v().phase));
  t.n(NKind::GearPos, 50); t.adv(2000);
  t.n(NKind::GearPos, 53); t.adv(2000);
  t.st(ST_STARTING);
  t.n(NKind::BrewStart);
  TEST_ASSERT_EQUAL(int(BrewPhase::Grinding), int(t.v().phase));
  t.adv(20000, false);  // ~20 s of total silence while grinding: no timeout
  TEST_ASSERT_FALSE(t.v().gap);
  for (int i = 0; i < 6; ++i) {
    t.n(NKind::PourStart, uint8_t(i));
    t.n(NKind::Water, 0, 40.0f * (i + 1));
    TEST_ASSERT_EQUAL(i, t.v().pourIndex);
    TEST_ASSERT_EQUAL(int(BrewPhase::Pouring), int(t.v().phase));
    t.adv(3000);
  }
  TEST_ASSERT_TRUE(t.v().timeValid);
  TEST_ASSERT_FLOAT_WITHIN(0.01, 240.0, t.v().waterG);
  t.n(NKind::BrewerStop);
  TEST_ASSERT_EQUAL(int(BrewPhase::Drawdown), int(t.v().phase));
  t.n(NKind::Enjoy);
  t.n(NKind::Enjoy);      // 40512 then 40513
  t.st(ST_READY_DONE);    // then 0x24
  BrewPhase last;
  TEST_ASSERT_EQUAL(1, t.terminals(&last));  // exactly one BrewDone
  TEST_ASSERT_EQUAL(int(BrewPhase::Done), int(last));
}

static void test_easy_idle_alone_is_not_done() {
  T t;
  t.st(ST_IDLE_EASY);
  TEST_ASSERT_EQUAL(int(BrewPhase::Idle), int(t.v().phase));
  TEST_ASSERT_EQUAL(0, t.terminals());
}

static void test_brewer_stop_then_idle_is_done() {
  T t;
  t.tr.armed(2, t.now);
  t.st(ST_STARTING);
  t.n(NKind::PourStart, 0);
  t.n(NKind::PourStart, 1);
  t.n(NKind::BrewerStop);
  t.st(ST_IDLE_PRO);
  BrewPhase last;
  TEST_ASSERT_EQUAL(1, t.terminals(&last));
  TEST_ASSERT_EQUAL(int(BrewPhase::Done), int(last));
}

static void test_missed_done_is_ended_unobserved() {
  T t;
  t.tr.armed(3, t.now);
  t.st(ST_STARTING);
  t.n(NKind::PourStart, 0);
  t.tr.onGap();          // link drop
  t.st(ST_IDLE_PRO);     // on reconnect: idle, no terminal event seen
  BrewPhase last;
  TEST_ASSERT_EQUAL(1, t.terminals(&last));
  TEST_ASSERT_EQUAL(int(BrewPhase::EndedUnobserved), int(last));
}

static void test_missed_start_reconnect_mid_brew() {
  T t;  // no armed(): we connected while the machine was pouring
  t.st(ST_BREWING_10);
  t.n(NKind::PourStart, 2);
  t.n(NKind::Water, 0, 120.0f);
  BrewView v = t.v();
  TEST_ASSERT_TRUE(v.active);
  TEST_ASSERT_EQUAL(2, v.pourIndex);
  TEST_ASSERT_FALSE(v.timeValid);   // we do not invent a start time
  TEST_ASSERT_EQUAL(0, v.pourCount);
  TEST_ASSERT_FALSE(v.ourRecipe);
}

static void test_dial_start_tracked_without_totals() {
  T t;
  t.st(ST_STARTING);
  t.n(NKind::BrewStart);
  TEST_ASSERT_TRUE(t.v().active);
  TEST_ASSERT_TRUE(t.v().timeValid);
  TEST_ASSERT_EQUAL(0, t.v().pourCount);
}

static void test_gap_hides_stage_and_time_until_reestablished() {
  T t;
  t.tr.armed(4, t.now);
  t.n(NKind::BrewStart);
  t.n(NKind::PourStart, 1);
  t.n(NKind::Water, 0, 60.0f);
  t.tr.onGap();
  BrewView v = t.v();
  TEST_ASSERT_TRUE(v.gap);
  TEST_ASSERT_EQUAL(-1, v.pourIndex);
  TEST_ASSERT_FALSE(v.timeValid);
  t.n(NKind::Water, 0, 70.0f);  // weights resume immediately (absolute)
  TEST_ASSERT_FLOAT_WITHIN(0.01, 70.0, t.v().waterG);
  t.n(NKind::PourStart, 2);
  v = t.v();
  TEST_ASSERT_FALSE(v.gap);
  TEST_ASSERT_EQUAL(2, v.pourIndex);
  TEST_ASSERT_TRUE(v.timeValid);
}

static void test_silence_budget_while_pouring() {
  T t;
  t.tr.armed(2, t.now);
  t.n(NKind::PourStart, 0);
  t.adv(9000, false);
  TEST_ASSERT_TRUE(t.v().gap);
}

static void test_bypass_phase() {
  T t;
  t.tr.armed(2, t.now);
  t.n(NKind::PourStart, 0);
  t.n(NKind::PourStart, 1);
  t.n(NKind::Bypass);
  TEST_ASSERT_EQUAL(int(BrewPhase::Bypass), int(t.v().phase));
}

static void test_no_water_by_phase() {
  T t;
  t.tr.armed(2, t.now);
  t.st(ST_NO_WATER);  // before water: blocks
  TEST_ASSERT_EQUAL(int(Blocked::NoWater), int(t.v().blocked));
  T u;
  u.tr.armed(2, u.now);
  u.n(NKind::PourStart, 0);
  u.st(ST_NO_WATER);  // transient level dip mid-pour: warning only, brew survives
  TEST_ASSERT_EQUAL(int(Blocked::None), int(u.v().blocked));
  TEST_ASSERT_TRUE(u.v().waterLowWarn);
  u.st(ST_BREWING_23);
  u.n(NKind::BrewerStop);
  u.n(NKind::Enjoy);
  BrewPhase last;
  TEST_ASSERT_EQUAL(1, u.terminals(&last));
  TEST_ASSERT_EQUAL(int(BrewPhase::Done), int(last));
  T w;
  w.tr.armed(2, w.now);
  w.n(NKind::PourStart, 0);
  w.n(NKind::WaterLow);  // 40522 is always only a warning
  TEST_ASSERT_TRUE(w.v().waterLowWarn);
  TEST_ASSERT_EQUAL(int(BrewPhase::Pouring), int(w.v().phase));
}

static void test_early_auto_tare_cup_weight() {
  T t;
  t.tr.armed(2, t.now);
  t.n(NKind::PourStart, 0);
  t.n(NKind::Cup, 0, 20.0f);
  t.n(NKind::Cup, 0, 0.0f);  // auto-tare
  t.n(NKind::Cup, 0, 5.0f);
  TEST_ASSERT_FLOAT_WITHIN(0.01, 5.0, t.v().cupG);
  TEST_ASSERT_EQUAL(int(BrewPhase::Pouring), int(t.v().phase));
}

static void test_errors_fail_once() {
  T t;
  t.tr.armed(2, t.now);
  t.n(NKind::BrewStart);
  t.n(NKind::ErrGear);
  t.n(NKind::ErrDoseWater);
  BrewPhase last;
  TEST_ASSERT_EQUAL(1, t.terminals(&last));
  TEST_ASSERT_EQUAL(int(BrewPhase::Failed), int(last));
  TEST_ASSERT_EQUAL(int(BrewFail::Gear), int(t.v().fail));
}

static void test_cancel_needs_observed_idle() {
  T t;
  t.tr.armed(2, t.now);
  t.n(NKind::PourStart, 0);
  t.tr.cancelRequested();
  TEST_ASSERT_EQUAL(0, t.terminals());
  t.st(ST_IDLE_PRO);
  BrewPhase last;
  TEST_ASSERT_EQUAL(1, t.terminals(&last));
  TEST_ASSERT_EQUAL(int(BrewPhase::Cancelled), int(last));
}

static void test_paused_only_when_machine_reports() {
  T t;
  t.tr.armed(2, t.now);
  t.n(NKind::PourStart, 0);
  TEST_ASSERT_FALSE(t.v().paused);
  t.n(NKind::Paused);
  TEST_ASSERT_TRUE(t.v().paused);
  t.n(NKind::Resumed);
  TEST_ASSERT_FALSE(t.v().paused);
}

static void test_no_grind_send_shows_starting_not_grinding() {
  T t;
  t.tr.armed(2, t.now, false);
  t.st(ST_ARMED);
  t.st(ST_AWAIT_CONFIRM);
  t.st(ST_STARTING);
  t.n(NKind::BrewStart);
  TEST_ASSERT_FALSE(t.v().grind);
  TEST_ASSERT_EQUAL_STRING("STARTING", brewPhaseName(t.v()));
  T g;
  g.tr.armed(2, g.now);
  g.st(ST_ARMED);
  g.st(ST_STARTING);
  g.n(NKind::BrewStart);
  TEST_ASSERT_TRUE(g.v().grind);
  TEST_ASSERT_EQUAL_STRING("GRINDING", brewPhaseName(g.v()));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_no_grind_send_shows_starting_not_grinding);
  RUN_TEST(test_six_pour_brew_with_grinding_silence);
  RUN_TEST(test_easy_idle_alone_is_not_done);
  RUN_TEST(test_brewer_stop_then_idle_is_done);
  RUN_TEST(test_missed_done_is_ended_unobserved);
  RUN_TEST(test_missed_start_reconnect_mid_brew);
  RUN_TEST(test_dial_start_tracked_without_totals);
  RUN_TEST(test_gap_hides_stage_and_time_until_reestablished);
  RUN_TEST(test_silence_budget_while_pouring);
  RUN_TEST(test_bypass_phase);
  RUN_TEST(test_no_water_by_phase);
  RUN_TEST(test_early_auto_tare_cup_weight);
  RUN_TEST(test_errors_fail_once);
  RUN_TEST(test_cancel_needs_observed_idle);
  RUN_TEST(test_paused_only_when_machine_reports);
  return UNITY_END();
}
