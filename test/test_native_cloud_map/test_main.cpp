#include <unity.h>

#include <string>

#include "../fixtures/cloud_json.h"
#include "xb_blob.h"
#include "xb_codes.h"
#include "xc_map.h"

using namespace xb;
using namespace xc;

void setUp() {}
void tearDown() {}

static Recipe mapStr(const char* json, MapIssues* iss = nullptr, bool* ok = nullptr) {
  JsonDocument d;
  TEST_ASSERT_EQUAL(int(DeserializationError::Ok), int(deserializeJson(d, json).code()));
  Recipe r;
  MapIssues i;
  bool s = mapRecipeVo(d.as<JsonVariantConst>(), r, i);
  if (iss) *iss = i;
  if (ok) *ok = s;
  return r;
}

static void test_row_ok() {
  bool ok;
  Recipe r = mapStr(J_ROW_OK, nullptr, &ok);
  TEST_ASSERT_TRUE_MESSAGE(ok, unsendableText(r.unsendable));
  TEST_ASSERT_EQUAL(4242, r.id);
  TEST_ASSERT_EQUAL_STRING("Synthetic Washed", r.name);
  TEST_ASSERT_EQUAL(16, r.doseG);                 // "16.00"
  TEST_ASSERT_TRUE(r.grinderOn);
  TEST_ASSERT_EQUAL(53, r.grind);
  TEST_ASSERT_EQUAL(100, r.rpm);
  TEST_ASSERT_EQUAL(2, r.pourCount);
  TEST_ASSERT_EQUAL(int(Pattern::Spiral), r.pours[0].pattern);   // cloud 2 -> spiral
  TEST_ASSERT_EQUAL(int(Pattern::Ring), r.pours[1].pattern);     // cloud 3 -> ring
  TEST_ASSERT_EQUAL(1, r.pours[0].vib);                           // before only
  TEST_ASSERT_EQUAL(32, r.pours[1].flow10);
  TEST_ASSERT_EQUAL(0, r.accent);                                 // #A0C4EF snaps to #9FC3F0
  TEST_ASSERT_EQUAL_STRING("AbC/d12", r.shareId);                 // URL-decoded once
  TEST_ASSERT_EQUAL(150, r.ratioDisplayX10);
}

static void expectGrinder(const char* fields, bool wantOn, Unsendable wantWhy = Unsendable::None) {
  std::string j = std::string("{\"tableId\":1,\"theName\":\"G\",\"dose\":15,\"cupType\":2,") + fields +
                  ",\"pourList\":[{\"volume\":100,\"temperature\":92,\"flowRate\":3.0,\"pausing\":5,\"pattern\":2}]}";
  bool ok;
  Recipe r = mapStr(j.c_str(), nullptr, &ok);
  TEST_ASSERT_EQUAL_STRING_MESSAGE(unsendableText(wantWhy), unsendableText(r.unsendable), fields);
  if (wantWhy != Unsendable::None) return;
  TEST_ASSERT_EQUAL_MESSAGE(wantOn, r.grinderOn, fields);
  LoadFrames lf;
  TEST_ASSERT_EQUAL(int(BlobErr::Ok), int(buildLoadFrames(r, lf)));
  const TxFrame& pf = lf.frames[3];
  // through to the opcode and the grind tail byte
  TEST_ASSERT_EQUAL_HEX16_MESSAGE(wantOn ? CMD_POURS_GRIND : CMD_POURS_NO_GRIND, pf.code(), fields);
  const uint8_t grindByte = pf.bytes[pf.len - 4];
  if (wantOn) TEST_ASSERT_EQUAL_HEX8(53, grindByte);
  else TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xFE, grindByte, fields);
}

static void test_grinder_normalisation() {
  expectGrinder("\"grinderSize\":53", false);                              // flag omitted, positive size -> off
  expectGrinder("\"grinderSize\":53,\"isSetGrinderSize\":2", false);       // flag 2 -> off
  expectGrinder("\"isSetGrinderSize\":1", false);                          // size missing -> off
  expectGrinder("\"grinderSize\":81,\"isSetGrinderSize\":1", false);       // displayed sentinel 81 -> off
  expectGrinder("\"grinderSize\":53,\"isSetGrinderSize\":1,\"rpm\":100", true);
  expectGrinder("\"grinderSize\":0,\"isSetGrinderSize\":1", false, Unsendable::Grinder);
  expectGrinder("\"grinderSize\":82,\"isSetGrinderSize\":1", false, Unsendable::Grinder);
  expectGrinder("\"grinderSize\":52.5,\"isSetGrinderSize\":1", false, Unsendable::Grinder);
  expectGrinder("\"grinderSize\":50,\"isSetGrinderSize\":3", false, Unsendable::Grinder);
}

static void test_rpm_default_chip_and_range() {
  Recipe r = mapStr(J_ROW_GRINDER("\"isSetGrinderSize\":1,\"grinderSize\":40"));
  TEST_ASSERT_EQUAL(120, r.rpm);
  TEST_ASSERT_TRUE(r.rpmDefaulted);
  r = mapStr(J_ROW_GRINDER("\"isSetGrinderSize\":1,\"grinderSize\":40,\"rpm\":130"));
  TEST_ASSERT_EQUAL(int(Unsendable::Rpm), int(r.unsendable));
}

