#include "xc_crypto.h"

#ifndef XB_CLOUD_WIRE_VARIANT
#define XB_CLOUD_WIRE_VARIANT 0
#endif

namespace xc {

// From xbloom-ble cloud.py RSA_PUBLIC_KEY_B64 (public key; MIT).
const char kRsaPublicKeyB64[] =
    "MIGfMA0GCSqGSIb3DQEBAQUAA4GNADCBiQKBgQC4LF40GZ72SdhMyl765K/i4nY5"
    "CPcHz2Q1IKWKZ9S79xmK7G8pUhbVf4EZLvnNF1+9IvOFQUKV5Z7ZNNviqSpnql9"
    "tAT+8+J/He0R7pcirvVSxgdr2i9V/C/gmqAEZ5qVTzRnd3uWdFoKzPdEBxP0Ipor"
    "J1VBbCv90yBSOhVxO+QIDAQAB";

static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64Encode(const uint8_t* d, size_t n) {
  std::string s;
  s.reserve((n + 2) / 3 * 4);
  size_t i = 0;
  for (; i + 2 < n; i += 3) {
    const uint32_t v = (uint32_t(d[i]) << 16) | (uint32_t(d[i + 1]) << 8) | d[i + 2];
    s += kB64[(v >> 18) & 63]; s += kB64[(v >> 12) & 63]; s += kB64[(v >> 6) & 63]; s += kB64[v & 63];
  }
  if (i < n) {
    uint32_t v = uint32_t(d[i]) << 16;
    if (i + 1 < n) v |= uint32_t(d[i + 1]) << 8;
    s += kB64[(v >> 18) & 63];
    s += kB64[(v >> 12) & 63];
    s += (i + 1 < n) ? kB64[(v >> 6) & 63] : '=';
    s += '=';
  }
  return s;
}

static int b64val(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

bool base64Decode(const char* s, size_t n, std::string& out) {
  out.clear();
  uint32_t acc = 0;
  int bits = 0;
  for (size_t i = 0; i < n; ++i) {
    const char c = s[i];
    if (c == '=') break;
    if (c == '\n' || c == '\r' || c == ' ') continue;
    const int v = b64val(c);
    if (v < 0) return false;
    acc = (acc << 6) | uint32_t(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out += char((acc >> bits) & 0xFF);
    }
  }
  return true;
}

bool encryptChunked(const uint8_t* plain, size_t n, BlockEncryptFn fn, void* ctx, std::string& b64) {
  b64.clear();
  if (!fn || n == 0) return false;
  const size_t blocks = (n + kRsaChunk - 1) / kRsaChunk;
  std::string cipher;
  cipher.resize(blocks * kRsaBlock);
  for (size_t b = 0; b < blocks; ++b) {
    const size_t off = b * kRsaChunk;
    const size_t len = (n - off) < kRsaChunk ? (n - off) : kRsaChunk;
    if (!fn(ctx, plain + off, len, reinterpret_cast<uint8_t*>(&cipher[b * kRsaBlock]))) {
      secureZero(cipher);
      return false;
    }
  }
  b64 = base64Encode(reinterpret_cast<const uint8_t*>(cipher.data()), cipher.size());
  return true;
}

std::string encryptedBodyForWire(const std::string& b64) {
#if XB_CLOUD_WIRE_VARIANT == 1
  return b64;
#else
  return "\"" + b64 + "\"";  // Base64 has no characters that need JSON escaping
#endif
}

void secureZero(void* p, size_t n) {
  volatile uint8_t* v = static_cast<volatile uint8_t*>(p);
  while (n--) *v++ = 0;
}

void secureZero(std::string& s) {
  if (!s.empty()) secureZero(&s[0], s.size());
  s.clear();
}

}  // namespace xc
