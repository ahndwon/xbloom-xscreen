// Native UI test: the real category screen + recipe list (src/ui/screens_recipe.cpp, widgets.cpp,
// theme.cpp) built on a headless 480x480 LVGL display with a fake recipe store. For every category
// that has recipes, the list must create cards, the centred card must be on screen, sized and
// visible (opa > 0); an empty category must show the "No recipes" label, never a blank screen.
#include <unity.h>

#include <cstdarg>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "Arduino.h"
#include "app/settings.h"
#define XB_BOARD_TRGB21 1
#include "ui/i18n.h"
#include "lvgl_port.h"
#include "net/recipe_store.h"
#include "ui/ui.h"
#include "../../src/ui/font_chain.h"

// ---------------------------------------------------------------- shims
static uint32_t s_ms = 0;
uint32_t millis() { return s_ms; }
XbSerialShim Serial;
static std::vector<std::string> g_log;
int XbSerialShim::printf(const char* f, ...) {
  char b[512];
  va_list ap;
  va_start(ap, f);
  vsnprintf(b, sizeof b, f, ap);
  va_end(ap);
  g_log.push_back(b);
  std::fputs(b, stdout);
  return 0;
}
namespace hal {
lv_indev_t* lvglTouchIndev() { return nullptr; }
uint32_t lastInputMs() { return 0; }
void markInputActivity() {}
}  // namespace hal

static std::vector<xb::Recipe> g_store;
static uint32_t g_storeVersion = 1;
namespace store {
uint32_t version() { return g_storeVersion; }
size_t count(bool) { return g_store.size(); }
bool at(size_t i, bool, xb::Recipe& out) {
  if (i >= g_store.size()) return false;
  out = g_store[i];
  return true;
}
bool byId(uint32_t id, xb::Recipe& out) {
  for (auto& r : g_store)
    if (r.id == id) { out = r; return true; }
  return false;
}
}  // namespace store

namespace settings {
Ui ui() { return Ui(); }
}  // namespace settings

static i18n::Lang g_lang = i18n::Lang::En;
namespace i18n {
Lang lang() { return g_lang; }
const char* tr(const char* en) { return translate(g_lang, en); }
static bool hasGlyph(uint32_t cp, void* ctx) {
  lv_font_glyph_dsc_t d;
  return lv_font_get_glyph_dsc(static_cast<const lv_font_t*>(ctx), &d, cp, 0) && !d.is_placeholder;
}
const char* display(const char* txt, const lv_font_t* font, char* buf, size_t cap) {
  sanitize(tr(txt ? txt : ""), buf, cap, hasGlyph, const_cast<lv_font_t*>(font));
  return buf;
}
}  // namespace i18n

bool postNet(NetCmdType, const char*) { return true; }
bool postMachine(MachineCmdType, uint32_t, bool, uint32_t, bool) { return true; }

namespace ui {
State g;
void recipesBuild(lv_obj_t*);
void recipesUpdate();
void categoriesBuild(lv_obj_t*);
void detailBuild(lv_obj_t*);
void detailUpdate();
static std::vector<Scr> g_nav;
static lv_obj_t* g_screen = nullptr;
static void show(Scr s) {
  lv_obj_t* scr = screenBase();  // black, like the device
  if (s == Scr::Recipes) recipesBuild(scr);
  else if (s == Scr::Categories) categoriesBuild(scr);
  else if (s == Scr::Detail) detailBuild(scr);
  lv_scr_load(scr);
  if (g_screen) lv_obj_del(g_screen);
  g_screen = scr;
}
void go(Scr s) {
  g_nav.push_back(s);
  show(s);
}
void replace(Scr s) { show(s); }
void back() {}
Scr current() { return g_nav.empty() ? Scr::Home : g_nav.back(); }
void toast(const char*) {}
bool loadRecipe(uint32_t) { return true; }
void fmtRatio(char* out, size_t n, uint32_t ml, uint8_t dose) { snprintf(out, n, "1:%u", dose ? unsigned(ml / dose) : 0u); }
lv_color_t recipeAccent(const xb::Recipe&) { return theme::accentSoft(); }
const char* cupName(uint8_t c) { return c == 1 ? "XPOD" : c == 2 ? "OMNI" : c == 3 ? "OTHER" : c == 4 ? "TEA" : "?"; }
const char* stateWord() { return "READY"; }
void fmtTime(char* out, size_t n, uint32_t ms, bool valid) {  // as ui_task.cpp: real widths on the detail
  if (!valid) snprintf(out, n, "\xE2\x80\x93:\xE2\x80\x93\xE2\x80\x93");
  else snprintf(out, n, "%lu:%02lu", (unsigned long)(ms / 60000), (unsigned long)(ms / 1000 % 60));
}
}  // namespace ui

