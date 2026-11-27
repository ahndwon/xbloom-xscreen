#include "xb_notify.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "xb_codes.h"

namespace xb {

const char* stateName(uint8_t s) {
  switch (s) {
    case ST_IDLE_PRO: return "IDLE";
    case ST_STANDBY: return "STANDBY";
    case ST_NO_WATER: return "NO WATER";
    case ST_NO_BEANS: return "NO BEANS";
    case ST_BREWING_10:
    case ST_BREWING_23:
    case ST_BREWING_3B: return "BREWING";
    case ST_LOADING: return "LOADING";
    case ST_AWAIT_CONFIRM: return "CONFIRM";
    case ST_ARMED: return "ARMED";
    case ST_PREBREW: return "PRE-BREW";
    case ST_STARTING: return "STARTING";
    case ST_READY_DONE: return "READY";
    case ST_SLOTS_SAVED: return "SAVED";
    case ST_IDLE_EASY: return "IDLE";
    case ST_SLOTS_SAVING: return "SAVING";
    default: return nullptr;
  }
}

bool plausibleGrams(float g) { return std::isfinite(g) && g >= 0.0f && g <= 2000.0f; }

static bool isOurCommand(uint16_t c) {
  return c == CMD_HANDSHAKE || c == CMD_STATUS_QUERY || c == CMD_BYPASS_DOSE || c == CMD_SET_CUP ||
         c == CMD_POURS_GRIND || c == CMD_POURS_NO_GRIND || c == CMD_TEA_UPLOAD || c == CMD_CANCEL;
}

Notification parseNotification(const RxFrame& f) {
  Notification n;
  n.code = f.code;
  if (f.bodyLen >= 1) n.u8 = f.body[0];
  if (f.bodyLen >= 4) n.u32 = rdU32(f.body);
  switch (f.code) {
    case EVT_STATE:
      n.kind = f.bodyLen >= 1 ? NKind::State : NKind::Unknown;
      return n;
    case EVT_WATER:
      if (f.bodyLen < 4) { n.kind = NKind::Unknown; return n; }
      n.value = rdF32(f.body) / 1000.0f;  // milligrams -> grams
      n.kind = plausibleGrams(n.value) ? NKind::Water : NKind::Ignored;
      return n;
    case EVT_CUP:
      if (f.bodyLen < 4) { n.kind = NKind::Unknown; return n; }
      n.value = rdF32(f.body);
      n.kind = plausibleGrams(n.value) ? NKind::Cup : NKind::Ignored;
      return n;
    case EVT_INFO:  // same code as our request: an empty body is the ACK echo
      n.kind = f.bodyLen == 0 ? NKind::Ack : (f.bodyLen >= kInfoMinPayload ? NKind::Info : NKind::InfoShort);
      return n;
    case EVT_MODE: n.kind = NKind::ModeEvent; return n;
    case EVT_BREW_START: n.kind = NKind::BrewStart; return n;
    case EVT_GEAR_POS: n.kind = NKind::GearPos; return n;
    case EVT_HEATER_START: n.kind = NKind::HeaterStart; return n;
    case EVT_GRINDER_STOP: n.kind = NKind::GrinderStop; return n;
    case EVT_POUR_START: n.kind = f.bodyLen >= 1 ? NKind::PourStart : NKind::Unknown; return n;
    case EVT_BYPASS: n.kind = NKind::Bypass; return n;
    case EVT_BREWER_STOP: n.kind = NKind::BrewerStop; return n;
    case EVT_ENJOY_A:
    case EVT_ENJOY_B: n.kind = NKind::Enjoy; return n;
    case EVT_PAUSED: n.kind = NKind::Paused; return n;
    case EVT_RESUMED: n.kind = NKind::Resumed; return n;
    case EVT_WATER_LOW: n.kind = NKind::WaterLow; return n;
    case EVT_ERR_IDLING: n.kind = NKind::ErrIdling; return n;
    case EVT_ERR_GEAR: n.kind = NKind::ErrGear; return n;
    case EVT_ERR_DOSE_WATER: n.kind = NKind::ErrDoseWater; return n;
    case EVT_SLEEPING: n.kind = NKind::Sleeping; return n;
    case EVT_AWAKE: n.kind = NKind::Awake; return n;
    default:
      n.kind = isOurCommand(f.code) ? NKind::Ack : NKind::Unknown;
      return n;
  }
}

// Info text fields are fixed-width and padded with 0x00 or 0xFF (an unset model is six 0xFF
// bytes on V12.0D.500, which used to show as "??????" on the home screen). Padding ends the
// field; any other non-printable byte is dropped, never shown as '?'.
static void copyAscii(char* dst, size_t cap, const uint8_t* src, size_t n) {
  size_t o = 0;
  for (size_t i = 0; i < n && o + 1 < cap; ++i) {
    const uint8_t c = src[i];
    if (c == 0 || c == 0xFF) break;
    if (c >= 0x20 && c < 0x7F) dst[o++] = char(c);
  }
  while (o > 0 && dst[o - 1] == ' ') --o;
  dst[o] = '\0';
}

MachineInfo decodeInfo(const uint8_t* body, size_t n) {
  MachineInfo mi;
  if (!body || n < kInfoMinPayload) return mi;  // valid=false, mode Unknown, water Unknown
  // Serial 0..12: masked at decode time; the raw serial never leaves this function.
  char serial[14];
  copyAscii(serial, sizeof serial, body, 13);
  const size_t sl = std::strlen(serial);
  if (sl >= 6) {
    std::snprintf(mi.serialMasked, sizeof mi.serialMasked, "%.3s***%s", serial, serial + sl - 3);
  } else {
    std::snprintf(mi.serialMasked, sizeof mi.serialMasked, "***");
  }
  std::memset(serial, 0, sizeof serial);
  copyAscii(mi.model, sizeof mi.model, body + 13, 6);
  copyAscii(mi.firmware, sizeof mi.firmware, body + 19, 10);
  mi.tapFeed = body[36] == 1;
  mi.waterOk = mi.tapFeed ? Tri::Unknown : (body[33] == 1 ? Tri::Yes : (body[33] == 0 ? Tri::No : Tri::Unknown));
  int dial = int(body[37]) - 30;
  mi.grinderDial = dial < 1 ? 1 : dial;
  mi.tempUnit = body[40];
  mi.weightUnit = body[41];
  // Mode: eight ASCII characters at 51..58; "91327856" -> Easy; other printable -> Pro;
  // non-printable -> Unknown.
  // V12.0D.500 sends the mode code as four packed bytes instead (91 32 78 56 = Easy, captured on
  // the owner's machine 2026-11-23). The packed Pro form is not captured yet: stays Unknown.
  static const uint8_t kEasyPacked[4] = {0x91, 0x32, 0x78, 0x56};
  bool printable = true;
  for (size_t i = 51; i < 59; ++i)
    if (body[i] < 0x20 || body[i] >= 0x7F) printable = false;
  if (!printable && std::memcmp(body + 51, kEasyPacked, 4) == 0) mi.mode = Mode::Easy;
  else if (!printable) mi.mode = Mode::Unknown;
  else if (std::memcmp(body + 51, "91327856", 8) == 0) mi.mode = Mode::Easy;
  else mi.mode = Mode::Pro;
  mi.valid = true;
  return mi;
}

void maskInfoSerialInPlace(uint8_t* body, size_t n) {
  for (size_t i = 0; i < n && i < 13; ++i) body[i] = '*';
}

Mode decodeModeEvent(const uint8_t* body, size_t n) {
  if (!body || n < 4) return Mode::Unknown;
  static const uint8_t easy[4] = {0x91, 0x32, 0x78, 0x56};
  static const uint8_t pro[4] = {0, 0, 0, 0};
  if (std::memcmp(body, easy, 4) == 0) return Mode::Easy;
  if (std::memcmp(body, pro, 4) == 0) return Mode::Pro;
  return Mode::Unknown;
}

}  // namespace xb
