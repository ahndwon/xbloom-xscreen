#include <unity.h>

#include "../../lib/hal/src/gt911_pointer.h"

using hal::Gt911Report;
using hal::updateGt911Pointer;

void setUp() {}
void tearDown() {}

void test_empty_polls_keep_the_press_until_a_release_report() {
  auto state = updateGt911Pointer({}, Gt911Report::Pressed, 100, 123, 456);
  state = updateGt911Pointer(state, Gt911Report::NoData, 130);
  state = updateGt911Pointer(state, Gt911Report::NoData, 160);
  TEST_ASSERT_TRUE(state.pressed);
  TEST_ASSERT_EQUAL_INT16(123, state.x);
  TEST_ASSERT_EQUAL_INT16(456, state.y);

  state = updateGt911Pointer(state, Gt911Report::Released, 161);
  TEST_ASSERT_FALSE(state.pressed);
  TEST_ASSERT_FALSE(updateGt911Pointer(state, Gt911Report::NoData, 162).pressed);
}

void test_empty_polls_expire_at_150_ms_even_when_the_clock_wraps() {
  auto state = updateGt911Pointer({}, Gt911Report::Pressed, UINT32_MAX - 99, 123, 456);
  state = updateGt911Pointer(state, Gt911Report::NoData, 49);
  TEST_ASSERT_TRUE(state.pressed);
  TEST_ASSERT_FALSE(updateGt911Pointer(state, Gt911Report::NoData, 50).pressed);
}

void test_errors_keep_last_coordinates_and_fresh_reports_restart_timeout() {
  auto state = updateGt911Pointer({}, Gt911Report::Pressed, 100, 123, 456);
  state = updateGt911Pointer(state, Gt911Report::Error, 200);
  TEST_ASSERT_TRUE(state.pressed);
  TEST_ASSERT_EQUAL_INT16(123, state.x);
  TEST_ASSERT_EQUAL_INT16(456, state.y);

  state = updateGt911Pointer(state, Gt911Report::Pressed, 225, 124, 455);
  state = updateGt911Pointer(state, Gt911Report::Error, 250);
  state = updateGt911Pointer(state, Gt911Report::NoData, 300);
  state = updateGt911Pointer(state, Gt911Report::Error, 374);
  TEST_ASSERT_TRUE(state.pressed);
  TEST_ASSERT_EQUAL_INT16(124, state.x);
  TEST_ASSERT_EQUAL_INT16(455, state.y);

  TEST_ASSERT_FALSE(updateGt911Pointer(state, Gt911Report::Error, 375).pressed);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_empty_polls_keep_the_press_until_a_release_report);
  RUN_TEST(test_empty_polls_expire_at_150_ms_even_when_the_clock_wraps);
  RUN_TEST(test_errors_keep_last_coordinates_and_fresh_reports_restart_timeout);
  return UNITY_END();
}
