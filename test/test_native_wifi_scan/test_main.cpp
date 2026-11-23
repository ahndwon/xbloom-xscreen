#include <unity.h>

#include <stdio.h>
#include <string.h>

#include "../../src/net/wifi_scan_list.h"

void setUp() {}
void tearDown() {}

namespace {
bool add(wscan::List& l, const char* s, int rssi, bool sec = true, const char* own = "xbloom-screen-EC34") {
  uint8_t raw[33] = {0};
  memcpy(raw, s, strlen(s) > 32 ? 32 : strlen(s));
  return l.add(raw, 32, rssi, sec, own);
}

void test_dedupe_keeps_strongest_and_sorts() {
  wscan::List l;
  l.clear();
  add(l, "home", -70);
  add(l, "cafe", -50, false);
  add(l, "home", -40);
  add(l, "home", -80);
  add(l, "far", -90);
  TEST_ASSERT_EQUAL(3, l.n);
  TEST_ASSERT_EQUAL_STRING("home", l.v[0].ssid);
  TEST_ASSERT_EQUAL(-40, l.v[0].rssi);
  TEST_ASSERT_EQUAL_STRING("cafe", l.v[1].ssid);
  TEST_ASSERT_FALSE(l.v[1].secured);
  TEST_ASSERT_EQUAL_STRING("far", l.v[2].ssid);
}

void test_skips_hidden_own_and_control_bytes() {
  wscan::List l;
  l.clear();
  TEST_ASSERT_FALSE(add(l, "", -30));
  TEST_ASSERT_FALSE(add(l, "xbloom-screen-EC34", -20));
  TEST_ASSERT_FALSE(add(l, "bad\nname", -30));
  const uint8_t tab[] = {'a', '\t', 'b', 0};
  TEST_ASSERT_FALSE(l.add(tab, sizeof tab, -30, true, ""));
  TEST_ASSERT_EQUAL(0, l.n);
}

void test_full_32_byte_ssid_without_nul() {
  wscan::List l;
  l.clear();
  uint8_t raw[32];
  memset(raw, 'x', sizeof raw);
  TEST_ASSERT_TRUE(l.add(raw, sizeof raw, -60, true, nullptr));
  TEST_ASSERT_EQUAL(32, strlen(l.v[0].ssid));
}

void test_cap_keeps_strongest() {
  wscan::List l;
  l.clear();
  char n[8];
  for (int i = 0; i < 30; ++i) {
    snprintf(n, sizeof n, "n%02d", i);
    add(l, n, -100 + i);  // strongest last
  }
  TEST_ASSERT_EQUAL(int(wscan::kMaxNets), l.n);
  TEST_ASSERT_EQUAL_STRING("n29", l.v[0].ssid);
  TEST_ASSERT_EQUAL(-100 + 10, l.v[wscan::kMaxNets - 1].rssi);
  for (size_t i = 1; i < l.n; ++i) TEST_ASSERT_TRUE(l.v[i - 1].rssi >= l.v[i].rssi);
}

void test_channel_of_strongest_bss() {
  wscan::List l;
  l.clear();
  uint8_t raw[33] = "home";
  l.add(raw, 32, -70, true, nullptr, 1);
  l.add(raw, 32, -40, true, nullptr, 11);
  l.add(raw, 32, -80, true, nullptr, 6);
  TEST_ASSERT_EQUAL(11, l.channelOf("home"));
  TEST_ASSERT_EQUAL(0, l.channelOf("other"));
}

void test_bars() {
  TEST_ASSERT_EQUAL(4, wscan::bars(-40));
  TEST_ASSERT_EQUAL(3, wscan::bars(-60));
  TEST_ASSERT_EQUAL(2, wscan::bars(-70));
  TEST_ASSERT_EQUAL(1, wscan::bars(-80));
  TEST_ASSERT_EQUAL(0, wscan::bars(-95));
}
}  // namespace

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_dedupe_keeps_strongest_and_sorts);
  RUN_TEST(test_skips_hidden_own_and_control_bytes);
  RUN_TEST(test_full_32_byte_ssid_without_nul);
  RUN_TEST(test_cap_keeps_strongest);
  RUN_TEST(test_channel_of_strongest_bss);
  RUN_TEST(test_bars);
  return UNITY_END();
}
