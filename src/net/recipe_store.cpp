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

std::string s_acc = "/recipes.json", s_loc = "/local.json";
#define kAccountPath s_acc.c_str()
#define kLocalPath s_loc.c_str()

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

struct FileSink {
  File* f;
  uint32_t hash;
  size_t n;
  bool (*cancelled)();
};
bool fileWrite(void* ctx, const char* d, size_t n) {
  FileSink* s = static_cast<FileSink*>(ctx);
  if (s->cancelled && s->cancelled()) return false;
  for (size_t i = 0; i < n; ++i) s->hash = (s->hash ^ uint8_t(d[i])) * 16777619u;
  s->n += n;
  return s->f->write(reinterpret_cast<const uint8_t*>(d), n) == n;
}

// Re-reads the file and checks its length and FNV-1a against what the encoder produced.
bool verifyFile(const char* path, size_t n, uint32_t hash, bool (*cancelled)()) {
  File f = LittleFS.open(path, "r");
  if (!f) return false;
  if (f.size() != n) { f.close(); return false; }
  uint8_t buf[256];
  uint32_t h = 2166136261u;
  size_t got = 0;
  while (!cancelled || !cancelled()) {
    const int k = f.read(buf, sizeof buf);
    if (k <= 0) break;
    for (int i = 0; i < k; ++i) h = (h ^ buf[i]) * 16777619u;
    got += size_t(k);
  }
  f.close();
  return got == n && h == hash;
}

// Streams the cache to path.tmp, verifies it, then replaces path. Never deletes the committed
// copy first: rename over the target; if the FS refuses, a two-generation swap via path.bak that
// load() can recover from after a power cut.
bool writeCache(const char* path, uint32_t member, uint32_t syncedAt, const xb::Recipe* items, size_t n,
                bool (*cancelled)() = nullptr, bool (*claimCommit)() = nullptr) {
  if (!s_fsOk || (cancelled && cancelled())) return false;
  const std::string tmp = std::string(path) + ".tmp", bak = std::string(path) + ".bak";
  File f = LittleFS.open(tmp.c_str(), "w");
  if (!f) return false;
  FileSink sink{&f, 2166136261u, 0, cancelled};
  bool ok = false;
  try {
    ok = xc::encodeCacheStream(member, syncedAt, items, n, fileWrite, &sink);
  } catch (...) {  // per-record std::string allocation
    ok = false;
  }
  f.close();
  if (!ok || !verifyFile(tmp.c_str(), sink.n, sink.hash, cancelled) || (claimCommit && !claimCommit())) {
    LittleFS.remove(tmp.c_str());
    return false;
  }
  if (LittleFS.rename(tmp.c_str(), path)) return true;
  if (LittleFS.exists(path)) {
    LittleFS.remove(bak.c_str());
    if (!LittleFS.rename(path, bak.c_str())) { LittleFS.remove(tmp.c_str()); return false; }
  }
  if (!LittleFS.rename(tmp.c_str(), path)) {
    LittleFS.rename(bak.c_str(), path);  // put the committed copy back
    LittleFS.remove(tmp.c_str());
    return false;
  }
  LittleFS.remove(bak.c_str());
  return true;
}

bool idFits(const char* path, uint32_t id) {
  if (s_acc == path) return id >= 1 && id <= xb::kCloudIdMax;
  return id >= xb::kLocalIdBase && id < xb::kSampleIdBase;
}

void load(const char* path, uint32_t member, RecipeVec& into, uint32_t* synced) {
  if (s_fsOk) {
    const std::string tmp = std::string(path) + ".tmp", bak = std::string(path) + ".bak";
    LittleFS.remove(tmp.c_str());  // an unverified, uncommitted write
    if (!LittleFS.exists(path) && LittleFS.exists(bak.c_str())) LittleFS.rename(bak.c_str(), path);
    else LittleFS.remove(bak.c_str());
  }
  std::string json;
  if (!readFile(path, json)) return;
  std::vector<xb::Recipe> items;
  if (!xc::decodeCache(json.data(), json.size(), member, items, synced)) {
    LittleFS.remove(path);  // wrong member, incomplete or corrupt: ignored and deleted
    return;
  }
  std::vector<xb::Recipe> ok;
  for (auto& r : items)
    if (idFits(path, r.id)) ok.push_back(r);  // ids outside the source's range are dropped
  xc::dedupeIds(ok);
  for (auto& r : ok) into.push_back(r);
}

bool visible(const xb::Recipe& r, bool includeOriginal) { return includeOriginal || r.model != 2; }

const xb::Recipe* nth(size_t index, bool includeOriginal) {
  for (RecipeVec* v : {s_account, s_local, s_samples})
    for (const auto& r : *v)
      if (visible(r, includeOriginal) && index-- == 0) return &r;
  return nullptr;
}
}  // namespace

void begin(uint32_t member, const char* root) {
  s_acc = std::string(root) + "/recipes.json";
  s_loc = std::string(root) + "/local.json";
  if (!s_mx) s_mx = xSemaphoreCreateMutex();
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

bool replaceAccount(RecipeVec& items, uint32_t member, uint32_t syncedAt,
                    bool (*cancelled)(), bool (*claimCommit)()) {
  if (items.size() > kMaxAccountRecipes) return false;
  // Streamed straight from the collection: no second full copy, no full JSON tree.
  try {
    if (!writeCache(kAccountPath, member, syncedAt, items.data(), items.size(), cancelled, claimCommit)) return false;
  } catch (...) {
    return false;
  }
  Lock l;
  s_account->swap(items);
  s_member = member;
  s_lastSync = syncedAt;
  ++s_version;
  return true;
}

uint32_t nextLocalId() {
  Lock l;
  return s_nextLocal++;
}

bool addLocal(xb::Recipe r) {
  if (r.id < xb::kLocalIdBase || r.id >= xb::kSampleIdBase) return false;
  try {
    RecipeVec next;
    {
      Lock l;
      next = *s_local;
    }
    bool replaced = false;
    for (auto& x : next)
      if (x.id == r.id || (r.shareId[0] && !strcmp(x.shareId, r.shareId))) {
        r.id = x.id;
        x = r;
        replaced = true;
        break;
      }
    if (!replaced) next.push_back(r);
    if (!writeCache(kLocalPath, 0, 0, next.data(), next.size())) return false;  // storage first
    Lock l;
    s_local->swap(next);
    ++s_version;
    return true;
  } catch (...) {
    return false;
  }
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
    LittleFS.remove((s_acc + ".tmp").c_str());
    LittleFS.remove((s_acc + ".bak").c_str());
  }
}

void clearAll(bool formatFs) {
  {
    Lock l;
    s_account->clear();
    s_local->clear();
    s_member = 0;
    s_lastSync = 0;
    ++s_version;
  }
  if (s_fsOk) {
    for (const std::string& b : {s_acc, s_loc})
      for (const char* ext : {"", ".tmp", ".bak"}) LittleFS.remove((b + ext).c_str());
    if (formatFs) {  // production: no residue of anything on the filesystem
      LittleFS.end();
      LittleFS.format();
      s_fsOk = LittleFS.begin(true);
    }
  }
}

bool fileExists(const char* name) {
  if (!s_fsOk) return false;
  const std::string& base = !strcmp(name, "local.json") ? s_loc : s_acc;
  return LittleFS.exists(base.c_str());
}

bool accountCacheExists() { return s_fsOk && LittleFS.exists(kAccountPath); }

}  // namespace store
