#include <unity.h>

#include <cmath>
#include <cstring>
#include <limits>
#include <string>

#include "../fixtures/recipe_util.h"
#include "xb_blob.h"
#include "xb_codes.h"

using namespace xb;

void setUp() {}
void tearDown() {}

static Unsendable why(const RecipeInput& in, const ValidateOptions& o = ValidateOptions()) {
  Recipe r;
  buildRecipe(in, r, o);
  return r.unsendable;
}
#define EXPECT_WHY(u, in) TEST_ASSERT_EQUAL_STRING(unsendableText(u), unsendableText(why(in)))

static void test_base_is_sendable() {
  Recipe r;
  TEST_ASSERT_TRUE(buildRecipe(baseInput(), r));
  TEST_ASSERT_EQUAL(2, r.pourCount);
  TEST_ASSERT_EQUAL(150, totalPourMl(r));
  TEST_ASSERT_EQUAL(94, r.ratioByte);
}

static void test_non_finite() {
  RecipeInput in = baseInput();
  in.pours[1].ml = std::numeric_limits<double>::quiet_NaN();
  EXPECT_WHY(Unsendable::NotFinite, in);
  in = baseInput(); in.dose = INFINITY; EXPECT_WHY(Unsendable::NotFinite, in);
  in = baseInput(); in.anyNonFinite = true; EXPECT_WHY(Unsendable::NotFinite, in);
}

static void test_pour_count_never_truncated() {
  RecipeInput in = baseInput();
  in.pourCount = 13;
  for (auto& p : in.pours) { p = in.pours[0]; }
  EXPECT_WHY(Unsendable::PourCount, in);
  in.pourCount = 0;
  EXPECT_WHY(Unsendable::PourCount, in);
}

static void test_pour_volume() {
  RecipeInput in = baseInput();
  in.pours[0].ml = 0; EXPECT_WHY(Unsendable::PourVolume, in);
  in.pours[0].ml = -5; EXPECT_WHY(Unsendable::PourVolume, in);
  in = baseInput(); in.dose = 18; in.pours[0].ml = 1017; EXPECT_WHY(Unsendable::PourVolume, in);
  in = baseInput(); in.pours[0].ml = 34.6; Recipe r; TEST_ASSERT_TRUE(buildRecipe(in, r)); TEST_ASSERT_EQUAL(35, r.pours[0].ml);
}

// XBRW library/cardLimits.ts brewProblems: TEMPERATURE {39, 99} C, whole degrees (units.ts
// CELSIUS_RANGE); XBloomRecipe.getRecipe sends the official app's BP (99.4) as clampCelsius(round)
// = 99. Here BP and 100 become 99 (flagged); everything else outside 39..99 stays unsendable.
static void test_temperature_and_bp() {
  RecipeInput in = baseInput();
  for (int t : {39, 40, 95, 96, 98, 99}) {
    in.pours[0].tempC = t;
    Recipe r;
    TEST_ASSERT_TRUE_MESSAGE(buildRecipe(in, r), std::to_string(t).c_str());
    TEST_ASSERT_EQUAL(t, r.pours[0].tempC);
    TEST_ASSERT_FALSE(r.bpRemapped);
  }
  in.pours[0].tempC = 38; EXPECT_WHY(Unsendable::PourTemp, in);
  in.pours[0].tempC = 0; EXPECT_WHY(Unsendable::PourTemp, in);    // never silently heated to 39
  in.pours[0].tempC = 101; EXPECT_WHY(Unsendable::PourTemp, in);
  for (double bp : {99.4, 100.0}) {  // the boiling setting, tagged by the parser or plain 100
    in = baseInput(); in.pours[0].tempC = bp; in.pours[0].tempIsBP = bp < 100;
    Recipe r;
    TEST_ASSERT_TRUE(buildRecipe(in, r));
    TEST_ASSERT_EQUAL(kBoilingWireC, r.pours[0].tempC);
    TEST_ASSERT_EQUAL(99, r.pours[0].tempC);
    TEST_ASSERT_TRUE(r.bpRemapped);
    TEST_ASSERT_EQUAL(1, r.bpPourMask);
  }
}