// ---------------------------------------------------------------- harness
static lv_color_t s_buf[480 * 40];
static uint16_t s_fb[480 * 480];  // copy of the panel, for optional PPM dumps (XB_DUMP_DIR)
static void flush(lv_disp_drv_t* d, const lv_area_t* a, lv_color_t* px) {
  for (int y = a->y1; y <= a->y2; ++y)
    for (int x = a->x1; x <= a->x2; ++x) s_fb[y * 480 + x] = (px++)->full;
  lv_disp_flush_ready(d);
}
static void dump(const char* name) {
  const char* dir = std::getenv("XB_DUMP_DIR");
  if (!dir) return;
  lv_obj_invalidate(lv_scr_act());
  lv_refr_now(nullptr);
  std::string path = std::string(dir) + "/" + name + ".ppm";
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return;
  std::fprintf(f, "P6 480 480 255\n");
  for (int i = 0; i < 480 * 480; ++i) {
    const uint16_t c = s_fb[i];
    const int dx = i % 480 - 240, dy = i / 480 - 240;
    const bool in = dx * dx + dy * dy <= 240 * 240;  // the round panel
    const unsigned char rgb[3] = {in ? (unsigned char)(((c >> 11) & 31) * 255 / 31) : (unsigned char)40,
                                  in ? (unsigned char)(((c >> 5) & 63) * 255 / 63) : (unsigned char)40,
                                  in ? (unsigned char)((c & 31) * 255 / 31) : (unsigned char)40};
    std::fwrite(rgb, 1, 3, f);
  }
  std::fclose(f);
}

static xb::Recipe recipe(uint32_t id, const char* name, uint8_t cup) {
  xb::Recipe r;
  std::memset(&r, 0, sizeof r);
  r.id = id;
  std::snprintf(r.name, sizeof r.name, "%s", name);
  r.cupType = cup;
  r.pourCount = 2;
  r.pours[0].ml = 50;
  r.pours[1].ml = 150;
  r.doseG = 15;
  return r;
}

void setUp() {
  ui::g_nav.clear();
  g_log.clear();
}
void tearDown() {}

// Cards carry user_data 0xCA4D; every other child (spacers, header, page pills, empty label) must
// not be snappable, or the snap/centre logic lands on them instead of a card.
static int s_snappable = 0;
static bool isCard(lv_obj_t* c) { return reinterpret_cast<uintptr_t>(lv_obj_get_user_data(c)) == 0xCA4D; }
static int countCards(lv_obj_t* cont, lv_obj_t** centred) {
  s_snappable = 0;
  lv_area_t ca;
  lv_obj_get_coords(cont, &ca);
  const int cy = (ca.y1 + ca.y2) / 2;
  int n = 0, best = 1 << 30;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(cont); ++i) {
    lv_obj_t* c = lv_obj_get_child(cont, i);
    if (lv_obj_has_flag(c, LV_OBJ_FLAG_SNAPPABLE)) ++s_snappable;
    if (!isCard(c)) continue;
    ++n;
    lv_area_t a;
    lv_obj_get_coords(c, &a);
    const int d = std::abs((a.y1 + a.y2) / 2 - cy);
    if (d < best) { best = d; *centred = c; }
  }
  return n;
}

