// xb_recipe.h — the fixed-size Recipe POD, its wide-valued input form and validation
// (PLAN.md §3 "Recipes", §4.4 validation table, §5.4 mapping rules that are not JSON-specific).
//
// Validation happens on the wide (double) values before any narrowing, splitting or copying.
// The first failure makes the recipe unsendable; nothing is truncated or silently altered.
// The only remap is the official app's boiling setting ("BP", 99.4 °C, or 100 °C) -> 99 °C, the
// hottest the machine takes, flagged for display (XBRW XBloomRecipe.getRecipe: clampCelsius(round)).
#pragma once
#include <cstddef>
#include <cstdint>

#ifndef XB_SEND_BYPASS
// Bypass water is sent in 8102 (xb_commands.h buildBypassDose: layout hardware-observed by XBRW,
// same in HomoLand's decoded build_a6). 0 restores the old view-only rule.
#define XB_SEND_BYPASS 1
#endif
#ifndef XB_SEND_TEA
// Tea recipes are uploaded with 4513 and left on the machine's pre-start screen (no start code).
// 0 restores the old view-only rule.
#define XB_SEND_TEA 1
#endif
#ifndef XB_ALLOW_BYPASS_ACK
#define XB_ALLOW_BYPASS_ACK 0   // with XB_SEND_BYPASS 0 only: send WITHOUT the bypass after an ack
#endif
#ifndef XB_CENTER_POUR_QUALIFIED
// R14 resolved: centre pours are sendable. Pattern and vibration are independent bytes in the
// official app: HomoLand/xbloom-studio-brew protocol.py MACHINE_PATTERN_CODES ("center": 0, "the
// app's generic J15 commands") and VIBRATION_CODES (none 0, before 1, after 2, both 3), decoded
// from the APK; its recipe.py reads the captured "center single dot" pair 00 01 (Janczykkkko
// xbloom-ble PATTERN_CODES, "verified combos from the capture") as centre + vibrate-before. So a
// centre pour is [pattern 0, vib from the cloud flags]: 00 00 without vibration, as XBRW sends.
#define XB_CENTER_POUR_QUALIFIED 1
#endif
#ifndef XB_QUALIFIED_CUP_MASK
// Every coffee cup: cupType is NOT on the BLE wire. XBRW library/Recipe.ts (CUP_TYPE comment) and
// Machine.ts brewOnce: "a brew started over Bluetooth sends the same cup frame whichever of the
// three coffee cups the recipe names"; XBloomRecipe.getRecipe maps cloud 1 xPod, 2 Omni, 3 Other,
// anything else -> xPod, and sends all of them. 0 (unknown) is xPod there. Tea (4) has its own
// view-only rule. A build may still narrow this mask (bit n = cupType n).
#define XB_QUALIFIED_CUP_MASK 0x0Fu
#endif

