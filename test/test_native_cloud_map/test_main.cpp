#include <unity.h>

#include <array>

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
  TEST_ASSERT_EQUAL(99, r.pours[0].tempC);  // XBRW XBloomRecipe.getRecipe: clampCelsius(round(99.4))
  TEST_ASSERT_TRUE(r.bpRemapped);
}

static void test_patterns() {
  for (int pat : {1, 2, 3, 0, 4}) {
    std::string j = "{\"tableId\":1,\"theName\":\"P\",\"dose\":15,\"cupType\":2,\"pourList\":[{\"volume\":100,"
                    "\"temperature\":92,\"flowRate\":3.0,\"pausing\":5,\"pattern\":" + std::to_string(pat) + "}]}";
    Recipe r = mapStr(j.c_str());
    if (pat == 1 || pat == 2 || pat == 3) {
      TEST_ASSERT_EQUAL(int(Unsendable::None), int(r.unsendable));
      if (pat == 1) TEST_ASSERT_EQUAL(int(Pattern::Center), r.pours[0].pattern);  // cloud 1 = centre (R14)
    } else {
      TEST_ASSERT_EQUAL(int(Unsendable::Pattern), int(r.unsendable));
    }
  }
}

static void test_bypass_tea_original() {
  Recipe r = mapStr(J_ROW_BYPASS);  // bypass is sent (8102 floats, xb_commands.h buildBypassDose)
  TEST_ASSERT_EQUAL(int(Unsendable::None), int(r.unsendable));
  TEST_ASSERT_EQUAL(40, r.bypassMl);
  TEST_ASSERT_EQUAL(85, r.bypassTempC);
  TEST_ASSERT_FALSE(r.needsBypassAck);
  r = mapStr(J_ROW_TEA);  // tea is uploaded now; this fixture's 200 ml steep is over 90 ml
  TEST_ASSERT_EQUAL(int(Unsendable::PourVolume), int(r.unsendable));
  r = mapStr(J_ROW_ORIGINAL);  // XBRW imports and brews adaptedModel 2 (cloudLibrary.ts, brewBlock)
  TEST_ASSERT_EQUAL(int(Unsendable::None), int(r.unsendable));
  TEST_ASSERT_EQUAL(2, r.model);  // kept, so the detail screen still notes ORIGINAL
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
  TEST_ASSERT_TRUE(recipeSendable(back[1]));  // bypass is sent now (xb_commands.h buildBypassDose)
  TEST_ASSERT_EQUAL(40, back[1].bypassMl);
  TEST_ASSERT_EQUAL(85, back[1].bypassTempC);
  TEST_ASSERT_TRUE(back[2].bpRemapped);
  TEST_ASSERT_TRUE(recipeSendable(back[2]));
  // member binding: a cache of another member is refused
  TEST_ASSERT_FALSE(decodeCache(c.data(), c.size(), 778, back));
  TEST_ASSERT_EQUAL(0, back.size());
  TEST_ASSERT_FALSE(decodeCache("{garbage", 8, 777, back));
}

static std::string cacheWith(const char* item) {
  return std::string("{\"v\":1,\"member\":5,\"synced_at\":1,\"items\":[") + item + "],\"complete\":true}";
}
static size_t decodeN(const std::string& c, std::vector<Recipe>& out, size_t* rej) {
  TEST_ASSERT_TRUE(decodeCache(c.data(), c.size(), 5, out, nullptr, ValidateOptions(), rej));
  return out.size();
}
#define ITEM(pours, extra) "{\"i\":7,\"n\":\"X\",\"o\":0,\"m\":1,\"c\":2,\"a\":0,\"d\":16,\"g\":62,\"r\":100," extra "\"u\":0,\"p\":[" pours "]}"
#define P1 "[35,90,2,0,40,30]"
#define P2 "[115,90,2,0,5,30]"

