// i18n: table sanity, glyph coverage of every KO UI string and every synced recipe name against
// the generated Pretendard fonts, region decision, sanitizer.
#include <unity.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "i18n_core.h"
#include "i18n_table.h"

using namespace i18n;

void setUp() {}
void tearDown() {}

static std::string readFile(const char* rel) {
  const char* prefixes[] = {"", "../", "../../", "../../../"};
  for (const char* p : prefixes) {
    std::ifstream f(std::string(p) + rel, std::ios::binary);
    if (f) {
      std::stringstream ss;
      ss << f.rdbuf();
      return ss.str();
    }
  }
  return "";
}

static std::set<uint32_t> fontCodepoints(const char* rel) {
  std::set<uint32_t> s;
  const std::string t = readFile(rel);
  size_t pos = 0;
  while ((pos = t.find("/* U+", pos)) != std::string::npos) {
    s.insert(uint32_t(std::stoul(t.substr(pos + 5, 6), nullptr, 16)));
    pos += 5;
  }
  return s;
}

static std::set<uint32_t> g_kr20, g_kr28;

static bool drawable20(uint32_t cp, void*) { return (cp >= 0x20 && cp < 0x7F) || g_kr20.count(cp); }
// 28 px chain: Montserrat ASCII -> kr_28 -> kr_20 (theme.cpp)
static bool drawable28(uint32_t cp, void*) { return drawable20(cp, nullptr) || g_kr28.count(cp); }

static std::vector<uint32_t> missing(const char* s, bool (*has)(uint32_t, void*)) {
  std::vector<uint32_t> m;
  while (*s) {
    size_t n;
    const uint32_t cp = decodeUtf8(s, &n);
    if (cp >= 0x80 && !has(cp, nullptr)) m.push_back(cp);
    s += n;
  }
  return m;
}

static std::string specs(const char* s) {
  std::string out;
  for (const char* p = s; *p; ++p) {
    if (*p != '%') continue;
    ++p;
    if (*p == '%') continue;
    std::string one = "%";
    while (*p && !std::strchr("diouxXcspfeEgG", *p)) one += *p++;
    if (*p) one += *p;
    out += one;
    if (!*p) break;
  }
  return out;
}

static void test_fonts_loaded() {
  g_kr20 = fontCodepoints("src/ui/fonts/xb_font_kr_20.c");
  g_kr28 = fontCodepoints("src/ui/fonts/xb_font_kr_28.c");
  TEST_ASSERT_TRUE(g_kr20.size() > 11172);
  TEST_ASSERT_TRUE(g_kr28.size() > 2350);
  for (uint32_t cp : {0x2014u, 0x2013u, 0x2018u, 0x201Cu, 0x2026u, 0x00B7u, 0x00B0u, 0x2103u, 0xFF01u})
    TEST_ASSERT_TRUE_MESSAGE(g_kr20.count(cp) && g_kr28.count(cp), "punctuation in both KR fonts");
}

static void test_table_specifiers_match_and_unique() {
  std::set<std::string> seen;
  for (unsigned i = 0; i < kKoCount; ++i) {
    char msg[200];
    std::snprintf(msg, sizeof msg, "format mismatch: %s", kKo[i].en);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(specs(kKo[i].en).c_str(), specs(kKo[i].ko).c_str(), msg);
    std::snprintf(msg, sizeof msg, "duplicate key: %s", kKo[i].en);
    TEST_ASSERT_TRUE_MESSAGE(seen.insert(kKo[i].en).second, msg);
  }
}

static void test_every_ko_string_is_drawable() {
  for (unsigned i = 0; i < kKoCount; ++i) {
    const auto m = missing(kKo[i].ko, drawable20);
    char msg[160];
    std::snprintf(msg, sizeof msg, "KO string has an undrawable glyph U+%04X: %s", m.empty() ? 0u : unsigned(m[0]),
                  kKo[i].en);
    TEST_ASSERT_TRUE_MESSAGE(m.empty(), msg);
  }
}

static void test_synced_names_are_drawable_at_20_and_28() {
  std::stringstream ss(readFile("test/fixtures/synced_names.txt"));
  std::string line;
  int names = 0;
  while (std::getline(ss, line)) {
    if (line.empty() || line[0] == '#') continue;
    ++names;
    // Names with emoji (outside every font) must come out of the sanitizer drawable and
    // otherwise intact; every other name must be drawable as-is.
    bool emoji = false;
    for (const char* p = line.c_str(); *p;) {
      size_t n;
      const uint32_t cp = decodeUtf8(p, &n);
      if (cp >= 0x1F000 || (cp >= 0x2600 && cp <= 0x27BF && cp != 0x2605 && cp != 0x2606) || cp == 0xFE0F) emoji = true;
      p += n;
    }
    for (auto has : {drawable20, drawable28}) {
      char out[256];
      const size_t changed = sanitize(line.c_str(), out, sizeof out, has, nullptr);
      const auto m = missing(out, has);
      char msg[200];
      std::snprintf(msg, sizeof msg, "U+%04X not drawable in \"%s\"", m.empty() ? 0u : unsigned(m[0]), out);
      TEST_ASSERT_TRUE_MESSAGE(m.empty(), msg);
      TEST_ASSERT_TRUE_MESSAGE(std::strchr(out, '?') == nullptr || std::strchr(line.c_str(), '?'), line.c_str());
      if (!emoji) {
        TEST_ASSERT_EQUAL(0, changed);
        TEST_ASSERT_EQUAL_STRING(line.c_str(), out);
      } else {
        TEST_ASSERT_TRUE(changed > 0 && out[0]);
      }
    }
  }
  TEST_ASSERT_TRUE(names >= 13);
}

