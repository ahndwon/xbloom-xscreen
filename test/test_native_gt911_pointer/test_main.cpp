#include <unity.h>

#include "../../lib/hal/src/gt911_pointer.h"

using hal::Gt911Report;
using hal::updateGt911Pointer;

void setUp() {}
void tearDown() {}

void test_one_missing_report_keeps_the_press_and_coordinates() {
  auto state = updateGt911Pointer({}, Gt911Report::Pressed, 123, 456);
  state = updateGt911Pointer(state, Gt911Report::Missing);
  TEST_ASSERT_TRUE(state.pressed);
  TEST_ASSERT_EQUAL_INT16(123, state.x);
  TEST_ASSERT_EQUAL_INT16(456, state.y);

  state = updateGt911Pointer(state, Gt911Report::Released);
  TEST_ASSERT_FALSE(state.pressed);
  TEST_ASSERT_FALSE(updateGt911Pointer(state, Gt911Report::Missing).pressed);
}

void test_second_miss_releases_and_a_fresh_press_resets_the_grace_period() {
  auto state = updateGt911Pointer({}, Gt911Report::Pressed, 123, 456);
  state = updateGt911Pointer(state, Gt911Report::Missing);
  state = updateGt911Pointer(state, Gt911Report::Pressed, 124, 455);
  state = updateGt911Pointer(state, Gt911Report::Missing);
  TEST_ASSERT_TRUE(state.pressed);
  TEST_ASSERT_EQUAL_INT16(124, state.x);
  TEST_ASSERT_EQUAL_INT16(455, state.y);

  TEST_ASSERT_FALSE(updateGt911Pointer(state, Gt911Report::Missing).pressed);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_one_missing_report_keeps_the_press_and_coordinates);
  RUN_TEST(test_second_miss_releases_and_a_fresh_press_resets_the_grace_period);
  return UNITY_END();
}
