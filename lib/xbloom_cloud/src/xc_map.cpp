#include "xc_map.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace xc {

namespace {

struct Num {
  bool present = false;
  bool ok = true;
  double v = 0;
};

Num num(JsonVariantConst v) {
  Num n;
  if (v.isNull()) return n;
  n.present = true;
  if (v.is<bool>()) {
    n.ok = false;
  } else if (v.is<double>() || v.is<long>() || v.is<unsigned long>()) {
    n.v = v.as<double>();
  } else if (v.is<const char*>()) {
    const char* s = v.as<const char*>();
    char* end = nullptr;
    n.v = std::strtod(s, &end);
    if (end == s) n.ok = false;
    while (end && (*end == ' ')) ++end;
    if (end && *end) n.ok = false;
  } else {
    n.ok = false;
  }
  if (n.ok && !std::isfinite(n.v)) n.ok = false;
  return n;
}

bool isOne(JsonVariantConst v) {
  Num n = num(v);
  return n.present && n.ok && n.v == 1;
}

bool isIntVal(const Num& n) { return n.present && n.ok && std::fabs(n.v - std::round(n.v)) < 1e-9; }

// Cloud boolean: absent / 2 = off, 1 = on, anything else is invalid (never silently dropped).
bool cloudBool(JsonVariantConst v, xb::RecipeInput& in) {
  Num n = num(v);
  if (!n.present) return false;
  if (n.ok && n.v == 1) return true;
  if (n.ok && (n.v == 2 || n.v == 0)) return false;
  in.invalidField = true;
  return false;
}

int mapCloudPattern(const Num& n) {
  if (!n.present || !n.ok) return -1;
  if (n.v == 1) return int(xb::Pattern::Center);
  if (n.v == 2) return int(xb::Pattern::Spiral);
  if (n.v == 3) return int(xb::Pattern::Ring);
  return -1;  // refs disagree on fallbacks: we do not guess
}

void fieldList(JsonObject o) {
  for (const char* k : {"tableId", "theName", "dose", "grinderSize", "isSetGrinderSize", "rpm", "grandWater",
                        "cupType", "isEnableBypassWater", "bypassVolume", "bypassTemp", "pourDataJSONStr",
                        "pourCount", "theColor", "adaptedModel", "shareRecipeLink"})
    o[k] = true;
  JsonObject p = o["pourList"].add<JsonObject>();
  for (const char* k : {"volume", "temperature", "flowRate", "pausing", "pattern", "isEnableVibrationBefore",
                        "isEnableVibrationAfter"})
    p[k] = true;
}

bool mapPours(JsonArrayConst arr, Num pourCount, xb::RecipeInput& in) {
  size_t n = arr.size();
  if (pourCount.present && pourCount.ok && pourCount.v >= 0 && pourCount.v < double(n)) n = size_t(pourCount.v);
  in.pourCount = n;
  size_t i = 0;
  for (JsonVariantConst pv : arr) {
    if (i >= n || i >= xb::kMaxPours) break;
    xb::PourInput& p = in.pours[i++];
    if (!pv.is<JsonObjectConst>()) {
      p.present = false;
      continue;
    }
    Num ml = num(pv["volume"]), t = num(pv["temperature"]), fl = num(pv["flowRate"]), pa = num(pv["pausing"]);
    if (!ml.present || !t.present) p.present = false;
    if ((ml.present && !ml.ok) || (fl.present && !fl.ok) || (pa.present && !pa.ok)) in.anyNonFinite = true;
    p.ml = ml.v;
    if (pv["temperature"].is<const char*>() && std::strcmp(pv["temperature"].as<const char*>(), "BP") == 0) {
      p.tempIsBP = true;
      p.tempC = 99.4;
    } else {
      if (t.present && !t.ok) in.anyNonFinite = true;
      p.tempC = t.v;
      p.tempIsBP = t.ok && std::fabs(t.v - 99.4) < 0.05;
    }
    p.flow = fl.present ? fl.v : 3.0;
    p.pauseS = pa.present ? pa.v : 0;
    p.pattern = mapCloudPattern(num(pv["pattern"]));
    p.vibBefore = cloudBool(pv["isEnableVibrationBefore"], in);
    p.vibAfter = cloudBool(pv["isEnableVibrationAfter"], in);
  }
  return true;
}

}  // namespace