// A malformed trailing pour rejects the whole record, never a sendable prefix (review #10).
static void test_cache_rejects_truncated_or_malformed_records() {
  std::vector<Recipe> out;
  size_t rej = 0;
  TEST_ASSERT_EQUAL(1, decodeN(cacheWith(ITEM(P1 "," P2, "")), out, &rej));
  TEST_ASSERT_TRUE(recipeSendable(out[0]));
  TEST_ASSERT_EQUAL(2, out[0].pourCount);
  TEST_ASSERT_EQUAL(0, decodeN(cacheWith(ITEM(P1 ",[115,90,2,0,5]", "")), out, &rej));  // short tuple
  TEST_ASSERT_EQUAL(1, rej);
  TEST_ASSERT_EQUAL(0, decodeN(cacheWith(ITEM(P1 ",[115,90,2,0,5,30,1]", "")), out, &rej));  // long tuple
  TEST_ASSERT_EQUAL(0, decodeN(cacheWith(ITEM(P1 ",\"x\"", "")), out, &rej));
  TEST_ASSERT_EQUAL(0, decodeN(cacheWith(ITEM(P1 ",[115.5,90,2,0,5,30]", "")), out, &rej));  // fractional
  TEST_ASSERT_EQUAL(0, decodeN(cacheWith(ITEM(P1 ",[-1,90,2,0,5,30]", "")), out, &rej));
  std::string thirteen;
  for (int i = 0; i < 13; ++i) thirteen += std::string(i ? "," : "") + "[10,90,2,0,0,30]";
  std::string it = std::string("{\"i\":7,\"n\":\"X\",\"o\":0,\"m\":1,\"c\":2,\"a\":0,\"d\":16,\"g\":62,\"r\":100,\"u\":0,\"p\":[") + thirteen + "]}";
  TEST_ASSERT_EQUAL(0, decodeN(cacheWith(it.c_str()), out, &rej));
  // Wide scalars: grind 257 is not narrowed to 1; it stays invalid (view-only).
  std::string g = cacheWith("{\"i\":7,\"n\":\"X\",\"o\":0,\"m\":1,\"c\":2,\"a\":0,\"d\":16,\"g\":257,\"r\":100,\"u\":0,\"p\":[" P1 "]}");
  TEST_ASSERT_EQUAL(0, decodeN(g, out, &rej));  // out of the stored byte range: rejected
  g = cacheWith("{\"i\":7,\"n\":\"X\",\"o\":0,\"m\":1,\"c\":2,\"a\":0,\"d\":16,\"g\":81,\"r\":100,\"u\":0,\"p\":[" P1 "]}");
  TEST_ASSERT_EQUAL(1, decodeN(g, out, &rej));
  TEST_ASSERT_EQUAL(int(Unsendable::Grinder), int(out[0].unsendable));
  // a stored reason is never upgraded to sendable (FLOW: the cache keeps 3.54 as 35)
  g = cacheWith("{\"i\":7,\"n\":\"X\",\"o\":0,\"m\":1,\"c\":2,\"a\":0,\"d\":16,\"g\":62,\"r\":100,\"u\":5,\"p\":[" P1 "]}");
  TEST_ASSERT_EQUAL(1, decodeN(g, out, &rej));
  TEST_ASSERT_FALSE(recipeSendable(out[0]));
  // a cut-off file is not "complete"
  std::string full = encodeCache(5, 1, {mapStr(J_ROW_OK)});
  TEST_ASSERT_FALSE(full.empty());
  TEST_ASSERT_FALSE(decodeCache(full.data(), full.size() - 20, 5, out));
}

