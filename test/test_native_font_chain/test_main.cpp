// Every UI font chain (src/ui/font_chain.h, the same table theme.cpp uses) against every string the
// UI can show in Korean mode: all KO table values, the EN table keys, the synced recipe names after
// the sanitizer, and the fixed home-screen strings. Uses LVGL's own lv_font_get_glyph_dsc (fallback
// walk included) and requires a real bitmap, so a box/placeholder can never reach the screen.
#include <unity.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#include "../../src/ui/cat_layout.h"
#define XB_BOARD_TRGB21 1
#include "ui/widgets.h"  // the back chevron tap-box constants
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

// Line metrics of a font chain, as widgets.cpp cardTextMetrics / fitLabel: pads that keep the
// tallest fallback glyph inside the label, and the height of an n-line label.
static int fitHeight(const lv_font_t* f, int lines) {
  const int asc = f->line_height - f->base_line, desc = f->base_line;
  int maxAsc = asc, maxDesc = desc;
  for (const lv_font_t* fb = f->fallback; fb; fb = fb->fallback) {
    maxAsc = std::max(maxAsc, fb->line_height - fb->base_line);
    maxDesc = std::max(maxDesc, int(fb->base_line));
  }
  const int space = (maxAsc + maxDesc) - f->line_height;
  return (maxAsc - asc) + lines * f->line_height + (lines - 1) * space + (maxDesc - desc);
}
static int linesOf(const char* t, int w) {  // lines LVGL wraps `t` into at width w (tracking 2)
  lv_point_t sz;
  lv_txt_get_size(&sz, t, &kDoto20, 2, 0, w, LV_TEXT_FLAG_NONE);
  return (sz.y + 0) / kDoto20.line_height;
}

// Category screen on the round panel: a 2x2 grid of rounded tiles + ALL as one wide tile below.
// Every tile's farthest point (rounded-rect math) within kMaxRadius (inside the flush rim), no
// overlap, ALL spans exactly both columns, the left column / ALL clear of the back chevron's tap
// box, and each name (<= 2 lines, no word split) and the count fit without touching each other.
static void test_category_layout_fits_round_screen() {
  using namespace catlayout;
  char msg[128];
  struct Box { double x1, y1, x2, y2; };
  Box b[kRows];
  for (int i = 0; i < kRows; ++i) {
    b[i] = {240.0 + x(i) - w(i) / 2.0, 240.0 + y(i) - kH / 2.0, 240.0 + x(i) + w(i) / 2.0, 240.0 + y(i) + kH / 2.0};
    // farthest point of a rounded rect: a corner-circle centre + the radius
    double far = 0;
    for (double cx : {b[i].x1 + kRadius, b[i].x2 - kRadius})
      for (double cy : {b[i].y1 + kRadius, b[i].y2 - kRadius}) far = std::max(far, std::hypot(cx - 240, cy - 240) + kRadius);
    std::snprintf(msg, sizeof msg, "tile %d reaches r=%.1f", i, far);
    TEST_ASSERT_TRUE_MESSAGE(far <= kMaxRadius, msg);
    TEST_ASSERT_TRUE_MESSAGE(far <= 236 - 8, msg);  // comfortably inside the flush rim's inner edge
    // clear of the back chevron's tap box (x 6..61, y 196..283) with a visible gap
    const double cx1 = ui::kBackChevronX, cx2 = ui::kBackChevronX + ui::kBackChevronW;
    const double cy1 = 240 - ui::kBackChevronH / 2.0, cy2 = 240 + ui::kBackChevronH / 2.0;
    const bool apart = b[i].x1 >= cx2 + 12 || b[i].y2 <= cy1 || b[i].y1 >= cy2;
    std::snprintf(msg, sizeof msg, "tile %d x %.0f..%.0f meets the chevron box x ..%.0f", i, b[i].x1, b[i].x2, cx2);
    TEST_ASSERT_TRUE_MESSAGE(apart, msg);
  }
  for (int i = 0; i < kRows; ++i)
    for (int j = i + 1; j < kRows; ++j) {
      const bool apart = b[i].x2 + kGap <= b[j].x1 || b[j].x2 + kGap <= b[i].x1 || b[i].y2 + kGap <= b[j].y1 ||
                         b[j].y2 + kGap <= b[i].y1;
      std::snprintf(msg, sizeof msg, "tiles %d and %d closer than %d px", i, j, kGap);
      TEST_ASSERT_TRUE_MESSAGE(apart, msg);
    }
  // 2x2 in the existing order, ALL last spanning both columns, the group centred
  TEST_ASSERT_TRUE(y(0) == y(1) && y(2) == y(3) && y(0) < y(2) && y(2) < y(4));
  TEST_ASSERT_TRUE(x(0) < 0 && x(1) > 0 && x(0) == x(2) && x(1) == x(3) && x(0) == -x(1));
  TEST_ASSERT_EQUAL(0, x(4));
  TEST_ASSERT_EQUAL(b[0].x1, b[4].x1);
  TEST_ASSERT_EQUAL(b[1].x2, b[4].x2);
  TEST_ASSERT_EQUAL(2 * kW + kGap, w(4));
  TEST_ASSERT_EQUAL(y(4), -y(0));  // vertically centred
  const int ids[kRows] = {1, 2, 3, 4, 0};
  for (int i = 0; i < kRows; ++i) TEST_ASSERT_EQUAL(ids[i], category(i));
  // labels: count top-right, name bottom-left; name <= 2 lines, no word split, clear of the count
  const lv_coord_t countW = lv_txt_get_width("999", 3, &kDoto20, 2, LV_TEXT_FLAG_NONE);
  TEST_ASSERT_TRUE_MESSAGE(countW <= kCountW - 6, std::to_string(countW).c_str());
  const int countBottom = kPadY + fitHeight(&kDoto20, 1);
  for (int i = 0; i < kRows; ++i)
    for (const char* t : {kEn[i], kKo[i]}) {
      const int lines = linesOf(t, nameW(i));
      std::snprintf(msg, sizeof msg, "\"%s\" takes %d lines on tile %d", t, lines, i);
      TEST_ASSERT_TRUE_MESSAGE(lines >= 1 && lines <= 2, msg);
      std::string word;  // every word fits one line: wrapping never splits a word
      for (const char* p = t;; ++p) {
        if (*p == ' ' || !*p) {
          const lv_coord_t ww = lv_txt_get_width(word.c_str(), uint32_t(word.size()), &kDoto20, 2, LV_TEXT_FLAG_NONE);
          std::snprintf(msg, sizeof msg, "word \"%s\" %d px > %d", word.c_str(), int(ww), nameW(i));
          TEST_ASSERT_TRUE_MESSAGE(ww <= nameW(i), msg);
          word.clear();
          if (!*p) break;
        } else {
          word += *p;
        }
      }
      // the name grows upwards from the bottom pad; its top must stay below the count with a gap,
      // unless a one-line name is narrow enough to sit beside the count
      const int nameTop = kH - kPadY - fitHeight(&kDoto20, lines);
      const lv_coord_t nw = lv_txt_get_width(t, uint32_t(std::strlen(t)), &kDoto20, 2, LV_TEXT_FLAG_NONE);
      const bool beside = lines == 1 && nw <= nameW(i) - kCountW - 4;
      std::snprintf(msg, sizeof msg, "\"%s\" top %d vs count bottom %d on tile %d", t, nameTop, countBottom, i);
      TEST_ASSERT_TRUE_MESSAGE(beside || nameTop >= countBottom + 4, msg);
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
