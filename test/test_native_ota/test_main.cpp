// XS-10: the wireless-update code (src/app/ota_secret.*) on the native NVS fake, and the window
// gate (src/app/ota_gate.h).
#include <unity.h>

#include <algorithm>
#include <cstring>
#include <set>
#include <string>

#include "Preferences.h"
#include "app/ota_gate.h"
#include "app/ota_secret.h"

static uint32_t s_seed = 1;
static uint32_t lcg() { return s_seed = s_seed * 1664525u + 1013904223u; }
static uint32_t zero() { return 0; }
static uint32_t s_seq = 0;
static uint32_t counter() { return (s_seq++ & 31u) << 27; }  // symbol i = top 5 bits

void setUp() {
  fakeNvs().ns.clear();
  fakeNvs().writes.clear();
  auto& xb = fakeNvs().ns["xb"];  // the device's existing keys
  xb["wifi_pass"] = "secret";
  xb["cloud_token"] = "tok";
  fakeNvs().ns["xbfav"]["ids"] = std::string("\x01\x01\x1a\xd5\x06\x00", 6);
  s_seed = 1;
  s_seq = 0;
  otasecret::begin("xbotat");
}
void tearDown() {}

static void assertOthersUntouched() {
  for (const std::string& w : fakeNvs().writes) TEST_ASSERT_EQUAL_STRING("xbotat/code", w.c_str());
  TEST_ASSERT_EQUAL(2u, fakeNvs().ns["xb"].size());
  TEST_ASSERT_EQUAL_STRING("secret", fakeNvs().ns["xb"]["wifi_pass"].c_str());
  TEST_ASSERT_EQUAL(6u, fakeNvs().ns["xbfav"]["ids"].size());
}

static void test_make_uses_the_alphabet_and_5_bits() {
  char c[otasecret::kLen + 1];
  otasecret::make(counter, c);
  TEST_ASSERT_EQUAL_STRING("23456789", c);  // symbol = rnd >> 27
  otasecret::make(zero, c);
  TEST_ASSERT_EQUAL_STRING("22222222", c);
  std::set<std::string> seen;
  for (int i = 0; i < 200; ++i) {
    otasecret::make(lcg, c);
    TEST_ASSERT_TRUE(otasecret::valid(c));
    for (const char* p = c; *p; ++p) TEST_ASSERT_NULL(std::strchr("01IO", *p));  // nothing ambiguous
    seen.insert(c);
  }
  TEST_ASSERT_EQUAL(200u, seen.size());
  TEST_ASSERT_EQUAL(32u, std::strlen(otasecret::kAlphabet));
}

static void test_normalize_and_format() {
  char c[otasecret::kLen + 1], f[otasecret::kLen + 2];
  TEST_ASSERT_TRUE(otasecret::normalize("abcd-efgh", c));
  TEST_ASSERT_EQUAL_STRING("ABCDEFGH", c);
  TEST_ASSERT_TRUE(otasecret::normalize(" 7KQ2 M9XZ ", c));
  TEST_ASSERT_EQUAL_STRING("7KQ2M9XZ", c);
  TEST_ASSERT_FALSE(otasecret::normalize("ABCD-EFG", c));    // short
  TEST_ASSERT_FALSE(otasecret::normalize("ABCD-EFGHJ", c));  // long
  TEST_ASSERT_FALSE(otasecret::normalize("ABCD-EF0H", c));   // 0 is not a symbol
  TEST_ASSERT_FALSE(otasecret::normalize("ABCD-EFIH", c));   // nor I
  TEST_ASSERT_FALSE(otasecret::normalize(nullptr, c));
  otasecret::format("ABCDEFGH", f);
  TEST_ASSERT_EQUAL_STRING("ABCD-EFGH", f);
}

static void test_first_use_stores_once_and_persists() {
  TEST_ASSERT_TRUE(fakeNvs().writes.empty());
  const std::string a = otasecret::get(lcg);
  TEST_ASSERT_TRUE(otasecret::valid(a.c_str()));
  TEST_ASSERT_EQUAL(1u, fakeNvs().writes.size());
  TEST_ASSERT_EQUAL_STRING(a.c_str(), otasecret::get(lcg));  // cached: no new code, no write
  TEST_ASSERT_EQUAL(1u, fakeNvs().writes.size());
  otasecret::begin("xbotat");  // "reboot"
  TEST_ASSERT_EQUAL_STRING(a.c_str(), otasecret::get(lcg));
  TEST_ASSERT_EQUAL(1u, fakeNvs().writes.size());
  TEST_ASSERT_EQUAL_STRING(a.c_str(), fakeNvs().ns["xbotat"]["code"].c_str());
  assertOthersUntouched();
}

static void test_regenerate_changes_and_persists() {
  const std::string a = otasecret::get(lcg);
  const std::string b = otasecret::regenerate(lcg);
  TEST_ASSERT_TRUE(otasecret::valid(b.c_str()));
  TEST_ASSERT_NOT_EQUAL(0, a.compare(b));
  otasecret::begin("xbotat");
  TEST_ASSERT_EQUAL_STRING(b.c_str(), otasecret::get(lcg));
  // a regenerate never returns the same code, even from a stuck RNG
  otasecret::begin("xbotz");
  const std::string z = otasecret::get(zero);
  s_seq = 0;
  TEST_ASSERT_NOT_EQUAL(0, z.compare(otasecret::regenerate(counter)));
  fakeNvs().writes.erase(std::remove_if(fakeNvs().writes.begin(), fakeNvs().writes.end(),
                                        [](const std::string& w) { return w == "xbotz/code"; }),
                         fakeNvs().writes.end());
  assertOthersUntouched();
}

static void test_bad_stored_code_is_replaced() {
  fakeNvs().ns["xbotat"]["code"] = "short";
  otasecret::begin("xbotat");
  const char* c = otasecret::get(lcg);
  TEST_ASSERT_TRUE(otasecret::valid(c));
  TEST_ASSERT_EQUAL_STRING(c, fakeNvs().ns["xbotat"]["code"].c_str());
}

static void test_gate() {
  using otagate::Refuse;
  otagate::In in;
  TEST_ASSERT_EQUAL(int(Refuse::NoWifi), int(otagate::check(in)));
  in.haveWifiCreds = true;
  TEST_ASSERT_EQUAL(int(Refuse::None), int(otagate::check(in)));
  TEST_ASSERT_NULL(otagate::text(Refuse::None));
  struct { bool otagate::In::*f; Refuse r; } cases[] = {
      {&otagate::In::brewActive, Refuse::Brewing},       {&otagate::In::loadInProgress, Refuse::Sending},
      {&otagate::In::armedByUs, Refuse::Armed},          {&otagate::In::machineOwnsRadio, Refuse::MachineBusy},
      {&otagate::In::setupOpen, Refuse::SetupOpen},
  };
  for (auto& c : cases) {
    otagate::In i = in;
    i.*(c.f) = true;
    TEST_ASSERT_EQUAL(int(c.r), int(otagate::check(i)));
    TEST_ASSERT_NOT_NULL(otagate::text(c.r));
  }
  in.brewActive = in.setupOpen = true;  // brewing wins: the most important reason is shown
  TEST_ASSERT_EQUAL(int(Refuse::Brewing), int(otagate::check(in)));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_make_uses_the_alphabet_and_5_bits);
  RUN_TEST(test_normalize_and_format);
  RUN_TEST(test_first_use_stores_once_and_persists);
  RUN_TEST(test_regenerate_changes_and_persists);
  RUN_TEST(test_bad_stored_code_is_replaced);
  RUN_TEST(test_gate);
  return UNITY_END();
}
