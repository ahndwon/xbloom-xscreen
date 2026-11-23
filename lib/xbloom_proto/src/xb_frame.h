// xb_frame.h — CRC-16/KERMIT, frame builder and receive-side frame splitter (PLAN.md §4.2).
//
//   host->machine:  58 01 FN | CODE(u16 LE) | LEN(u32 LE, whole frame incl. CRC) | 01 | BODY | CRC16(LE)
//   machine->host:  58 02 07 | CODE(u16 LE) | LEN(u32 LE)                         | C1 | BODY | CRC16(LE)
//
// Port of xbloom-ble protocol.py crc16_kermit / xbloom_frame (MIT, (c) 2026 Janczykkkko),
// generalised to the 16-bit code / 32-bit length view.
#pragma once
#include <cstddef>
#include <cstdint>

namespace xb {

uint16_t crc16Kermit(const uint8_t* data, size_t n);

constexpr size_t kFrameOverhead = 12;   // 3 hdr + 2 code + 4 len + 1 marker + 2 crc
constexpr size_t kMaxBlobSegmentBytes = 255;
// Largest frame we ever build: pours blob = 1 len + 255 segments + grind + ratio.
constexpr size_t kMaxTxFrame = kFrameOverhead + 1 + kMaxBlobSegmentBytes + 2;  // 270
constexpr size_t kMinUsableMtu = 78;    // 75-byte info frame + 3 ATT bytes (§4.1)
constexpr size_t kMaxNotification = 514;  // MTU 517 - 3

struct TxFrame {
  uint8_t bytes[kMaxTxFrame];
  size_t len = 0;
  uint16_t code() const { return len >= 5 ? uint16_t(bytes[3] | (bytes[4] << 8)) : 0; }
};

// Builds a host->machine frame. fn = 1 (type 1) or 2 (type 2). Returns false if it does not fit.
bool buildFrame(uint16_t code, uint8_t fn, const uint8_t* body, size_t n, TxFrame& out);

// Structural check of an outbound frame (header, LEN, CRC). Used by the TX gate so that the
// code it checks is the code that is actually on the wire.
bool txFrameWellFormed(const uint8_t* b, size_t n, uint16_t* codeOut);

struct RxFrame {
  uint16_t code = 0;
  const uint8_t* body = nullptr;  // bytes after the status byte
  size_t bodyLen = 0;
  uint8_t status = 0xC1;          // byte 9: 0xC1 normally; receipts may carry another status
};

// BadStatus is kept for ABI/test compatibility but no longer returned: a CRC-valid frame whose
// byte 9 is not 0xC1 is a command receipt carrying a status (XBRW protocol.ts parseNotification
// treats it as data, e.g. refusals on 11510/40526), not corruption.
enum class RxResult : uint8_t { Ok, End, BadHeader, BadLength, Truncated, BadStatus, BadCrc };

// Walks one notification value. Returns Ok and advances `off` for each valid frame; End when
// the notification is consumed; any other result means the rest of the notification is
// garbage and must not be walked further (§4.2 b).
RxResult nextRxFrame(const uint8_t* data, size_t len, size_t& off, RxFrame& out);

inline uint32_t rdU32(const uint8_t* p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
float rdF32(const uint8_t* p);
void wrF32(uint8_t* p, float f);
inline void wrU32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); p[2] = uint8_t(v >> 16); p[3] = uint8_t(v >> 24);
}

}  // namespace xb