int snapAccent(const char* hex) {
  if (!hex) return -1;
  if (*hex == '#') ++hex;
  if (std::strlen(hex) < 6) return -1;
  char* end = nullptr;
  char buf[7];
  std::memcpy(buf, hex, 6);
  buf[6] = 0;
  const unsigned long v = std::strtoul(buf, &end, 16);
  if (end != buf + 6) return -1;
  const int r = int(v >> 16) & 255, g = int(v >> 8) & 255, b = int(v) & 255;
  int best = 0;
  long bestD = -1;
  for (int i = 0; i < 8; ++i) {
    const int ar = int(kCoffeeAccents[i] >> 16) & 255, ag = int(kCoffeeAccents[i] >> 8) & 255,
              ab = int(kCoffeeAccents[i]) & 255;
    const long d = long(r - ar) * (r - ar) + long(g - ag) * (g - ag) + long(b - ab) * (b - ab);
    if (bestD < 0 || d < bestD) { bestD = d; best = i; }
  }
  return best;
}

bool mapRecipeVo(JsonVariantConst vo, xb::Recipe& out, MapIssues& issues, int defaultModel,
                 const xb::ValidateOptions& opt) {
  issues = MapIssues();
  std::memset(&out, 0, sizeof out);
  if (!vo.is<JsonObjectConst>() || !vo["theName"].is<const char*>() || !vo["theName"].as<const char*>()[0]) {
    issues.unreadable = true;
    return false;
  }
  xb::RecipeInput in;
  // Identity: a positive integer tableId inside the cloud range, never truncated or defaulted.
  // A row without one cannot be selected unambiguously, so it is not listed (review #7).
  Num id = num(vo["tableId"]);
  if (!isIntVal(id) || id.v < 1 || id.v > double(xb::kCloudIdMax)) {
    issues.unreadable = true;
    return false;
  }
  in.id = uint32_t(id.v);
  in.name = vo["theName"].as<const char*>();
  char share[xb::kShareIdBytes + 1] = {0};
  if (vo["shareRecipeLink"].is<const char*>()) parseShareId(vo["shareRecipeLink"].as<const char*>(), share, sizeof share);
  in.shareId = share;
  in.source = xb::Source::Cloud;
  Num model = num(vo["adaptedModel"]);
  // Enumerations are validated wide: a fractional or out-of-range value is unknown (view-only),
  // never narrowed into a valid one.
  in.model = !model.present ? defaultModel : (isIntVal(model) && (model.v == 1 || model.v == 2)) ? int(model.v) : 0;
  Num cup = num(vo["cupType"]);
  in.cupType = (isIntVal(cup) && cup.v >= 0 && cup.v <= 4) ? int(cup.v) : 0;
  in.accent = vo["theColor"].is<const char*>() ? snapAccent(vo["theColor"].as<const char*>()) : -1;

  Num dose = num(vo["dose"]);
  if (dose.present && !dose.ok) in.anyNonFinite = true;
  in.dose = dose.v;

  // Grinder normalisation BEFORE any range check (PLAN.md §5.4). Cloud booleans: 1 on, 2 off.
  Num flag = num(vo["isSetGrinderSize"]), size = num(vo["grinderSize"]);
  if (!flag.present || (flag.ok && flag.v == 2)) {
    in.grinder = xb::GrinderInput::Off;  // missing flag defaults to off, even with a positive size
  } else if (flag.ok && flag.v == 1) {
    if (!size.present) in.grinder = xb::GrinderInput::Off;
    else if (!size.ok) in.grinder = xb::GrinderInput::Invalid;
    else if (size.v == 81) in.grinder = xb::GrinderInput::Off;  // displayed off sentinel (40 + 41)
    else if (std::fabs(size.v - std::round(size.v)) < 1e-9 && size.v >= 1 && size.v <= 80) {
      in.grinder = xb::GrinderInput::On;
      in.grind = size.v;
    } else {
      in.grinder = xb::GrinderInput::Invalid;
    }
  } else {
    in.grinder = xb::GrinderInput::Invalid;
  }

  Num rpm = num(vo["rpm"]);
  in.rpmPresent = rpm.present;
  if (rpm.present && !rpm.ok) in.anyNonFinite = true;
  in.rpm = rpm.v;

  if (isOne(vo["isEnableBypassWater"])) {
    in.bypassFlag = true;
    Num bv = num(vo["bypassVolume"]), bt = num(vo["bypassTemp"]);
    in.bypassMl = bv.present && bv.ok ? bv.v : 0;
    in.bypassTemp = bt.present && bt.ok ? bt.v : 0;
  }
  Num gw = num(vo["grandWater"]);
  in.ratioDisplay = gw.present && gw.ok ? gw.v : 0;

  Num pc = num(vo["pourCount"]);
  JsonDocument pourDoc;  // lives until the end of this function
  if (vo["pourList"].is<JsonArrayConst>()) {
    mapPours(vo["pourList"].as<JsonArrayConst>(), pc, in);
  } else if (vo["pourDataJSONStr"].is<const char*>()) {
    if (deserializeJson(pourDoc, vo["pourDataJSONStr"].as<const char*>()) == DeserializationError::Ok &&
        pourDoc.is<JsonArrayConst>())
      mapPours(pourDoc.as<JsonArrayConst>(), pc, in);
    else
      in.pourCount = 0;  // -> unsendable (pour count)
  }
  return xb::buildRecipe(in, out, opt);
}