// RT (room temperature): the official app's TemperatureConstant.RT = 20.0, decoded from the public
// Android APK by HomoLand/xbloom-studio-brew (packages/core/xbloom_ble/protocol.py
// ROOM_TEMPERATURE_C; references/sources.md). The cloud stores an RT pour as 20 (its
// xbloom_catalog.py; our sync of official-app recipes 1773643 / 1773536). Exactly 20 is RT and
// sendable; every other sub-39 value stays unsendable, and the general 39..99 band is unchanged.
static void test_room_temperature() {
  RecipeInput in = baseInput();
  for (double rt : {20.0, 20.04, 19.96}) {
    in.pours[1].tempC = rt;
    Recipe r;
    TEST_ASSERT_TRUE_MESSAGE(buildRecipe(in, r), std::to_string(rt).c_str());
    TEST_ASSERT_EQUAL(kRoomTempC, r.pours[1].tempC);
    TEST_ASSERT_TRUE(isRoomTemp(r.pours[1].tempC));
    TEST_ASSERT_FALSE(r.bpRemapped);
  }
  for (double cold : {19.6, 20.5, 19.0, 21.0, 25.0, 0.0, 38.0, 10.0})  // literal cold values: not RT
    in.pours[1].tempC = cold, EXPECT_WHY(Unsendable::PourTemp, in);
  TEST_ASSERT_FALSE(isRoomTemp(93));
  TEST_ASSERT_EQUAL(20, kRoomTempC);
}

// The pour byte for RT is 20 = 0x14 in the 8004 (no grind) and 8001 (grind) pours frames: the
// temperature byte of a segment is the value itself (HomoLand protocol.py _pour_segments:
// `temp = int(p["temp"]) & 0xFF`; XBRW library/machine/protocol.ts segmentsFor:
// `Math.round(pour.temperature)`). Shape of recipe 1773643: 65 then RT pours.
static void test_room_temperature_on_the_wire() {
  for (bool grind : {false, true}) {
    RecipeInput in = baseInput();
    in.grinder = grind ? GrinderInput::On : GrinderInput::Off;
    in.pours[0].tempC = 65;
    in.pours[1].tempC = 20;
    Recipe r;
    TEST_ASSERT_TRUE(buildRecipe(in, r));
    uint8_t blob[kMaxBlobSegmentBytes + 3];
    size_t n = 0;
    TEST_ASSERT_EQUAL(int(BlobErr::Ok), int(encodeBlob(r, blob, sizeof blob, n)));
    // [seg len] then 8-byte segments [ml, temp, pattern, vib, pause, 0, rpm, flow]
    TEST_ASSERT_EQUAL_HEX8(65, blob[1 + 1]);
    TEST_ASSERT_EQUAL_HEX8(0x14, blob[1 + 8 + 1]);
    LoadFrames f;
    TEST_ASSERT_EQUAL(int(BlobErr::Ok), int(buildLoadFrames(r, f)));
    TEST_ASSERT_EQUAL_HEX16(grind ? CMD_POURS_GRIND : CMD_POURS_NO_GRIND, f.frames[3].code());
    bool found = false;  // the same blob, byte for byte, inside the pours frame
    for (size_t k = 0; k + n <= f.frames[3].len && !found; ++k)
      found = std::memcmp(f.frames[3].bytes + k, blob, n) == 0;
    TEST_ASSERT_TRUE(found);
  }
}

static void test_flow_once() {
  RecipeInput in = baseInput();
  in.pours[0].flow = 2.9; EXPECT_WHY(Unsendable::Flow, in);
  in.pours[0].flow = 3.6; EXPECT_WHY(Unsendable::Flow, in);
  in.pours[0].flow = 3.25;
  Recipe r; TEST_ASSERT_TRUE(buildRecipe(in, r));
  TEST_ASSERT_EQUAL(33, r.pours[0].flow10);  // lround(32.5) once
}

static void test_pause_pattern_dose() {
  RecipeInput in = baseInput();
  in.pours[0].pauseS = 256; EXPECT_WHY(Unsendable::Pause, in);
  in = baseInput(); in.pours[0].pauseS = -1; EXPECT_WHY(Unsendable::Pause, in);
  in = baseInput(); in.pours[0].pattern = 3; EXPECT_WHY(Unsendable::Pattern, in);
  in = baseInput(); in.pours[0].pattern = -1; EXPECT_WHY(Unsendable::Pattern, in);
  // XBRW library/cardLimits.ts DOSE {1, 31} g (coffee), the range brewProblems checks before
  // Machine.brew; the dose travels as an integer in 8102 (protocol.ts buildBypassDose)
  in = baseInput(); in.dose = 0.4; EXPECT_WHY(Unsendable::Dose, in);
  in = baseInput(); in.dose = 32; EXPECT_WHY(Unsendable::Dose, in);
  in = baseInput(); in.dose = 31.4; EXPECT_WHY(Unsendable::None, in);
  in = baseInput(); in.dose = 31.5; EXPECT_WHY(Unsendable::Dose, in);
  for (double d : {6.0, 18.0, 19.0, 20.0, 25.0, 31.0}) {  // 1 g passes the dose gate too (ratio test)
    in = baseInput(); in.dose = d;
    Recipe r;
    TEST_ASSERT_TRUE_MESSAGE(buildRecipe(in, r), std::to_string(d).c_str());
    TEST_ASSERT_EQUAL(int(d), r.doseG);
  }
}

