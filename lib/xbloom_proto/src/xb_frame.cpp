#include "xb_frame.h"

#include <cstring>

namespace xb {

uint16_t crc16Kermit(const uint8_t* data, size_t n) {
  // Reflected CCITT: poly 0x1021 reflected = 0x8408, init 0, no xorout.
  uint16_t crc = 0;
  for (size_t i = 0; i < n; ++i) {
    crc ^= data[i];
    for (int b = 0; b < 8; ++b) crc = (crc & 1) ? uint16_t((crc >> 1) ^ 0x8408) : uint16_t(crc >> 1);
  }
  return crc;
}

float rdF32(const uint8_t* p) {
  uint32_t v = rdU32(p);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}

void wrF32(uint8_t* p, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  wrU32(p, v);
}

bool buildFrame(uint16_t code, uint8_t fn, const uint8_t* body, size_t n, TxFrame& out) {
  // Check n against the remaining capacity before any addition (no unsigned wrap), and never
  // copy from a null body.
  if (n > kMaxTxFrame - kFrameOverhead || (n && !body) || (fn != 1 && fn != 2)) {
    out.len = 0;
    return false;
  }
  const size_t total = kFrameOverhead + n;
  uint8_t* b = out.bytes;
  b[0] = 0x58; b[1] = 0x01; b[2] = fn;
  b[3] = uint8_t(code); b[4] = uint8_t(code >> 8);
  wrU32(b + 5, uint32_t(total));
  b[9] = 0x01;
  if (n) std::memcpy(b + 10, body, n);
  const uint16_t crc = crc16Kermit(b, total - 2);
  b[total - 2] = uint8_t(crc);
  b[total - 1] = uint8_t(crc >> 8);
  out.len = total;
  return true;
}

bool txFrameWellFormed(const uint8_t* b, size_t n, uint16_t* codeOut) {
  if (!b || n < kFrameOverhead || n > kMaxTxFrame) return false;
  if (b[0] != 0x58 || b[1] != 0x01 || (b[2] != 1 && b[2] != 2) || b[9] != 0x01) return false;
  if (rdU32(b + 5) != n) return false;
  const uint16_t crc = crc16Kermit(b, n - 2);
  if (b[n - 2] != uint8_t(crc) || b[n - 1] != uint8_t(crc >> 8)) return false;
  if (codeOut) *codeOut = uint16_t(b[3] | (b[4] << 8));
  return true;
}

RxResult nextRxFrame(const uint8_t* data, size_t len, size_t& off, RxFrame& out) {
  if (off >= len) return RxResult::End;
  const size_t remaining = len - off;
  const uint8_t* p = data + off;
  if (remaining < 3 || p[0] != 0x58 || p[1] != 0x02 || p[2] != 0x07) return RxResult::BadHeader;
  if (remaining < kFrameOverhead) return RxResult::Truncated;
  const uint32_t flen = rdU32(p + 5);
  if (flen < kFrameOverhead) return RxResult::BadLength;
  if (flen > remaining) return RxResult::Truncated;  // e.g. cut at MTU-3: never parse short
  if (p[9] != 0xC1) return RxResult::BadStatus;
  const uint16_t crc = crc16Kermit(p, flen - 2);
  if (p[flen - 2] != uint8_t(crc) || p[flen - 1] != uint8_t(crc >> 8)) return RxResult::BadCrc;
  out.code = uint16_t(p[3] | (p[4] << 8));
  out.body = p + 10;
  out.bodyLen = flen - kFrameOverhead;
  off += flen;
  return RxResult::Ok;
}

}  // namespace xb