void makeListFilter(JsonDocument& f) {
  f.clear();
  f["result"] = true;
  f["info"] = true;
  fieldList(f["list"].add<JsonObject>());
}

void makeDetailFilter(JsonDocument& f) {
  f.clear();
  f["result"] = true;
  f["info"] = true;
  f["shareMemberName"] = true;
  fieldList(f["recipeVo"].to<JsonObject>());
}

PageResult parseListPage(int httpStatus, bool jsonOk, JsonVariantConst root, int adaptedModel, RecipeSink sink,
                         void* ctx, const xb::ValidateOptions& opt, bool (*cancelled)()) {
  PageResult r;
  r.env = classify(httpStatus, jsonOk, root);
  if (r.env.err != CloudErr::None) return r;
  // Absent "list" is the documented empty-partition case. A present field of the wrong type
  // (object, string, number, null — the production filter turns all of them into null) is a
  // shape error, never an empty page (review #18).
  bool present = false;
  if (root.is<JsonObjectConst>())
    for (JsonPairConst kv : root.as<JsonObjectConst>())
      if (std::strcmp(kv.key().c_str(), "list") == 0) present = true;
  JsonVariantConst list = root["list"];
  if (!present) {
    r.rows = -1;
    return r;
  }
  if (!list.is<JsonArrayConst>()) {
    r.env.err = CloudErr::Shape;
    return r;
  }
  for (JsonVariantConst row : list.as<JsonArrayConst>()) {
    if (cancelled && cancelled()) {
      r.env.err = CloudErr::Network;
      return r;
    }
    ++r.rows;
    xb::Recipe rec;
    MapIssues iss;
    mapRecipeVo(row, rec, iss, adaptedModel, opt);
    if (iss.unreadable) {
      ++r.unreadable;
      continue;
    }
    ++r.mapped;
    if (sink) sink(ctx, rec);
  }
  return r;
}