static void test_center_pour_gated_until_qualified() {
  RecipeInput in = baseInput();
  in.pours[0].pattern = 0;
  EXPECT_WHY(Unsendable::CenterPourUnqualified, in);
  ValidateOptions o; o.centerPourQualified = true;
  TEST_ASSERT_EQUAL(int(Unsendable::None), int(why(in, o)));
}

static void test_grinder_and_rpm() {
  RecipeInput in = baseInput();
  in.grinder = GrinderInput::Invalid; EXPECT_WHY(Unsendable::Grinder, in);
  in = baseInput(); in.grind = 81; EXPECT_WHY(Unsendable::Grinder, in);
  in = baseInput(); in.grind = 0; EXPECT_WHY(Unsendable::Grinder, in);
  in = baseInput(); in.rpm = 59; EXPECT_WHY(Unsendable::Rpm, in);
  in = baseInput(); in.rpm = 121; EXPECT_WHY(Unsendable::Rpm, in);   // never clamped
  in = baseInput(); in.rpmPresent = false;
  Recipe r; TEST_ASSERT_TRUE(buildRecipe(in, r));
  TEST_ASSERT_EQUAL(120, r.rpm);
  TEST_ASSERT_TRUE(r.rpmDefaulted);
  in = baseInput(); in.grinder = GrinderInput::Off; in.rpm = 500;  // rpm irrelevant with grinder off
  TEST_ASSERT_TRUE(buildRecipe(in, r));
  TEST_ASSERT_EQUAL(0, r.rpm);
  TEST_ASSERT_FALSE(r.grinderOn);
}

static void test_ratio_over_255_rejected() {
  RecipeInput in = baseInput();
  in.dose = 1;
  EXPECT_WHY(Unsendable::Ratio, in);  // 150 ml / 1 g = 1500
}

static void test_bypass_view_only_by_default() {
  RecipeInput in = baseInput();
  in.bypassFlag = true; in.bypassMl = 40; in.bypassTemp = 85;
  EXPECT_WHY(Unsendable::Bypass, in);   // Q5: blocked by default
  ValidateOptions o; o.allowBypassAck = true;
  Recipe r;
  TEST_ASSERT_TRUE(buildRecipe(in, r, o));
  TEST_ASSERT_TRUE(r.needsBypassAck);
  TEST_ASSERT_EQUAL(40, r.bypassMl);
  in.bypassMl = 600; EXPECT_WHY(Unsendable::BypassImplausible, in);
}

// Cup: XBRW library/Recipe.ts (CUP_TYPE) + Machine.ts brewOnce: cupType is not in the BLE blob and
// every coffee cup gets the same frames; XBloomRecipe.getRecipe maps cloud 1/2/3 and anything else
// (-> xPod) and sends them all. So every coffee cupType 0..3 sends, with identical load frames.
// Tea: XBRW brews it with 4513/4512, a path this firmware does not have -> view-only.
// Original (adaptedModel 2): XBRW imports both partitions (cloudLibrary.ts) and brewBlock has no
// model check -> sendable.
static void test_tea_original_vessel() {
  RecipeInput in = baseInput(); in.cupType = 4; EXPECT_WHY(Unsendable::Tea, in);
  in = baseInput(); in.model = 2; EXPECT_WHY(Unsendable::None, in);
  Recipe omni;
  TEST_ASSERT_TRUE(buildRecipe(baseInput(), omni));
  LoadFrames ref;
  TEST_ASSERT_EQUAL(int(BlobErr::Ok), int(buildLoadFrames(omni, ref)));
  for (int cup : {0, 1, 2, 3}) {
    in = baseInput(); in.cupType = cup;
    Recipe r;
    TEST_ASSERT_TRUE_MESSAGE(buildRecipe(in, r), std::to_string(cup).c_str());
    LoadFrames f;  // byte-identical to the Omni frames: the cup is not on the wire
    TEST_ASSERT_EQUAL(int(BlobErr::Ok), int(buildLoadFrames(r, f)));
    for (size_t k = 0; k < sizeof f.frames / sizeof f.frames[0]; ++k) {
      TEST_ASSERT_EQUAL(ref.frames[k].len, f.frames[k].len);
      TEST_ASSERT_EQUAL_MEMORY(ref.frames[k].bytes, f.frames[k].bytes, f.frames[k].len);
    }
  }
  // a build may still narrow the mask; the gate mechanism stays
  ValidateOptions o; o.qualifiedCupMask = 1u << 2;
  in = baseInput(); in.cupType = 1;
  TEST_ASSERT_EQUAL(int(Unsendable::VesselUnqualified), int(why(in, o)));
}

