#include "rsa.h"

#include <string.h>

#include "xc_crypto.h"

RsaEncryptor::RsaEncryptor() {
  mbedtls_pk_init(&pk_);
  mbedtls_entropy_init(&ent_);  // ESP-IDF entropy source = hardware RNG (esp_random)
  mbedtls_ctr_drbg_init(&drbg_);
}

RsaEncryptor::~RsaEncryptor() {
  mbedtls_pk_free(&pk_);
  mbedtls_ctr_drbg_free(&drbg_);
  mbedtls_entropy_free(&ent_);
}

bool RsaEncryptor::seed() {
  if (seeded_) return true;
  static const char pers[] = "xbloom-screen-rsa";
  seeded_ = mbedtls_ctr_drbg_seed(&drbg_, mbedtls_entropy_func, &ent_, reinterpret_cast<const unsigned char*>(pers),
                                  sizeof pers - 1) == 0;
  return seeded_;
}

bool RsaEncryptor::loadPublicKeyB64(const char* b64) {
  std::string der;
  if (!xc::base64Decode(b64, strlen(b64), der)) return false;
  ready_ = mbedtls_pk_parse_public_key(&pk_, reinterpret_cast<const unsigned char*>(der.data()), der.size()) == 0;
  return ready_ && seed();
}

bool RsaEncryptor::loadPublicKeyPem(const char* pem) {
  ready_ = mbedtls_pk_parse_public_key(&pk_, reinterpret_cast<const unsigned char*>(pem), strlen(pem) + 1) == 0;
  return ready_ && seed();
}

bool RsaEncryptor::block(void* ctx, const uint8_t* in, size_t n, uint8_t out[128]) {
  auto* self = static_cast<RsaEncryptor*>(ctx);
  size_t olen = 0;
  // mbedtls_pk_encrypt: same signature in mbedTLS 2.x and 3.x; RSA default padding is PKCS#1 v1.5.
  const int rc = mbedtls_pk_encrypt(&self->pk_, in, n, out, &olen, 128, mbedtls_ctr_drbg_random, &self->drbg_);
  return rc == 0 && olen == 128;
}

bool RsaEncryptor::encrypt(const std::string& plain, std::string& b64) {
  if (!ready_) return false;
  return xc::encryptChunked(reinterpret_cast<const uint8_t*>(plain.data()), plain.size(), block, this, b64);
}
