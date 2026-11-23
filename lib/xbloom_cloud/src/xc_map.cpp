#include "xc_map.h"

#include <cmath>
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
    p.vibBefore = isOne(pv["isEnableVibrationBefore"]);
    p.vibAfter = isOne(pv["isEnableVibrationAfter"]);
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
  Num id = num(vo["tableId"]);
  in.id = (id.present && id.ok && id.v > 0 && id.v < 4294967295.0) ? uint32_t(id.v) : 0;
  in.name = vo["theName"].as<const char*>();
  char share[xb::kShareIdBytes + 1] = {0};
  if (vo["shareRecipeLink"].is<const char*>()) parseShareId(vo["shareRecipeLink"].as<const char*>(), share, sizeof share);
  in.shareId = share;
  in.source = xb::Source::Cloud;
  Num model = num(vo["adaptedModel"]);
  in.model = (model.present && model.ok) ? int(model.v) : defaultModel;
  Num cup = num(vo["cupType"]);
  in.cupType = (cup.present && cup.ok) ? int(cup.v) : 0;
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
                         void* ctx, const xb::ValidateOptions& opt) {
  PageResult r;
  r.env = classify(httpStatus, jsonOk, root);
  if (r.env.err != CloudErr::None) return r;
  JsonVariantConst list = root["list"];
  if (!list.is<JsonArrayConst>()) {
    r.rows = -1;
    return r;
  }
  for (JsonVariantConst row : list.as<JsonArrayConst>()) {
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
  const char* cup = v["cup"] | "omni";
  in.cupType = !std::strcmp(cup, "xpod") ? 1 : !std::strcmp(cup, "other") ? 3 : !std::strcmp(cup, "tea") ? 4 : 2;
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
    Num ml = num(pv["ml"]), t = num(pv["temp_c"]), fl = num(pv["flow"]), pa = num(pv["pause_s"]);
    if (!ml.present || !t.present) p.present = false;
    if ((ml.present && !ml.ok) || (t.present && !t.ok) || (fl.present && !fl.ok) || (pa.present && !pa.ok))
      in.anyNonFinite = true;
    p.ml = ml.v;
    p.tempC = t.v;
    p.flow = fl.present ? fl.v : 3.0;
    p.pauseS = pa.present ? pa.v : 0;
    const char* pat = pv["pattern"] | "spiral";
    p.pattern = !std::strcmp(pat, "spiral") ? 2 : !std::strcmp(pat, "ring") ? 1 : !std::strcmp(pat, "center") ? 0 : -1;
    const char* ag = pv["agitate"] | "none";
    p.vibBefore = !std::strcmp(ag, "before") || !std::strcmp(ag, "both");
    p.vibAfter = !std::strcmp(ag, "after") || !std::strcmp(ag, "both");
  }
  return xb::buildRecipe(in, out, opt);
}

// ------------------------------------------------------------------ cache codec
std::string encodeCache(uint32_t member, uint32_t syncedAt, const std::vector<xb::Recipe>& items) {
  JsonDocument d;
  d["v"] = 1;
  d["member"] = member;
  d["synced_at"] = syncedAt;
  d["complete"] = true;
  JsonArray arr = d["items"].to<JsonArray>();
  for (const auto& r : items) {
    JsonObject o = arr.add<JsonObject>();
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
  }
  std::string out;
  serializeJson(d, out);
  return out;
}

bool decodeCache(const char* json, size_t n, uint32_t expectMember, std::vector<xb::Recipe>& items,
                 uint32_t* syncedAt, const xb::ValidateOptions& opt) {
  items.clear();
  JsonDocument d;
  if (deserializeJson(d, json, n) != DeserializationError::Ok) return false;
  if ((d["v"] | 0) != 1 || !(d["complete"] | false)) return false;
  if ((d["member"] | 0xFFFFFFFFu) != expectMember) return false;  // cache bound to its member
  if (syncedAt) *syncedAt = d["synced_at"] | 0u;
  for (JsonObjectConst o : d["items"].as<JsonArrayConst>()) {
    xb::Recipe r;
    std::memset(&r, 0, sizeof r);
    r.id = o["i"] | 0u;
    xb::copyUtf8Trunc(r.name, xb::kNameBytes, o["n"] | "");
    xb::copyUtf8Trunc(r.shareId, xb::kShareIdBytes, o["s"] | "");
    r.source = o["o"] | 0;
    r.model = o["m"] | 0;
    r.cupType = o["c"] | 0;
    r.accent = uint8_t((o["a"] | 0) % 8);
    r.doseG = o["d"] | 0;
    const int g = o["g"] | 0;
    r.grinderOn = g > 0;
    r.grind = uint8_t(g);
    r.rpm = o["r"] | 0;
    r.rpmDefaulted = (o["rd"] | 0) == 1;
    r.bpPourMask = o["bm"] | 0;
    r.bpRemapped = r.bpPourMask != 0;
    r.bypassMl = o["bv"] | 0;
    r.bypassTempC = o["bt"] | 0;
    r.ratioDisplayX10 = o["q"] | 0;
    const int u = o["u"] | 0;
    for (JsonArrayConst a : o["p"].as<JsonArrayConst>()) {
      if (r.pourCount >= xb::kMaxPours || a.size() < 6) break;
      xb::Pour& p = r.pours[r.pourCount++];
      p.ml = a[0]; p.tempC = a[1]; p.pattern = a[2]; p.vib = a[3]; p.pauseS = a[4]; p.flow10 = a[5];
    }
    if (u == 0) {
      // Re-validate what we are about to call sendable (a cache file is not trusted blindly).
      xb::RecipeInput in;
      xb::inputFromRecipe(r, in);
      xb::Recipe v;
      xb::buildRecipe(in, v, opt);
      r = v;
    } else {
      r.unsendable = xb::Unsendable(u);
    }
    items.push_back(r);
  }
  return true;
}

}  // namespace xc
