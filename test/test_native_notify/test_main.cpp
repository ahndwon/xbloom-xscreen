#include <unity.h>

#include <cmath>
#include <cstring>

#include "../fixtures/test_util.h"
#include "../fixtures/vectors.h"
#include "xb_codes.h"
#include "xb_notify.h"

using namespace xb;

void setUp() {}
void tearDown() {}

static Notification parseOne(const std::vector<uint8_t>& v) {
  size_t off = 0;
  RxFrame f;
  TEST_ASSERT_EQUAL(int(RxResult::Ok), int(nextRxFrame(v.data(), v.size(), off, f)));
  return parseNotification(f);
}

static void test_states_and_acks() {
  Notification n = parseOne(hx(V_ST_ARMED));
  TEST_ASSERT_EQUAL(int(NKind::State), int(n.kind));
  TEST_ASSERT_EQUAL_HEX8(0x1F, n.u8);
  TEST_ASSERT_EQUAL_HEX8(0x1E, parseOne(hx(V_ST_AWAIT)).u8);
  n = parseOne(hx(V_ACK_A6));
  TEST_ASSERT_EQUAL(int(NKind::Ack), int(n.kind));
  TEST_ASSERT_EQUAL_HEX16(CMD_BYPASS_DOSE, n.code);
  TEST_ASSERT_EQUAL(int(NKind::Ack), int(parseOne(hx(V_ACK_41)).kind));
}

static void test_weights_crc_recomputed() {
  // SYNTHESIZED: the python samples' bodies with a CRC computed by us.
  auto z = hx(V_WATER_256_ZCRC);
  std::vector<uint8_t> body(z.begin() + 10, z.end() - 2);
  Notification n = parseOne(rxFrame(EVT_WATER, body));
  TEST_ASSERT_EQUAL(int(NKind::Water), int(n.kind));
  TEST_ASSERT_FLOAT_WITHIN(0.001, 256.0, n.value);
  auto c = hx(V_CUP_22645_ZCRC);
  std::vector<uint8_t> cb(c.begin() + 10, c.end() - 2);
  n = parseOne(rxFrame(EVT_CUP, cb));
  TEST_ASSERT_EQUAL(int(NKind::Cup), int(n.kind));
  TEST_ASSERT_FLOAT_WITHIN(0.01, 226.45, n.value);
}

static void test_scale_sanity_filter() {
  TEST_ASSERT_EQUAL(int(NKind::Ignored), int(parseOne(rxFrame(EVT_CUP, f32le(-1))).kind));
  TEST_ASSERT_EQUAL(int(NKind::Ignored), int(parseOne(rxFrame(EVT_CUP, f32le(2500))).kind));
  TEST_ASSERT_EQUAL(int(NKind::Ignored), int(parseOne(rxFrame(EVT_WATER, f32le(NAN))).kind));
}

static void test_events_and_pour_index() {
  Notification n = parseOne(rxFrame(EVT_POUR_START, {2, 0, 0, 0}));
  TEST_ASSERT_EQUAL(int(NKind::PourStart), int(n.kind));
  TEST_ASSERT_EQUAL(2, n.u8);
  TEST_ASSERT_EQUAL(int(NKind::Enjoy), int(parseOne(rxFrame(EVT_ENJOY_B, {})).kind));
  TEST_ASSERT_EQUAL(int(NKind::WaterLow), int(parseOne(rxFrame(EVT_WATER_LOW, {})).kind));
  TEST_ASSERT_EQUAL(int(NKind::Awake), int(parseOne(rxFrame(EVT_AWAKE, {})).kind));
}

// Info blob: SYNTHESIZED 59-byte payload, ASCII mode at 51..58.
static std::vector<uint8_t> infoBody(const char* mode8, size_t len = 59) {
  std::vector<uint8_t> b(len, 0);
  const char* serial = "J15SN00000000";  // placeholder serial
  std::memcpy(b.data(), serial, 13);
  std::memcpy(b.data() + 13, "STUDIO", 6);
  std::memcpy(b.data() + 19, "V12.0D.500", 10);
  b[33] = 1;      // water enough
  b[36] = 0;      // tank
  b[37] = 30 + 53;
  if (len >= 59) std::memcpy(b.data() + 51, mode8, 8);
  return b;
}

static void test_water_shortage_reports() {
  const auto state = parseOne(rxFrame(EVT_STATE, {0x0C, 0, 0, 0}));
  TEST_ASSERT_EQUAL(int(NKind::State), int(state.kind));
  TEST_ASSERT_EQUAL_HEX8(ST_NO_WATER, state.u8);
  TEST_ASSERT_EQUAL(int(StateClass::Fault), int(classifyState(state.u8)));
  auto body = infoBody("91327856");
  body[33] = 0;
  TEST_ASSERT_EQUAL(int(NKind::Info), int(parseOne(rxFrame(EVT_INFO, body)).kind));
  TEST_ASSERT_EQUAL(int(Tri::No), int(decodeInfo(body.data(), body.size()).waterOk));
  body[33] = 1;
  TEST_ASSERT_EQUAL(int(Tri::Yes), int(decodeInfo(body.data(), body.size()).waterOk));
}

