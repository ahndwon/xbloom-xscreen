// xc_crypto.h — Base64 and the RSA chunking scheme of the xBloom cloud (PLAN.md §5.2).
// Port of xbloom-ble cloud.py rsa_encrypt / encrypt_form (MIT, (c) 2026 Janczykkkko).
//
// Plaintext (compact UTF-8 JSON) is cut into 117-byte chunks on BYTES (a multibyte character may
// straddle a boundary), each chunk is PKCS#1 v1.5 encrypted to a 128-byte block by an injected
// block cipher (mbedTLS on the device, a fake in native tests), the blocks are concatenated and
// Base64-encoded once. The request body is that Base64 as a JSON string (quoted).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace xc {

constexpr size_t kRsaBlock = 128;
constexpr size_t kRsaChunk = 117;

// Public RSA-1024 key of the xBloom app (SubjectPublicKeyInfo DER, base64). Public by nature.
extern const char kRsaPublicKeyB64[];

std::string base64Encode(const uint8_t* data, size_t n);
bool base64Decode(const char* s, size_t n, std::string& out);

// Encrypts one chunk (1..117 bytes) into exactly 128 bytes. Returns false on failure.
using BlockEncryptFn = bool (*)(void* ctx, const uint8_t* in, size_t n, uint8_t out[kRsaBlock]);

// Returns false if any block fails; `b64` then holds nothing usable.
bool encryptChunked(const uint8_t* plain, size_t n, BlockEncryptFn fn, void* ctx, std::string& b64);

// Wire form of an encrypted body: one Base64 layer inside one pair of JSON quotes (XBRW,
// live-verified). XB_CLOUD_WIRE_VARIANT=1 selects the raw (unquoted) form for bench diagnosis only.
std::string encryptedBodyForWire(const std::string& b64);

// Overwrites a buffer we own (portable stand-in for mbedtls_platform_zeroize).
void secureZero(void* p, size_t n);
void secureZero(std::string& s);

}  // namespace xc