// Identity and enumerations are validated wide (review #7, #11).
static void test_ids_and_enums_not_narrowed() {
  MapIssues iss;
  bool ok;
  mapStr(R"({"theName":"A","dose":15,"cupType":2,"pourList":[{"volume":100,"temperature":92,"pattern":2}]})", &iss, &ok);
  TEST_ASSERT_TRUE(iss.unreadable);  // no tableId
  mapStr(R"({"tableId":7.5,"theName":"A","dose":15,"cupType":2,"pourList":[{"volume":100,"temperature":92,"pattern":2}]})", &iss, &ok);
  TEST_ASSERT_TRUE(iss.unreadable);
  mapStr(R"({"tableId":2147483648,"theName":"A","dose":15,"cupType":2,"pourList":[{"volume":100,"temperature":92,"pattern":2}]})", &iss, &ok);
  TEST_ASSERT_TRUE(iss.unreadable);  // would collide with the local id range
  Recipe r = mapStr(R"({"tableId":9,"theName":"A","dose":15,"cupType":2.5,"pourList":[{"volume":100,"temperature":92,"pattern":2}]})", &iss);
  TEST_ASSERT_FALSE(iss.unreadable);
  TEST_ASSERT_EQUAL(0, r.cupType);  // not an integer -> unknown cup (XBRW: xPod); not on the wire
  TEST_ASSERT_EQUAL(int(Unsendable::None), int(r.unsendable));
  r = mapStr(R"({"tableId":9,"theName":"A","dose":15,"cupType":2,"adaptedModel":1.5,"pourList":[{"volume":100,"temperature":92,"pattern":2}]})");
  TEST_ASSERT_EQUAL(int(Unsendable::Unreadable), int(r.unsendable));
  r = mapStr(R"({"tableId":9,"theName":"A","dose":15,"cupType":2,"pourList":[{"volume":100,"temperature":92,"pattern":2,"isEnableVibrationAfter":3}]})");
  TEST_ASSERT_EQUAL(int(Unsendable::Unreadable), int(r.unsendable));

  auto manual = [](const char* j) {
    JsonDocument d;
    deserializeJson(d, j);
    Recipe m;
    parseManualRecipe(d.as<JsonVariantConst>(), kLocalIdBase, Source::Manual, m);
    return m;
  };
  TEST_ASSERT_TRUE(recipeSendable(manual(R"({"name":"M","dose_g":16,"grind":62,"rpm":100,"pours":[{"ml":45,"temp_c":93,"pattern":"spiral"}]})")));
  TEST_ASSERT_EQUAL(int(Unsendable::None),  // unknown cup name -> 0, sent like every coffee cup
                    int(manual(R"({"name":"M","dose_g":16,"grind":62,"rpm":100,"cup":"omnii","pours":[{"ml":45,"temp_c":93,"pattern":"spiral"}]})").unsendable));
  TEST_ASSERT_EQUAL(int(Unsendable::Unreadable),
                    int(manual(R"({"name":"M","dose_g":16,"grind":62,"rpm":100,"pours":[{"ml":45,"temp_c":93,"pattern":"spiral","agitate":"sometimes"}]})").unsendable));

  std::vector<Recipe> v = {mapStr(J_ROW_OK), mapStr(J_ROW_OK), mapStr(J_ROW_BYPASS)};
  const uint32_t firstId = v[0].id;
  TEST_ASSERT_EQUAL(v[0].id == v[2].id ? 2 : 1, dedupeIds(v));
  TEST_ASSERT_EQUAL(firstId, v[0].id);
}

// A cache written by an older build: VESSEL / ORIGINAL (gates dropped, checked last) re-check
// to sendable on load; DOSE / TEMPERATURE stay until the next sync (the cache holds narrowed
// values that could hide a later failure).
static void test_cache_relaxed_reasons() {
  Recipe a = mapStr(J_ROW_OK);
  TEST_ASSERT_TRUE(recipeSendable(a));
  for (Unsendable u : {Unsendable::VesselUnqualified, Unsendable::OriginalModel, Unsendable::Bypass,
                       Unsendable::Tea, Unsendable::Ratio, Unsendable::Dose, Unsendable::PourTemp,
                       Unsendable::Flow}) {
    Recipe old = a;
    old.unsendable = u;
    std::vector<Recipe> out;
    const std::string c = encodeCache(5, 1, {old});
    TEST_ASSERT_TRUE(decodeCache(c.data(), c.size(), 5, out));
    TEST_ASSERT_EQUAL(1, int(out.size()));
    const bool upgraded = u == Unsendable::VesselUnqualified || u == Unsendable::OriginalModel ||
                          u == Unsendable::Bypass || u == Unsendable::Tea || u == Unsendable::Ratio;
    TEST_ASSERT_EQUAL_MESSAGE(int(upgraded ? Unsendable::None : u), int(out[0].unsendable), unsendableText(u));
  }
  Recipe tea = mapStr(J_ROW_TEA);  // a re-check still applies the rules that remain
  tea.unsendable = Unsendable::Tea;
  std::vector<Recipe> out;
  const std::string c = encodeCache(5, 1, {tea});
  TEST_ASSERT_TRUE(decodeCache(c.data(), c.size(), 5, out));
  TEST_ASSERT_EQUAL(int(Unsendable::PourVolume), int(out[0].unsendable));  // TEA cleared, 200 ml tea is not
}

