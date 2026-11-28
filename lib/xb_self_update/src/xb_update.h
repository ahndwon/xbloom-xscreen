#pragma once

#include <ArduinoJson.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace upd {

using View = std::string_view;
constexpr View kReleaseHost = "github.com";
constexpr View kReleasePath = "/ahndwon/xbloom-xscreen/releases/download/";
constexpr char kLatest[] = "https://github.com/ahndwon/xbloom-xscreen/releases/latest/download/manifest.json";
constexpr View kLatestPath = View(kLatest).substr(View("https://").size() + kReleaseHost.size());
constexpr size_t kMaxUrl = 2048, kManifestBytes = 2048;
constexpr unsigned kMaxRedirects = 4;
enum class Result : uint8_t { Ok, Network, Size, Checksum, Flash, Cancelled };

inline bool digit(char c) { return c >= '0' && c <= '9'; }
inline bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
inline bool starts(View value, View prefix) { return value.substr(0, prefix.size()) == prefix; }
inline int hex(char c) {
  if (digit(c)) return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}
inline View take(View& value, char delimiter) {
  const auto end = value.find(delimiter);
  const auto part = value.substr(0, end);
  value.remove_prefix(end == View::npos ? value.size() : end + 1);
  return part;
}

struct Version {
  uint32_t number[3]{};
  View pre;
};
inline bool semver(View text, Version& version) {
  if (text.empty() || text.size() > 31) return false;
  if (text.front() == 'v') text.remove_prefix(1);
  const bool prerelease = text.find('-') != View::npos;
  auto core = take(text, '-');
  version.pre = text;
  for (unsigned i = 0; i < 3; ++i) {
    if ((core.find('.') != View::npos) != (i < 2)) return false;
    const auto part = take(core, '.');
    if (part.empty() || part.size() > 9 || (part.size() > 1 && part.front() == '0')) return false;
    uint32_t n = 0;
    for (char c : part) {
      if (!digit(c)) return false;
      n = n * 10 + c - '0';
    }
    version.number[i] = n;
  }
  if (prerelease && (text.empty() || text.back() == '.')) return false;
  while (!text.empty()) {
    const auto part = take(text, '.');
    if (part.empty()) return false;
    bool numeric = true;
    for (char c : part) {
      if (!digit(c) && !letter(c) && c != '-') return false;
      numeric &= digit(c);
    }
    if (numeric && part.size() > 1 && part.front() == '0') return false;
  }
  return true;
}

inline int compare(Version a, Version b) {
  for (unsigned i = 0; i < 3; ++i) {
    if (a.number[i] != b.number[i]) return a.number[i] < b.number[i] ? -1 : 1;
  }
  if (a.pre.empty() != b.pre.empty()) return a.pre.empty() ? 1 : -1;
  while (!a.pre.empty() && !b.pre.empty()) {
    const auto x = take(a.pre, '.'), y = take(b.pre, '.');
    if (x == y) continue;
    const bool nx = std::all_of(x.begin(), x.end(), digit);
    const bool ny = std::all_of(y.begin(), y.end(), digit);
    if (nx != ny) return nx ? -1 : 1;
    if (nx && x.size() != y.size()) return x.size() < y.size() ? -1 : 1;
    return x < y ? -1 : 1;
  }
  return a.pre.empty() == b.pre.empty() ? 0 : a.pre.empty() ? -1 : 1;
}

inline bool orderedBuild(View running, Version& version) {
  if (!semver(running, version)) return false;
  const auto suffix = version.pre;
  if (suffix == "dirty" || (suffix.size() > 6 && suffix.substr(suffix.size() - 6) == "-dirty")) return false;
  // git describe emits <tag>-<distance>-g<hex>. SemVer cannot order that as a commit distance.
  const auto git = suffix.rfind("-g");
  if (git == View::npos || git == 0 || git + 2 == suffix.size()) return true;
  auto distance = suffix.substr(0, git);
  const auto dash = distance.rfind('-');
  if (dash != View::npos) distance.remove_prefix(dash + 1);
  return distance.empty() || !std::all_of(distance.begin(), distance.end(), digit) ||
         !std::all_of(suffix.begin() + git + 2, suffix.end(), [](char c) { return hex(c) >= 0; });
}

inline bool releaseTag(View tag) {
  Version v;
  return starts(tag, "v") && semver(tag, v) && v.pre.empty();
}

struct Url { View host, target; };

inline bool releaseHostAllowed(View host) {
  return host == kReleaseHost || host == "objects.githubusercontent.com" ||
         host == "release-assets.githubusercontent.com";
}

