#include "xb_recipe.h"

#include <cmath>
#include <cstring>

#include "xb_blob.h"

namespace xb {

const char* unsendableText(Unsendable u) {
  switch (u) {
    case Unsendable::None: return "";
    case Unsendable::NotFinite: return "INVALID NUMBER";
    case Unsendable::PourCount: return "POUR COUNT";
    case Unsendable::PourVolume: return "POUR VOLUME";
    case Unsendable::PourTemp: return "TEMPERATURE";
    case Unsendable::Flow: return "FLOW RATE";
    case Unsendable::Pause: return "PAUSE";
    case Unsendable::Pattern: return "UNKNOWN PATTERN";
    case Unsendable::Dose: return "DOSE";
    case Unsendable::Grinder: return "GRINDER";
    case Unsendable::Rpm: return "RPM";
    case Unsendable::Ratio: return "RATIO > 25.5";
    case Unsendable::SegmentBytes: return "TOO LONG";
    case Unsendable::Bypass: return "BYPASS: VIEW ONLY";
    case Unsendable::BypassImplausible: return "BYPASS VALUE";
    case Unsendable::Tea: return "TEA: VIEW ONLY";
    case Unsendable::OriginalModel: return "ORIGINAL: VIEW ONLY";
    case Unsendable::CenterPourUnqualified: return "CENTRE POUR";
    case Unsendable::VesselUnqualified: return "VESSEL";
    case Unsendable::Unreadable: return "UNREADABLE";
  }
  return "?";
}

bool recipeSendable(const Recipe& r) { return r.unsendable == Unsendable::None; }

uint32_t totalPourMl(const Recipe& r) {
  uint32_t t = 0;
  for (size_t i = 0; i < r.pourCount && i < kMaxPours; ++i) t += r.pours[i].ml;
  return t;
}

Recipe withoutGrinder(const Recipe& r) {
  Recipe c = r;
  c.grinderOn = false;
  c.rpm = 0;
  c.rpmDefaulted = false;
  return c;
}

void copyUtf8Trunc(char* dst, size_t maxBytes, const char* src) {
  if (!src) src = "";
  size_t n = std::strlen(src);
  if (n > maxBytes) {
    n = maxBytes;
    // Step back over continuation bytes so we never split a code point.
    while (n > 0 && (uint8_t(src[n]) & 0xC0) == 0x80) --n;
  }
  std::memcpy(dst, src, n);
  dst[n] = '\0';
}

namespace {

bool fin(double v) { return std::isfinite(v); }

bool isInt(double v) { return fin(v) && std::fabs(v - std::round(v)) < 1e-9; }

// "Integer after rounding" (PLAN.md §4.4): values such as 18.00 arrive as decimals.
long rnd(double v) { return std::lround(v); }

// Physical-range check on the wide value, before any rounding (temperature, flow, pause).
constexpr double kEps = 1e-9;
bool inRange(double v, double lo, double hi) { return fin(v) && v >= lo - kEps && v <= hi + kEps; }

}  // namespace

bool buildRecipe(const RecipeInput& in, Recipe& r, const ValidateOptions& opt) {
  std::memset(&r, 0, sizeof r);
  r.id = in.id;
  copyUtf8Trunc(r.name, kNameBytes, in.name);
  copyUtf8Trunc(r.shareId, kShareIdBytes, in.shareId);
  r.source = uint8_t(in.source);
  r.model = uint8_t(in.model >= 0 && in.model <= 2 ? in.model : 0);
  r.cupType = uint8_t(in.cupType >= 0 && in.cupType <= 4 ? in.cupType : 0);
  r.accent = uint8_t(in.accent >= 0 ? in.accent % 8 : in.id % 8);
  r.ratioDisplayX10 = (fin(in.ratioDisplay) && in.ratioDisplay > 0 && in.ratioDisplay < 100)
                          ? uint16_t(std::lround(in.ratioDisplay * 10))
                          : 0;

  auto fail = [&](Unsendable u) {
    if (r.unsendable == Unsendable::None) r.unsendable = u;
    return false;
  };

  // Copy displayable values even for unsendable recipes (detail screen shows them), but only
  // values that already passed their own check; validation order follows PLAN.md §4.4.
  // 1. every numeric finite
  if (in.anyNonFinite || !fin(in.dose) || !fin(in.grind) || (in.rpmPresent && !fin(in.rpm)) ||
      (in.bypassFlag && (!fin(in.bypassMl) || !fin(in.bypassTemp))))
    fail(Unsendable::NotFinite);
  if (in.invalidField) fail(Unsendable::Unreadable);
  const size_t nParsed = in.pourCount;
  for (size_t i = 0; i < nParsed && i < kMaxPours; ++i) {
    const PourInput& p = in.pours[i];
    if (!p.present || !fin(p.ml) || !fin(p.tempC) || !fin(p.flow) || !fin(p.pauseS))
      fail(Unsendable::NotFinite);
  }
  // 2. pour count 1..12 — never truncated
  if (nParsed < 1 || nParsed > kMaxPours) fail(Unsendable::PourCount);

  const size_t n = nParsed > kMaxPours ? kMaxPours : nParsed;
  r.pourCount = uint8_t(n);
  for (size_t i = 0; i < n; ++i) {
    const PourInput& p = in.pours[i];
    Pour& o = r.pours[i];
    // 3. ml integer after rounding, 1..1016
    if (fin(p.ml)) {
      const long ml = rnd(p.ml);
      if (ml < 1 || ml > 1016) fail(Unsendable::PourVolume);
      o.ml = uint16_t(ml < 0 ? 0 : (ml > 65535 ? 65535 : ml));
    }
    // 4. temperature: whole degrees 39..99 after rounding (XBRW normaliseCelsius rounds the
    //    fractional Celsius xBloom derives from Fahrenheit; brewProblems then wants 39..99). The
    //    official app's boiling setting (BP = 99.4, or 100) is sent as 99 and flagged, exactly as
    //    XBRW's clampCelsius(round(t)) does; the app's RT setting (exactly 20) is sent as 20;
    //    anything else outside the band stays unsendable (XBRW would clamp e.g. 25 -> 39, which
    //    would silently heat a cold recipe).
    const long t = fin(p.tempC) ? rnd(p.tempC) : 0;
    if (p.tempIsBP || (fin(p.tempC) && t == kTempMaxC + 1)) {
      o.tempC = kBoilingWireC;
      r.bpRemapped = true;
      r.bpPourMask = uint16_t(r.bpPourMask | (1u << i));
    } else if (fin(p.tempC) && std::fabs(p.tempC - kRoomTempC) < 0.05) {
      o.tempC = kRoomTempC;  // RT: the app's own value, sent unchanged (xb_recipe.h kRoomTempC)
    } else if (fin(p.tempC)) {
      if (t < kTempMinC || t > kTempMaxC) fail(Unsendable::PourTemp);  // 19.6 is not RT
      o.tempC = uint8_t(t < 0 ? 0 : (t > 255 ? 255 : t));
    }
    // 5. flow 3.0..3.5, converted to tenths once
    if (fin(p.flow)) {
      if (!inRange(p.flow, 3.0, 3.5)) fail(Unsendable::Flow);  // 3.54 is out, not 3.5
      const long f10 = std::lround(p.flow * 10.0);
      o.flow10 = uint8_t(f10 < 0 ? 0 : (f10 > 255 ? 255 : f10));
    }
    // 6. pause 0..255 s
    if (fin(p.pauseS)) {
      if (!inRange(p.pauseS, 0, 255)) fail(Unsendable::Pause);  // -0.4 is out, not 0
      const long ps = rnd(p.pauseS);
      o.pauseS = uint8_t(ps < 0 ? 0 : (ps > 255 ? 255 : ps));
    }
    // 7. pattern 0/1/2 after mapping
    if (p.pattern < 0 || p.pattern > 2) fail(Unsendable::Pattern);
    o.pattern = uint8_t(p.pattern < 0 || p.pattern > 2 ? 0 : p.pattern);
    if (o.pattern == uint8_t(Pattern::Center) && p.pattern == 0 && !opt.centerPourQualified)
      fail(Unsendable::CenterPourUnqualified);
    o.vib = uint8_t((p.vibBefore ? 1 : 0) | (p.vibAfter ? 2 : 0));
  }

  // 8. dose 1..31 g after rounding (XBRW cardLimits.ts DOSE; the dose travels as an integer in
  //    8102, protocol.ts buildBypassDose)
  if (fin(in.dose)) {
    const long d = rnd(in.dose);
    if (d < kDoseMinG || d > kDoseMaxG) fail(Unsendable::Dose);
    r.doseG = uint8_t(d < 0 ? 0 : (d > 255 ? 255 : d));
  }

  // 9. grinder: already normalised (off / on / invalid); on requires integer 1..80
  switch (in.grinder) {
    case GrinderInput::Off:
      r.grinderOn = false;
      r.grind = 0;
      break;
    case GrinderInput::On:
      if (!isInt(in.grind) || in.grind < 1 || in.grind > 80) {
        fail(Unsendable::Grinder);
      } else {
        r.grinderOn = true;
        r.grind = uint8_t(rnd(in.grind));
      }
      break;
    case GrinderInput::Invalid:
      fail(Unsendable::Grinder);
      break;
  }

  // 10. rpm 60..120 with grinder on; missing -> 120 (chip); 0 with grinder off
  if (r.grinderOn) {
    if (!in.rpmPresent) {
      r.rpm = 120;
      r.rpmDefaulted = true;
    } else if (fin(in.rpm)) {
      const long rp = rnd(in.rpm);
      if (rp < 60 || rp > 120) fail(Unsendable::Rpm);
      else r.rpm = uint8_t(rp);
    }
  } else {
    r.rpm = 0;
  }

  // Tea: uploaded with 4513 (xb_blob.h encodeTeaBlob), never on the coffee path, never started by
  // us. XBRW's tea limits (library/cardLimits.ts brewProblems, the app whose tea path brewed on
  // hardware): 1..3 steeps (MAX_TEA_POURS), 1..90 ml each (TEA_POUR_VOLUME), dose up to 10 g.
  // The steep time is the pour's pause (0..255 s here; XBRW allows 360).
  if (r.cupType == 4) {
    if (!opt.sendTea) fail(Unsendable::Tea);
    if (r.pourCount > 3) fail(Unsendable::PourCount);
    for (size_t i = 0; i < r.pourCount; ++i)
      if (r.pours[i].ml > 90) fail(Unsendable::PourVolume);
    if (r.doseG > 10) fail(Unsendable::Dose);
  }

  // 11/12. ratio byte (xb_blob.h ratioByteFor: coffee ceiling, saturated at 255 only without the
  // grinder; tea from the cloud ratio), segment bytes <= 255
  if (r.unsendable == Unsendable::None) {
    const int ratio = ratioByteFor(r);
    if (ratio < 0) fail(Unsendable::Ratio);
    else r.ratioByte = uint8_t(ratio);
    const size_t seg = segmentBytesFor(r.pours, r.pourCount);
    r.segmentBytes = uint16_t(seg);
    if (seg > kMaxBlobSegmentBytes) fail(Unsendable::SegmentBytes);
  }

  // Bypass, after the numeric rules: volume 1..500 ml (XBRW bypassLimits.ts BYPASS_VOLUME),
  // temperature by the pour rules (XBRW BYPASS_TEMPERATURE = TEMPERATURE 39..99; the official
  // app's RT 20 and BP -> 99 as for pours; HomoLand recipe-schema.md: bypass_temp_c "RT, 40-95
  // or BP"). Anything else is refused, never replaced (XBRW would fall back to 85 C).
  if (in.bypassFlag) {
    const long bt = fin(in.bypassTemp) ? rnd(in.bypassTemp) : -1;
    const bool rt = fin(in.bypassTemp) && std::fabs(in.bypassTemp - kRoomTempC) < 0.05;
    const bool boil = bt == kTempMaxC + 1 || (fin(in.bypassTemp) && std::fabs(in.bypassTemp - 99.4) < 0.05);
    if (!(in.bypassMl >= 1 && in.bypassMl <= 500) ||
        !(rt || boil || (bt >= kTempMinC && bt <= kTempMaxC))) {
      fail(Unsendable::BypassImplausible);
    } else {
      r.bypassMl = uint16_t(rnd(in.bypassMl));
      r.bypassTempC = uint8_t(rt ? kRoomTempC : boil ? kBoilingWireC : bt);
      if (!opt.sendBypass) {
        if (opt.allowBypassAck) r.needsBypassAck = true;
        else fail(Unsendable::Bypass);
      }
    }
  }
  // Tea (checked above): sent as an upload only. Every source starts tea from the app with the
  // tea execute code (forbidden_codes.h, never sent); whether the machine's own control starts a
  // loaded tea is NOT confirmed by any source (HomoLand client.py: the upload "stop[s] at the
  // pre-start screen"). The detail screen says so.
  // Original-model (adaptedModel 2) recipes are sendable: XBRW imports both partitions
  // (cloud/cloudLibrary.ts) and Machine.brewBlock has no model check. Their grind number is on
  // the original's scale (machineModel.ts: "the two grind scales do not convert"); the detail
  // screen keeps the ORIGINAL note so the user knows. Unsendable::OriginalModel stays for stored
  // caches and is no longer produced.
  if (in.model != 1 && in.model != 2) fail(Unsendable::Unreadable);  // unknown machine model: view only
  if (r.cupType != 4 && !(opt.qualifiedCupMask & (1u << r.cupType)))
    fail(Unsendable::VesselUnqualified);

  return r.unsendable == Unsendable::None;
}

uint32_t recipeFingerprint(const Recipe& r) {
  uint32_t h = 2166136261u;  // FNV-1a
  auto mix = [&](const uint8_t* p, size_t n) {
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 16777619u;
  };
  const uint8_t idb[5] = {uint8_t(r.id), uint8_t(r.id >> 8), uint8_t(r.id >> 16), uint8_t(r.id >> 24),
                          uint8_t(r.unsendable)};
  mix(idb, sizeof idb);
  LoadFrames f;
  if (buildLoadFrames(r, f) == BlobErr::Ok)
    for (const auto& fr : f.frames) mix(fr.bytes, fr.len);
  mix(reinterpret_cast<const uint8_t*>(r.name), std::strlen(r.name));
  return h ? h : 1;
}

void inputFromRecipe(const Recipe& r, RecipeInput& in) {
  in = RecipeInput();
  in.id = r.id;
  in.name = r.name;
  in.shareId = r.shareId;
  in.source = Source(r.source);
  in.model = r.model;
  in.cupType = r.cupType;
  in.accent = r.accent;
  in.dose = r.doseG;
  in.grinder = r.grinderOn ? GrinderInput::On : GrinderInput::Off;
  in.grind = r.grind;
  in.rpmPresent = r.grinderOn && !r.rpmDefaulted;
  in.rpm = r.rpm;
  in.bypassFlag = r.bypassMl > 0;
  in.bypassMl = r.bypassMl;
  in.bypassTemp = r.bypassTempC;
  in.ratioDisplay = r.ratioDisplayX10 / 10.0;
  in.pourCount = r.pourCount;
  for (size_t i = 0; i < r.pourCount && i < kMaxPours; ++i) {
    const Pour& p = r.pours[i];
    PourInput& o = in.pours[i];
    o.ml = p.ml;
    o.tempC = p.tempC;
    o.tempIsBP = (r.bpPourMask >> i) & 1u;
    o.flow = p.flow10 / 10.0;
    o.pauseS = p.pauseS;
    o.pattern = p.pattern;
    o.vibBefore = p.vib & 1;
    o.vibAfter = (p.vib & 2) != 0;
  }
}

}  // namespace xb
