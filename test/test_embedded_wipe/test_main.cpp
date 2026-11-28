// Wipe table (PLAN.md §5.5), exercised through the PRODUCTION handlers (src/app/actions.cpp):
// if logout / forget stopped deleting, these tests fail. Isolated storage: NVS namespace
// "xbtest" and the store root "/xbtest" — the real settings and caches are not touched.
// forgetAll(formatFs=false) runs every production step except the final LittleFS format, which
// would erase the board's real filesystem.
#include <Arduino.h>
#include <LittleFS.h>
#include <unity.h>

#include "../../src/app/actions.cpp"
#include "../../src/app/credential_slot.cpp"
#include "../../src/app/events.cpp"
#include "../../src/app/favorites.cpp"
#include "../../src/app/settings.cpp"
#include "../../src/net/recipe_store.cpp"

void setUp() {}
void tearDown() {}

static void seed() {
  xc::Session s;
  s.memberId = 777;
  strcpy(s.token, "tok%2Fen");
  settings::setSession(s, "a@b.invalid");
  settings::setWifi("ssid", "pass");
  settings::setMachine("aa:bb:cc:dd:ee:ff", 0);
  LittleFS.mkdir("/xbtest");
  File f = LittleFS.open("/xbtest/recipes.json", "w");
  f.print("{\"v\":1,\"member\":777,\"items\":[],\"complete\":true}");
  f.close();
  f = LittleFS.open("/xbtest/local.json", "w");
  f.print("{\"v\":1,\"member\":0,\"items\":[],\"complete\":true}");
  f.close();
  creds::put("a@b.invalid", "test-only-pw");
  favs::set(448026, true);
}

static void test_logout() {
  seed();
  actions::logout();
  TEST_ASSERT_FALSE(settings::keyExists("cloud_token"));
  TEST_ASSERT_FALSE(settings::keyExists("cloud_member"));
  TEST_ASSERT_FALSE(settings::keyExists("cloud_email"));
  TEST_ASSERT_TRUE(settings::keyExists("wifi_ssid"));      // Wi-Fi survives logout
  TEST_ASSERT_FALSE(store::fileExists("recipes.json"));   // account cache deleted by production code
  TEST_ASSERT_TRUE(store::fileExists("local.json"));      // local recipes survive logout
  TEST_ASSERT_TRUE(favs::has(448026));                    // favorites survive logout (hidden until synced)
}

static void test_forget_wifi() {
  seed();
  settings::forgetWifi();
  TEST_ASSERT_FALSE(settings::keyExists("wifi_ssid"));
  TEST_ASSERT_FALSE(settings::keyExists("wifi_pass"));
  TEST_ASSERT_TRUE(settings::keyExists("cloud_token"));
}

static void test_forget_everything() {
  seed();
  actions::forgetAll(false);
  for (const char* k : {"cloud_token", "cloud_member", "cloud_email", "wifi_ssid", "wifi_pass", "ble_mac"})
    TEST_ASSERT_FALSE_MESSAGE(settings::keyExists(k), k);
  TEST_ASSERT_FALSE(store::fileExists("recipes.json"));
  TEST_ASSERT_FALSE(store::fileExists("local.json"));
  TEST_ASSERT_TRUE(creds::empty());
  TEST_ASSERT_EQUAL(0u, favs::count());
  TEST_ASSERT_EQUAL(0, store::count(true) - 3);  // only the built-in samples remain
}

void setup() {
  delay(2000);
  settings::begin("xbtest");
  favs::begin("xbtestfav");
  LittleFS.begin(true);
  store::begin(777, "/xbtest");
  UNITY_BEGIN();
  RUN_TEST(test_logout);
  RUN_TEST(test_forget_wifi);
  RUN_TEST(test_forget_everything);
  UNITY_END();
}
void loop() {}
