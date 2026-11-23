// rsa.h — mbedTLS RSA public-key block cipher for xc::encryptChunked (PLAN.md §5.2).
#pragma once
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/pk.h>

#include <string>

class RsaEncryptor {
 public:
  RsaEncryptor();
  ~RsaEncryptor();
  bool loadPublicKeyB64(const char* b64);       // SPKI DER, base64
  bool loadPublicKeyPem(const char* pem);       // tests
  // Production code path: chunk + encrypt + Base64 (xc::encryptChunked with mbedtls_pk_encrypt).
  bool encrypt(const std::string& plain, std::string& b64);
  static bool block(void* ctx, const uint8_t* in, size_t n, uint8_t out[128]);

 private:
  bool seed();
  mbedtls_pk_context pk_;
  mbedtls_entropy_context ent_;
  mbedtls_ctr_drbg_context drbg_;
  bool ready_ = false, seeded_ = false;
};
