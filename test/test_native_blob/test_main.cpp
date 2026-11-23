#include <unity.h>

#include <cstring>

#include "../fixtures/recipe_util.h"
#include "../fixtures/test_util.h"
#include "../fixtures/vectors.h"
#include "xb_blob.h"
#include "xb_codes.h"

using namespace xb;

void setUp() {}
void tearDown() {}

static std::string blobHex(const Recipe& r) {
  uint8_t b[300];
  size_t n = 0;
  TEST_ASSERT_EQUAL(int(BlobErr::Ok), int(encodeBlob(r, b, sizeof b, n)));
  return tohex(b, n);
}

// DERIVED vectors (match xbloom-ble for cases where it agrees with our encoding).
static void test_derived_simple() {
  Recipe r;
  TEST_ASSERT_TRUE(buildRecipe(baseInput(), r));
  LoadFrames lf;
  TEST_ASSERT_EQUAL(int(BlobErr::Ok), int(buildLoadFrames(r, lf)));
  TEST_ASSERT_EQUAL_STRING(V_A4, tohex(lf.frames[0]).c_str());
  TEST_ASSERT_EQUAL_STRING(V_A6_DOSE16, tohex(lf.frames[1]).c_str());
  TEST_ASSERT_EQUAL_STRING(V_A8, tohex(lf.frames[2]).c_str());
  TEST_ASSERT_EQUAL_STRING(V_41_SIMPLE, tohex(lf.frames[3]).c_str());
}

static void test_derived_over_127() {
  RecipeInput in = baseInput();
  in.dose = 18; in.grind = 75; in.rpm = 90;
  in.pours[0] = PourInput(); in.pours[0].ml = 45; in.pours[0].tempC = 92; in.pours[0].pauseS = 30;
  in.pours[0].pattern = 2; in.pours[0].vibAfter = true; in.pours[0].flow = 3.0;
  in.pours[1] = PourInput(); in.pours[1].ml = 235; in.pours[1].tempC = 91; in.pours[1].pauseS = 5;
  in.pours[1].pattern = 2; in.pours[1].flow = 3.2;
  Recipe r;
  TEST_ASSERT_TRUE(buildRecipe(in, r));
  LoadFrames lf;
  buildLoadFrames(r, lf);
  TEST_ASSERT_EQUAL_STRING(V_41_OVER127, tohex(lf.frames[3]).c_str());
}

// Load frames are exactly A4, A6, A8, 41|44 (port of test_load_frames_are_load_only / _opcode_order).
static void test_load_frames_are_load_only() {
  Recipe r;
  buildRecipe(baseInput(), r);
  LoadFrames lf;
  buildLoadFrames(r, lf);
  TEST_ASSERT_EQUAL_HEX16(CMD_HANDSHAKE, lf.frames[0].code());
  TEST_ASSERT_EQUAL_HEX16(CMD_BYPASS_DOSE, lf.frames[1].code());
  TEST_ASSERT_EQUAL_HEX16(CMD_SET_CUP, lf.frames[2].code());
  TEST_ASSERT_EQUAL_HEX16(CMD_POURS_GRIND, lf.frames[3].code());
  r.grinderOn = false;
  buildLoadFrames(r, lf);
  TEST_ASSERT_EQUAL_HEX16(CMD_POURS_NO_GRIND, lf.frames[3].code());
}

// One-shot "No Grind" send: a copy goes out as 8004 with grind byte 0xFE and rpm 0; the stored
// recipe (and so its fingerprint and later normal sends) is untouched.
static void test_no_grind_send_is_a_copy() {
  Recipe stored;
  buildRecipe(baseInput(), stored);
  TEST_ASSERT_TRUE(stored.grinderOn);
  Recipe before;
  std::memcpy(&before, &stored, sizeof before);
  const uint32_t fp = recipeFingerprint(stored);
  const Recipe ng = withoutGrinder(stored);
  TEST_ASSERT_EQUAL_MEMORY(&before, &stored, sizeof before);
  TEST_ASSERT_EQUAL_UINT32(fp, recipeFingerprint(stored));
  TEST_ASSERT_FALSE(ng.grinderOn);
  TEST_ASSERT_EQUAL(0, ng.rpm);
  TEST_ASSERT_EQUAL(stored.pourCount, ng.pourCount);
  TEST_ASSERT_EQUAL(stored.doseG, ng.doseG);
  LoadFrames lf;
  TEST_ASSERT_EQUAL(int(BlobErr::Ok), int(buildLoadFrames(ng, lf)));
  TEST_ASSERT_EQUAL_HEX16(CMD_POURS_NO_GRIND, lf.frames[3].code());
  for (size_t i = 0; i < LoadFrames::count; ++i) TEST_ASSERT_NOT_EQUAL(0x1F42, lf.frames[i].code());  // never 8002
  uint8_t blob[256];
  size_t n = 0;
  TEST_ASSERT_EQUAL(int(BlobErr::Ok), int(encodeBlob(ng, blob, sizeof blob, n)));
  TEST_ASSERT_EQUAL_HEX8(kGrindOffWire, blob[n - 2]);  // grind byte, then ratio
  TEST_ASSERT_EQUAL_HEX8(0, blob[7]);                  // first pour's rpm byte
  // the stored recipe still sends with the grinder
  TEST_ASSERT_EQUAL(int(BlobErr::Ok), int(buildLoadFrames(stored, lf)));
  TEST_ASSERT_EQUAL_HEX16(CMD_POURS_GRIND, lf.frames[3].code());
  TEST_ASSERT_EQUAL(int(BlobErr::Ok), int(encodeBlob(stored, blob, sizeof blob, n)));
  TEST_ASSERT_EQUAL_HEX8(stored.grind, blob[n - 2]);
  TEST_ASSERT_EQUAL_HEX8(stored.rpm, blob[7]);
}