// Every label inside a card: (1) label boxes never intersect, (2) the ink of every glyph on every
// visible line - fallback Pretendard glyphs included, placed on the primary font's baseline the
// way lv_draw_sw_letter does - stays inside its own label box and inside the card.
static void collectLabels(lv_obj_t* o, std::vector<lv_obj_t*>& out) {
  if (lv_obj_check_type(o, &lv_label_class)) out.push_back(o);
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i) collectLabels(lv_obj_get_child(o, i), out);
}
static void checkInk(lv_obj_t* l, const lv_area_t& card, const char* who) {
  const lv_font_t* f = lv_obj_get_style_text_font(l, LV_PART_MAIN);
  const lv_coord_t ls = lv_obj_get_style_text_letter_space(l, LV_PART_MAIN);
  const lv_coord_t sp = lv_obj_get_style_text_line_space(l, LV_PART_MAIN);
  lv_area_t box, content;
  lv_obj_get_coords(l, &box);
  lv_obj_get_content_coords(l, &content);
  const char* txt = lv_label_get_text(l);
  const int w = lv_area_get_width(&content);
  int lineTop = content.y1;
  char msg[160];
  while (*txt && lineTop + f->line_height - 1 <= content.y2) {
    const uint32_t len = _lv_txt_get_next_line(txt, f, ls, w, nullptr, LV_TEXT_FLAG_NONE);
    if (!len) break;
    uint32_t i = 0;
    while (i < len) {
      const uint32_t cp = _lv_txt_encoded_next(txt, &i);
      lv_font_glyph_dsc_t g;
      if (cp < 0x20 || !lv_font_get_glyph_dsc(f, &g, cp, 0) || g.box_h == 0) continue;
      const int top = lineTop + (f->line_height - f->base_line) - g.box_h - g.ofs_y;
      const int bottom = top + g.box_h - 1;
      std::snprintf(msg, sizeof msg, "%s: U+%04X ink y %d..%d outside label %d..%d / card %d..%d", who, unsigned(cp), top,
                    bottom, int(box.y1), int(box.y2), int(card.y1), int(card.y2));
      TEST_ASSERT_TRUE_MESSAGE(top >= box.y1 && bottom <= box.y2, msg);
      TEST_ASSERT_TRUE_MESSAGE(top >= card.y1 && bottom <= card.y2, msg);
    }
    txt += len;
    lineTop += f->line_height + sp;
  }
}
static void checkCardText(lv_obj_t* card) {
  lv_area_t ca;
  lv_obj_get_coords(card, &ca);
  std::vector<lv_obj_t*> labels;
  collectLabels(card, labels);
  TEST_ASSERT_TRUE(labels.size() >= 3);
  char msg[200];
  for (size_t i = 0; i < labels.size(); ++i) {
    lv_area_t a;
    lv_obj_get_coords(labels[i], &a);
    std::snprintf(msg, sizeof msg, "label \"%s\" %d,%d..%d,%d outside card %d,%d..%d,%d", lv_label_get_text(labels[i]),
                  int(a.x1), int(a.y1), int(a.x2), int(a.y2), int(ca.x1), int(ca.y1), int(ca.x2), int(ca.y2));
    TEST_ASSERT_TRUE_MESSAGE(a.x1 >= ca.x1 && a.x2 <= ca.x2 && a.y1 >= ca.y1 && a.y2 <= ca.y2, msg);
    checkInk(labels[i], ca, lv_label_get_text(labels[i]));
    for (size_t j = i + 1; j < labels.size(); ++j) {
      lv_area_t b, x;
      lv_obj_get_coords(labels[j], &b);
      std::snprintf(msg, sizeof msg, "\"%s\" (y %d..%d) overlaps \"%s\" (y %d..%d)", lv_label_get_text(labels[i]),
                    int(a.y1), int(a.y2), lv_label_get_text(labels[j]), int(b.y1), int(b.y2));
      TEST_ASSERT_FALSE_MESSAGE(_lv_area_intersect(&x, &a, &b), msg);
    }
  }
}

static lv_obj_t* listContainer() {
  // the scrolling column is the screen child with flex flow + vertical scroll
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(ui::g_screen); ++i) {
    lv_obj_t* c = lv_obj_get_child(ui::g_screen, i);
    if (lv_obj_get_child_cnt(c) > 2 && lv_obj_has_flag(c, LV_OBJ_FLAG_SCROLLABLE)) return c;
  }
  return nullptr;
}

static bool labelShows(lv_obj_t* o, const char* text) {
  if (lv_obj_check_type(o, &lv_label_class) && std::strstr(lv_label_get_text(o), text)) return true;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i)
    if (labelShows(lv_obj_get_child(o, i), text)) return true;
  return false;
}

