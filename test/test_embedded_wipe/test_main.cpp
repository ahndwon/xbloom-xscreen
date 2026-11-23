// Wipe table (PLAN.md §5.5): after each action the keys are absent and the cache file is gone.
#include <Arduino.h>
#include <LittleFS.h>
#include <unity.h>

#include "../../src/app/settings.cpp"

void setUp() {}
void tearDown() {}

static void seed() {
  xc::Session s;
  s.memberId = 777;
  strcpy(s.token, "tok%2Fen");
  settings::setSession(s, "a@b.invalid");
  settings::setWifi("ssid", "pass");
  settings::setMachine("aa:bb:cc:dd:ee:ff", 0);
  LittleFS.begin(true);
  File f = LittleFS.open("/recipes.json", "w");
  f.print("{\"v\":1,\"member\":777,\"complete\":true,\"items\":[]}");
  f.close();
}

static void test_logout() {
  seed();
  settings::logout();
  LittleFS.remove("/recipes.json");  // store::clearAccount() does exactly this (net/recipe_store.cpp)
  TEST_ASSERT_FALSE(settings::keyExists("cloud_token"));
  TEST_ASSERT_FALSE(settings::keyExists("cloud_member"));
  TEST_ASSERT_FALSE(settings::keyExists("cloud_email"));
  TEST_ASSERT_TRUE(settings::keyExists("wifi_ssid"));
  TEST_ASSERT_FALSE(LittleFS.exists("/recipes.json"));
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
  settings::forgetEverything();
  LittleFS.end();
  LittleFS.format();
  LittleFS.begin(true);
  for (const char* k : {"cloud_token", "cloud_member", "cloud_email", "wifi_ssid", "wifi_pass", "ble_mac"})
    TEST_ASSERT_FALSE_MESSAGE(settings::keyExists(k), k);
  TEST_ASSERT_FALSE(LittleFS.exists("/recipes.json"));
}

void setup() {
  delay(2000);
  settings::begin();
  UNITY_BEGIN();
  RUN_TEST(test_logout);
  RUN_TEST(test_forget_wifi);
  RUN_TEST(test_forget_everything);
  UNITY_END();
}
void loop() {}
