// XS-8 favorites store (src/app/favorites.cpp) on the native NVS fake: add / remove / toggle,
// persist + reload ("reboot"), prune after a sync, a full list, a corrupt / unknown blob, clear,
// and that only the "xbfav/ids" key is ever written (settings / Wi-Fi / session keys untouched).
#include <unity.h>

#include <set>
#include <string>

#include "Preferences.h"
#include "app/favorites.h"

static const char* kNs = "xbfavt";

void setUp() {
  fakeNvs().ns.clear();
  fakeNvs().writes.clear();
  // existing keys of other namespaces (as the device has them)
  auto& xb = fakeNvs().ns["xb"];
  xb["wifi_ssid"] = "home";
  xb["wifi_pass"] = "secret";
  xb["token"] = "tok";
  xb["lang"] = std::string(1, '\x02');
  favs::begin(kNs);
}
void tearDown() {}

static void assertOthersUntouched() {
  for (const std::string& w : fakeNvs().writes) TEST_ASSERT_EQUAL_STRING((std::string(kNs) + "/ids").c_str(), w.c_str());
  auto& xb = fakeNvs().ns["xb"];
  TEST_ASSERT_EQUAL(4u, xb.size());
  TEST_ASSERT_EQUAL_STRING("home", xb["wifi_ssid"].c_str());
  TEST_ASSERT_EQUAL_STRING("secret", xb["wifi_pass"].c_str());
  TEST_ASSERT_EQUAL_STRING("tok", xb["token"].c_str());
  TEST_ASSERT_EQUAL_STRING("\x02", xb["lang"].c_str());
}

static void test_empty_by_default_and_reading_never_writes() {
  TEST_ASSERT_EQUAL(0u, favs::count());
  TEST_ASSERT_FALSE(favs::has(448026));
  TEST_ASSERT_TRUE(fakeNvs().writes.empty());
}

static void test_add_remove_toggle() {
  const uint32_t v0 = favs::version();
  TEST_ASSERT_TRUE(favs::set(448026, true));
  TEST_ASSERT_TRUE(favs::set(512001, true));
  TEST_ASSERT_TRUE(favs::has(448026));
  TEST_ASSERT_EQUAL(2u, favs::count());
  TEST_ASSERT_EQUAL_UINT32(512001, favs::at(0));  // newest first
  TEST_ASSERT_EQUAL_UINT32(448026, favs::at(1));
  TEST_ASSERT_NOT_EQUAL(v0, favs::version());
  const size_t writes = fakeNvs().writes.size();
  TEST_ASSERT_TRUE(favs::set(448026, true));  // already on: no change, no flash write
  TEST_ASSERT_EQUAL(writes, fakeNvs().writes.size());
  TEST_ASSERT_TRUE(favs::set(448026, false));
  TEST_ASSERT_FALSE(favs::has(448026));
  TEST_ASSERT_EQUAL(1u, favs::count());
  TEST_ASSERT_FALSE(favs::toggle(512001));
  TEST_ASSERT_EQUAL(0u, favs::count());
  TEST_ASSERT_FALSE(fakeNvs().ns[kNs].count("ids"));  // an empty list leaves no blob behind
  TEST_ASSERT_TRUE(favs::toggle(512001));
  TEST_ASSERT_TRUE(favs::has(512001));
  TEST_ASSERT_FALSE(favs::set(0, true));  // id 0 is never a recipe
  assertOthersUntouched();
}