static void test_pourdatajsonstr_and_bp() {
  bool ok;
  Recipe r = mapStr(J_ROW_POURSTR, nullptr, &ok);
  TEST_ASSERT_TRUE(ok);
  TEST_ASSERT_EQUAL(1, r.pourCount);
  TEST_ASSERT_EQUAL(120, r.pours[0].ml);
  TEST_ASSERT_EQUAL(95, r.pours[0].tempC);
  TEST_ASSERT_TRUE(r.bpRemapped);
}

static void test_patterns() {
  for (int pat : {1, 2, 3, 0, 4}) {
    std::string j = "{\"tableId\":1,\"theName\":\"P\",\"dose\":15,\"cupType\":2,\"pourList\":[{\"volume\":100,"
                    "\"temperature\":92,\"flowRate\":3.0,\"pausing\":5,\"pattern\":" + std::to_string(pat) + "}]}";
    Recipe r = mapStr(j.c_str());
    if (pat == 2 || pat == 3) TEST_ASSERT_EQUAL(int(Unsendable::None), int(r.unsendable));
    else if (pat == 1) TEST_ASSERT_EQUAL(int(Unsendable::CenterPourUnqualified), int(r.unsendable));
    else TEST_ASSERT_EQUAL(int(Unsendable::Pattern), int(r.unsendable));
  }
}

static void test_bypass_tea_original() {
  Recipe r = mapStr(J_ROW_BYPASS);
  TEST_ASSERT_EQUAL(int(Unsendable::Bypass), int(r.unsendable));  // Q5: view-only by default
  TEST_ASSERT_EQUAL(40, r.bypassMl);
  r = mapStr(J_ROW_TEA);
  TEST_ASSERT_EQUAL(int(Unsendable::Tea), int(r.unsendable));
  r = mapStr(J_ROW_ORIGINAL);
  TEST_ASSERT_EQUAL(int(Unsendable::OriginalModel), int(r.unsendable));
}

static void test_missing_fields_and_non_numeric() {
  MapIssues iss;
  mapStr("{\"tableId\":1}", &iss);
  TEST_ASSERT_TRUE(iss.unreadable);
  Recipe r = mapStr("{\"tableId\":1,\"theName\":\"N\",\"dose\":\"abc\",\"cupType\":2,\"pourList\":[]}", &iss);
  TEST_ASSERT_FALSE(iss.unreadable);
  TEST_ASSERT_EQUAL(int(Unsendable::NotFinite), int(r.unsendable));
  r = mapStr("{\"tableId\":1,\"theName\":\"N\",\"dose\":15,\"cupType\":2}");
  TEST_ASSERT_EQUAL(int(Unsendable::PourCount), int(r.unsendable));
}

static void test_manual_schema_and_cache_roundtrip() {
  const char* manual = R"({"name":"Example Washed","dose_g":16,"grind":62,"rpm":100,"cup":"omni",
    "pours":[{"ml":45,"temp_c":93,"pattern":"spiral","agitate":"after","pause_s":40,"flow":3.0},
             {"ml":100,"temp_c":91,"pattern":"spiral","pause_s":10,"flow":3.2},
             {"ml":95,"temp_c":90,"pattern":"spiral","pause_s":5,"flow":3.2}]})";
  JsonDocument d;
  deserializeJson(d, manual);
  Recipe r;
  TEST_ASSERT_TRUE(parseManualRecipe(d.as<JsonVariantConst>(), 100, Source::Manual, r));
  TEST_ASSERT_EQUAL(3, r.pourCount);
  TEST_ASSERT_EQUAL(2, r.pours[0].vib);
  std::vector<Recipe> items = {r, mapStr(J_ROW_BYPASS), mapStr(J_ROW_POURSTR)};
  std::string c = encodeCache(777, 123456, items);
  std::vector<Recipe> back;
  uint32_t at = 0;
  TEST_ASSERT_TRUE(decodeCache(c.data(), c.size(), 777, back, &at));
  TEST_ASSERT_EQUAL(123456, at);
  TEST_ASSERT_EQUAL(3, back.size());
  TEST_ASSERT_EQUAL(0, memcmp(&items[0].pours, &back[0].pours, sizeof(Pour) * 3));
  TEST_ASSERT_EQUAL_STRING(items[0].name, back[0].name);
  TEST_ASSERT_EQUAL(items[0].ratioByte, back[0].ratioByte);
  TEST_ASSERT_TRUE(recipeSendable(back[0]));
  TEST_ASSERT_EQUAL(int(Unsendable::Bypass), int(back[1].unsendable));
  TEST_ASSERT_TRUE(back[2].bpRemapped);
  TEST_ASSERT_TRUE(recipeSendable(back[2]));
  // member binding: a cache of another member is refused
  TEST_ASSERT_FALSE(decodeCache(c.data(), c.size(), 778, back));
  TEST_ASSERT_EQUAL(0, back.size());
  TEST_ASSERT_FALSE(decodeCache("{garbage", 8, 777, back));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_row_ok);
  RUN_TEST(test_grinder_normalisation);
  RUN_TEST(test_rpm_default_chip_and_range);
  RUN_TEST(test_pourdatajsonstr_and_bp);
  RUN_TEST(test_patterns);
  RUN_TEST(test_bypass_tea_original);
  RUN_TEST(test_missing_fields_and_non_numeric);
  RUN_TEST(test_manual_schema_and_cache_roundtrip);
  return UNITY_END();
}