Envelope parseDetail(int httpStatus, bool jsonOk, JsonVariantConst root, xb::Recipe& out,
                     const xb::ValidateOptions& opt) {
  Envelope e = classify(httpStatus, jsonOk, root);
  if (e.err != CloudErr::None) return e;
  MapIssues iss;
  if (!root["recipeVo"].is<JsonObjectConst>()) {
    e.err = CloudErr::Shape;
    return e;
  }
  mapRecipeVo(root["recipeVo"], out, iss, 1, opt);
  if (iss.unreadable) e.err = CloudErr::Shape;
  else out.source = uint8_t(xb::Source::Share);
  return e;
}

PartitionWalk::Next PartitionWalk::onPage(const PageResult& r) {
  if (finished_) return err_ == CloudErr::None ? Next::Done : Next::Error;
  if (r.env.err != CloudErr::None) {
    err_ = r.env.err;
    finished_ = true;
    return Next::Error;
  }
  if (r.rows < 0) {  // "list" missing
    finished_ = true;
    if (page_ == 1 && collected_ == 0) return Next::Done;  // empty partition
    err_ = CloudErr::Shape;
    return Next::Error;
  }
  collected_ += r.rows;
  if (r.rows < kPageSize) {  // short page (incl. the empty page after an exactly full one)
    finished_ = true;
    return Next::Done;
  }
  if (page_ >= kPageCap) {
    err_ = CloudErr::Shape;
    finished_ = true;
    return Next::Error;
  }
  ++page_;
  return Next::Fetch;
}

SyncOutcome walkPartitions(PageFetch fetch, void* ctx) {
  SyncOutcome o;
  for (int model : {1, 2}) {
    PartitionWalk walk(model);
    PartitionWalk::Next next = PartitionWalk::Next::Fetch;
    while (next == PartitionWalk::Next::Fetch) {
      const PageResult pr = fetch(ctx, model, walk.page());
      o.unreadable += pr.unreadable;
      next = walk.onPage(pr);
    }
    if (next == PartitionWalk::Next::Error) {
      o.err = walk.error();
      o.failedModel = model;
      return o;
    }
  }
  o.ok = true;
  return o;
}