namespace xb {

constexpr size_t kMaxPours = 12;

// Send ranges, from XBRW library/cardLimits.ts brewProblems (the gate before Machine.brew):
// DOSE {1, 31} g for coffee; TEMPERATURE / units.ts CELSIUS_RANGE {39, 99} C, whole degrees.
constexpr int kDoseMinG = 1, kDoseMaxG = 31;
constexpr int kTempMinC = 39, kTempMaxC = 99;
constexpr int kBoilingWireC = 99;  // what the official app's BP / 100 C setting is sent as
// The official app's RT (room temperature / pass-through) setting: TemperatureConstant.RT = 20.0
// in the Android app (decoded from the public APK by HomoLand/xbloom-studio-brew,
// packages/core/xbloom_ble/protocol.py ROOM_TEMPERATURE_C, references/sources.md). The cloud
// stores an RT pour as the number 20 (that repo's xbloom_catalog.py reads/writes RT as 20; our
// own sync of the official-app recipes shows 20), and the pour segment carries it unchanged as
// the temperature byte 20 = 0x14 (its _pour_segments: `temp = int(p["temp"]) & 0xFF`). The app's
// numeric range starts at 40, so exactly 20 is RT, never a literal heat target; any other value
// below kTempMinC stays unsendable. Not a promise of cooling: the machine passes tank water.
constexpr int kRoomTempC = 20;
inline bool isRoomTemp(uint8_t tempC) { return tempC == kRoomTempC; }

// Identity ranges, disjoint by source, so an id alone names one recipe (review #7):
// cloud tableIds 1..kCloudIdMax, local (share/manual) kLocalIdBase..<kSampleIdBase, samples above.
constexpr uint32_t kCloudIdMax = 0x7FFFFFFFu;
constexpr uint32_t kLocalIdBase = 0x80000001u;
constexpr uint32_t kSampleIdBase = 0xFFFF0000u;
constexpr size_t kNameBytes = 48;
constexpr size_t kShareIdBytes = 64;

enum class Pattern : uint8_t { Center = 0, Ring = 1, Spiral = 2 };

struct Pour {
  uint16_t ml;       // 1..1016
  uint8_t tempC;     // 40..95
  uint8_t pattern;   // Pattern
  uint8_t vib;       // bit0 agitate before, bit1 after
  uint8_t pauseS;    // 0..255
  uint8_t flow10;    // 30..35
};

enum class Unsendable : uint8_t {
  None = 0,
  NotFinite,
  PourCount,
  PourVolume,
  PourTemp,
  Flow,
  Pause,
  Pattern,
  Dose,
  Grinder,
  Rpm,
  Ratio,
  SegmentBytes,
  Bypass,          // bypass recipe, product build cannot send bypass (Q5)
  BypassImplausible,
  Tea,
  OriginalModel,
  CenterPourUnqualified,
  VesselUnqualified,
  Unreadable,
};
const char* unsendableText(Unsendable u);   // short UPPERCASE reason for chips

enum class Source : uint8_t { Cloud = 0, Share = 1, Manual = 2, Sample = 3 };

// Fixed-size POD: copied by value between tasks; no pointers cross tasks.
struct Recipe {
  uint32_t id;                 // cloud tableId, or a local id
  char name[kNameBytes + 1];   // UTF-8, truncated on a code-point boundary (display only)
  char shareId[kShareIdBytes + 1];
  uint8_t source;              // Source
  uint8_t model;               // 1 Studio, 2 original xBloom, 0 unknown
  uint8_t cupType;             // 1 xPod, 2 xDripper/Omni, 3 other, 4 tea, 0 unknown
  uint8_t accent;              // index into theme accents
  uint8_t pourCount;
  Pour pours[kMaxPours];
  uint8_t doseG;               // 1..18
  bool grinderOn;
  uint8_t grind;               // 1..80 when grinderOn
  uint8_t rpm;                 // 60..120 when grinderOn, else 0
  bool rpmDefaulted;           // missing rpm with grinder on -> 120, shown as a chip
  bool bpRemapped;             // some pour had BP (99.4 / 100) -> 99, shown as a chip
  uint16_t bpPourMask;         // which pours were remapped (bit i = pour i)
  uint16_t bypassMl;           // 0 = none; sent in 8102 (XB_SEND_BYPASS)
  uint8_t bypassTempC;
  bool needsBypassAck;         // only with XB_SEND_BYPASS 0 + XB_ALLOW_BYPASS_ACK: sent without it
  uint16_t ratioDisplayX10;    // cloud grandWater (display only), 0 unknown
  Unsendable unsendable;       // None = sendable
  uint8_t ratioByte;           // computed wire ratio (valid when sendable)
  uint16_t segmentBytes;       // computed blob segment length
};

bool recipeSendable(const Recipe& r);
uint32_t totalPourMl(const Recipe& r);

// Wide values as parsed (from cloud JSON, the manual JSON schema or the built-in samples).
struct PourInput {
  double ml = 0, tempC = 0, flow = 3.0, pauseS = 0;
  int pattern = -1;       // already mapped to Pattern (0/1/2); anything else -> unsendable
  bool vibBefore = false, vibAfter = false;
  bool present = true;    // false if the row was not an object / numbers missing
  bool tempIsBP = false;  // cloud BP sentinel seen
};

enum class GrinderInput : uint8_t { Off, On, Invalid };

struct RecipeInput {
  uint32_t id = 0;
  const char* name = "";
  const char* shareId = "";
  Source source = Source::Cloud;
  int model = 1;
  int cupType = 2;
  int accent = -1;              // -1 = derive from id
  double dose = 0;
  GrinderInput grinder = GrinderInput::Off;  // normalised per §5.4 before validation
  double grind = 0;
  bool rpmPresent = false;
  double rpm = 0;
  bool bypassFlag = false;
  double bypassMl = 0, bypassTemp = 0;
  double ratioDisplay = 0;
  size_t pourCount = 0;         // number of pour rows parsed (may exceed kMaxPours)
  PourInput pours[kMaxPours];
  bool anyNonFinite = false;    // set by parsers that met NaN/Inf/non-numeric fields
  bool invalidField = false;    // set by parsers that met an unrecognised enum value (-> Unreadable)
};

struct ValidateOptions {
  bool sendBypass = XB_SEND_BYPASS != 0;
  bool sendTea = XB_SEND_TEA != 0;
  bool allowBypassAck = XB_ALLOW_BYPASS_ACK != 0;
  bool centerPourQualified = XB_CENTER_POUR_QUALIFIED != 0;
  uint32_t qualifiedCupMask = XB_QUALIFIED_CUP_MASK;
};

// Fills `out` (always, so unsendable recipes can be listed with their reason) and returns
// true if sendable. The first failing rule (PLAN.md §4.4 order) is stored in out.unsendable.
bool buildRecipe(const RecipeInput& in, Recipe& out, const ValidateOptions& opt = ValidateOptions());

// Fingerprint of what a SEND of this recipe would write (id + load frames + reason). The UI
// passes it with LoadRecipe so the machine only sends the version shown on Detail.
uint32_t recipeFingerprint(const Recipe& r);

// Rebuilds the wide input of a (sendable) recipe, e.g. to re-validate a cached copy.
void inputFromRecipe(const Recipe& r, RecipeInput& in);

// One-shot "No Grind" send: a copy of `r` with the grinder off (8004 pours, grind byte 0xFE,
// rpm 0). The stored recipe is never modified; everything else (pours, dose, cup) is unchanged.
Recipe withoutGrinder(const Recipe& r);

// Copies a UTF-8 string, truncating to at most `maxBytes` on a code-point boundary.
void copyUtf8Trunc(char* dst, size_t maxBytes, const char* src);

}  // namespace xb
