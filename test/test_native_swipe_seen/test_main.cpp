// settings::swipeSeen / setSwipeSeen: default unseen, persists in its namespace (NVS key
// "swipe_seen"), and the setter writes that one key only - never the display / language / Wi-Fi
// / session keys that setUi() and friends own.
#include <unity.h>

#include <algorithm>
#include <string>

#include "Preferences.h"
#include "app/settings.h"

void setUp() {}
void tearDown() {}

static void test_default_is_unseen() {
  settings::begin("xbswipe");
  TEST_ASSERT_FALSE(settings::swipeSeen());
  TEST_ASSERT_FALSE(settings::keyExists("swipe_seen"));
  TEST_ASSERT_TRUE(fakeNvs().writes.empty());  // reading never writes
}

static void test_set_persists_and_writes_only_its_key() {
  settings::begin("xbswipe");
  settings::Ui u;
  u.brightLevel = 2;
  u.lang = 2;
  settings::setUi(u);
  settings::setWifi("ssid", "pw");
  const auto before = fakeNvs().ns["xbswipe"];
  fakeNvs().writes.clear();
  settings::setSwipeSeen();
  TEST_ASSERT_EQUAL(1, int(fakeNvs().writes.size()));
  TEST_ASSERT_EQUAL_STRING("xbswipe/swipe_seen", fakeNvs().writes[0].c_str());
  // every other key is byte-for-byte unchanged
  auto after = fakeNvs().ns["xbswipe"];
  after.erase("swipe_seen");
  TEST_ASSERT_TRUE(before == after);
  TEST_ASSERT_TRUE(settings::swipeSeen());
  // a second call does not rewrite flash
  settings::setSwipeSeen();
  TEST_ASSERT_EQUAL(1, int(fakeNvs().writes.size()));
  // "next boot": a fresh Preferences on the same namespace still reads it; other namespaces don't
  Preferences p;
  p.begin("xbswipe", true);
  TEST_ASSERT_TRUE(p.getBool("swipe_seen", false));
  Preferences q;
  q.begin("xbother", true);
  TEST_ASSERT_FALSE(q.getBool("swipe_seen", false));
  // the display / language settings read back exactly as set
  TEST_ASSERT_EQUAL_UINT8(2, settings::ui().brightLevel);
  TEST_ASSERT_EQUAL_UINT8(2, settings::ui().lang);
}

static void test_forget_everything_clears_it() {
  settings::begin("xbswipe");
  settings::forgetEverything();
  TEST_ASSERT_FALSE(settings::swipeSeen());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_default_is_unseen);
  RUN_TEST(test_set_persists_and_writes_only_its_key);
  RUN_TEST(test_forget_everything_clears_it);
  return UNITY_END();
}
