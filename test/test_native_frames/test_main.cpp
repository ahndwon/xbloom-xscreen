#include <cstdint>
#include <unity.h>

#include "../fixtures/test_util.h"
#include "../fixtures/vectors.h"
#include "xb_codes.h"
#include "xb_commands.h"
#include "xb_frame.h"

using namespace xb;

void setUp() {}
void tearDown() {}

static void test_command_vectors() {
  TxFrame f;
  buildHandshake(f);   TEST_ASSERT_EQUAL_STRING(V_A4, tohex(f).c_str());
  buildStatusQuery(f); TEST_ASSERT_EQUAL_STRING(V_STATUS_QUERY, tohex(f).c_str());
  buildInfoRequest(f); TEST_ASSERT_EQUAL_STRING(V_INFO_REQ, tohex(f).c_str());
  buildBypassDose(f, 16); TEST_ASSERT_EQUAL_STRING(V_A6_DOSE16, tohex(f).c_str());
  buildSetCup(f);      TEST_ASSERT_EQUAL_STRING(V_A8, tohex(f).c_str());
  buildCancel(f);      TEST_ASSERT_EQUAL_STRING(V_CANCEL, tohex(f).c_str());
  buildCancelAlt(f);
  TEST_ASSERT_EQUAL(16, f.len);
  TEST_ASSERT_EQUAL_HEX16(CMD_CANCEL, f.code());
  TEST_ASSERT_TRUE(txFrameWellFormed(f.bytes, f.len, nullptr));
}

static void test_build_parse_roundtrip_and_wellformed() {
  TxFrame f;
  const uint8_t body[] = {1, 2, 3};
  TEST_ASSERT_TRUE(buildFrame(0x1234, 1, body, 3, f));
  uint16_t code = 0;
  TEST_ASSERT_TRUE(txFrameWellFormed(f.bytes, f.len, &code));
  TEST_ASSERT_EQUAL_HEX16(0x1234, code);
  f.bytes[10] ^= 1;  // corrupt body -> CRC fails
  TEST_ASSERT_FALSE(txFrameWellFormed(f.bytes, f.len, nullptr));
  uint8_t big[300] = {0};
  TEST_ASSERT_FALSE(buildFrame(0x1234, 1, big, sizeof big, f));
}

static void test_rx_single_and_status() {
  auto v = hx(V_ST_ARMED);
  size_t off = 0;
  RxFrame fr;
  TEST_ASSERT_EQUAL(int(RxResult::Ok), int(nextRxFrame(v.data(), v.size(), off, fr)));
  TEST_ASSERT_EQUAL_HEX16(EVT_STATE, fr.code);
  TEST_ASSERT_EQUAL(4, fr.bodyLen);
  TEST_ASSERT_EQUAL_HEX8(0x1F, fr.body[0]);
  TEST_ASSERT_EQUAL(int(RxResult::End), int(nextRxFrame(v.data(), v.size(), off, fr)));
}

static void test_rx_packed_two_frames() {
  auto v = hx(V_PACKED_MODE_WATER);
  size_t off = 0;
  RxFrame fr;
  TEST_ASSERT_EQUAL(int(RxResult::Ok), int(nextRxFrame(v.data(), v.size(), off, fr)));
  TEST_ASSERT_EQUAL_HEX16(EVT_MODE, fr.code);
  TEST_ASSERT_EQUAL(int(RxResult::Ok), int(nextRxFrame(v.data(), v.size(), off, fr)));
  TEST_ASSERT_EQUAL_HEX16(EVT_WATER, fr.code);
  TEST_ASSERT_EQUAL(int(RxResult::End), int(nextRxFrame(v.data(), v.size(), off, fr)));
}

