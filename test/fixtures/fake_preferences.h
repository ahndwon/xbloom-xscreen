// Native fake of the Arduino-ESP32 Preferences API used by src/app/settings.cpp and favorites.cpp: an in-memory
// store per namespace that records every write, so tests can prove which keys a setter touches.
#pragma once
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

struct FakeNvs {
  std::map<std::string, std::map<std::string, std::string>> ns;  // namespace -> key -> bytes
  std::vector<std::string> writes;                               // "ns/key" per put / remove
};
inline FakeNvs& fakeNvs() {
  static FakeNvs n;
  return n;
}

class Preferences {
 public:
  bool begin(const char* name, bool) { ns_ = name; fakeNvs().ns[ns_]; return true; }
  bool isKey(const char* k) { return kv().count(k) > 0; }
  bool remove(const char* k) { log(k); return kv().erase(k) > 0; }
  bool clear() { log("*"); kv().clear(); return true; }
  bool getBool(const char* k, bool d) { return get<uint8_t>(k, d) != 0; }
  size_t putBool(const char* k, bool v) { return put<uint8_t>(k, v ? 1 : 0); }
  uint8_t getUChar(const char* k, uint8_t d) { return get<uint8_t>(k, d); }
  size_t putUChar(const char* k, uint8_t v) { return put(k, v); }
  uint16_t getUShort(const char* k, uint16_t d) { return get<uint16_t>(k, d); }
  size_t putUShort(const char* k, uint16_t v) { return put(k, v); }
  uint32_t getULong(const char* k, uint32_t d) { return get<uint32_t>(k, d); }
  size_t putULong(const char* k, uint32_t v) { return put(k, v); }
  size_t getString(const char* k, char* out, size_t cap) {
    if (!isKey(k) || !cap) return 0;
    const std::string& v = kv()[k];
    const size_t n = v.size() < cap - 1 ? v.size() : cap - 1;
    std::memcpy(out, v.data(), n);
    out[n] = 0;
    return n + 1;
  }
  size_t putString(const char* k, const char* v) { log(k); kv()[k] = v ? v : ""; return kv()[k].size(); }
  size_t getBytesLength(const char* k) { return isKey(k) ? kv()[k].size() : 0; }
  size_t getBytes(const char* k, void* out, size_t cap) {
    if (!isKey(k) || kv()[k].size() > cap) return 0;
    std::memcpy(out, kv()[k].data(), kv()[k].size());
    return kv()[k].size();
  }
  size_t putBytes(const char* k, const void* v, size_t n) {
    log(k);
    kv()[k] = std::string(static_cast<const char*>(v), n);
    return n;
  }

 private:
  std::string ns_;
  std::map<std::string, std::string>& kv() { return fakeNvs().ns[ns_]; }
  void log(const char* k) { fakeNvs().writes.push_back(ns_ + "/" + k); }
  template <class T> T get(const char* k, T d) {
    if (!isKey(k) || kv()[k].size() != sizeof(T)) return d;
    T v;
    std::memcpy(&v, kv()[k].data(), sizeof v);
    return v;
  }
  template <class T> size_t put(const char* k, T v) {
    log(k);
    kv()[k] = std::string(reinterpret_cast<const char*>(&v), sizeof v);
    return sizeof v;
  }
};