inline bool url(View raw, Url& out) {
  if (raw.size() > kMaxUrl || !starts(raw, "https://")) return false;
  raw.remove_prefix(8);
  const auto slash = raw.find('/');
  if (slash == View::npos) return false;
  out = {raw.substr(0, slash), raw.substr(slash)};
  if (!releaseHostAllowed(out.host)) return false;
  for (char c : out.target) if (c <= ' ' || c >= 127 || c == '\\' || c == '#') return false;
  const auto path = out.target.substr(0, out.target.find('?'));
  if (starts(path, "//") || path.find("/../") != View::npos || path.find("/./") != View::npos ||
      (path.size() >= 3 && path.substr(path.size() - 3) == "/..") ||
      (path.size() >= 2 && path.substr(path.size() - 2) == "/.")) return false;
  if (out.host != kReleaseHost) return true;
  if (out.target == kLatestPath) return true;
  if (path != out.target || !starts(path, kReleasePath)) return false;
  auto tagAndFile = path.substr(kReleasePath.size());
  auto tag = take(tagAndFile, '/');
  return releaseTag(tag) && (tagAndFile == "manifest.json" || tagAndFile == "firmware.bin");
}

inline bool copy(View src, char* dst, size_t capacity) {
  if (src.empty() || src.size() >= capacity) return false;
  memcpy(dst, src.data(), src.size());
  dst[src.size()] = 0;
  return true;
}

class Redirects {
 public:
  bool follow(View current, View location, char (&next)[kMaxUrl + 1]) {
    View rejectedHost;
    return resolve(current, location, next, rejectedHost) == nullptr;
  }

  const char* resolve(View current, View location, char (&next)[kMaxUrl + 1], View& rejectedHost) {
    if (count_ == kMaxRedirects) return "Too many redirects";
    if (location.empty()) return "Redirect Location missing";
    if (starts(location, "//")) return "Invalid release redirect";
    Url from, to;
    if (!url(current, from)) return "Invalid release redirect";
    size_t prefix = 0;
    if (!starts(location, "https://")) {
      const auto colon = location.find(':');
      if (colon < location.find_first_of("/?")) return "Invalid release redirect";
      const auto path = current.substr(0, current.find('?'));
      prefix = location.front() == '/' ? 8 + from.host.size()
               : location.front() == '?' ? path.size() : path.rfind('/') + 1;
    }
    if (prefix + location.size() > kMaxUrl) return "Invalid release redirect";
    memcpy(next, current.data(), prefix);
    memcpy(next + prefix, location.data(), location.size());
    next[prefix + location.size()] = 0;
    if (!url(next, to)) {
      if (!to.host.empty() && !releaseHostAllowed(to.host)) {
        // Only a bare hostname is safe to log. Reject userinfo and URL delimiters.
        if (to.host.size() <= 253 && std::all_of(to.host.begin(), to.host.end(), [](char c) {
              return letter(c) || digit(c) || c == '.' || c == '-';
            })) rejectedHost = to.host;
        return "Disallowed redirect host";
      }
      return "Invalid release redirect";
    }
    // The latest alias may resolve to a tagged manifest. Tagged downloads can only go to a CDN.
    if (to.host == kReleaseHost &&
        (from.host != kReleaseHost || from.target != kLatestPath || to.target == kLatestPath ||
         to.target.substr(to.target.rfind('/') + 1) != "manifest.json")) return "Invalid release redirect";
    if (!count_) seen_[0] = hash(current);
    const auto h = hash(next);
    for (unsigned i = 0; i <= count_; ++i) if (seen_[i] == h) return "Invalid release redirect";
    seen_[++count_] = h;
    return nullptr;
  }

 private:
  static uint64_t hash(View v) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : v) h = (h ^ c) * 1099511628211ULL;
    return h;
  }
  uint64_t seen_[kMaxRedirects + 1]{};
  unsigned count_ = 0;
};

inline bool firmwareUrl(View tag, char (&out)[128]) {
  if (!releaseTag(tag)) return false;
  constexpr View base = "https://github.com/ahndwon/xbloom-xscreen/releases/download/";
  memcpy(out, base.data(), base.size());
  memcpy(out + base.size(), tag.data(), tag.size());
  strcpy(out + base.size() + tag.size(), "/firmware.bin");
  return true;
}

struct Manifest {
  uint32_t size = 0;
  uint8_t sha[32]{};
  char tag[32]{};
};

// ArduinoJson stops at the first complete object. Ensure the entire payload is strict JSON
// before extracting the few fields we need. Recursion, strings and total input are bounded.
class JsonSyntax {
 public:
  explicit JsonSyntax(View in) : in_(in) {}
  bool object() {
    space();
    if (front() != '{' || !value(0)) return false;
    space();
    return in_.empty();
  }

