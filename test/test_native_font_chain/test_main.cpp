// Every UI font chain (src/ui/font_chain.h, the same table theme.cpp uses) against every string the
// UI can show in Korean mode: all KO table values, the EN table keys, the synced recipe names after
// the sanitizer, and the fixed home-screen strings. Uses LVGL's own lv_font_get_glyph_dsc (fallback
// walk included) and requires a real bitmap, so a box/placeholder can never reach the screen.
#include <unity.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#include "../../src/ui/cat_layout.h"
#include "../../src/ui/font_chain.h"
#include <cmath>
#include "i18n_core.h"
#include "i18n_table.h"

#define XB_DEFINE_FONT(name, base, fb) static const lv_font_t name = xbWithFallback(base, fb);
XB_FONT_CHAIN(XB_DEFINE_FONT)
#undef XB_DEFINE_FONT

void setUp() {}
void tearDown() {}

struct Named {
  const char* name;
  const lv_font_t* f;
};
// Doto 72 (the hero numeral) is included: any text set on it must still draw.
static const Named kFonts[] = {{"sans20", &kSans20}, {"sans28", &kSans28}, {"doto20", &kDoto20},
                               {"doto32", &kDoto32}, {"doto72", &kDoto72}};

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

static bool drawable(uint32_t cp, const lv_font_t* f) {
  if (cp == ' ' || cp == '\n') return true;
  lv_font_glyph_dsc_t d;
  if (!lv_font_get_glyph_dsc(f, &d, cp, 0) || d.is_placeholder || !d.resolved_font) return false;
  return lv_font_get_glyph_bitmap(d.resolved_font, cp) != nullptr || d.box_w == 0;
}
static bool hasGlyph(uint32_t cp, void* ctx) { return drawable(cp, static_cast<const lv_font_t*>(ctx)); }

static int g_fail = 0;
static void checkText(const char* what, const char* text) {
  for (const Named& n : kFonts) {
    char out[512];
    i18n::sanitize(text, out, sizeof out, hasGlyph, const_cast<lv_font_t*>(n.f));
    for (const char* p = out; *p;) {
      size_t len;
      const uint32_t cp = i18n::decodeUtf8(p, &len);
      if (!drawable(cp, n.f)) {
        ++g_fail;
        if (g_fail < 20) std::printf("  %s: U+%04X not drawable in %s \"%s\"\n", n.name, unsigned(cp), what, out);
      }
      p += len;
    }
  }
}

static void test_every_ko_and_en_ui_string_draws_in_every_font() {
  g_fail = 0;
  for (size_t i = 0; i < sizeof i18n::kKo / sizeof i18n::kKo[0]; ++i) {
    checkText("KO", i18n::kKo[i].ko);
    checkText("EN", i18n::kKo[i].en);
  }
  TEST_ASSERT_EQUAL(0, g_fail);
}

static void test_synced_names_draw_in_every_font_after_sanitize() {
  g_fail = 0;
  std::stringstream ss(readFile("test/fixtures/synced_names.txt"));
  std::string line;
  int n = 0;
  while (std::getline(ss, line)) {
    if (line.empty() || line[0] == '#') continue;
    ++n;
    checkText("name", line.c_str());
  }
  TEST_ASSERT_TRUE(n >= 13);
  TEST_ASSERT_EQUAL(0, g_fail);
}

// Korean syllables outside KS X 1001 (only in kr_20) still draw via the chain at 28 px.
static void test_rare_hangul_falls_back_to_kr20() {
  g_fail = 0;
  checkText("rare", "\xEB\x98\xA0 \xEC\x80\xBC \xED\x9E\x9D");  // 똠 쀼 힝
  TEST_ASSERT_EQUAL(0, g_fail);
}

// Home screen fixed strings (state words, hints, button), KO and EN.
static void test_home_strings() {
  g_fail = 0;
  const char* home[] = {"RECIPES", "READY", "NO STATE YET", "SEARCHING", "CONNECTING", "BREWING", "NOT FOUND",
                        "Auto mode", "Pro mode", "Studio", "<", ">", "BREWING  >", "APPROVE ON MACHINE  >",
                        "CHECK THE MACHINE  >", "Close the xBloom app on your phone", "NO WATER", "V12.0D.500"};
  for (const char* s : home) {
    checkText("home EN", s);
    checkText("home KO", i18n::translate(i18n::Lang::Ko, s));
  }
  TEST_ASSERT_EQUAL(0, g_fail);
}

// Category screen on the round panel: every pill corner within 200 px of the centre, no overlap,
// one-line label + right-aligned count fit inside each pill (Doto 20 + its chain, tracking 2).
static void test_category_layout_fits_round_screen() {
  using namespace catlayout;
  for (int i = 0; i < kRows; ++i) {
    const double top = y(i) - kH / 2.0, bottom = y(i) + kH / 2.0;
    for (double yy : {top, bottom}) {
      const double r = std::sqrt((kW / 2.0) * (kW / 2.0) + yy * yy);
      char msg[64];
      std::snprintf(msg, sizeof msg, "row %d corner at r=%.1f", i, r);
      TEST_ASSERT_TRUE_MESSAGE(r <= kMaxRadius, msg);
    }
    if (i > 0) TEST_ASSERT_TRUE(y(i) - y(i - 1) >= kH + kGap);
    if (i == kRows - 1) TEST_ASSERT_TRUE(y(i) - y(i - 1) == kH + kAllGap);  // ALL: separated a bit more
  }
  const lv_coord_t countW = lv_txt_get_width("999", 3, &kDoto20, 2, LV_TEXT_FLAG_NONE);
  TEST_ASSERT_TRUE_MESSAGE(countW <= kCountW - 6, std::to_string(countW).c_str());
  for (int i = 0; i < kRows; ++i)
    for (const char* t : {kEn[i], kKo[i]}) {
      const lv_coord_t w = lv_txt_get_width(t, uint32_t(std::strlen(t)), &kDoto20, 2, LV_TEXT_FLAG_NONE);
      char msg[64];
      std::snprintf(msg, sizeof msg, "\"%s\" is %d px", t, int(w));
      TEST_ASSERT_TRUE_MESSAGE(w <= kW - 2 * kPadX - kCountW, msg);
      checkText("category", t);
    }
  TEST_ASSERT_EQUAL(0, g_fail);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_every_ko_and_en_ui_string_draws_in_every_font);
  RUN_TEST(test_synced_names_draw_in_every_font_after_sanitize);
  RUN_TEST(test_rare_hangul_falls_back_to_kr20);
  RUN_TEST(test_home_strings);
  RUN_TEST(test_category_layout_fits_round_screen);
  return UNITY_END();
}