// ------------------------------------------------------------------ manual schema
bool parseManualRecipe(JsonVariantConst v, uint32_t id, xb::Source src, xb::Recipe& out,
                       const xb::ValidateOptions& opt) {
  std::memset(&out, 0, sizeof out);
  if (!v.is<JsonObjectConst>() || !v["name"].is<const char*>()) {
    out.unsendable = xb::Unsendable::Unreadable;
    return false;
  }
  xb::RecipeInput in;
  in.id = id;
  in.name = v["name"].as<const char*>();
  in.source = src;
  in.model = 1;
  // Omitted cup = the documented default (omni). An unrecognised cup is unknown (0): view-only,
  // never mislabelled as the qualified Omni vessel (review #11).
  if (v["cup"].isNull()) {
    in.cupType = 2;
  } else {
    const char* cup = v["cup"].is<const char*>() ? v["cup"].as<const char*>() : "";
    in.cupType = !std::strcmp(cup, "omni") ? 2 : !std::strcmp(cup, "xpod") ? 1 : !std::strcmp(cup, "other") ? 3
                 : !std::strcmp(cup, "tea") ? 4 : 0;
  }
  Num dose = num(v["dose_g"]), grind = num(v["grind"]), rpm = num(v["rpm"]);
  if ((dose.present && !dose.ok) || (grind.present && !grind.ok) || (rpm.present && !rpm.ok)) in.anyNonFinite = true;
  in.dose = dose.v;
  if (!grind.present || (grind.ok && grind.v == 0)) {
    in.grinder = xb::GrinderInput::Off;
  } else {
    in.grinder = xb::GrinderInput::On;
    in.grind = grind.v;
  }
  in.rpmPresent = rpm.present;
  in.rpm = rpm.v;
  in.accent = v["accent"].is<int>() ? v["accent"].as<int>() : -1;
  JsonArrayConst pours = v["pours"].as<JsonArrayConst>();
  in.pourCount = pours.size();
  size_t i = 0;
  for (JsonVariantConst pv : pours) {
    if (i >= xb::kMaxPours) break;
    xb::PourInput& p = in.pours[i++];
    if (!pv.is<JsonObjectConst>()) {
      p.present = false;
      continue;
    }
    Num ml = num(pv["ml"]), t = num(pv["temp_c"]), fl = num(pv["flow"]), pa = num(pv["pause_s"]);
    if (!ml.present || !t.present) p.present = false;
    if ((ml.present && !ml.ok) || (t.present && !t.ok) || (fl.present && !fl.ok) || (pa.present && !pa.ok))
      in.anyNonFinite = true;
    p.ml = ml.v;
    p.tempC = t.v;
    p.flow = fl.present ? fl.v : 3.0;
    p.pauseS = pa.present ? pa.v : 0;
    const char* pat = pv["pattern"].isNull() ? "spiral" : pv["pattern"].is<const char*>() ? pv["pattern"].as<const char*>() : "";
    p.pattern = !std::strcmp(pat, "spiral") ? 2 : !std::strcmp(pat, "ring") ? 1 : !std::strcmp(pat, "center") ? 0 : -1;
    const char* ag = pv["agitate"].isNull() ? "none" : pv["agitate"].is<const char*>() ? pv["agitate"].as<const char*>() : "";
    const bool agOk = !std::strcmp(ag, "none") || !std::strcmp(ag, "before") || !std::strcmp(ag, "after") ||
                      !std::strcmp(ag, "both");
    if (!agOk) in.invalidField = true;  // rejected, not silently dropped
    p.vibBefore = !std::strcmp(ag, "before") || !std::strcmp(ag, "both");
    p.vibAfter = !std::strcmp(ag, "after") || !std::strcmp(ag, "both");
  }
  return xb::buildRecipe(in, out, opt);
}