// Picks category row `row` on the real category screen by clicking its pill.
static void pickRow(int row) {
  ui::go(ui::Scr::Categories);
  lv_refr_now(nullptr);
  lv_obj_t* pillObj = lv_obj_get_child(ui::g_screen, row);
  TEST_ASSERT_NOT_NULL(pillObj);
  lv_event_send(pillObj, LV_EVENT_CLICKED, nullptr);
  for (int i = 0; i < 5; ++i) {
    s_ms += 20;
    lv_tick_inc(20);
    lv_timer_handler();
  }
  lv_refr_now(nullptr);
}

static void checkCategory(int row, int expected, const char* firstName) {
  pickRow(row);
  TEST_ASSERT_EQUAL(int(ui::Scr::Recipes), int(ui::current()));
  lv_obj_t* cont = listContainer();
  TEST_ASSERT_NOT_NULL_MESSAGE(cont, "list container");
  lv_obj_t* centred = nullptr;
  const int n = countCards(cont, &centred);
  char msg[96];
  std::snprintf(msg, sizeof msg, "row %d cards", row);
  TEST_ASSERT_EQUAL_MESSAGE(expected, n, msg);
  std::snprintf(msg, sizeof msg, "row %d snappable children", row);
  TEST_ASSERT_EQUAL_MESSAGE(n, s_snappable, msg);
  bool logged = false;
  if (expected == 0) {
    TEST_ASSERT_TRUE_MESSAGE(labelShows(ui::g_screen, "No recipes") ||
                                 labelShows(ui::g_screen, "\xEB\xA0\x88\xEC\x8B\x9C\xED\x94\xBC \xEC\x97\x86\xEC\x9D\x8C"),
                             "empty label");  // 레시피 없음
    for (auto& l : g_log) logged = logged || l.find("[ui] list empty:") != std::string::npos;
    TEST_ASSERT_TRUE_MESSAGE(logged, "empty log");
    return;
  }
  TEST_ASSERT_NOT_NULL(centred);
  lv_area_t a;
  lv_obj_get_coords(centred, &a);
  std::snprintf(msg, sizeof msg, "centred card at y %d..%d x %d..%d", int(a.y1), int(a.y2), int(a.x1), int(a.x2));
  TEST_ASSERT_TRUE_MESSAGE(a.y2 - a.y1 > 50 && a.x2 - a.x1 > 200, msg);
  TEST_ASSERT_TRUE_MESSAGE(a.y1 >= 0 && a.y2 < 480 && a.x1 >= 0 && a.x2 < 480, msg);
  // every corner of the centred card inside the round panel (r = 240, 4 px margin)
  for (int cx : {int(a.x1), int(a.x2)})
    for (int cy : {int(a.y1), int(a.y2)}) {
      const int dx = cx - 240, dy = cy - 240;
      TEST_ASSERT_TRUE_MESSAGE(dx * dx + dy * dy <= 236 * 236, msg);
    }
  const int mid = (a.y1 + a.y2) / 2;
  TEST_ASSERT_TRUE_MESSAGE(mid > 140 && mid < 340, msg);
  TEST_ASSERT_TRUE(lv_obj_is_visible(centred));
  TEST_ASSERT_TRUE(lv_obj_get_style_opa_recursive(centred, LV_PART_MAIN) > 0);
  TEST_ASSERT_TRUE(lv_obj_get_style_bg_opa(centred, LV_PART_MAIN) > 0);
  TEST_ASSERT_TRUE_MESSAGE(labelShows(centred, firstName), firstName);
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(cont); ++i)
    if (isCard(lv_obj_get_child(cont, i))) checkCardText(lv_obj_get_child(cont, i));
  for (auto& l : g_log) logged = logged || l.find("[ui] list cat=") != std::string::npos;
  TEST_ASSERT_TRUE(logged);
}