// The user's official-app recipes 1773643 "Cold brew NG— 16g 200ml v1" and 1773536 "Hot Bloom + RT —
// 16g 200ml v1" (sync log: temps=65,20,20,20,20,20,20,20,20): the 20 C pours are the app's RT
// setting (TemperatureConstant.RT = 20.0, HomoLand xbloom-studio-brew protocol.py; cloud carries
// RT as 20, its xbloom_catalog.py). Shapes reproduced: 9 pours, 16 g, 200 ml; grinder off / on.
static std::string rtRow(uint32_t id, bool grind) {
  std::string j = "{\"tableId\":" + std::to_string(id) + ",\"theName\":\"RT\",\"dose\":16.00,\"cupType\":2,"
                  "\"adaptedModel\":1,\"grandWater\":12.5," +
                  std::string(grind ? "\"isSetGrinderSize\":1,\"grinderSize\":50,\"rpm\":100," : "\"isSetGrinderSize\":2,") +
                  "\"pourList\":[";
  for (int k = 0; k < 9; ++k)
    j += std::string(k ? "," : "") + "{\"volume\":" + (k ? "20" : "40") + ",\"temperature\":" + (k ? "20.00" : "65.00") +
         ",\"flowRate\":3.0,\"pausing\":0,\"pattern\":3}";
  return j + "]}";
}
static void test_room_temperature_recipes() {
  for (bool grind : {false, true}) {
    Recipe r = mapStr(rtRow(grind ? 1773536 : 1773643, grind).c_str());
    TEST_ASSERT_EQUAL_MESSAGE(int(Unsendable::None), int(r.unsendable), unsendableText(r.unsendable));
    TEST_ASSERT_EQUAL(9, r.pourCount);
    TEST_ASSERT_EQUAL(200, int(totalPourMl(r)));
    TEST_ASSERT_EQUAL(65, r.pours[0].tempC);
    for (int k = 1; k < 9; ++k) TEST_ASSERT_TRUE(isRoomTemp(r.pours[k].tempC));
    TEST_ASSERT_EQUAL(grind, r.grinderOn);
    // the cache round trip keeps it sendable, RT stays 20
    std::vector<Recipe> out;
    const std::string c = encodeCache(5, 1, {r});
    TEST_ASSERT_TRUE(decodeCache(c.data(), c.size(), 5, out));
    TEST_ASSERT_EQUAL(int(Unsendable::None), int(out[0].unsendable));
    TEST_ASSERT_EQUAL(20, out[0].pours[8].tempC);
  }
  // a literal cold value that is not RT stays blocked
  std::string cold = rtRow(1, false);
  for (size_t at = cold.find("20.00"); at != std::string::npos; at = cold.find("20.00")) cold.replace(at, 5, "25.00");
  TEST_ASSERT_EQUAL(int(Unsendable::PourTemp), int(mapStr(cold.c_str()).unsendable));
  // A copy stored by the previous build carries TEMPERATURE: kept on load (the stored values are
  // narrowed and could hide a later failure, e.g. an invalid grinder stored as off) and replaced by
  // the freshly validated recipe on the next sync, which is what store::replaceAccount does.
  Recipe old = mapStr(rtRow(1773643, false).c_str());
  old.unsendable = Unsendable::PourTemp;
  std::vector<Recipe> out;
  const std::string c = encodeCache(5, 1, {old});
  TEST_ASSERT_TRUE(decodeCache(c.data(), c.size(), 5, out));
  TEST_ASSERT_EQUAL(int(Unsendable::PourTemp), int(out[0].unsendable));
  TEST_ASSERT_TRUE(recipeSendable(mapStr(rtRow(1773643, false).c_str())));  // after one sync
}