// ------------------------------------------------------------------ cache codec
namespace {
// One record in the compact cache schema. Returns false if the per-record document overflowed.
bool encodeItem(const xb::Recipe& r, std::string& out) {
  JsonDocument o;
  o["i"] = r.id;
  o["n"] = static_cast<const char*>(r.name);
  if (r.shareId[0]) o["s"] = static_cast<const char*>(r.shareId);
  o["o"] = r.source;
  o["m"] = r.model;
  o["c"] = r.cupType;
  o["a"] = r.accent;
  o["d"] = r.doseG;
  o["g"] = r.grinderOn ? r.grind : 0;
  o["r"] = r.rpm;
  o["rd"] = r.rpmDefaulted ? 1 : 0;
  o["bm"] = r.bpPourMask;
  o["bv"] = r.bypassMl;
  o["bt"] = r.bypassTempC;
  o["q"] = r.ratioDisplayX10;
  o["u"] = uint8_t(r.unsendable);
  JsonArray ps = o["p"].to<JsonArray>();
  for (size_t i = 0; i < r.pourCount && i < xb::kMaxPours; ++i) {
    const xb::Pour& p = r.pours[i];
    JsonArray a = ps.add<JsonArray>();
    a.add(p.ml); a.add(p.tempC); a.add(p.pattern); a.add(p.vib); a.add(p.pauseS); a.add(p.flow10);
  }
  if (o.overflowed()) return false;
  out.clear();
  serializeJson(o, out);
  return !out.empty();
}

// Wide, strictly typed field read: present, numeric, integral and in [lo, hi].
bool intField(JsonVariantConst v, double lo, double hi, double& out) {
  Num n = num(v);
  if (!isIntVal(n) || n.v < lo || n.v > hi) return false;
  out = n.v;
  return true;
}
bool optIntField(JsonVariantConst v, double lo, double hi, double& out, double def) {
  if (v.isNull()) { out = def; return true; }
  return intField(v, lo, hi, out);
}

// Decodes and validates one cached record from wide values. Any malformed field, a pour tuple
// of the wrong shape or a thirteenth pour rejects the whole record (review #10).
bool decodeItem(JsonVariantConst ov, xb::Recipe& out, const xb::ValidateOptions& opt) {
  if (!ov.is<JsonObjectConst>() || !ov["n"].is<const char*>()) return false;
  JsonArrayConst ps = ov["p"].as<JsonArrayConst>();
  if (!ov["p"].is<JsonArrayConst>() || ps.size() < 1 || ps.size() > xb::kMaxPours) return false;
  double id, src, model, cup, acc, dose, g, rpm, rd, bm, bv, bt, q, u;
  if (!intField(ov["i"], 1, 4294967295.0, id) || !intField(ov["o"], 0, 3, src) || !intField(ov["m"], 0, 2, model) ||
      !intField(ov["c"], 0, 4, cup) || !optIntField(ov["a"], 0, 7, acc, 0) || !intField(ov["d"], 0, 255, dose) ||
      !intField(ov["g"], 0, 255, g) || !intField(ov["r"], 0, 255, rpm) || !optIntField(ov["rd"], 0, 1, rd, 0) ||
      !optIntField(ov["bm"], 0, (1u << xb::kMaxPours) - 1, bm, 0) || !optIntField(ov["bv"], 0, 65535, bv, 0) ||
      !optIntField(ov["bt"], 0, 255, bt, 0) || !optIntField(ov["q"], 0, 65535, q, 0) ||
      !intField(ov["u"], 0, double(xb::Unsendable::Unreadable), u))
    return false;
  if (ov["s"].is<const char*>() && std::strlen(ov["s"].as<const char*>()) > xb::kShareIdBytes) return false;

  xb::RecipeInput in;
  in.id = uint32_t(id);
  in.name = ov["n"].as<const char*>();
  in.shareId = ov["s"].is<const char*>() ? ov["s"].as<const char*>() : "";
  in.source = xb::Source(int(src));
  in.model = int(model);
  in.cupType = int(cup);
  in.accent = int(acc);
  in.dose = dose;
  // grind 0 = off; anything else is validated by buildRecipe as wide (257 stays 257 -> invalid)
  in.grinder = g == 0 ? xb::GrinderInput::Off : xb::GrinderInput::On;
  in.grind = g;
  in.rpmPresent = g != 0 && rd == 0;
  in.rpm = rpm;
  in.bypassFlag = bv > 0;
  in.bypassMl = bv;
  in.bypassTemp = bt;
  in.ratioDisplay = q / 10.0;
  in.pourCount = ps.size();
  size_t i = 0;
  for (JsonVariantConst pv : ps) {
    if (!pv.is<JsonArrayConst>()) return false;
    JsonArrayConst a = pv.as<JsonArrayConst>();
    if (a.size() != 6) return false;
    double ml, t, pat, vib, pause, f10;
    if (!intField(a[0], 0, 65535, ml) || !intField(a[1], 0, 255, t) || !intField(a[2], 0, 255, pat) ||
        !intField(a[3], 0, 3, vib) || !intField(a[4], 0, 255, pause) || !intField(a[5], 0, 255, f10))
      return false;
    xb::PourInput& p = in.pours[i];
    p.ml = ml;
    p.tempIsBP = (uint32_t(bm) >> i) & 1u;
    p.tempC = p.tempIsBP ? 99.4 : t;
    p.pattern = pat <= 2 ? int(pat) : -1;
    p.vibBefore = uint32_t(vib) & 1u;
    p.vibAfter = (uint32_t(vib) & 2u) != 0;
    p.pauseS = pause;
    p.flow = f10 / 10.0;
    ++i;
  }
  xb::buildRecipe(in, out, opt);  // the cache is not trusted: every rule runs again
  // A stored reason is kept (never upgraded to sendable by a re-check): the cache holds narrowed
  // values (flow 3.54 is stored as 35, an invalid grinder as off) that could pass a rule the wide
  // value failed. Except VESSEL, ORIGINAL, BYPASS, TEA and RATIO, gates relaxed since: they are
  // checked last, so a stored one means every numeric rule had passed, and the rules after them
  // (model, cup) re-run on lossless fields. DOSE / TEMPERATURE badges clear on the next sync.
  const xb::Unsendable stored = xb::Unsendable(int(u));
  // TEA (now uploaded) and RATIO (tea ratio, no-grind saturation) are recorded only after every
  // numeric rule passed, and the ratio / tea rules re-run on lossless fields (ml, dose, cup).
  const bool relaxed = stored == xb::Unsendable::VesselUnqualified || stored == xb::Unsendable::OriginalModel ||
                       stored == xb::Unsendable::Bypass || stored == xb::Unsendable::Tea ||
                       stored == xb::Unsendable::Ratio;
  if (u != 0 && !relaxed) out.unsendable = stored;
  return true;
}
}  // namespace

