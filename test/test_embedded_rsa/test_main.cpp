// RSA interoperability round-trip on the device (PLAN.md §5.2): the production code path
// (RsaEncryptor -> xc::encryptChunked -> mbedtls_pk_encrypt) encrypts a 300-byte compact JSON with
// a throwaway test public key; each 128-byte block is decrypted with mbedtls_pk_decrypt and the
// reassembled bytes must equal the input. The wire body must be one Base64 layer in one pair of quotes.
// The Base64 is also printed so tools/rsa_roundtrip.py can decrypt it on the host.
#include <Arduino.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/pk.h>
#include <unity.h>

#include <string>

#include "../../src/net/rsa.cpp"  // production code, compiled into the test image
#include "../fixtures/rsa_test_key.h"
#include "xc_crypto.h"

void setUp() {}
void tearDown() {}

static std::string payload300() {
  std::string s = "{\"interfaceVersion\":20240918,\"skey\":\"testskey\",\"note\":\"";
  while (s.size() < 290) s += "a\xEC\xBB\xA4";  // multibyte characters straddle chunk boundaries
  s += "\"}";
  return s;
}

static void test_roundtrip() {
  RsaEncryptor enc;
  TEST_ASSERT_TRUE(enc.loadPublicKeyPem(kTestRsaPublicPem));
  const std::string plain = payload300();
  std::string b64;
  TEST_ASSERT_TRUE(enc.encrypt(plain, b64));
  const std::string wire = xc::encryptedBodyForWire(b64);
  TEST_ASSERT_EQUAL('"', wire.front());
  TEST_ASSERT_EQUAL('"', wire.back());
  TEST_ASSERT_EQUAL(wire.size() - 1, wire.find('"', 1));  // exactly one pair of quotes
  std::string raw;
  TEST_ASSERT_TRUE(xc::base64Decode(b64.data(), b64.size(), raw));
  TEST_ASSERT_EQUAL(0, raw.size() % 128);
  TEST_ASSERT_EQUAL((plain.size() + 116) / 117 * 128, raw.size());

  mbedtls_pk_context pk;
  mbedtls_entropy_context ent;
  mbedtls_ctr_drbg_context drbg;
  mbedtls_pk_init(&pk);
  mbedtls_entropy_init(&ent);
  mbedtls_ctr_drbg_init(&drbg);
  TEST_ASSERT_EQUAL(0, mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &ent, nullptr, 0));
  TEST_ASSERT_EQUAL(0, mbedtls_pk_parse_key(&pk, reinterpret_cast<const unsigned char*>(kTestRsaPrivatePem),
                                            sizeof kTestRsaPrivatePem, nullptr, 0));
  std::string back;
  for (size_t off = 0; off < raw.size(); off += 128) {
    unsigned char out[128];
    size_t olen = 0;
    TEST_ASSERT_EQUAL(0, mbedtls_pk_decrypt(&pk, reinterpret_cast<const unsigned char*>(raw.data()) + off, 128, out,
                                            &olen, sizeof out, mbedtls_ctr_drbg_random, &drbg));
    back.append(reinterpret_cast<char*>(out), olen);
  }
  TEST_ASSERT_TRUE(back == plain);
  mbedtls_pk_free(&pk);
  mbedtls_ctr_drbg_free(&drbg);
  mbedtls_entropy_free(&ent);
  Serial.printf("RSA_ROUNDTRIP_B64 %s\n", b64.c_str());
}

static void test_production_key_parses() {
  RsaEncryptor enc;
  TEST_ASSERT_TRUE(enc.loadPublicKeyB64(xc::kRsaPublicKeyB64));
  std::string b64;
  TEST_ASSERT_TRUE(enc.encrypt("{}", b64));
  TEST_ASSERT_EQUAL(172, b64.size());  // one 128-byte block
}

void setup() {
  delay(2000);
  UNITY_BEGIN();
  RUN_TEST(test_roundtrip);
  RUN_TEST(test_production_key_parses);
  UNITY_END();
}
void loop() {}