static void test_info_easy_mode_and_masking() {
  auto body = infoBody("91327856");
  Notification n = parseOne(rxFrame(EVT_INFO, body));
  TEST_ASSERT_EQUAL(int(NKind::Info), int(n.kind));
  MachineInfo mi = decodeInfo(body.data(), body.size());
  TEST_ASSERT_TRUE(mi.valid);
  TEST_ASSERT_EQUAL(int(Mode::Easy), int(mi.mode));
  TEST_ASSERT_EQUAL(int(Tri::Yes), int(mi.waterOk));
  TEST_ASSERT_EQUAL(53, mi.grinderDial);
  TEST_ASSERT_EQUAL_STRING("V12.0D.500", mi.firmware);
  TEST_ASSERT_EQUAL_STRING("J15***000", mi.serialMasked);
  TEST_ASSERT_NULL(std::strstr(mi.serialMasked, "ABC123"));
  maskInfoSerialInPlace(body.data(), body.size());
  TEST_ASSERT_EQUAL(0, std::memcmp(body.data(), "*************", 13));
}

static void test_info_other_modes() {
  auto body = infoBody("00000000");
  TEST_ASSERT_EQUAL(int(Mode::Pro), int(decodeInfo(body.data(), body.size()).mode));
  body = infoBody("\x01\x02\x03\x04\x05\x06\x07\x08");
  TEST_ASSERT_EQUAL(int(Mode::Unknown), int(decodeInfo(body.data(), body.size()).mode));
  // 58-byte payload -> Unknown (never "Pro" by default), InfoShort kind
  body = infoBody("91327856", 58);
  MachineInfo mi = decodeInfo(body.data(), body.size());
  TEST_ASSERT_FALSE(mi.valid);
  TEST_ASSERT_EQUAL(int(Mode::Unknown), int(mi.mode));
  TEST_ASSERT_EQUAL(int(Tri::Unknown), int(mi.waterOk));
  TEST_ASSERT_EQUAL(int(NKind::InfoShort), int(parseOne(rxFrame(EVT_INFO, body)).kind));
  // tap feed -> water flag ignored
  body = infoBody("91327856");
  body[36] = 1; body[33] = 0;
  TEST_ASSERT_EQUAL(int(Tri::Unknown), int(decodeInfo(body.data(), body.size()).waterOk));
}

// Real 40521 answer from the owner's machine (V12.0D.500, 2026-11-23; serial already masked in
// the log): model is six 0xFF filler bytes, mode is the packed Easy code 91 32 78 56.
static void test_info_real_frame_blank_model_packed_mode() {
  const auto f = hx("580207499e4b000000c12a2a2a2a2a2a2a2a2a2a2a2a2affffffffffff5631322e30442e3530308076c447010001005d0fdc01010a3c03"
                    "00004006574391327856da020000e80300007168");
  std::vector<uint8_t> body(f.begin() + 10, f.end() - 2);
  TEST_ASSERT_EQUAL(63, body.size());
  MachineInfo mi = decodeInfo(body.data(), body.size());
  TEST_ASSERT_TRUE(mi.valid);
  TEST_ASSERT_EQUAL_STRING("", mi.model);  // was "??????" on the home screen
  TEST_ASSERT_NULL(std::strchr(mi.model, '?'));
  TEST_ASSERT_EQUAL_STRING("V12.0D.500", mi.firmware);
  TEST_ASSERT_EQUAL(int(Mode::Easy), int(mi.mode));
  TEST_ASSERT_EQUAL(int(Tri::Yes), int(mi.waterOk));
  TEST_ASSERT_FALSE(mi.tapFeed);
  // a non-printable byte inside a text field is dropped, never shown as '?'
  body[13] = 'J'; body[14] = 0x07; body[15] = '1'; body[16] = 0xFF;
  TEST_ASSERT_EQUAL_STRING("J1", decodeInfo(body.data(), body.size()).model);
}

static void test_binary_mode_event_separate_decoder() {
  auto v = hx(V_PACKED_MODE_WATER);
  size_t off = 0;
  RxFrame f;
  nextRxFrame(v.data(), v.size(), off, f);
  TEST_ASSERT_EQUAL(int(NKind::ModeEvent), int(parseNotification(f).kind));
  TEST_ASSERT_EQUAL(int(Mode::Easy), int(decodeModeEvent(f.body, f.bodyLen)));
  // The binary event bytes are NOT a valid info blob.
  TEST_ASSERT_FALSE(decodeInfo(f.body, f.bodyLen).valid);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_states_and_acks);
  RUN_TEST(test_weights_crc_recomputed);
  RUN_TEST(test_scale_sanity_filter);
  RUN_TEST(test_events_and_pour_index);
  RUN_TEST(test_water_shortage_reports);
  RUN_TEST(test_info_easy_mode_and_masking);
  RUN_TEST(test_info_other_modes);
  RUN_TEST(test_binary_mode_event_separate_decoder);
  RUN_TEST(test_info_real_frame_blank_model_packed_mode);
  return UNITY_END();
}