static void fixture() {
  g_store.clear();
  g_store.push_back(recipe(1, "Cold brew NG\xE2\x80\x94 16g", 2));
  g_store.push_back(recipe(2, "\xEC\xB9\xB4\xEC\xB8\xA0\xEC\x95\xBC - 15g", 2));  // 카츠야
  g_store.push_back(recipe(3, "\xED\x98\xB8\xEC\xA7\x80\xEC\xB0\xA8\xF0\x9F\x8D\xB5", 4));  // 호지차🍵
  g_store.push_back(recipe(4, "Eucalyptus Tea", 4));
  g_store.push_back(recipe(5, "Light Roast No grind", 0));
  g_store.push_back(recipe(6, "Colombia Potosi Tres Dragones", 2));
  g_store.push_back(recipe(7, "Hot Bloom + RT \xE2\x80\x94 16g 200ml v1", 2));
  g_store.push_back(recipe(8, "\xEC\xBD\x9C\xEB\xA1\xAC\xEB\xB9\x84\xEC\x95\x84 \xED\x8F\xAC\xED\x86\xA0\xEC\x8B\x9C \xED\x8A\xB8\xEB\xA0\x88\xC2\xB7\xEB\x93\x9C\xEB\x9D\xBC\xEA\xB3\xA4\xEC\x8A\xA4 \xEA\xB2\x8C\xEC\x9D\xB4\xEC\x83\xA4 \xEB\xB8\x94\xEB\xA0\x8C\xEB\x93\x9C", 2));
  g_store[5].grinderOn = true;
  g_store[5].grind = 62;
  g_store[6].bypassMl = 30;  // badge on the first row
  g_store[7].unsendable = xb::Unsendable::VesselUnqualified;  // grey card + warning badge
  ++g_storeVersion;
}

static void test_each_category_shows_cards_en() {
  g_lang = i18n::Lang::En;
  fixture();
  checkCategory(0, 0, "");                  // xPod: none in the fixture -> "No recipes"
  checkCategory(1, 5, "Cold brew");         // omni brewer
  checkCategory(2, 2, "\xED\x98\xB8\xEC\xA7\x80\xEC\xB0\xA8");  // tea
  checkCategory(3, 1, "Light Roast");       // other brewers (cupType 0)
  checkCategory(4, 8, "Cold brew");         // all
}

static void test_each_category_shows_cards_ko() {
  g_lang = i18n::Lang::Ko;
  fixture();
  checkCategory(1, 5, "Cold brew");
  checkCategory(4, 8, "Cold brew");
  checkCategory(0, 0, "");
}

// The longest synced names show in full (two lines, no ellipsis) on a card at every level.
static void test_long_titles_are_not_truncated() {
  for (i18n::Lang lang : {i18n::Lang::En, i18n::Lang::Ko}) {
    g_lang = lang;
    fixture();
    pickRow(1);
    lv_obj_t* cont = listContainer();
    TEST_ASSERT_NOT_NULL(cont);
    int checked = 0;
    lv_obj_t* longCard = nullptr;
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(cont); ++i) {
      lv_obj_t* c = lv_obj_get_child(cont, i);
      if (!isCard(c)) continue;
      lv_obj_t* title = lv_obj_get_child(c, 1);
      const char* t = lv_label_get_text(title);
      for (const char* want : {"Colombia Potosi Tres Dragones", "Hot Bloom + RT \xE2\x80\x94 16g 200ml v1"})
        if (std::strncmp(t, want, 8) == 0) {
          TEST_ASSERT_EQUAL_STRING(want, t);
          ++checked;
          if (!longCard) longCard = c;
        }
      checkCardText(c);
    }
    TEST_ASSERT_EQUAL(2, checked);
    lv_obj_scroll_to_view(longCard, LV_ANIM_OFF);
    lv_obj_update_layout(cont);
    checkCardText(longCard);  // still clean at full width (centred level)
    dump(lang == i18n::Lang::Ko ? "list_ko" : "list_en");
    pickRow(4);
    dump(lang == i18n::Lang::Ko ? "list_all_ko" : "list_all_en");
    ui::go(ui::Scr::Categories);
    dump(lang == i18n::Lang::Ko ? "cats_ko" : "cats_en");
  }
}