 private:
  char front() const { return in_.empty() ? 0 : in_.front(); }
  bool eat(char c) {
    if (front() != c || in_.empty()) return false;
    in_.remove_prefix(1);
    return true;
  }
  void space() { while (front() && strchr(" \t\r\n", front())) in_.remove_prefix(1); }
  bool string() {
    if (!eat('"')) return false;
    for (size_t n = 0; n <= 8192 && !in_.empty(); ++n) {
      const unsigned char c = front();
      in_.remove_prefix(1);
      if (c == '"') return true;
      if (c < 32) return false;
      if (c != '\\') continue;
      if (eat('u')) {
        for (int i = 0; i < 4; ++i) {
          if (hex(front()) < 0) return false;
          in_.remove_prefix(1);
        }
      } else {
        if (!front() || !strchr("\"\\/bfnrt", front())) return false;
        in_.remove_prefix(1);
      }
    }
    return false;
  }
  bool digits() {
    if (!digit(front())) return false;
    do { in_.remove_prefix(1); } while (digit(front()));
    return true;
  }
  bool number() {
    eat('-');
    if (!eat('0') && !digits()) return false;
    if (eat('.') && !digits()) return false;
    if (eat('e') || eat('E')) {
      if (!eat('+')) eat('-');
      if (!digits()) return false;
    }
    return true;
  }
  bool value(unsigned depth) {
    if (depth > 12) return false;
    space();
    if (front() == '"') return string();
    const bool obj = eat('{');
    if (obj || eat('[')) {
      const char end = obj ? '}' : ']';
      space();
      if (eat(end)) return true;
      do {
        space();
        if (obj) {
          if (!string()) return false;
          space();
          if (!eat(':')) return false;
        }
        if (!value(depth + 1)) return false;
        space();
      } while (eat(','));
      return eat(end);
    }
    for (View literal : {"true", "false", "null"}) {
      if (starts(in_, literal)) {
        in_.remove_prefix(literal.size());
        return true;
      }
    }
    return number();
  }
  View in_;
};

inline View field(JsonVariantConst value) {
  const auto s = value.as<JsonString>();
  return s.isNull() ? View{} : View(s.c_str(), s.size());
}

inline const char* parseManifest(View input, uint32_t slot, Manifest& out, const char*& missing) {
  missing = nullptr;
  if (input.size() > kManifestBytes || !JsonSyntax(input).object()) return "Invalid manifest JSON";
  JsonDocument doc;
  if (deserializeJson(doc, input.data(), input.size(), DeserializationOption::NestingLimit(12)))
    return "Invalid manifest JSON";
  for (const char* key : {"version", "tag", "name", "board", "file", "image_type", "chip", "size", "sha256"}) {
    if (doc[key].isNull()) {
      missing = key;
      return "Manifest field missing";
    }
  }
  const auto tag = field(doc["tag"]), version = field(doc["version"]);
  if (!releaseTag(tag) || (version != tag && version != tag.substr(1))) return "Invalid manifest version";
  if (field(doc["board"]) != "t_rgb_21" || field(doc["chip"]) != "esp32s3") return "Update board mismatch";
  if (field(doc["name"]) != "xbloom-xscreen" || field(doc["file"]) != "firmware.bin" ||
      field(doc["image_type"]) != "app-only") return "Invalid release metadata";
  Manifest result;
  copy(tag, result.tag, sizeof result.tag);
  result.size = doc["size"].as<uint32_t>();
  if (!doc["size"].is<uint32_t>() || result.size < 256 || result.size > slot) return "Update size mismatch";
  const auto sha = field(doc["sha256"]);
  if (sha.size() != 64) return "Invalid manifest SHA-256";
  for (size_t i = 0; i < sizeof result.sha; ++i) {
    const int hi = hex(sha[2 * i]), lo = hex(sha[2 * i + 1]);
    if (hi < 0 || lo < 0) return "Invalid manifest SHA-256";
    result.sha[i] = uint8_t(hi * 16 + lo);
  }
  out = result;
  return nullptr;
}

// Reader returns bytes, 0 at end of body, or a negative error. Writer owns cleanup after
// begin; finish validates the image without selecting it. claim is the cancellation boundary.
template<class Reader, class Writer, class Digest, class Stop, class Progress, class Claim>
Result install(const Manifest& m, uint8_t* buffer, size_t capacity, Reader& reader, Writer& writer,
               Digest& sha, Stop stop, Progress progress, Claim claim) {
  if (stop()) return Result::Cancelled;
  if (!writer.begin(m.size)) return Result::Flash;
  const auto fail = [&](Result r) { writer.abort(); return r; };
  uint32_t size = 0;
  while (!stop()) {
    const int n = reader.read(buffer, capacity);
    if (stop()) return fail(Result::Cancelled);
    if (n < 0) return fail(Result::Network);
    if (!n) break;
    if (size_t(n) > capacity || uint32_t(n) > m.size - size) return fail(Result::Size);
    if (!sha.add(buffer, size_t(n)) || !writer.write(buffer, size_t(n))) return fail(Result::Flash);
    size += n;
    progress(size, m.size);
  }
  if (stop()) return fail(Result::Cancelled);
  if (size != m.size) return fail(Result::Size);
  uint8_t digest[32];
  if (!sha.finish(digest) || memcmp(digest, m.sha, sizeof digest)) return fail(Result::Checksum);
  if (stop()) return fail(Result::Cancelled);
  if (!writer.finish()) return fail(Result::Flash);
  if (stop() || !claim()) return fail(Result::Cancelled);
  if (!writer.setBoot()) return fail(Result::Flash);
  return Result::Ok;
}

}  // namespace upd