static void test_utf8_truncation() {
  char buf[8];
  copyUtf8Trunc(buf, 4, "ab\xEC\xBB\xA4");  // "ab" + 3-byte Hangul: cannot fit -> "ab"
  TEST_ASSERT_EQUAL_STRING("ab", buf);
  copyUtf8Trunc(buf, 5, "ab\xEC\xBB\xA4");
  TEST_ASSERT_EQUAL_STRING("ab\xEC\xBB\xA4", buf);
}

// Physical ranges are checked on the wide value before rounding (review #26).
static void test_validation_before_rounding() {
  struct C { double v; bool ok; };
  auto pour = [](int field, double v) {
    RecipeInput in = baseInput();
    if (field == 0) in.pours[0].tempC = v;
    if (field == 1) in.pours[0].flow = v;
    if (field == 2) in.pours[0].pauseS = v;
    return why(in);
  };
  // temperature: whole degrees after rounding, as XBRW normaliseCelsius (Fahrenheit-derived
  // fractions such as 92.2 are normal); 99.5..100.49 rounds to 100 = the boiling setting -> 99
  for (C c : {C{39, true}, C{99, true}, C{38.5, true}, C{99.4, true}, C{92.2, true}, C{100.4, true}, C{38.49, false},
              C{100.5, false}, C{37, false}})
    TEST_ASSERT_EQUAL_MESSAGE(c.ok ? int(Unsendable::None) : int(Unsendable::PourTemp), int(pour(0, c.v)), "temp");
  for (C c : {C{3.0, true}, C{3.5, true}, C{3.54, false}, C{2.96, false}, C{3.51, false}})
    TEST_ASSERT_EQUAL_MESSAGE(c.ok ? int(Unsendable::None) : int(Unsendable::Flow), int(pour(1, c.v)), "flow");
  for (C c : {C{0, true}, C{255, true}, C{-0.4, false}, C{255.4, false}, C{-0.001, false}})
    TEST_ASSERT_EQUAL_MESSAGE(c.ok ? int(Unsendable::None) : int(Unsendable::Pause), int(pour(2, c.v)), "pause");
  RecipeInput in = baseInput();
  in.model = 3;
  EXPECT_WHY(Unsendable::Unreadable, in);
  in = baseInput(); in.model = 0; EXPECT_WHY(Unsendable::Unreadable, in);
  in = baseInput(); in.cupType = 9; EXPECT_WHY(Unsendable::None, in);  // unknown cup -> 0 (XBRW: xPod)
  in = baseInput(); in.invalidField = true; EXPECT_WHY(Unsendable::Unreadable, in);
}

static void test_fingerprint_tracks_content() {
  Recipe a, b;
  TEST_ASSERT_TRUE(buildRecipe(baseInput(), a));
  RecipeInput in = baseInput();
  in.pours[1].ml = 116;
  TEST_ASSERT_TRUE(buildRecipe(in, b));
  TEST_ASSERT_EQUAL_HEX32(recipeFingerprint(a), recipeFingerprint(a));
  TEST_ASSERT_NOT_EQUAL(recipeFingerprint(a), recipeFingerprint(b));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_base_is_sendable);
  RUN_TEST(test_non_finite);
  RUN_TEST(test_pour_count_never_truncated);
  RUN_TEST(test_pour_volume);
  RUN_TEST(test_temperature_and_bp);
  RUN_TEST(test_room_temperature);
  RUN_TEST(test_room_temperature_on_the_wire);
  RUN_TEST(test_flow_once);
  RUN_TEST(test_pause_pattern_dose);
  RUN_TEST(test_center_pour_gated_until_qualified);
  RUN_TEST(test_grinder_and_rpm);
  RUN_TEST(test_ratio_over_255_rejected);
  RUN_TEST(test_bypass_view_only_by_default);
  RUN_TEST(test_tea_original_vessel);
  RUN_TEST(test_utf8_truncation);
  RUN_TEST(test_validation_before_rounding);
  RUN_TEST(test_fingerprint_tracks_content);
  return UNITY_END();
}
