#include "xc_forms.h"

#include <cstdio>
#include <cstring>

#include "xb_recipe.h"
#include "xc_crypto.h"

namespace xc {

const char* cloudErrText(CloudErr e) {
  switch (e) {
    case CloudErr::None: return "";
    case CloudErr::Time: return "Clock not set";
    case CloudErr::Network: return "Offline";
    case CloudErr::Tls: return "Secure connection failed";
    case CloudErr::Http: return "xBloom replied with an error";
    case CloudErr::Format: return "xBloom sent a reply we could not read";
    case CloudErr::Rejected: return "xBloom rejected the request";
    case CloudErr::Shape: return "Unexpected reply from xBloom";
    case CloudErr::NoMemory: return "Out of memory";
  }
  return "?";
}

bool jsonEscapeInto(char* out, size_t cap, size_t& pos, const char* s) {
  for (; *s; ++s) {
    const unsigned char c = static_cast<unsigned char>(*s);
    char esc[8];
    const char* w = nullptr;
    size_t wl = 1;
    char one = char(c);
    switch (c) {
      case '"': w = "\\\""; wl = 2; break;
      case '\\': w = "\\\\"; wl = 2; break;
      case '\n': w = "\\n"; wl = 2; break;
      case '\r': w = "\\r"; wl = 2; break;
      case '\t': w = "\\t"; wl = 2; break;
      default:
        if (c < 0x20) {
          std::snprintf(esc, sizeof esc, "\\u%04x", c);
          w = esc;
          wl = 6;
        } else {
          w = &one;
        }
    }
    if (pos + wl >= cap) return false;
    std::memcpy(out + pos, w, wl);
    pos += wl;
  }
  return true;
}

static bool put(char* out, size_t cap, size_t& pos, const char* lit) {
  const size_t n = std::strlen(lit);
  if (pos + n >= cap) return false;
  std::memcpy(out + pos, lit, n);
  pos += n;
  return true;
}

size_t buildLoginJson(char* buf, size_t cap, const char* email, const char* password) {
  size_t pos = 0;
  char tail[160];
  std::snprintf(tail, sizeof tail,
                "\",\"jpushId\":\"\",\"interfaceVersion\":%ld,\"skey\":\"%s\",\"phoneType\":\"Android\","
                "\"clientType\":2,\"languageType\":1}",
                kInterfaceVersion, kSkey);
  const bool ok = put(buf, cap, pos, "{\"email\":\"") && jsonEscapeInto(buf, cap, pos, email) &&
                  put(buf, cap, pos, "\",\"password\":\"") && jsonEscapeInto(buf, cap, pos, password) &&
                  put(buf, cap, pos, tail);
  if (!ok) {
    secureZero(buf, cap);
    return 0;
  }
  buf[pos] = '\0';
  return pos;
}

std::string buildListForm(const Session& s, int pageNumber, int countPerPage, int adaptedModel) {
  JsonDocument d;
  d["interfaceVersion"] = kInterfaceVersion;
  d["skey"] = kSkey;
  d["phoneType"] = "Android";
  d["clientType"] = 2;
  d["languageType"] = 1;
  d["memberId"] = s.memberId;
  d["token"] = static_cast<const char*>(s.token);  // verbatim
  d["pageNumber"] = pageNumber;
  d["countPerPage"] = countPerPage;
  d["adaptedModel"] = adaptedModel;
  std::string out;
  serializeJson(d, out);
  return out;
}

std::string buildDetailBody(const char* shareId) {
  JsonDocument d;
  d["tableIdOfRSA"] = shareId;
  d["interfaceVersion"] = kPublicInterfaceVersion;
  d["skey"] = kSkey;
  std::string out;
  serializeJson(d, out);
  return out;
}

static int hexv(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool parseShareId(const char* in, char* out, size_t cap) {
  if (!in || !out || cap < 2) return false;
  while (*in == ' ' || *in == '\t' || *in == '\n' || *in == '\r') ++in;
  const char* id = std::strstr(in, "id=");
  const char* p = id ? id + 3 : in;
  size_t o = 0;
  for (; *p && *p != '&' && *p != '#' && *p != ' ' && *p != '\r' && *p != '\n'; ++p) {
    char c = *p;
    if (c == '%' && hexv(p[1]) >= 0 && hexv(p[2]) >= 0) {  // URL-decoded exactly once
      c = char(hexv(p[1]) * 16 + hexv(p[2]));
      p += 2;
    }
    if (o + 1 >= cap) return false;
    out[o++] = c;
  }
  out[o] = '\0';
  return o > 0;
}

Envelope classify(int httpStatus, bool jsonOk, JsonVariantConst root) {
  Envelope e;
  e.http = httpStatus;
  if (httpStatus < 200 || httpStatus > 299) {
    e.err = CloudErr::Http;
    return e;
  }
  if (!jsonOk || !root.is<JsonObjectConst>() || !root["result"].is<const char*>()) {
    e.err = CloudErr::Format;  // captive portal, proxy page, ...
    return e;
  }
  if (std::strcmp(root["result"].as<const char*>(), "success") != 0) {
    e.err = CloudErr::Rejected;
    const char* info = root["info"] | "";
    xb::copyUtf8Trunc(e.info, sizeof e.info - 1, info);
    return e;
  }
  return e;
}

CloudErr parseLogin(JsonVariantConst root, Session& out) {
  out = Session();
  JsonVariantConst tok = root["token"];
  JsonVariantConst mid = root["member"]["tableId"];
  if (!tok.is<const char*>() || !(mid.is<long>() || mid.is<unsigned long>())) return CloudErr::Shape;
  const char* t = tok.as<const char*>();
  const long m = mid.as<long>();
  if (!t[0] || std::strlen(t) > kTokenMax || m <= 0) return CloudErr::Shape;
  std::strcpy(out.token, t);
  out.memberId = uint32_t(m);
  return CloudErr::None;
}

bool regionFromLogin(JsonVariantConst root, char* cc, size_t cap) {
  if (!cc || cap < 2) return false;
  cc[0] = 0;
  static const char* const kKeys[] = {"countryCode", "country", "countryName", "areaCode", "phoneAreaCode",
                                      "region", "regionCode", "nation", "nationality", "area", "timeZone",
                                      "timezone", "locale"};
  JsonVariantConst objs[2] = {root["member"], root};
  for (JsonVariantConst o : objs) {
    if (!o.is<JsonObjectConst>()) continue;
    for (const char* k : kKeys) {
      JsonVariantConst v = o[k];
      char tmp[40] = {0};
      if (v.is<const char*>()) {
        const char* s = v.as<const char*>();
        if (!s || !s[0]) continue;
        std::strncpy(tmp, s, sizeof tmp - 1);
      } else if (v.is<long>() && v.as<long>() > 0) {
        std::snprintf(tmp, sizeof tmp, "%ld", v.as<long>());
      } else {
        continue;
      }
      std::strncpy(cc, tmp, cap - 1);
      cc[cap - 1] = 0;
      return true;
    }
  }
  return false;
}

namespace {
long long certKey(const CertTime& t) {
  return ((((static_cast<long long>(t.year) * 13 + t.mon) * 32 + t.day) * 24 + t.hour) * 60 + t.min) * 61 + t.sec;
}
}  // namespace

bool certTimeValid(const CertTime& from, const CertTime& to, const CertTime& now) {
  if (from.year < 1950 || to.year < 1950 || now.year < 2023) return false;
  return certKey(from) <= certKey(now) && certKey(now) <= certKey(to);
}

}  // namespace xc