static void test_persists_across_reboot() {
  favs::set(448026, true);
  favs::set(0x80000001u, true);  // a local recipe id
  favs::set(777, true);
  favs::set(777, false);
  favs::begin(kNs);  // "reboot": reload from NVS
  TEST_ASSERT_EQUAL(2u, favs::count());
  TEST_ASSERT_EQUAL_UINT32(0x80000001u, favs::at(0));
  TEST_ASSERT_EQUAL_UINT32(448026, favs::at(1));
  TEST_ASSERT_FALSE(favs::has(777));
  // the blob: version 1, count, ids little-endian
  const std::string& b = fakeNvs().ns[kNs]["ids"];
  TEST_ASSERT_EQUAL(2u + 8u, b.size());
  TEST_ASSERT_EQUAL_UINT8(favs::kBlobVersion, uint8_t(b[0]));
  TEST_ASSERT_EQUAL_UINT8(2, uint8_t(b[1]));
  favs::begin("xbfav_other");  // another namespace knows nothing of them
  TEST_ASSERT_EQUAL(0u, favs::count());
  favs::begin(kNs);
  TEST_ASSERT_EQUAL(2u, favs::count());
  assertOthersUntouched();
}

static std::set<uint32_t> g_synced;
static bool inStore(uint32_t id) { return g_synced.count(id) > 0; }

static void test_prune_drops_missing_after_sync() {
  favs::set(1, true);
  favs::set(448026, true);
  favs::set(3, true);
  g_synced = {448026, 3, 99};
  fakeNvs().writes.clear();
  TEST_ASSERT_EQUAL(1u, favs::prune(inStore));
  TEST_ASSERT_EQUAL(1u, fakeNvs().writes.size());  // one write for the whole prune
  TEST_ASSERT_EQUAL(2u, favs::count());
  TEST_ASSERT_FALSE(favs::has(1));
  TEST_ASSERT_EQUAL_UINT32(3, favs::at(0));  // order kept
  TEST_ASSERT_EQUAL_UINT32(448026, favs::at(1));
  TEST_ASSERT_EQUAL(0u, favs::prune(inStore));  // nothing missing: no write
  TEST_ASSERT_EQUAL(1u, fakeNvs().writes.size());
  favs::begin(kNs);  // the prune survived a reboot
  TEST_ASSERT_EQUAL(2u, favs::count());
  TEST_ASSERT_FALSE(favs::has(1));
  g_synced.clear();  // everything gone: the blob is removed
  TEST_ASSERT_EQUAL(2u, favs::prune(inStore));
  TEST_ASSERT_EQUAL(0u, favs::count());
  assertOthersUntouched();
}

static void test_full_list_and_bad_blobs() {
  for (uint32_t i = 1; i <= favs::kMax; ++i) TEST_ASSERT_TRUE(favs::set(1000 + i, true));
  TEST_ASSERT_FALSE(favs::set(5, true));  // full: refused, nothing lost
  TEST_ASSERT_EQUAL(favs::kMax, favs::count());
  favs::begin(kNs);
  TEST_ASSERT_EQUAL(favs::kMax, favs::count());
  // an unknown version / malformed length reads as empty (and is not rewritten by reading)
  fakeNvs().ns[kNs]["ids"] = std::string("\x09\x01\x01\x00\x00\x00", 6);
  fakeNvs().writes.clear();
  favs::begin(kNs);
  TEST_ASSERT_EQUAL(0u, favs::count());
  fakeNvs().ns[kNs]["ids"] = std::string("\x01\x02\x01\x00\x00\x00", 6);
  favs::begin(kNs);
  TEST_ASSERT_EQUAL(0u, favs::count());
  TEST_ASSERT_TRUE(fakeNvs().writes.empty());
  assertOthersUntouched();
}

static void test_clear_removes_only_the_key() {
  favs::set(448026, true);
  favs::clear();
  TEST_ASSERT_EQUAL(0u, favs::count());
  TEST_ASSERT_FALSE(fakeNvs().ns[kNs].count("ids"));
  favs::begin(kNs);
  TEST_ASSERT_EQUAL(0u, favs::count());
  assertOthersUntouched();
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_empty_by_default_and_reading_never_writes);
  RUN_TEST(test_add_remove_toggle);
  RUN_TEST(test_persists_across_reboot);
  RUN_TEST(test_prune_drops_missing_after_sync);
  RUN_TEST(test_full_list_and_bad_blobs);
  RUN_TEST(test_clear_removes_only_the_key);
  return UNITY_END();
}
