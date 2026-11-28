#include <unity.h>

#include <string.h>

#include "../../src/net/email_mask.h"

void setUp() {}
void tearDown() {}

static const char* m(const char* e, size_t cap = 64) {
  static char out[128];
  emailmask::mask(e, out, cap);
  return out;
}

static void test_ascii() {
  TEST_ASSERT_EQUAL_STRING("ab***@example.com", m("abcdef@example.com"));
  TEST_ASSERT_EQUAL_STRING("ab***@example.com", m("abc@example.com"));
  TEST_ASSERT_EQUAL_STRING("a***@example.com", m("ab@example.com"));
  TEST_ASSERT_EQUAL_STRING("ab***@example.com", m("a@x.example"));
  TEST_ASSERT_EQUAL_STRING("ab***@example.com", m("  abcdef@example.com \r\n"));
  TEST_ASSERT_EQUAL_STRING("***@x.example", m("@x.example"));
  TEST_ASSERT_EQUAL_STRING("us***", m("username"));
  TEST_ASSERT_EQUAL_STRING("", m(""));
  TEST_ASSERT_EQUAL_STRING("", m(nullptr));
}

static void test_utf8_never_split() {
  // 김철수@example.net: two Hangul syllables (3 bytes each) kept whole
  TEST_ASSERT_EQUAL_STRING("\xEA\xB9\x80\xEC\xB2\xA0***@example.net", m("\xEA\xB9\x80\xEC\xB2\xA0\xEC\x88\x98@example.net"));
  // tight buffer: cut on a character boundary, always NUL-terminated
  const char* r = m("abcdef@\xEB\x8F\x84\xEB\xA9\x94\xEC\x9D\xB8.kr", 14);
  TEST_ASSERT_EQUAL_STRING("ab***@\xEB\x8F\x84\xEB\xA9\x94", r);
  TEST_ASSERT_EQUAL_STRING("ab***@exa", m("abcdef@example.com", 10));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_ascii);
  RUN_TEST(test_utf8_never_split);
  return UNITY_END();
}
