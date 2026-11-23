// xb_notify.h — decode of machine->host frames (PLAN.md §4.6) and the machine info blob (§4.8).
// Port of xbloom-ble telemetry.py parse_notification / _decode_scale_grams (MIT), dispatching on
// the full 16-bit code (not the low byte), plus the documented info-blob layout.
#pragma once
#include <cstddef>
#include <cstdint>

#include "xb_frame.h"

namespace xb {

enum class NKind : uint8_t {
  Ack,          // echo of a command we sent (empty body)
  State,        // u8 state
  Water,        // grams (converted from milligrams)
  Cup,          // grams
  Info,         // info blob (decode with decodeInfo)
  InfoShort,    // 40521 with a body that is too short -> Unknown
  ModeEvent,    // 11518, 4 binary bytes
  BrewStart,
  GearPos,
  HeaterStart,
  GrinderStop,
  PourStart,    // index (zero-based)
  Bypass,
  BrewerStop,
  Enjoy,
  Paused,
  Resumed,
  WaterLow,
  ErrIdling,
  ErrGear,
  ErrDoseWater,
  Sleeping,
  Awake,
  Ignored,      // weight outside the sanity filter, etc.
  Unknown,
};

struct Notification {
  NKind kind = NKind::Unknown;
  uint16_t code = 0;
  uint8_t u8 = 0;        // state byte, pour index, gear position (low byte)
  float value = 0;       // grams for Water/Cup
  uint32_t u32 = 0;      // raw first u32 of body (mode event, gear)
};

Notification parseNotification(const RxFrame& f);

// Scale sanity filter: NaN, < 0 or > 2000 g -> ignore.
bool plausibleGrams(float g);

// ---- info blob ----
constexpr size_t kInfoMinPayload = 59;

enum class Mode : uint8_t { Unknown, Pro, Easy };
enum class Tri : uint8_t { Unknown, No, Yes };

struct MachineInfo {
  bool valid = false;
  char serialMasked[16] = {0};   // e.g. "J15***456"; raw serial never stored
  char model[8] = {0};
  char firmware[12] = {0};
  Tri waterOk = Tri::Unknown;    // Unknown when tap-fed
  bool tapFeed = false;
  int grinderDial = 0;           // raw - 30, min 1
  uint8_t tempUnit = 0, weightUnit = 0;
  Mode mode = Mode::Unknown;
};

// Decodes the body after C1. A payload shorter than 59 bytes yields valid=false, mode Unknown.
MachineInfo decodeInfo(const uint8_t* body, size_t n);
// Masks bytes 0..12 of an info body in place (for the raw-frame debug ring).
void maskInfoSerialInPlace(uint8_t* body, size_t n);
// Mode event 11518: 91 32 78 56 -> Easy, 00 00 00 00 -> Pro, else Unknown.
Mode decodeModeEvent(const uint8_t* body, size_t n);

}  // namespace xb