// ---------------------------------------------------------------- recipe detail
// Every glyph's ink rectangle (placed like lv_draw_sw_letter: primary-font baseline, text_align,
// letter spacing) for one label; returns false for an empty / hidden label.
template <class F>
static void forEachGlyph(lv_obj_t* l, F cb) {
  const lv_font_t* f = lv_obj_get_style_text_font(l, LV_PART_MAIN);
  const lv_coord_t ls = lv_obj_get_style_text_letter_space(l, LV_PART_MAIN);
  const lv_coord_t sp = lv_obj_get_style_text_line_space(l, LV_PART_MAIN);
  const lv_text_align_t al = lv_obj_get_style_text_align(l, LV_PART_MAIN);
  lv_area_t content;
  lv_obj_get_content_coords(l, &content);
  const int w = lv_area_get_width(&content);
  const char* txt = lv_label_get_text(l);
  int lineTop = content.y1;
  while (*txt && lineTop + f->line_height - 1 <= content.y2) {
    const uint32_t len = _lv_txt_get_next_line(txt, f, ls, w, nullptr, LV_TEXT_FLAG_NONE);
    if (!len) break;
    const int lw = lv_txt_get_width(txt, len, f, ls, LV_TEXT_FLAG_NONE);
    int x = content.x1 + (al == LV_TEXT_ALIGN_CENTER ? (w - lw) / 2 : al == LV_TEXT_ALIGN_RIGHT ? w - lw : 0);
    uint32_t i = 0;
    while (i < len) {
      const uint32_t cp = _lv_txt_encoded_next(txt, &i);
      const uint32_t next = i < len ? _lv_txt_encoded_next(txt, nullptr) : 0;
      (void)next;
      lv_font_glyph_dsc_t g;
      if (cp < 0x20 || !lv_font_get_glyph_dsc(f, &g, cp, 0)) continue;
      if (g.box_h && g.box_w) {
        lv_area_t ink;
        ink.x1 = lv_coord_t(x + g.ofs_x);
        ink.x2 = lv_coord_t(ink.x1 + g.box_w - 1);
        ink.y1 = lv_coord_t(lineTop + (f->line_height - f->base_line) - g.box_h - g.ofs_y);
        ink.y2 = lv_coord_t(ink.y1 + g.box_h - 1);
        cb(cp, ink);
      }
      x += g.adv_w + ls;
    }
    txt += len;
    lineTop += f->line_height + sp;
  }
}

static bool insideCircle(const lv_area_t& a, int r) {
  for (int x : {int(a.x1), int(a.x2 + 1)})
    for (int y : {int(a.y1), int(a.y2 + 1)}) {
      const int dx = x - 240, dy = y - 240;
      if (dx * dx + dy * dy > r * r) return false;
    }
  return true;
}
// farthest point of a rounded rectangle (radius rc) from the panel centre
static double maxDist(const lv_area_t& a, int rc) {
  rc = LV_MIN(rc, LV_MIN(lv_area_get_width(&a), lv_area_get_height(&a)) / 2);
  double m = 0;
  for (int x : {int(a.x1) + rc, int(a.x2 + 1) - rc})
    for (int y : {int(a.y1) + rc, int(a.y2 + 1) - rc}) m = LV_MAX(m, std::hypot(x - 240.0, y - 240.0) + rc);
  return m;
}

static void collectByClass(lv_obj_t* o, const lv_obj_class_t* c, std::vector<lv_obj_t*>& out) {
  if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
  if (lv_obj_check_type(o, c)) out.push_back(o);
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i) collectByClass(lv_obj_get_child(o, i), c, out);
}

static constexpr int kSafeR = 220;

