// Display power config: AW9364 step mapping (exact round trip through the driver's formula),
// standby <= active, timeouts and the active -> standby -> off schedule.
#include <unity.h>

#include "app/display_cfg.h"

using namespace dispcfg;

void setUp() {}
void tearDown() {}

static void test_levels_map_to_exact_aw9364_steps() {
  for (uint8_t s = 1; s <= kSteps; ++s) TEST_ASSERT_EQUAL_UINT8(s, stepsOf(toBrightness(s)));
  for (uint8_t l = 1; l <= kLevels; ++l) {
    TEST_ASSERT_EQUAL_UINT8(kActiveSteps[l - 1], stepsOf(activeBrightness(l)));
    if (l > 1) TEST_ASSERT_TRUE(kActiveSteps[l - 1] > kActiveSteps[l - 2]);
    TEST_ASSERT_TRUE(activeBrightness(l) > 0);
  }
  TEST_ASSERT_EQUAL_UINT8(16, stepsOf(activeBrightness(5)));  // top level = full current
}

static void test_standby_never_brighter_than_active() {
  for (uint8_t a = 1; a <= kLevels; ++a)
    for (uint8_t s = 1; s <= kLevels; ++s) {
      TEST_ASSERT_TRUE(standbySteps(s, a) <= activeSteps(a));
      TEST_ASSERT_TRUE(standbySteps(s, a) >= 1);  // standby is dim, never black
      TEST_ASSERT_EQUAL_UINT8(standbySteps(s, a), stepsOf(standbyBrightness(s, a)));
    }
}

static void test_defaults_and_clamps() {
  TEST_ASSERT_EQUAL_UINT8(12, activeSteps(kDefaultActive));
  TEST_ASSERT_EQUAL_UINT8(2, standbySteps(kDefaultStandby, kDefaultActive));
  TEST_ASSERT_TRUE(validTimeout(kDefaultTimeoutS));
  TEST_ASSERT_EQUAL_UINT8(1, clampLevel(0));
  TEST_ASSERT_EQUAL_UINT8(5, clampLevel(9));
  TEST_ASSERT_FALSE(validTimeout(45));
  TEST_ASSERT_TRUE(validTimeout(0));
}

static void test_schedule() {
  // 2 min: standby at 30 s, off at 120 s
  TEST_ASSERT_EQUAL(int(Power::Active), int(powerFor(29999, 120, false)));
  TEST_ASSERT_EQUAL(int(Power::Standby), int(powerFor(30000, 120, false)));
  TEST_ASSERT_EQUAL(int(Power::Off), int(powerFor(120000, 120, false)));
  // 30 s: standby at 15 s
  TEST_ASSERT_EQUAL(int(Power::Standby), int(powerFor(15000, 30, false)));
  TEST_ASSERT_EQUAL(int(Power::Off), int(powerFor(30000, 30, false)));
  // never: dims, never off
  TEST_ASSERT_EQUAL(int(Power::Standby), int(powerFor(86400000u, 0, false)));
  // brewing keeps it awake
  TEST_ASSERT_EQUAL(int(Power::Active), int(powerFor(86400000u, 30, true)));
  for (uint8_t i = 0; i < kTimeouts; ++i)
    if (kTimeoutsS[i]) TEST_ASSERT_TRUE(dimAfterMs(kTimeoutsS[i]) < uint32_t(kTimeoutsS[i]) * 1000u);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_levels_map_to_exact_aw9364_steps);
  RUN_TEST(test_standby_never_brighter_than_active);
  RUN_TEST(test_defaults_and_clamps);
  RUN_TEST(test_schedule);
  return UNITY_END();
}
