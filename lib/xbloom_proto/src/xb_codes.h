// xb_codes.h — 16-bit xBloom Studio BLE command / event codes we use.
//
// Codes are the little-endian u16 at frame offset 3..4 (PLAN.md §4.2). Only codes the product
// SENDS (the allowlist, §0/§4.3) and codes it DECODES (§4.6) are named here. The codes that
// must never be sent live exclusively in forbidden_codes.h.
//
// Protocol knowledge: xbloom-ble (MIT, (c) 2026 Janczykkkko) and the documented wire formats
// in XBRW docs/machine-integration/ble-protocol.md (behaviour reference only).
#pragma once
#include <cstdint>

namespace xb {

// ---- Commands the product sends (complete set; equals the allowlist) ----
constexpr uint16_t CMD_HANDSHAKE      = 0x1FA4;  // 8100  session handshake ("A4")
constexpr uint16_t CMD_STATUS_QUERY   = 0x1F56;  // 8022  status query / back-to-home
constexpr uint16_t CMD_INFO_REQUEST   = 0x9E49;  // 40521 read machine info
constexpr uint16_t CMD_BYPASS_DOSE    = 0x1FA6;  // 8102  bypass + dose ("A6")
constexpr uint16_t CMD_SET_CUP        = 0x1FA8;  // 8104  set cup / stage temps ("A8")
constexpr uint16_t CMD_POURS_GRIND    = 0x1F41;  // 8001  pours blob, grinder on
constexpr uint16_t CMD_POURS_NO_GRIND = 0x1F44;  // 8004  pours blob, grinder off
constexpr uint16_t CMD_CANCEL         = 0x9E47;  // 40519 cancel (user-initiated only)
// Tea recipe UPLOAD (not start): XBRW library/machine/Machine.ts brewOnce sends it after 8100 /
// 8102 for a tea recipe (protocol.ts encodeTeaBlob); HomoLand xbloom-studio-brew client.py
// load_tea_recipe: "Upload a tea recipe and stop at the pre-start screen; never execute it."
// The tea execute code that would start it is in forbidden_codes.h and never sent.
constexpr uint16_t CMD_TEA_UPLOAD     = 0x11A1;  // 4513

// ---- Notifications we decode ----
constexpr uint16_t EVT_STATE          = 0x1F57;  // 8023  machine state byte
constexpr uint16_t EVT_WATER          = 0x9E4B;  // 40523 water dispensed, f32 milligrams
constexpr uint16_t EVT_CUP            = 0x5015;  // 20501 cup/scale weight, f32 grams
constexpr uint16_t EVT_INFO           = 0x9E49;  // 40521 info blob (on request)
constexpr uint16_t EVT_MODE           = 0x2CFE;  // 11518 mode event, 4 binary bytes
constexpr uint16_t EVT_BREW_START     = 0x9E36;  // 40502 brew starting / grinder start
constexpr uint16_t EVT_GEAR_POS       = 0x9E39;  // 40505 grinder gear position
constexpr uint16_t EVT_HEATER_START   = 0x9E3A;  // 40506
constexpr uint16_t EVT_GRINDER_STOP   = 0x9E3B;  // 40507
constexpr uint16_t EVT_POUR_START     = 0x9E3E;  // 40510 pour index, zero-based
constexpr uint16_t EVT_BREWER_STOP    = 0x9E3F;  // 40511
constexpr uint16_t EVT_ENJOY_A        = 0x9E40;  // 40512
constexpr uint16_t EVT_ENJOY_B        = 0x9E41;  // 40513
constexpr uint16_t EVT_PAUSED         = 0x9E43;  // 40515 (paused at the machine / other client)
constexpr uint16_t EVT_RESUMED        = 0x9E44;  // 40516
constexpr uint16_t EVT_ERR_IDLING     = 0x9E45;  // 40517
constexpr uint16_t EVT_BYPASS         = 0x9E48;  // 40520 bypass firing
constexpr uint16_t EVT_WATER_LOW      = 0x9E4A;  // 40522 water level warning (never a failure)
constexpr uint16_t EVT_ERR_GEAR       = 0x200B;  // 8203
constexpr uint16_t EVT_ERR_DOSE_WATER = 0x200C;  // 8204
constexpr uint16_t EVT_SLEEPING       = 0x1F49;  // 8009
constexpr uint16_t EVT_AWAKE          = 0x1F4B;  // 8011

// ---- Machine state byte (EVT_STATE) ----
enum : uint8_t {
  ST_IDLE_PRO       = 0x01,
  ST_STANDBY        = 0x0A,   // undocumented (XBRW / xbloom-ble tables lack it); our logs xs5:127,
                              // xs7:137: after minutes idle, streams continue, before 8009 sleep
  ST_NO_WATER       = 0x0C,
  ST_NO_BEANS       = 0x0F,
  ST_BREWING_10     = 0x10,
  ST_LOADING        = 0x1D,
  ST_AWAIT_CONFIRM  = 0x1E,
  ST_ARMED          = 0x1F,   // armed (or paused)
  ST_PREBREW        = 0x20,
  ST_STARTING       = 0x22,
  ST_BREWING_23     = 0x23,
  ST_READY_DONE     = 0x24,
  ST_SLOTS_SAVED    = 0x25,
  ST_BREWING_3B     = 0x3B,
  ST_IDLE_EASY      = 0x41,   // Easy/Auto home, or complete
  ST_SLOTS_SAVING   = 0x43,
};

inline bool isIdleState(uint8_t s) { return s == ST_IDLE_PRO || s == ST_IDLE_EASY; }

// What a SEND does in a state (XS-7). Idle: load. Armed: REPLACE (XS-6). Busy: a brew / grinder /
// tea / dispense / slot job is running - refused ("MACHINE BUSY"). Fault: no water / no beans -
// refused with its name. Recoverable: anything else (standby 0x0A, brew-done 0x24 waiting for the
// cup to be lifted, slots-saved 0x25, scale sub-states 0x04/0x05, undocumented codes): SEND holds,
// wakes the machine (8100) and loads only after an observed idle; nothing is staged otherwise.
// Sources: XBRW ble-protocol.md state table (0x02 grinder, 0x03 FreeSolo dispensing, 0x10/0x23/0x3B
// brewing, 0x1D loading, 0x1E awaiting confirm, 0x20 pre-brew, 0x22 starting, 0x24 ready, 0x43 saving
// slots, 0x45 tea steeping), xbloom-ble telemetry.py STATE_NAMES (0x24 "returns to idle once the cup
// is lifted"), XBRW Machine.ts STARTABLE = IDLE / COMPLETE / READY.
enum class StateClass : uint8_t { Idle, Armed, Busy, Fault, Recoverable };
constexpr uint8_t ST_GRINDER_BUSY = 0x02, ST_DISPENSING = 0x03, ST_TEA_STEEPING = 0x45;
inline StateClass classifyState(uint8_t s) {
  switch (s) {
    case ST_IDLE_PRO: case ST_IDLE_EASY: return StateClass::Idle;
    case ST_ARMED: return StateClass::Armed;
    case ST_GRINDER_BUSY: case ST_DISPENSING: case ST_BREWING_10: case ST_LOADING: case ST_AWAIT_CONFIRM:
    case ST_PREBREW: case ST_STARTING: case ST_BREWING_23: case ST_BREWING_3B: case ST_SLOTS_SAVING:
    case ST_TEA_STEEPING:
      return StateClass::Busy;
    case ST_NO_WATER: case ST_NO_BEANS: return StateClass::Fault;
    default: return StateClass::Recoverable;
  }
}
inline bool isBrewingState(uint8_t s) {
  return s == ST_BREWING_10 || s == ST_BREWING_23 || s == ST_BREWING_3B;
}
const char* stateName(uint8_t s);  // "IDLE", "ARMED", ... or nullptr for unknown

}  // namespace xb