static void test_rx_rejections() {
  RxFrame fr;
  size_t off = 0;
  auto z = hx(V_WATER_256_ZCRC);  // zero CRC from the python tests -> rejected
  TEST_ASSERT_EQUAL(int(RxResult::BadCrc), int(nextRxFrame(z.data(), z.size(), off, fr)));
  auto v = hx(V_ST_IDLE);
  // truncated at MTU-3: LEN larger than the bytes received
  off = 0;
  TEST_ASSERT_EQUAL(int(RxResult::Truncated), int(nextRxFrame(v.data(), v.size() - 3, off, fr)));
  // bad header
  auto b = v; b[1] = 0x01; off = 0;
  TEST_ASSERT_EQUAL(int(RxResult::BadHeader), int(nextRxFrame(b.data(), b.size(), off, fr)));
  // non-C1 status byte with a valid CRC: a receipt carrying a status, not corruption
  b = v; b[9] = 0xC2; off = 0;
  {
    const uint16_t crc = crc16Kermit(b.data(), b.size() - 2);
    b[b.size() - 2] = uint8_t(crc); b[b.size() - 1] = uint8_t(crc >> 8);
  }
  TEST_ASSERT_EQUAL(int(RxResult::Ok), int(nextRxFrame(b.data(), b.size(), off, fr)));
  TEST_ASSERT_EQUAL_HEX8(0xC2, fr.status);
  // ...but with the old CRC it is rejected
  b = v; b[9] = 0xC2; off = 0;
  TEST_ASSERT_EQUAL(int(RxResult::BadCrc), int(nextRxFrame(b.data(), b.size(), off, fr)));
  // LEN too small
  b = v; b[5] = 0x05; off = 0;
  TEST_ASSERT_EQUAL(int(RxResult::BadLength), int(nextRxFrame(b.data(), b.size(), off, fr)));
}

static void test_rx_corrupt_len_in_first_of_two() {
  auto v = hx(V_PACKED_MODE_WATER);
  v[5] = 0x11;  // first frame claims 17 bytes: CRC mismatch -> stop walking, second not guessed
  size_t off = 0;
  RxFrame fr;
  RxResult r = nextRxFrame(v.data(), v.size(), off, fr);
  TEST_ASSERT_TRUE(r != RxResult::Ok);
  TEST_ASSERT_EQUAL(0, off);
}

static void test_rx_16bit_dispatch() {
  // 0x9E4B water vs 0x1F4B "awake": same low byte, different codes.
  auto w = rxFrame(EVT_WATER, f32le(1000.0f));
  auto a = rxFrame(EVT_AWAKE, {});
  size_t off = 0;
  RxFrame fr;
  nextRxFrame(w.data(), w.size(), off, fr);
  TEST_ASSERT_EQUAL_HEX16(0x9E4B, fr.code);
  off = 0;
  nextRxFrame(a.data(), a.size(), off, fr);
  TEST_ASSERT_EQUAL_HEX16(0x1F4B, fr.code);
}

static void test_build_frame_boundaries_and_args() {
  static uint8_t body[kMaxTxFrame] = {0};
  TxFrame f;
  const size_t maxBody = kMaxTxFrame - kFrameOverhead;
  TEST_ASSERT_TRUE(buildFrame(0x1234, 1, body, maxBody, f));          // exact fit
  TEST_ASSERT_EQUAL(kMaxTxFrame, f.len);
  TEST_ASSERT_TRUE(txFrameWellFormed(f.bytes, f.len, nullptr));
  TEST_ASSERT_FALSE(buildFrame(0x1234, 1, body, maxBody + 1, f));     // one over
  TEST_ASSERT_EQUAL(0, f.len);
  TEST_ASSERT_FALSE(buildFrame(0x1234, 1, body, SIZE_MAX, f));        // would wrap n + overhead
  TEST_ASSERT_FALSE(buildFrame(0x1234, 1, body, SIZE_MAX - kFrameOverhead + 1, f));
  TEST_ASSERT_FALSE(buildFrame(0x1234, 1, nullptr, 4, f));            // null body, n > 0
  TEST_ASSERT_TRUE(buildFrame(0x1234, 1, nullptr, 0, f));             // empty body is fine
  TEST_ASSERT_EQUAL(kFrameOverhead, f.len);
  TEST_ASSERT_FALSE(buildFrame(0x1234, 3, body, 1, f));               // bad frame type
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_command_vectors);
  RUN_TEST(test_build_parse_roundtrip_and_wellformed);
  RUN_TEST(test_rx_single_and_status);
  RUN_TEST(test_rx_packed_two_frames);
  RUN_TEST(test_rx_rejections);
  RUN_TEST(test_rx_corrupt_len_in_first_of_two);
  RUN_TEST(test_rx_16bit_dispatch);
  RUN_TEST(test_build_frame_boundaries_and_args);
  return UNITY_END();
}
