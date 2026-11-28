#include <unity.h>

#include <initializer_list>

#include "app/version.h"

void setUp() {}
void tearDown() {}

static void test_default_is_dev_and_well_formed() {
  TEST_ASSERT_EQUAL_STRING("dev", XB_FW_VERSION);
  TEST_ASSERT_TRUE(xbver::wellFormed(XB_FW_VERSION));
  static_assert(xbver::wellFormed(XB_FW_VERSION), "the version string is printable and short");
}

static void test_well_formed() {
  for (const char* ok : {"1.2.3", "0.1.0", "1.2.3-4-gabc1234-dirty", "abc1234", "dev", "1.0.0+build_7"})
    TEST_ASSERT_TRUE_MESSAGE(xbver::wellFormed(ok), ok);
  for (const char* bad : {"", "1.2 3", "1.2.3\"", "v1;rm", "0123456789012345678901234567890123"})
    TEST_ASSERT_FALSE_MESSAGE(xbver::wellFormed(bad), bad);
  TEST_ASSERT_FALSE(xbver::wellFormed(nullptr));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_default_is_dev_and_well_formed);
  RUN_TEST(test_well_formed);
  return UNITY_END();
}