bool encodeCacheStream(uint32_t member, uint32_t syncedAt, const xb::Recipe* items, size_t n, CacheWriteFn write,
                       void* ctx) {
  char head[96];
  std::snprintf(head, sizeof head, "{\"v\":1,\"member\":%lu,\"synced_at\":%lu,\"items\":[",
                (unsigned long)member, (unsigned long)syncedAt);
  if (!write(ctx, head, std::strlen(head))) return false;
  std::string one;
  for (size_t k = 0; k < n; ++k) {
    if (!encodeItem(items[k], one)) return false;
    if (k && !write(ctx, ",", 1)) return false;
    if (!write(ctx, one.data(), one.size())) return false;
  }
  // "complete" is written last: a truncated file is incomplete as well as unparseable.
  static const char tail[] = "],\"complete\":true}";
  return write(ctx, tail, sizeof tail - 1);
}

bool encodeCache(uint32_t member, uint32_t syncedAt, const std::vector<xb::Recipe>& items, std::string& out) {
  out.clear();
  auto w = [](void* c, const char* d, size_t len) {
    static_cast<std::string*>(c)->append(d, len);
    return true;
  };
  return encodeCacheStream(member, syncedAt, items.data(), items.size(), w, &out);
}

std::string encodeCache(uint32_t member, uint32_t syncedAt, const std::vector<xb::Recipe>& items) {
  std::string out;
  if (!encodeCache(member, syncedAt, items, out)) out.clear();
  return out;
}

bool decodeCache(const char* json, size_t n, uint32_t expectMember, std::vector<xb::Recipe>& items,
                 uint32_t* syncedAt, const xb::ValidateOptions& opt, size_t* rejected) {
  items.clear();
  if (rejected) *rejected = 0;
  JsonDocument d;
  if (deserializeJson(d, json, n) != DeserializationError::Ok) return false;
  if ((d["v"] | 0) != 1 || !(d["complete"] | false)) return false;
  if ((d["member"] | 0xFFFFFFFFu) != expectMember) return false;  // cache bound to its member
  if (!d["items"].is<JsonArrayConst>()) return false;
  if (syncedAt) *syncedAt = d["synced_at"] | 0u;
  for (JsonVariantConst o : d["items"].as<JsonArrayConst>()) {
    xb::Recipe r;
    if (!decodeItem(o, r, opt)) {
      if (rejected) ++*rejected;
      continue;  // the whole record is rejected; never a truncated prefix
    }
    items.push_back(r);
  }
  return true;
}

size_t dedupeIds(std::vector<xb::Recipe>& items) {
  size_t dropped = 0;
  std::vector<xb::Recipe> out;
  out.reserve(items.size());
  for (const auto& r : items) {
    bool dup = false;
    for (const auto& x : out)
      if (x.id == r.id) { dup = true; break; }
    if (dup) ++dropped;
    else out.push_back(r);
  }
  items.swap(out);
  return dropped;
}

}  // namespace xc
