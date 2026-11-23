// xb_blob.h — recipe pours blob (PLAN.md §4.4). Port of xbloom-ble protocol.py
// _pour_segments / build_41 (MIT, (c) 2026 Janczykkkko), with the plan's deviations:
// independent pattern / vibration bytes, ceiling ratio, overflow rejected instead of masked.
//
//   blob    = LEN(u8 = #segment bytes) | segments... | grind(u8) | ratio(u8)
//   segment = [ml, tempC, pattern, vib, negPause, 00, rpm, flow*10]   (8 bytes, ml <= 127)
//   lead    = [127, tempC, pattern, vib]                              (4 bytes, while ml > 127)
#pragma once
#include <cstddef>
#include <cstdint>

#include "xb_frame.h"
#include "xb_recipe.h"

namespace xb {

constexpr uint8_t kGrindOffWire = 0xFE;

// Ceiling of (10 * totalMl / dose); returns -1 when > 255 or dose == 0 (rejected, never clamped).
int ratioByteCeil(uint32_t totalMl, uint32_t doseG);
// Number of segment bytes the pours encode to.
size_t segmentBytesFor(const Pour* pours, size_t n);

enum class BlobErr : uint8_t { Ok, NoPours, TooLong, Ratio, Capacity };

// Writes the blob into out (without the frame's leading 01 marker). Grind byte = r.grind or
// 0xFE with the grinder off; rpm only in the first pour's 8-byte segment.
BlobErr encodeBlob(const Recipe& r, uint8_t* out, size_t cap, size_t& len);

// The four LOAD frames: A4, A6 (bypass 0, dose), A8 (110, 90), 41|44 blob. Nothing else.
struct LoadFrames {
  TxFrame frames[4];
  static constexpr size_t count = 4;
  size_t maxLen() const;
};
BlobErr buildLoadFrames(const Recipe& r, LoadFrames& out);

}  // namespace xb
