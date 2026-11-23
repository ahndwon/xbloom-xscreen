#include "recipe_store.h"

#include <FS.h>
#include <LittleFS.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <string>

#include "samples.h"
#include "xc_map.h"

namespace store {

namespace {
SemaphoreHandle_t s_mx = nullptr;
RecipeVec* s_account = nullptr;
RecipeVec* s_local = nullptr;
RecipeVec* s_samples = nullptr;
uint32_t s_version = 1;
uint32_t s_lastSync = 0;
uint32_t s_member = 0;
uint32_t s_nextLocal = 0x80000001u;
bool s_fsOk = false;

constexpr const char* kAccountPath = "/recipes.json";
constexpr const char* kLocalPath = "/local.json";

struct Lock {
  Lock() { xSemaphoreTake(s_mx, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(s_mx); }
};

bool readFile(const char* path, std::string& out) {
  if (!s_fsOk || !LittleFS.exists(path)) return false;
  File f = LittleFS.open(path, "r");
  if (!f) return false;
  out.resize(f.size());
  const size_t n = f.read(reinterpret_cast<uint8_t*>(&out[0]), out.size());
  f.close();
  return n == out.size();
}

// Atomic: write tmp, then rename over the target.
bool writeAtomic(const char* path, const std::string& data) {
  if (!s_fsOk) return false;
  std::string tmp = std::string(path) + ".tmp";
  File f = LittleFS.open(tmp.c_str(), "w");
  if (!f) return false;
  const size_t n = f.write(reinterpret_cast<const uint8_t*>(data.data()), data.size());
  f.close();
  if (n != data.size()) {
    LittleFS.remove(tmp.c_str());
    return false;
  }
  LittleFS.remove(path);
  return LittleFS.rename(tmp.c_str(), path);
}

void load(const char* path, uint32_t member, RecipeVec& into, uint32_t* synced) {
  std::string json;
  if (!readFile(path, json)) return;
  std::vector<xb::Recipe> items;
  if (!xc::decodeCache(json.data(), json.size(), member, items, synced)) {
    LittleFS.remove(path);  // wrong member, incomplete or corrupt: ignored and deleted
    return;
  }
  for (auto& r : items) into.push_back(r);
}

bool visible(const xb::Recipe& r, bool includeOriginal) { return includeOriginal || r.model != 2; }

const xb::Recipe* nth(size_t index, bool includeOriginal) {
  for (RecipeVec* v : {s_account, s_local, s_samples})
    for (const auto& r : *v)
      if (visible(r, includeOriginal) && index-- == 0) return &r;
  return nullptr;
}
}  // namespace

void begin(uint32_t member) {
  s_mx = xSemaphoreCreateMutex();
  s_account = new RecipeVec();
  s_local = new RecipeVec();
  s_samples = new RecipeVec();
  s_member = member;
  s_fsOk = LittleFS.begin(true);
  if (member) load(kAccountPath, member, *s_account, &s_lastSync);
  else if (s_fsOk) LittleFS.remove(kAccountPath);
  load(kLocalPath, 0, *s_local, nullptr);
  for (const auto& r : *s_local)
    if (r.id >= s_nextLocal && r.id < kSampleIdBase) s_nextLocal = r.id + 1;
  uint32_t id = kSampleIdBase;
  for (const char* js : kSampleRecipes) {
    JsonDocument d;
    deserializeJson(d, js);
    xb::Recipe r;
    xc::parseManualRecipe(d.as<JsonVariantConst>(), ++id, xb::Source::Sample, r);
    s_samples->push_back(r);
  }
}

uint32_t version() { return s_version; }
uint32_t lastSync() { return s_lastSync; }

size_t count(bool includeOriginal) {
  Lock l;
  size_t n = 0;
  for (RecipeVec* v : {s_account, s_local, s_samples})
    for (const auto& r : *v) n += visible(r, includeOriginal);
  return n;
}

bool at(size_t index, bool includeOriginal, xb::Recipe& out) {
  Lock l;
  const xb::Recipe* r = nth(index, includeOriginal);
  if (!r) return false;
  out = *r;
  return true;
}

bool byId(uint32_t id, xb::Recipe& out) {
  Lock l;
  for (RecipeVec* v : {s_account, s_local, s_samples})
    for (const auto& r : *v)
      if (r.id == id) {
        out = r;
        return true;
      }
  return false;
}

bool replaceAccount(const RecipeVec& items, uint32_t member, uint32_t syncedAt) {
  std::vector<xb::Recipe> copy(items.begin(), items.end());
  const std::string json = xc::encodeCache(member, syncedAt, copy);
  const bool written = writeAtomic(kAccountPath, json);
  Lock l;
  *s_account = items;
  s_member = member;
  s_lastSync = syncedAt;
  ++s_version;
  return written;
}

uint32_t nextLocalId() {
  Lock l;
  return s_nextLocal++;
}

bool addLocal(xb::Recipe r) {
  std::vector<xb::Recipe> copy;
  {
    Lock l;
    for (auto& x : *s_local)
      if (x.id == r.id || (r.shareId[0] && !strcmp(x.shareId, r.shareId))) {
        r.id = x.id;
        x = r;
        goto replaced;
      }
    s_local->push_back(r);
  replaced:
    copy.assign(s_local->begin(), s_local->end());
    ++s_version;
  }
  return writeAtomic(kLocalPath, xc::encodeCache(0, 0, copy));
}

void clearAccount() {
  {
    Lock l;
    s_account->clear();
    s_member = 0;
    s_lastSync = 0;
    ++s_version;
  }
  if (s_fsOk) {
    LittleFS.remove(kAccountPath);
    LittleFS.remove("/recipes.json.tmp");
  }
}

void clearAll() {
  {
    Lock l;
    s_account->clear();
    s_local->clear();
    s_member = 0;
    s_lastSync = 0;
    ++s_version;
  }
  if (s_fsOk) {
    LittleFS.end();
    LittleFS.format();
    s_fsOk = LittleFS.begin(true);
  }
}

bool accountCacheExists() { return s_fsOk && LittleFS.exists(kAccountPath); }

}  // namespace store
