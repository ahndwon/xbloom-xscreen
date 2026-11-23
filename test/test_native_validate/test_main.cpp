#include <unity.h>

#include <cmath>
#include <limits>

#include "../fixtures/recipe_util.h"
#include "xb_blob.h"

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

static void test_temperature_and_bp() {
  RecipeInput in = baseInput();
  in.pours[0].tempC = 39; EXPECT_WHY(Unsendable::PourTemp, in);
  in.pours[0].tempC = 96; EXPECT_WHY(Unsendable::PourTemp, in);
  in = baseInput(); in.pours[0].tempIsBP = true; in.pours[0].tempC = 99.4;
  Recipe r;
  TEST_ASSERT_TRUE(buildRecipe(in, r));
  TEST_ASSERT_EQUAL(95, r.pours[0].tempC);
  TEST_ASSERT_TRUE(r.bpRemapped);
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
  in = baseInput(); in.dose = 0.4; EXPECT_WHY(Unsendable::Dose, in);
  in = baseInput(); in.dose = 19; EXPECT_WHY(Unsendable::Dose, in);
  in = baseInput(); in.dose = 18.00; Recipe r; TEST_ASSERT_TRUE(buildRecipe(in, r)); TEST_ASSERT_EQUAL(18, r.doseG);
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

static void test_tea_original_vessel() {
  RecipeInput in = baseInput(); in.cupType = 4; EXPECT_WHY(Unsendable::Tea, in);
  in = baseInput(); in.model = 2; EXPECT_WHY(Unsendable::OriginalModel, in);
  in = baseInput(); in.cupType = 1; EXPECT_WHY(Unsendable::VesselUnqualified, in);
  ValidateOptions o; o.qualifiedCupMask = 0xFF;
  TEST_ASSERT_EQUAL(int(Unsendable::None), int(why(in, o)));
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
  for (C c : {C{40, true}, C{95, true}, C{39.6, false}, C{95.4, false}, C{39.99, false}, C{95.01, false}})
    TEST_ASSERT_EQUAL_MESSAGE(c.ok ? int(Unsendable::None) : int(Unsendable::PourTemp), int(pour(0, c.v)), "temp");
  for (C c : {C{3.0, true}, C{3.5, true}, C{3.54, false}, C{2.96, false}, C{3.51, false}})
    TEST_ASSERT_EQUAL_MESSAGE(c.ok ? int(Unsendable::None) : int(Unsendable::Flow), int(pour(1, c.v)), "flow");
  for (C c : {C{0, true}, C{255, true}, C{-0.4, false}, C{255.4, false}, C{-0.001, false}})
    TEST_ASSERT_EQUAL_MESSAGE(c.ok ? int(Unsendable::None) : int(Unsendable::Pause), int(pour(2, c.v)), "pause");
  RecipeInput in = baseInput();
  in.model = 3;
  EXPECT_WHY(Unsendable::Unreadable, in);
  in = baseInput(); in.model = 0; EXPECT_WHY(Unsendable::Unreadable, in);
  in = baseInput(); in.cupType = 9; EXPECT_WHY(Unsendable::VesselUnqualified, in);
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
