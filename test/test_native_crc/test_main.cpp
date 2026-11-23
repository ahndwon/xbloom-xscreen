#include <unity.h>

#include "../fixtures/test_util.h"
#include "../fixtures/vectors.h"
#include "xb_frame.h"

void setUp() {}
void tearDown() {}

static void test_check_value() {
  const char* s = "123456789";
  TEST_ASSERT_EQUAL_HEX16(0x2189, xb::crc16Kermit(reinterpret_cast<const uint8_t*>(s), 9));
}

static void test_crc_of_captured_frames() {
  for (const char* h : {V_A4, V_CANCEL, V_ST_ARMED, V_ST_IDLE, V_ACK_A6}) {
    auto v = hx(h);
    const uint16_t c = xb::crc16Kermit(v.data(), v.size() - 2);
    TEST_ASSERT_EQUAL_HEX8(uint8_t(c), v[v.size() - 2]);
    TEST_ASSERT_EQUAL_HEX8(uint8_t(c >> 8), v[v.size() - 1]);
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_check_value);
  RUN_TEST(test_crc_of_captured_frames);
  return UNITY_END();
}