static void test_sanitize_replaces_or_drops() {
  char out[64];
  // emoji + ZWJ + variation selector dropped; Hangul kept
  TEST_ASSERT_EQUAL(4, sanitize("\xEC\xBB\xA4\xED\x94\xBC \xE2\x98\x95\xEF\xB8\x8F\xF0\x9F\x98\x80\xE2\x80\x8D", out,
                                sizeof out, drawable20, nullptr));
  TEST_ASSERT_EQUAL_STRING("\xEC\xBB\xA4\xED\x94\xBC ", out);
  // no glyphs beyond ASCII: em dash / quotes / ellipsis become ASCII look-alikes
  TEST_ASSERT_EQUAL(4, sanitize("a\xE2\x80\x94" "b \xE2\x80\x9Cq\xE2\x80\x9D\xE2\x80\xA6", out, sizeof out,
                                [](uint32_t, void*) { return false; }, nullptr));
  TEST_ASSERT_EQUAL_STRING("a-b \"q\"...", out);
  // invalid UTF-8 is dropped, never printed as '?'
  sanitize("x\xFFy", out, sizeof out, drawable20, nullptr);
  TEST_ASSERT_EQUAL_STRING("xy", out);
}

static void test_update_error_messages() {
  const Pair messages[] = {
      {"GitHub HTTP error", "GitHub 요청이 실패했어요"},
      {"Manifest body too large", "업데이트 정보가 너무 커요"},
      {"Release body truncated", "파일을 끝까지 받지 못했어요"},
      {"Invalid manifest JSON", "업데이트 정보 형식이 잘못됐어요"},
      {"Manifest field missing", "필수 업데이트 정보가 빠졌어요"},
      {"Invalid manifest version", "버전 정보가 올바르지 않아요"},
      {"Update board mismatch", "이 보드용 업데이트가 아니에요"},
      {"Invalid manifest SHA-256", "SHA-256 정보가 올바르지 않아요"},
      {"Update checksum mismatch", "파일 검증에 실패했어요"},
  };
  for (const auto& msg : messages) {
    TEST_ASSERT_EQUAL_STRING(msg.en, translate(Lang::En, msg.en));
    TEST_ASSERT_EQUAL_STRING(msg.ko, translate(Lang::Ko, msg.en));
  }
}

static void test_translate() {
  TEST_ASSERT_EQUAL_STRING("\xEC\xA0\x84\xEC\x86\xA1", translate(Lang::Ko, "SEND"));  // 전송
  TEST_ASSERT_EQUAL_STRING("SEND", translate(Lang::En, "SEND"));
  TEST_ASSERT_EQUAL_STRING("My Recipe", translate(Lang::Ko, "My Recipe"));
}

static void test_region_decision() {
  const char* via = nullptr;
  RegionSignals s;
  TEST_ASSERT_EQUAL(int(Lang::En), int(decide(s, &via)));
  s.emailDomain = "naver.com";
  TEST_ASSERT_EQUAL(int(Lang::Ko), int(decide(s, &via)));
  TEST_ASSERT_EQUAL_STRING("account email domain", via);
  s.hangulRecipes = true;
  decide(s, &via);
  TEST_ASSERT_EQUAL_STRING("Hangul in synced recipe names", via);
  s.wifiCc = "US";
  TEST_ASSERT_EQUAL(int(Lang::En), int(decide(s, &via)));  // the stronger signal wins
  TEST_ASSERT_EQUAL_STRING("Wi-Fi country code", via);
  s.wifiCc = "KR";
  TEST_ASSERT_EQUAL(int(Lang::Ko), int(decide(s, &via)));
  s.accountCc = "+82";
  TEST_ASSERT_EQUAL(int(Lang::Ko), int(decide(s, &via)));
  TEST_ASSERT_EQUAL_STRING("xBloom account region", via);
  s.accountCc = "FR";
  TEST_ASSERT_EQUAL(int(Lang::En), int(decide(s, &via)));
  TEST_ASSERT_TRUE(containsHangul("\xEC\xB9\xB4\xEC\xB8\xA0\xEC\x95\xBC"));
  TEST_ASSERT_FALSE(containsHangul("Cold brew NG\xE2\x80\x94"));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_fonts_loaded);
  RUN_TEST(test_table_specifiers_match_and_unique);
  RUN_TEST(test_every_ko_string_is_drawable);
  RUN_TEST(test_synced_names_are_drawable_at_20_and_28);
  RUN_TEST(test_sanitize_replaces_or_drops);
  RUN_TEST(test_translate);
  RUN_TEST(test_update_error_messages);
  RUN_TEST(test_region_decision);
  return UNITY_END();
}