// Labels never overlap and their ink stays inside their own box; everything whose box is inside
// [yTop, yBottom] on screen must be inside the 220 px circle (glyph ink, buttons, chips).
static void checkView(lv_obj_t* root, int yTop, int yBottom, const char* what) {
  std::vector<lv_obj_t*> labels, btns;
  collectByClass(root, &lv_label_class, labels);
  collectByClass(root, &lv_btn_class, btns);
  char msg[256];
  for (size_t i = 0; i < labels.size(); ++i) {
    lv_area_t a;
    lv_obj_get_coords(labels[i], &a);
    const bool inView = a.y1 >= yTop && a.y2 <= yBottom;
    {  // a non-empty label shows at least one full line (a too-short box hides the text entirely)
      lv_area_t c;
      lv_obj_get_content_coords(labels[i], &c);
      const lv_font_t* f = lv_obj_get_style_text_font(labels[i], LV_PART_MAIN);
      std::snprintf(msg, sizeof msg, "%s: \"%s\" content %d px < one %d px line", what, lv_label_get_text(labels[i]),
                    int(lv_area_get_height(&c)), int(f->line_height));
      TEST_ASSERT_TRUE_MESSAGE(!*lv_label_get_text(labels[i]) || lv_area_get_height(&c) >= f->line_height, msg);
    }
    forEachGlyph(labels[i], [&](uint32_t cp, const lv_area_t& ink) {
      std::snprintf(msg, sizeof msg, "%s: \"%s\" U+%04X ink %d,%d..%d,%d outside its label %d,%d..%d,%d", what,
                    lv_label_get_text(labels[i]), unsigned(cp), int(ink.x1), int(ink.y1), int(ink.x2), int(ink.y2),
                    int(a.x1), int(a.y1), int(a.x2), int(a.y2));
      TEST_ASSERT_TRUE_MESSAGE(ink.y1 >= a.y1 && ink.y2 <= a.y2, msg);
      if (inView) {
        std::snprintf(msg, sizeof msg, "%s: \"%s\" U+%04X ink %d,%d..%d,%d outside the %d px circle", what,
                      lv_label_get_text(labels[i]), unsigned(cp), int(ink.x1), int(ink.y1), int(ink.x2), int(ink.y2),
                      kSafeR);
        TEST_ASSERT_TRUE_MESSAGE(insideCircle(ink, kSafeR), msg);
      }
    });
    for (size_t j = i + 1; j < labels.size(); ++j) {
      lv_area_t b, x;
      lv_obj_get_coords(labels[j], &b);
      std::snprintf(msg, sizeof msg, "%s: \"%s\" (%d,%d..%d,%d) overlaps \"%s\" (%d,%d..%d,%d)", what,
                    lv_label_get_text(labels[i]), int(a.x1), int(a.y1), int(a.x2), int(a.y2),
                    lv_label_get_text(labels[j]), int(b.x1), int(b.y1), int(b.x2), int(b.y2));
      TEST_ASSERT_FALSE_MESSAGE(_lv_area_intersect(&x, &a, &b), msg);
    }
  }
  for (lv_obj_t* b : btns) {
    lv_area_t a;
    lv_obj_get_coords(b, &a);
    if (!(a.y1 >= yTop && a.y2 <= yBottom)) continue;
    const double d = maxDist(a, lv_obj_get_style_radius(b, LV_PART_MAIN));
    std::snprintf(msg, sizeof msg, "%s: button %d,%d..%d,%d reaches r=%.1f", what, int(a.x1), int(a.y1), int(a.x2),
                  int(a.y2), d);
    TEST_ASSERT_TRUE_MESSAGE(d <= kSafeR, msg);
  }
}

static std::vector<std::string> syncedNames() {
  std::vector<std::string> v;
  for (const char* pre : {"", "../", "../../", "../../../"}) {
    FILE* f = std::fopen((std::string(pre) + "test/fixtures/synced_names.txt").c_str(), "rb");
    if (!f) continue;
    char line[256];
    while (std::fgets(line, sizeof line, f)) {
      std::string s(line);
      while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
      if (!s.empty() && s[0] != '#') v.push_back(s);
    }
    std::fclose(f);
    break;
  }
  return v;
}

