// Credential lifetime (PLAN.md §6): the slot and every buffer we own are zero after the success,
// failure and abort paths. No network: the login JSON path is exercised up to the send.
#include <Arduino.h>
#include <unity.h>

#include "../../src/app/credential_slot.cpp"
#include "xc_forms.h"

void setUp() {}
void tearDown() {}

static const char* kPw = "test-only-password-Zq7";

static bool allZero(const void* p, size_t n) {
  const uint8_t* b = static_cast<const uint8_t*>(p);
  for (size_t i = 0; i < n; ++i)
    if (b[i]) return false;
  return true;
}

static void test_take_wipes_slot() {
  TEST_ASSERT_TRUE(creds::put("a@b.invalid", kPw));
  char e[96], p[128];
  TEST_ASSERT_TRUE(creds::take(e, sizeof e, p, sizeof p));
  TEST_ASSERT_EQUAL_STRING(kPw, p);
  TEST_ASSERT_TRUE(creds::empty());
  creds::zero(p, sizeof p);
  TEST_ASSERT_TRUE(allZero(p, sizeof p));
}

static void test_abort_wipes_slot() {
  creds::put("a@b.invalid", kPw);
  creds::wipe();
  TEST_ASSERT_TRUE(creds::empty());
  char e[96], p[128];
  TEST_ASSERT_FALSE(creds::take(e, sizeof e, p, sizeof p));
}

static void test_login_body_buffer_wiped_on_overflow() {
  char small[24];
  TEST_ASSERT_EQUAL(0, xc::buildLoginJson(small, sizeof small, "a@b.invalid", kPw));
  TEST_ASSERT_TRUE(allZero(small, sizeof small));
}

static void test_too_long_is_rejected_and_empty() {
  char big[200];
  memset(big, 'x', sizeof big - 1);
  big[sizeof big - 1] = 0;
  TEST_ASSERT_FALSE(creds::put("a@b.invalid", big));
  TEST_ASSERT_TRUE(creds::empty());
}

void setup() {
  delay(2000);
  UNITY_BEGIN();
  RUN_TEST(test_take_wipes_slot);
  RUN_TEST(test_abort_wipes_slot);
  RUN_TEST(test_login_body_buffer_wiped_on_overflow);
  RUN_TEST(test_too_long_is_rejected_and_empty);
  UNITY_END();
}
void loop() {}
