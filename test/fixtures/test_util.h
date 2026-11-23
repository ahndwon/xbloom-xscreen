// Shared helpers for native tests.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "xb_frame.h"

inline std::vector<uint8_t> hx(const char* s) {
  std::vector<uint8_t> v;
  auto nib = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  int hi = -1;
  for (; *s; ++s) {
    int n = nib(*s);
    if (n < 0) continue;
    if (hi < 0) hi = n;
    else { v.push_back(uint8_t(hi << 4 | n)); hi = -1; }
  }
  return v;
}

inline std::string tohex(const uint8_t* b, size_t n) {
  static const char* d = "0123456789abcdef";
  std::string s;
  for (size_t i = 0; i < n; ++i) { s += d[b[i] >> 4]; s += d[b[i] & 15]; }
  return s;
}
inline std::string tohex(const xb::TxFrame& f) { return tohex(f.bytes, f.len); }

// Builds a machine->host frame with a correct CRC (synthesized fixtures).
inline std::vector<uint8_t> rxFrame(uint16_t code, const std::vector<uint8_t>& body) {
  std::vector<uint8_t> v = {0x58, 0x02, 0x07, uint8_t(code), uint8_t(code >> 8), 0, 0, 0, 0, 0xC1};
  v.insert(v.end(), body.begin(), body.end());
  const uint32_t total = uint32_t(v.size() + 2);
  v[5] = uint8_t(total); v[6] = uint8_t(total >> 8); v[7] = uint8_t(total >> 16); v[8] = uint8_t(total >> 24);
  const uint16_t c = xb::crc16Kermit(v.data(), v.size());
  v.push_back(uint8_t(c)); v.push_back(uint8_t(c >> 8));
  return v;
}

inline std::vector<uint8_t> f32le(float f) {
  uint8_t b[4];
  xb::wrF32(b, f);
  return {b[0], b[1], b[2], b[3]};
}
