#include "i18n_core.h"

#include <cctype>
#include <cstring>

#include "i18n_table.h"

namespace i18n {

const char* translate(Lang l, const char* en) {
  if (!en || l != Lang::Ko || !en[0]) return en;
  for (unsigned i = 0; i < kKoCount; ++i)
    if (std::strcmp(kKo[i].en, en) == 0) return kKo[i].ko;
  return en;
}

static bool ieq(const char* a, const char* b) {
  for (; *a && *b; ++a, ++b)
    if (std::tolower((unsigned char)*a) != std::tolower((unsigned char)*b)) return false;
  return *a == *b;
}

bool isKoreaCode(const char* cc) {
  if (!cc || !cc[0]) return false;
  while (*cc == ' ' || *cc == '+') ++cc;
  return ieq(cc, "KR") || ieq(cc, "KOR") || ieq(cc, "82") || ieq(cc, "0082") || ieq(cc, "Korea") ||
         ieq(cc, "South Korea") || ieq(cc, "Republic of Korea") || std::strcmp(cc, "\xED\x95\x9C\xEA\xB5\xAD") == 0 ||
         std::strcmp(cc, "\xEB\x8C\x80\xED\x95\x9C\xEB\xAF\xBC\xEA\xB5\xAD") == 0 || ieq(cc, "ko") ||
         ieq(cc, "ko-KR") || ieq(cc, "ko_KR") || ieq(cc, "Asia/Seoul");
}

bool isKoreanEmailDomain(const char* d) {
  if (!d || !d[0]) return false;
  static const char* const kDomains[] = {"naver.com", "daum.net", "hanmail.net", "kakao.com", "nate.com",
                                         "korea.com", "hotmail.co.kr", "naver.co.kr"};
  for (const char* k : kDomains)
    if (ieq(d, k)) return true;
  const size_t n = std::strlen(d);
  return n > 3 && (ieq(d + n - 3, ".kr"));
}

uint32_t decodeUtf8(const char* s, size_t* len) {
  const unsigned char* p = reinterpret_cast<const unsigned char*>(s);
  auto cont = [&](int i) { return (p[i] & 0xC0) == 0x80; };
  if (p[0] < 0x80) { *len = 1; return p[0]; }
  if ((p[0] & 0xE0) == 0xC0 && cont(1)) {
    *len = 2;
    return uint32_t(p[0] & 0x1F) << 6 | (p[1] & 0x3F);
  }
  if ((p[0] & 0xF0) == 0xE0 && cont(1) && cont(2)) {
    *len = 3;
    return uint32_t(p[0] & 0x0F) << 12 | uint32_t(p[1] & 0x3F) << 6 | (p[2] & 0x3F);
  }
  if ((p[0] & 0xF8) == 0xF0 && cont(1) && cont(2) && cont(3)) {
    *len = 4;
    return uint32_t(p[0] & 0x07) << 18 | uint32_t(p[1] & 0x3F) << 12 | uint32_t(p[2] & 0x3F) << 6 | (p[3] & 0x3F);
  }
  *len = 1;
  return 0xFFFD;
}

bool containsHangul(const char* s) {
  if (!s) return false;
  while (*s) {
    size_t n;
    const uint32_t cp = decodeUtf8(s, &n);
    if ((cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0x3131 && cp <= 0x318E) || (cp >= 0x1100 && cp <= 0x11FF))
      return true;
    s += n;
  }
  return false;
}

Lang decide(const RegionSignals& s, const char** via) {
  const char* v = "default (no Korea signal)";
  Lang l = Lang::En;
  if (s.accountCc && s.accountCc[0]) {
    l = isKoreaCode(s.accountCc) ? Lang::Ko : Lang::En;
    v = "xBloom account region";
  } else if (s.wifiCc && s.wifiCc[0]) {
    l = isKoreaCode(s.wifiCc) ? Lang::Ko : Lang::En;
    v = "Wi-Fi country code";
  } else if (s.hangulRecipes) {
    l = Lang::Ko;
    v = "Hangul in synced recipe names";
  } else if (isKoreanEmailDomain(s.emailDomain)) {
    l = Lang::Ko;
    v = "account email domain";
  }
  if (via) *via = v;
  return l;
}

// ASCII look-alikes for codepoints the fonts may lack.
static const char* lookAlike(uint32_t cp) {
  switch (cp) {
    case 0x00A0: case 0x2002: case 0x2003: case 0x2009: case 0x3000: return " ";
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2015: case 0x2212: return "-";
    case 0x2018: case 0x2019: case 0x201A: case 0x2032: return "'";
    case 0x201C: case 0x201D: case 0x201E: case 0x2033: return "\"";
    case 0x2026: return "...";
    case 0x2022: case 0x00B7: case 0x30FB: return "\xC2\xB7";
    case 0x2103: return "\xC2\xB0" "C";
    case 0x00B0: return "o";
    case 0x2122: return "TM";
    case 0xFFFD: return "";
    default: break;
  }
  if (cp >= 0xFF01 && cp <= 0xFF5E) {  // fullwidth ASCII
    static char one[2];
    one[0] = char(cp - 0xFF01 + 0x21);
    one[1] = 0;
    return one;
  }
  return nullptr;
}

size_t sanitize(const char* in, char* out, size_t cap, HasGlyph has, void* ctx) {
  size_t o = 0, changed = 0;
  if (!out || !cap) return 0;
  out[0] = 0;
  if (!in) return 0;
  auto put = [&](const char* b, size_t n) {
    if (o + n >= cap) return false;
    std::memcpy(out + o, b, n);
    o += n;
    return true;
  };
  while (*in) {
    size_t n;
    const uint32_t cp = decodeUtf8(in, &n);
    const bool ctrl = cp < 0x20 && cp != '\n';
    if (!ctrl && cp != 0xFFFD && (cp < 0x80 || !has || has(cp, ctx))) {
      if (!put(in, n)) break;
    } else {
      ++changed;
      const bool joiner = cp == 0x200B || cp == 0x200C || cp == 0x200D || cp == 0x2060 ||
                          (cp >= 0xFE00 && cp <= 0xFE0F) || cp == 0xFEFF;
      const char* alt = joiner ? "" : lookAlike(cp);
      // a look-alike is used only if it is drawable itself (ASCII always is)
      if (alt && alt[0]) {
        size_t an;
        bool drawable = true;
        for (const char* a = alt; *a; a += an) {
          const uint32_t ac = decodeUtf8(a, &an);
          if (ac >= 0x80 && has && !has(ac, ctx)) drawable = false;
        }
        if (drawable && !put(alt, std::strlen(alt))) break;
      }
    }
    in += n;
  }
  out[o] = 0;
  return changed;
}

}  // namespace i18n