// Independent vectors, hand-computed from the documented layout.
static void test_lead_chunks() {
  // 127 ml: one 8-byte segment; temp 90 (5a), spiral (02), vib 0, pause 0, rpm 0x64, flow 1e
  TEST_ASSERT_EQUAL_STRING("087f5a02000000641e327f", blobHex(podWith({{127, 90, 2, 0, 0, 30}}, 10)).c_str());
  // 128 = lead 127 + remainder 1 -> LEN 12; ratio ceil(1280/20) = 64
  TEST_ASSERT_EQUAL_STRING("0c7f5a0200015a02000000641e3240", blobHex(podWith({{128, 90, 2, 0, 0, 30}}, 20)).c_str());
  // 254 = lead + remainder 127; ratio ceil(2540/18) = 142
  TEST_ASSERT_EQUAL_STRING("0c7f5a02007f5a02000000641e328e", blobHex(podWith({{254, 90, 2, 0, 0, 30}}, 18)).c_str());
  // 255 = 2 leads + remainder 1
  TEST_ASSERT_EQUAL_STRING("107f5a02007f5a0200015a02000000641e328e",
                           blobHex(podWith({{255, 90, 2, 0, 0, 30}}, 18)).c_str());
}

static void test_center_vibration_bytes() {
  for (uint8_t vib = 0; vib < 4; ++vib) {
    std::string h = blobHex(podWith({{50, 90, 0, vib, 0, 30}}, 5, true, 50));
    char expect[16];
    snprintf(expect, sizeof expect, "08325a00%02x", vib);
    TEST_ASSERT_EQUAL_STRING(expect, h.substr(0, 10).c_str());
  }
}

static void test_rpm_first_pour_only_and_negpause() {
  std::string h = blobHex(podWith({{40, 90, 2, 0, 30, 30}, {60, 91, 1, 0, 5, 32}}, 10, true, 50, 110));
  // seg1: 28 5a 02 00 e2 00 6e 1e ; seg2: 3c 5b 01 00 fb 00 00 20 ; grind 32 ; ratio 100 (0x64)
  TEST_ASSERT_EQUAL_STRING("10285a0200e2006e1e3c5b0100fb0000203264", h.c_str());
}

static void test_no_grind_tail_fe_and_rpm_zero() {
  std::string h = blobHex(podWith({{100, 90, 2, 0, 0, 30}}, 10, false, 0, 0));
  TEST_ASSERT_EQUAL_STRING("08645a02000000001efe64", h.c_str());
}

static void test_ratio_ceiling() {
  TEST_ASSERT_EQUAL(154, ratioByteCeil(245, 16));  // 153.125: ceil 154, round would be 153
  TEST_ASSERT_EQUAL(139, ratioByteCeil(250, 18));  // 138.9 -> 139 (truncation gave 138: skipped grind)
  TEST_ASSERT_EQUAL(150, ratioByteCeil(240, 16));
  TEST_ASSERT_EQUAL(-1, ratioByteCeil(26, 1));     // 260 -> rejected, never clamped
  TEST_ASSERT_EQUAL(-1, ratioByteCeil(100, 0));
  TEST_ASSERT_EQUAL(255, ratioByteCeil(255, 10));
}

static void test_segment_overflow_rejected() {
  Recipe r = podWith({}, 18);
  for (int i = 0; i < 12; ++i) r.pours[r.pourCount++] = Pour{100, 90, 2, 0, 0, 30};
  // 12 x 8 = 96 bytes: fine
  uint8_t b[300]; size_t n;
  r.doseG = 18;
  r.pours[0].ml = 1016;  // + 7 leads -> 96 + 28 = 124
  TEST_ASSERT_EQUAL(int(BlobErr::Ratio), int(encodeBlob(r, b, sizeof b, n)));  // 2116 ml/18 g > 25.5
  Recipe big = podWith({}, 18);
  for (int i = 0; i < 8; ++i) big.pours[big.pourCount++] = Pour{508, 90, 2, 0, 0, 30};  // 3 leads each
  TEST_ASSERT_EQUAL(160, segmentBytesFor(big.pours, big.pourCount));
  for (int i = 0; i < 4; ++i) big.pours[big.pourCount++] = Pour{1016, 90, 2, 0, 0, 30};
  TEST_ASSERT_TRUE(segmentBytesFor(big.pours, big.pourCount) > 255);
  TEST_ASSERT_EQUAL(int(BlobErr::TooLong), int(encodeBlob(big, b, sizeof b, n)));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_derived_simple);
  RUN_TEST(test_derived_over_127);
  RUN_TEST(test_load_frames_are_load_only);
  RUN_TEST(test_no_grind_send_is_a_copy);
  RUN_TEST(test_lead_chunks);
  RUN_TEST(test_center_vibration_bytes);
  RUN_TEST(test_rpm_first_pour_only_and_negpause);
  RUN_TEST(test_no_grind_tail_fe_and_rpm_zero);
  RUN_TEST(test_ratio_ceiling);
  RUN_TEST(test_segment_overflow_rejected);
  return UNITY_END();
}
