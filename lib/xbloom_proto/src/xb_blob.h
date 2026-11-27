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
constexpr uint8_t kTeaFirstPourByte = 120;  // tea segment 0, byte 6 (capture 0x78)

// Ceiling of (10 * totalMl / dose); returns -1 when > 255 or dose == 0 (rejected, never clamped).
int ratioByteCeil(uint32_t totalMl, uint32_t doseG);
// The ratio byte a recipe is sent with:
//  - coffee: ratioByteCeil (unchanged); above 25.5 with the grinder OFF it saturates at 255, as
//    XBRW protocol.ts ratioByte does (Math.min(..., 255)); with the grinder ON it stays -1
//    (rejected): XBRW found on hardware that a ratio byte below the real ratio makes the machine
//    skip grinding (protocol.ts ratioByte comment), so a saturated byte is unsafe there;
//  - tea: the official app's cloud grandWater x 10 (HomoLand xbloom-studio-brew tea suffix
//    "int(grand_water * 10)"; our ratioDisplayX10) when present, else ratioByteCeil of the pours;
//    above 255 it saturates: the 2026-10-16 tea capture (XBRW library/machine/__tests__/fixtures/
//    teaCapture.ts) carried ratio byte 255 for 270 ml / 5 g and brewed all three steeps.
int ratioByteFor(const Recipe& r);
constexpr bool isTea(const Recipe& r) { return r.cupType == 4; }
// Tea steep bytes 4..5 of a segment: [(-seconds % 60) & 0xFF, (minutes * 32) & 0xFF]. XBRW
// protocol.ts teaSteepBytes ("HomoLand's way"); stopwatch-confirmed on hardware 2026-09-01 (XBRW
// ble-protocol.md C11) and in the 2026-10-16 capture (45 s -> D3 00, 60 s -> 00 20, 90 s -> E2 20).
void teaSteepBytes(uint32_t seconds, uint8_t out[2]);
// Number of segment bytes the pours encode to.
size_t segmentBytesFor(const Pour* pours, size_t n);

enum class BlobErr : uint8_t { Ok, NoPours, TooLong, Ratio, Capacity };

// Writes the blob into out (without the frame's leading 01 marker). Grind byte = r.grind or
// 0xFE with the grinder off; rpm only in the first pour's 8-byte segment.
BlobErr encodeBlob(const Recipe& r, uint8_t* out, size_t cap, size_t& len);
// Tea blob for 4513: same segment shape, steep bytes instead of [negPause, 00], first pour's
// byte 6 = 120 (XBRW encodeTeaBlob grindRPM, HomoLand tea "rpm": 120, capture 0x78), then
// grind 0xFE (never grinds) and ratioByteFor. Byte-identical to the 2026-10-16 capture.
BlobErr encodeTeaBlob(const Recipe& r, uint8_t* out, size_t cap, size_t& len);

// The LOAD frames: A4, A6 (bypass, dose), A8 (110, 90), 41|44 blob. Nothing else.
// Tea: A4, A6 (no bypass, dose), 4513 tea blob; frames[2] is empty (len 0) and skipped: XBRW
// brewOnce sends no cup frame for tea, and that sequence brewed on hardware (capture above).
struct LoadFrames {
  TxFrame frames[4];
  static constexpr size_t count = 4;
  size_t maxLen() const;
};
BlobErr buildLoadFrames(const Recipe& r, LoadFrames& out);

}  // namespace xb
