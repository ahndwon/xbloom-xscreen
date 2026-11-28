#include <unity.h>

#include "net/ota_flash_pacing.h"

namespace {

constexpr int kOk = 0;
constexpr int kTimeout = -1;
constexpr int kFlashError = -2;

struct Panel {
  unsigned restarts = 0;
  bool token = false;

  bool vsync() {
    TEST_ASSERT_FALSE(token);
    ++restarts;
    token = true;
    return true;
  }
};

void test_fresh_vsync_per_chunk_and_recovery_after_write() {
  Panel panel;
  const uint8_t image[2200]{};
  unsigned writes = 0;
  size_t consumed = 0;
  const int result = otaflash::program(
      32, image, sizeof image, kOk, kTimeout, [&] { return panel.vsync(); },
      [&](size_t offset, const void* data, size_t count) {
        TEST_ASSERT_TRUE(panel.token);
        panel.token = false;
        TEST_ASSERT_EQUAL_UINT(writes + 1, panel.restarts);
        TEST_ASSERT_EQUAL_UINT(32 + consumed, offset);
        TEST_ASSERT_EQUAL_PTR(image + consumed, data);
        TEST_ASSERT_EQUAL_UINT(writes < 2 ? 1024 : 152, count);
        consumed += count;
        ++writes;
        return kOk;
      });
  TEST_ASSERT_EQUAL_INT(kOk, result);
  TEST_ASSERT_EQUAL_UINT(sizeof image, consumed);
  TEST_ASSERT_EQUAL_UINT(3, writes);
  panel.vsync();
  TEST_ASSERT_EQUAL_UINT(writes + 1, panel.restarts);
}

void test_timeout_after_one_chunk_never_programs_without_vsync() {
  const uint8_t image[2048]{};
  unsigned waits = 0;
  unsigned writes = 0;
  const int result = otaflash::program(
      0, image, sizeof image, kOk, kTimeout, [&] { return ++waits == 1; },
      [&](size_t, const void*, size_t) { ++writes; return kOk; });
  TEST_ASSERT_EQUAL_INT(kTimeout, result);
  TEST_ASSERT_EQUAL_UINT(2, waits);
  TEST_ASSERT_EQUAL_UINT(1, writes);
}

void test_flash_error_stops_future_chunks() {
  const uint8_t image[2048]{};
  unsigned waits = 0;
  unsigned writes = 0;
  const int result = otaflash::program(
      0, image, sizeof image, kOk, kTimeout, [&] { ++waits; return true; },
      [&](size_t, const void*, size_t) { ++writes; return kFlashError; });
  TEST_ASSERT_EQUAL_INT(kFlashError, result);
  TEST_ASSERT_EQUAL_UINT(1, waits);
  TEST_ASSERT_EQUAL_UINT(1, writes);
}

void test_empty_write_needs_no_token() {
  const int result = otaflash::program(
      0, nullptr, 0, kOk, kTimeout, [] { TEST_FAIL(); return false; },
      [](size_t, const void*, size_t) { TEST_FAIL(); return kFlashError; });
  TEST_ASSERT_EQUAL_INT(kOk, result);
}

void test_batches_fragmented_network_reads() {
  struct Reader {
    int next = 1;
    int read(uint8_t* out, size_t count) {
      TEST_ASSERT_GREATER_THAN_UINT(0, count);
      if (next == 7) return 0;
      *out = uint8_t(next++);
      return 1;
    }
  } reader;
  uint8_t out[4]{};
  const uint8_t expected[] = {1, 2, 3, 4, 5, 6};
  TEST_ASSERT_EQUAL_INT(4, otaflash::readBatch(reader, out, sizeof out));
  TEST_ASSERT_EQUAL_MEMORY(expected, out, 4);
  TEST_ASSERT_EQUAL_INT(2, otaflash::readBatch(reader, out, sizeof out));
  TEST_ASSERT_EQUAL_MEMORY(expected + 4, out, 2);
}

void test_batch_discards_partial_data_on_network_error() {
  struct Reader {
    bool first = true;
    int read(uint8_t* out, size_t) {
      if (!first) return -1;
      first = false;
      *out = 1;
      return 1;
    }
  } reader;
  uint8_t out[4]{};
  TEST_ASSERT_EQUAL_INT(-1, otaflash::readBatch(reader, out, sizeof out));
}

}  // namespace

void setUp() {}
void tearDown() {}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_fresh_vsync_per_chunk_and_recovery_after_write);
  RUN_TEST(test_timeout_after_one_chunk_never_programs_without_vsync);
  RUN_TEST(test_flash_error_stops_future_chunks);
  RUN_TEST(test_empty_write_needs_no_token);
  RUN_TEST(test_batches_fragmented_network_reads);
  RUN_TEST(test_batch_discards_partial_data_on_network_error);
  return UNITY_END();
}
