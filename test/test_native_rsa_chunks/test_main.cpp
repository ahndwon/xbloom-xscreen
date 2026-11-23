// RSA chunking with a fake (reversible) block cipher: lengths, boundaries, order, single Base64,
// quoted wire form. The real RSA interoperability round-trip runs on the device
// (test/test_embedded_rsa) because it needs mbedTLS.
#include <unity.h>

#include <cstring>
#include <string>

#include "xc_crypto.h"

using namespace xc;

void setUp() {}
void tearDown() {}

// Fake: block = [len][index][chunk bytes...][padding 0xAA] — reversible, order-revealing.
static int g_calls = 0;
static bool fakeEnc(void*, const uint8_t* in, size_t n, uint8_t out[kRsaBlock]) {
  if (n == 0 || n > kRsaChunk) return false;
  out[0] = uint8_t(n);
  out[1] = uint8_t(g_calls++);
  for (size_t i = 0; i < kRsaBlock - 2; ++i) out[2 + i] = i < n ? in[i] : 0xAA;
  return true;
}
static std::string fakeDecrypt(const std::string& b64) {
  std::string raw, plain;
  TEST_ASSERT_TRUE(base64Decode(b64.data(), b64.size(), raw));
  TEST_ASSERT_EQUAL(0, raw.size() % kRsaBlock);
  for (size_t b = 0; b * kRsaBlock < raw.size(); ++b) {
    const uint8_t* blk = reinterpret_cast<const uint8_t*>(raw.data()) + b * kRsaBlock;
    TEST_ASSERT_EQUAL(b, blk[1]);  // block order
    plain.append(reinterpret_cast<const char*>(blk + 2), blk[0]);
  }
  return plain;
}

static std::string payload(size_t n) {
  std::string s;
  for (size_t i = 0; i < n; ++i) s += char('a' + i % 26);
  return s;
}

static void test_base64_vectors() {
  const uint8_t f[] = {'f', 'o', 'o', 'b', 'a', 'r'};
  TEST_ASSERT_EQUAL_STRING("", base64Encode(f, 0).c_str());
  TEST_ASSERT_EQUAL_STRING("Zg==", base64Encode(f, 1).c_str());
  TEST_ASSERT_EQUAL_STRING("Zm8=", base64Encode(f, 2).c_str());
  TEST_ASSERT_EQUAL_STRING("Zm9vYmFy", base64Encode(f, 6).c_str());
  std::string d;
  TEST_ASSERT_TRUE(base64Decode("Zm9vYmFy", 8, d));
  TEST_ASSERT_EQUAL_STRING("foobar", d.c_str());
  TEST_ASSERT_FALSE(base64Decode("Zm9v!mFy", 8, d));
  // the embedded public key decodes to a 162-byte SPKI DER
  TEST_ASSERT_TRUE(base64Decode(kRsaPublicKeyB64, strlen(kRsaPublicKeyB64), d));
  TEST_ASSERT_EQUAL(162, d.size());
}

static void test_chunk_boundaries() {
  for (size_t n : {1u, 116u, 117u, 118u, 234u, 235u, 300u}) {
    g_calls = 0;
    std::string p = payload(n), b64;
    TEST_ASSERT_TRUE(encryptChunked(reinterpret_cast<const uint8_t*>(p.data()), p.size(), fakeEnc, nullptr, b64));
    const size_t blocks = (n + 116) / 117;
    TEST_ASSERT_EQUAL(blocks, size_t(g_calls));
    std::string raw;
    base64Decode(b64.data(), b64.size(), raw);
    TEST_ASSERT_EQUAL(blocks * 128, raw.size());
    TEST_ASSERT_EQUAL_STRING(p.c_str(), fakeDecrypt(b64).c_str());
  }
}

static void test_multibyte_utf8_straddles_byte_117() {
  std::string p = payload(116) + "\xEC\xBB\xA4" + payload(10);  // 3-byte char at bytes 116..118
  std::string b64;
  g_calls = 0;
  TEST_ASSERT_TRUE(encryptChunked(reinterpret_cast<const uint8_t*>(p.data()), p.size(), fakeEnc, nullptr, b64));
  std::string raw;
  base64Decode(b64.data(), b64.size(), raw);
  TEST_ASSERT_EQUAL(117, uint8_t(raw[0]));               // cut on bytes, not code points
  TEST_ASSERT_EQUAL_STRING(p.c_str(), fakeDecrypt(b64).c_str());
}

static void test_failure_propagates() {
  std::string b64;
  TEST_ASSERT_FALSE(encryptChunked(reinterpret_cast<const uint8_t*>("x"), 1,
                                   [](void*, const uint8_t*, size_t, uint8_t*) { return false; }, nullptr, b64));
  TEST_ASSERT_TRUE(b64.empty());
}

static void test_wire_form_single_layer_quoted() {
  std::string b64 = "QUJD";
  std::string w = encryptedBodyForWire(b64);
  TEST_ASSERT_EQUAL_STRING("\"QUJD\"", w.c_str());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_base64_vectors);
  RUN_TEST(test_chunk_boundaries);
  RUN_TEST(test_multibyte_utf8_straddles_byte_117);
  RUN_TEST(test_failure_propagates);
  RUN_TEST(test_wire_form_single_layer_quoted);
  return UNITY_END();
}