// The five recipes the last device sync still blocked, in their synced shapes (cup / dose / temps
// from the [sync] log; pattern 1 = the centre pours the log reported). After XS-4:
//  480894 "물 테스트"      cup 3, 1 pour 85 C, bypass  -> sendable (bypass sent in 8102)
//  423951 "호지차 360"     cup 4, centre pours        -> sendable (tea upload 4513, XS-4 phase 2)
//  418306 "Eucalyptus Tea" cup 4, centre pours        -> sendable
//  413984 "호지차"         cup 4, centre pours        -> sendable
//  418266 "60s 60s"        cup 4, dose 3, 1:40        -> sendable (tea ratio byte saturates at 255)
// (pour volumes are not in the sync log; 60 ml steeps stand in, within the 90 ml tea limit)
static std::string row(uint32_t id, int cup, int dose, std::initializer_list<int> temps, int pattern, int ml,
                       const char* extra = "") {
  std::string j = "{\"tableId\":" + std::to_string(id) + ",\"theName\":\"R\",\"dose\":" + std::to_string(dose) +
                  ",\"cupType\":" + std::to_string(cup) + ",\"adaptedModel\":1,\"isSetGrinderSize\":2," + extra +
                  "\"pourList\":[";
  bool first = true;
  for (int t : temps) {
    j += std::string(first ? "" : ",") + "{\"volume\":" + std::to_string(ml) + ",\"temperature\":" + std::to_string(t) +
         ",\"flowRate\":3.0,\"pausing\":30,\"pattern\":" + std::to_string(pattern) + "}";
    first = false;
  }
  return j + "]}";
}
static void test_previously_blocked_recipes() {
  Recipe water = mapStr(row(480894, 3, 15, {85}, 3, 200, "\"isEnableBypassWater\":1,\"bypassVolume\":50,\"bypassTemp\":85,").c_str());
  TEST_ASSERT_EQUAL_MESSAGE(int(Unsendable::None), int(water.unsendable), unsendableText(water.unsendable));
  TEST_ASSERT_EQUAL(50, water.bypassMl);
  for (auto [id, dose, t1, t2, t3] : {std::array<int, 5>{423951, 5, 85, 80, 75}, {418306, 3, 92, 88, 80}, {413984, 3, 85, 80, 92}}) {
    Recipe tea = mapStr(row(uint32_t(id), 4, dose, {t1, t2, t3}, 1, 60).c_str());
    TEST_ASSERT_EQUAL_MESSAGE(int(Unsendable::None), int(tea.unsendable), unsendableText(tea.unsendable));
    LoadFrames f;
    TEST_ASSERT_EQUAL(int(BlobErr::Ok), int(buildLoadFrames(tea, f)));
    TEST_ASSERT_EQUAL_HEX16(CMD_TEA_UPLOAD, f.frames[3].code());
    TEST_ASSERT_EQUAL(int(Pattern::Center), tea.pours[0].pattern);
  }
  Recipe sixty = mapStr(row(418266, 4, 3, {92, 92}, 3, 60).c_str());  // 120 ml / 3 g = 1:40
  TEST_ASSERT_EQUAL(int(Unsendable::None), int(sixty.unsendable));
  TEST_ASSERT_EQUAL(255, sixty.ratioByte);  // 120 ml / 3 g = 40: saturates (no cloud ratio here)
  // the same ratio on a coffee cup WITHOUT grinder saturates at 255 (XBRW); WITH the grinder it is
  // still refused (a too-low ratio byte made the machine skip grinding, XBRW protocol.ts)
  Recipe ng = mapStr(row(1, 2, 3, {92, 92}, 3, 60).c_str());
  TEST_ASSERT_EQUAL(int(Unsendable::None), int(ng.unsendable));
  TEST_ASSERT_EQUAL(255, ng.ratioByte);
  Recipe gr = mapStr(row(1, 2, 3, {92, 92}, 3, 60, "\"isSetGrinderSize\":1,\"grinderSize\":50,\"rpm\":100,").c_str());
  TEST_ASSERT_EQUAL(int(Unsendable::Ratio), int(gr.unsendable));
  // the cloud's own ratio travels for tea: grandWater 12.5 -> byte 125
  Recipe g125 = mapStr(row(2, 4, 3, {92, 92}, 3, 60, "\"grandWater\":12.5,").c_str());
  TEST_ASSERT_EQUAL(int(Unsendable::None), int(g125.unsendable));
  TEST_ASSERT_EQUAL(125, g125.ratioByte);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_previously_blocked_recipes);
  RUN_TEST(test_room_temperature_recipes);
  RUN_TEST(test_cache_relaxed_reasons);
  RUN_TEST(test_row_ok);
  RUN_TEST(test_grinder_normalisation);
  RUN_TEST(test_rpm_default_chip_and_range);
  RUN_TEST(test_pourdatajsonstr_and_bp);
  RUN_TEST(test_patterns);
  RUN_TEST(test_bypass_tea_original);
  RUN_TEST(test_missing_fields_and_non_numeric);
  RUN_TEST(test_manual_schema_and_cache_roundtrip);
  RUN_TEST(test_cache_rejects_truncated_or_malformed_records);
  RUN_TEST(test_ids_and_enums_not_narrowed);
  return UNITY_END();
}