// Detail screen for every synced name, cycling grinder / bypass / remap chips, EN and KO:
// the first view (title .. buttons) inside 220 px, no label overlap, every pour row readable
// inside the circle when scrolled to the middle.
static void test_detail_layout_for_every_synced_recipe() {
  const std::vector<std::string> names = syncedNames();
  TEST_ASSERT_TRUE(names.size() >= 13);
  for (i18n::Lang lang : {i18n::Lang::En, i18n::Lang::Ko}) {
    g_lang = lang;
    for (size_t k = 0; k < names.size(); ++k) {
      xb::Recipe r = recipe(uint32_t(100 + k), names[k].c_str(), uint8_t(k % 5));
      r.grinderOn = k % 2 == 0;
      r.grind = 55;
      r.rpm = 120;
      r.pourCount = uint8_t(2 + k % 5);
      for (int i = 0; i < r.pourCount; ++i) {
        r.pours[i].ml = uint16_t(30 + 10 * i);
        r.pours[i].tempC = 93;
        r.pours[i].pauseS = 30;
        r.pours[i].flow10 = 35;
        r.pours[i].vib = i % 2;
      }
      r.bypassMl = k % 3 == 0 ? 40 : 0;
      r.bpRemapped = k % 4 == 1;
      r.rpmDefaulted = k % 4 == 2;
      if (k % 6 == 5) r.unsendable = xb::Unsendable::VesselUnqualified;
      ui::g.recipe = r;
      ui::g.haveRecipe = true;
      ui::go(ui::Scr::Detail);
      ui::detailUpdate();
      lv_refr_now(nullptr);
      char what[96];
      std::snprintf(what, sizeof what, "%s detail \"%s\"", lang == i18n::Lang::Ko ? "KO" : "EN", names[k].c_str());
      // first view: everything above the POURS header
      lv_obj_t* col = nullptr;
      for (uint32_t i = 0; i < lv_obj_get_child_cnt(ui::g_screen); ++i)
        if (lv_obj_has_flag(lv_obj_get_child(ui::g_screen, i), LV_OBJ_FLAG_SCROLLABLE) &&
            lv_obj_get_child_cnt(lv_obj_get_child(ui::g_screen, i)) > 4)
          col = lv_obj_get_child(ui::g_screen, i);
      TEST_ASSERT_NOT_NULL_MESSAGE(col, what);
      TEST_ASSERT_EQUAL_MESSAGE(LV_SCROLLBAR_MODE_OFF, lv_obj_get_scrollbar_mode(col), what);
      int poursY = 480;
      for (uint32_t i = 0; i < lv_obj_get_child_cnt(col); ++i) {
        lv_obj_t* c = lv_obj_get_child(col, i);
        if (lv_obj_check_type(c, &lv_label_class) && labelShows(c, i18n::tr("POURS"))) {
          lv_area_t a;
          lv_obj_get_coords(c, &a);
          poursY = a.y1;
        }
      }
      checkView(ui::g_screen, 0, poursY - 1, what);
      // the title (the one sans28 label) shows two lines at most
      lv_obj_t* title = nullptr;
      for (uint32_t i = 0; i < lv_obj_get_child_cnt(col); ++i) {
        lv_obj_t* c = lv_obj_get_child(col, i);
        if (lv_obj_check_type(c, &lv_label_class) && lv_obj_get_style_text_font(c, LV_PART_MAIN) == theme::sans28())
          title = c;
      }
      TEST_ASSERT_NOT_NULL_MESSAGE(title, what);
      TEST_ASSERT_TRUE_MESSAGE(lv_obj_get_height(title) <= 2 * 34 + 4, what);
      // every pour row, scrolled into view, is inside the circle
      for (uint32_t i = 0; i < lv_obj_get_child_cnt(col); ++i) {
        lv_obj_t* c = lv_obj_get_child(col, i);
        if (!lv_obj_has_flag(c, LV_OBJ_FLAG_CLICKABLE) || lv_obj_get_height(c) != 52) continue;
        lv_area_t a;
        lv_obj_get_coords(c, &a);
        lv_obj_scroll_by_bounded(col, 0, 240 - (a.y1 + a.y2) / 2, LV_ANIM_OFF);  // to the middle
        lv_obj_update_layout(col);
        lv_obj_get_coords(c, &a);
        checkView(c, a.y1, a.y2, what);
      }
      if (k == 7) {
        lv_obj_scroll_to_y(col, 0, LV_ANIM_OFF);  // the first view, as opened
        dump(lang == i18n::Lang::Ko ? "detail_ko" : "detail_en");
        lv_obj_scroll_to_y(col, 260, LV_ANIM_OFF);
        dump(lang == i18n::Lang::Ko ? "detail_pours_ko" : "detail_pours_en");
      }
    }
  }
}

int main(int, char**) {
  lv_init();
  static lv_disp_draw_buf_t db;
  lv_disp_draw_buf_init(&db, s_buf, nullptr, 480 * 40);
  static lv_disp_drv_t dd;
  lv_disp_drv_init(&dd);
  dd.hor_res = 480;
  dd.ver_res = 480;
  dd.flush_cb = flush;
  dd.draw_buf = &db;
  lv_disp_drv_register(&dd);
  theme::apply();
  UNITY_BEGIN();
  RUN_TEST(test_each_category_shows_cards_en);
  RUN_TEST(test_each_category_shows_cards_ko);
  RUN_TEST(test_long_titles_are_not_truncated);
  RUN_TEST(test_detail_layout_for_every_synced_recipe);
  return UNITY_END();
}
