// On-device smoke test (PLAN.md §9.2): PSRAM, NVS round-trip, LittleFS mount.
// Run: pio test -e tdisplay_amoled_175 -f test_embedded_smoke
#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <unity.h>

void setUp() {}
void tearDown() {}

static void test_psram_8mb() {
  TEST_ASSERT_TRUE(psramFound());
  TEST_ASSERT_GREATER_THAN(7 * 1024 * 1024, heap_caps_get_total_size(MALLOC_CAP_SPIRAM));
}
static void test_nvs_roundtrip() {
  Preferences p;
  TEST_ASSERT_TRUE(p.begin("xbtest", false));
  p.putString("k", "value-123");
  TEST_ASSERT_EQUAL_STRING("value-123", p.getString("k", "").c_str());
  p.clear();
  p.end();
}
static void test_littlefs_mount() {
  TEST_ASSERT_TRUE(LittleFS.begin(true));
  File f = LittleFS.open("/smoke.txt", "w");
  TEST_ASSERT_TRUE(bool(f));
  f.print("ok");
  f.close();
  TEST_ASSERT_TRUE(LittleFS.exists("/smoke.txt"));
  LittleFS.remove("/smoke.txt");
}

void setup() {
  delay(2000);
  UNITY_BEGIN();
  RUN_TEST(test_psram_8mb);
  RUN_TEST(test_nvs_roundtrip);
  RUN_TEST(test_littlefs_mount);
  UNITY_END();
}
void loop() {}
