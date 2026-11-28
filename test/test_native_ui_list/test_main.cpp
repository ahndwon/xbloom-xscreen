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
#include "Preferences.h"
#include "app/favorites.h"
#include "app/settings.h"
#define XB_BOARD_TRGB21 1
#include "ui/i18n.h"
#include "lvgl_port.h"
#include "net/recipe_store.h"
#include "ui/ui.h"
#include "ui/cat_layout.h"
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

static std::vector<NetCmdType> g_net;  // commands posted to the Net task
bool postNet(NetCmdType t, const char*) { g_net.push_back(t); return true; }
static int g_loads = 0, g_replaces = 0;  // LoadRecipe commands posted by the detail screen
bool postMachine(MachineCmdType t, uint32_t, bool, uint32_t, bool, bool replace) {
  if (t == MachineCmdType::LoadRecipe) { ++g_loads; g_replaces += replace; }
  return true;
}

namespace ui {
State g;
void recipesBuild(lv_obj_t*);
void recipesUpdate();
void categoriesBuild(lv_obj_t*);
void detailBuild(lv_obj_t*);
void replaceBuild(lv_obj_t*);
void replaceUpdate();
void detailUpdate();
void otaBuild(lv_obj_t*);
void otaUpdate();
void otaLeave();
static std::vector<Scr> g_nav;
static lv_obj_t* g_screen = nullptr;
static void show(Scr s) {
  lv_obj_t* scr = screenBase();  // black, like the device
  if (s == Scr::Recipes) recipesBuild(scr);
  else if (s == Scr::Categories) categoriesBuild(scr);
  else if (s == Scr::Detail) detailBuild(scr);
  else if (s == Scr::Replace) replaceBuild(scr);
  else if (s == Scr::Ota) otaBuild(scr);
  attachBackChevron(scr, s);  // as ui_task load(): the shared '<' after the build
  lv_scr_load(scr);
  if (g_screen) lv_obj_del(g_screen);
  g_screen = scr;
}
void go(Scr s) {
  g_nav.push_back(s);
  show(s);
}
static int g_replacedTo = -1;  // the screen replace() switched to (no history)
void replace(Scr s) {
  g_replacedTo = int(s);
  show(s);
}
static int g_backs = 0;
void back() { ++g_backs; }
const ScreenOps& ops(Scr s) {  // the screens built here; backAllowed as in screens_ops.cpp
  static const ScreenOps kBack = {nullptr, nullptr, nullptr, nullptr, true};
  static const ScreenOps kNoBack = {nullptr, nullptr, nullptr, nullptr, false};
  return s == Scr::Recipes || s == Scr::Detail || s == Scr::Categories || s == Scr::Replace || s == Scr::Ota ? kBack
                                                                                                             : kNoBack;
}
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
  fakeNvs().ns.clear();  // no favorites unless a test adds them (fake NVS namespace "uifav")
  favs::begin("uifav");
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
  checkCategory(5, 8, "Cold brew");         // all
}

static void test_each_category_shows_cards_ko() {
  g_lang = i18n::Lang::Ko;
  fixture();
  checkCategory(1, 5, "Cold brew");
  checkCategory(5, 8, "Cold brew");
  checkCategory(0, 0, "");
}

static void checkView(lv_obj_t* root, int yTop, int yBottom, const char* what);
// The built category grid: tiles are screen children 0..5 in layout order (3x2, FAVORITES | ALL last), every
// label / tile inside the 220 px circle with no overlaps (checkView), same tile style for ALL,
// each tile clear of the back chevron's tap box, and the chevron attached last.
static void checkCategoryGrid(const char* what) {
  lv_obj_t* scr = ui::g_screen;
  TEST_ASSERT_EQUAL_MESSAGE(7, int(lv_obj_get_child_cnt(scr)), what);  // 6 tiles + the chevron
  lv_obj_t* chev = lv_obj_get_child(scr, 6);
  TEST_ASSERT_EQUAL_MESSAGE(0xED6E, int(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(chev))), what);
  lv_area_t ca, t[6];
  lv_obj_get_coords(chev, &ca);
  lv_obj_t* first = lv_obj_get_child(scr, 0);
  for (int i = 0; i < 6; ++i) {
    lv_obj_t* tile = lv_obj_get_child(scr, i);
    lv_obj_get_coords(tile, &t[i]);
    lv_area_t x;
    TEST_ASSERT_FALSE_MESSAGE(_lv_area_intersect(&x, &t[i], &ca), what);
    TEST_ASSERT_TRUE_MESSAGE(t[i].x1 >= ca.x2 + 12 || t[i].y2 < ca.y1 || t[i].y1 > ca.y2, what);
    // ALL is styled exactly like the others: same fill, outline, radius, height
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(lv_obj_get_style_bg_color(first, 0).full, lv_obj_get_style_bg_color(tile, 0).full, what);
    TEST_ASSERT_EQUAL_MESSAGE(lv_obj_get_style_border_width(first, 0), lv_obj_get_style_border_width(tile, 0), what);
    TEST_ASSERT_EQUAL_MESSAGE(lv_obj_get_style_radius(first, 0), lv_obj_get_style_radius(tile, 0), what);
    TEST_ASSERT_EQUAL_MESSAGE(lv_area_get_height(&t[0]), lv_area_get_height(&t[i]), what);
    TEST_ASSERT_EQUAL_MESSAGE(i == 4 ? 3 : 2, int(lv_obj_get_child_cnt(tile)), what);  // count + name (+ star)
  }
  TEST_ASSERT_TRUE_MESSAGE(t[0].y1 == t[1].y1 && t[2].y1 == t[3].y1 && t[0].x1 == t[2].x1 && t[1].x1 == t[3].x1, what);
  // XS-8 follow-up: the favorites tile (4) leads with a large dot star; no other tile has one
  lv_obj_invalidate(scr);
  lv_refr_now(nullptr);  // fresh pixels in s_fb
  for (int i = 0; i < 6; ++i) {
    lv_obj_t* tile = lv_obj_get_child(scr, i);
    lv_obj_t* star = nullptr;
    for (uint32_t k = 0; k < lv_obj_get_child_cnt(tile); ++k)
      if (reinterpret_cast<uintptr_t>(lv_obj_get_user_data(lv_obj_get_child(tile, k))) == catlayout::kStarTag)
        star = lv_obj_get_child(tile, k);
    TEST_ASSERT_EQUAL_MESSAGE(i == 4, star != nullptr, what);
    if (!star) continue;
    lv_area_t sa;
    lv_obj_get_coords(star, &sa);
    TEST_ASSERT_TRUE_MESSAGE(lv_area_get_width(&sa) >= 36 && lv_area_get_height(&sa) >= 36, what);  // prominent
    // inside the rounded tile (the star's lit dots never reach a corner arc) and off both labels
    const int r = catlayout::kRadius;
    int lit = 0;
    for (int y = sa.y1; y <= sa.y2; ++y)
      for (int x = sa.x1; x <= sa.x2; ++x) {
        const uint16_t c = s_fb[y * 480 + x];
        if (((c >> 11) & 31) < 24) continue;  // a bright (text-white) dot
        ++lit;
        const int cx = x < t[i].x1 + r ? t[i].x1 + r : x > t[i].x2 - r ? t[i].x2 - r : x;
        const int cy = y < t[i].y1 + r ? t[i].y1 + r : y > t[i].y2 - r ? t[i].y2 - r : y;
        TEST_ASSERT_TRUE_MESSAGE(std::hypot(x - cx, y - cy) <= r - 4, what);
      }
    TEST_ASSERT_TRUE_MESSAGE(lit > 150, what);  // visibly drawn, not an empty box
    for (uint32_t k = 0; k < lv_obj_get_child_cnt(tile); ++k) {
      lv_obj_t* l = lv_obj_get_child(tile, k);
      if (l == star) continue;
      lv_area_t la, x;
      lv_obj_get_coords(l, &la);
      la.x1 -= 4; la.y1 -= 4; la.x2 += 4; la.y2 += 4;  // a visible gap, not just no overlap
      TEST_ASSERT_FALSE_MESSAGE(_lv_area_intersect(&x, &la, &sa), what);
    }
  }
  TEST_ASSERT_TRUE_MESSAGE(t[4].y1 == t[5].y1 && t[4].x1 == t[0].x1 && t[5].x2 == t[1].x2 && t[4].y1 > t[2].y2, what);
  checkView(scr, 0, 479, what);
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
    pickRow(5);
    dump(lang == i18n::Lang::Ko ? "list_all_ko" : "list_all_en");
    ui::go(ui::Scr::Categories);
    lv_refr_now(nullptr);
    checkCategoryGrid(lang == i18n::Lang::Ko ? "KO categories" : "EN categories");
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
    // the shared back chevron sits at the very edge by design: its tap box is held to the physical
    // r=240 circle (test_native_back_chevron / test_native_home), not to the 220 px content circle
    if (reinterpret_cast<uintptr_t>(lv_obj_get_user_data(b)) == 0xED6E) continue;
    lv_area_t a;
    lv_obj_get_coords(b, &a);
    if (!(a.y1 >= yTop && a.y2 <= yBottom)) continue;
    const double d = maxDist(a, lv_obj_get_style_radius(b, LV_PART_MAIN));
    std::snprintf(msg, sizeof msg, "%s: button %d,%d..%d,%d reaches r=%.1f", what, int(a.x1), int(a.y1), int(a.x2),
                  int(a.y2), d);
    TEST_ASSERT_TRUE_MESSAGE(d <= kSafeR, msg);
  }
}

static bool anyClickable(lv_obj_t* o) {
  if (lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) return true;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i)
    if (anyClickable(lv_obj_get_child(o, i))) return true;
  return false;
}
static bool isDescendant(lv_obj_t* o, lv_obj_t* root) {
  for (; o; o = lv_obj_get_parent(o))
    if (o == root) return true;
  return false;
}
static void checkRimAbove(lv_obj_t* col, const char* what) {
  lv_obj_t* scr = ui::g_screen;
  TEST_ASSERT_EQUAL_PTR_MESSAGE(scr, lv_obj_get_parent(col), what);
  TEST_ASSERT_EQUAL_MESSAGE(0, int(lv_obj_get_index(col)), what);
  // column, rim, scroll arc, then the back chevron (attached last, on top of everything)
  TEST_ASSERT_EQUAL_MESSAGE(4, int(lv_obj_get_child_cnt(scr)), what);
  lv_obj_t* rim = lv_obj_get_child(scr, 1);
  lv_obj_t* arc = lv_obj_get_child(scr, 2);
  lv_obj_t* chev = lv_obj_get_child(scr, 3);
  TEST_ASSERT_EQUAL_MESSAGE(0xED6E, int(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(chev))), what);
  TEST_ASSERT_TRUE_MESSAGE(lv_obj_has_flag(chev, LV_OBJ_FLAG_CLICKABLE), what);
  {  // a hit on the chevron lands on the chevron, not on the content scrolled under it
    lv_area_t ca;
    lv_obj_get_coords(chev, &ca);
    lv_point_t p = {lv_coord_t((ca.x1 + ca.x2) / 2), lv_coord_t((ca.y1 + ca.y2) / 2)};
    TEST_ASSERT_EQUAL_PTR_MESSAGE(chev, lv_indev_search_obj(scr, &p), what);
  }
  lv_area_t ra;
  lv_obj_get_coords(rim, &ra);
  TEST_ASSERT_TRUE_MESSAGE(lv_area_get_width(&ra) == 480 && lv_area_get_height(&ra) == 480, what);  // the rim
  TEST_ASSERT_TRUE_MESSAGE(lv_obj_has_flag(arc, LV_OBJ_FLAG_FLOATING), what);                     // the arc
  for (lv_obj_t* o : {rim, arc}) {
    TEST_ASSERT_TRUE_MESSAGE(lv_obj_get_index(o) > lv_obj_get_index(col), what);
    TEST_ASSERT_FALSE_MESSAGE(isDescendant(o, col), what);
    TEST_ASSERT_FALSE_MESSAGE(anyClickable(o), what);
  }
}
// LVGL's own hit test at a screen point lands in the column (rim / arc on top do not catch it).
static void checkHitsColumn(lv_obj_t* col, int x, int y, lv_obj_t* want, const char* what) {
  lv_point_t p = {lv_coord_t(x), lv_coord_t(y)};
  lv_obj_t* hit = lv_indev_search_obj(ui::g_screen, &p);
  char msg[192];
  std::snprintf(msg, sizeof msg, "%s: hit at %d,%d is not in the column", what, x, y);
  TEST_ASSERT_TRUE_MESSAGE(hit && isDescendant(hit, col), msg);
  if (want) TEST_ASSERT_EQUAL_PTR_MESSAGE(want, hit, msg);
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

static bool hasFont(lv_obj_t* o, const lv_font_t* f) {
  if (lv_obj_check_type(o, &lv_label_class) && lv_obj_get_style_text_font(o, LV_PART_MAIN) == f) return true;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i)
    if (hasFont(lv_obj_get_child(o, i), f)) return true;
  return false;
}
static bool hasLabels(lv_obj_t* o) {
  std::vector<lv_obj_t*> v;
  collectByClass(o, &lv_label_class, v);
  return !v.empty();
}
static void scrollToMiddle(lv_obj_t* col, lv_obj_t* c, lv_area_t& a) {
  lv_obj_get_coords(c, &a);
  lv_obj_scroll_by_bounded(col, 0, 240 - (a.y1 + a.y2) / 2, LV_ANIM_OFF);
  lv_obj_update_layout(col);
  lv_obj_get_coords(c, &a);
}

// Detail screen for every synced name, cycling grinder / bypass / remap / blocked states, EN and
// KO. First view (cup tag .. SEND / NO GRIND, the full-panel first child of the column): inside
// 220 px, no label overlap, title <= 2 lines, and the major blocks (title, figures, the "why"
// line if shown, SEND) at least kMinGap apart - the point of the airy layout. Below the fold:
// every row (details, warning line, pours) readable inside the circle when scrolled to the middle.
static constexpr int kMinGap = 14;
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
        r.pours[i].ml = uint16_t(30 + 10 * i + (k % 7 == 3 ? 300 : 0));  // some 4-digit water totals
        r.pours[i].tempC = uint8_t(i == 0 && k % 2 ? 96 - 3 : 93 - (k % 3));
        if (k % 7 == 5 && i > 0) r.pours[i].tempC = xb::kRoomTempC;  // the app's RT pours (1773643 shape)
        r.pours[i].pauseS = 30;
        r.pours[i].flow10 = 35;
        r.pours[i].vib = i % 2;
        r.pours[i].pattern = uint8_t(i % 3);
      }
      r.bypassMl = k % 3 == 0 ? 40 : 0;
      r.bpRemapped = k % 4 == 1;
      r.rpmDefaulted = k % 4 == 2;
      r.model = k % 7 == 6 ? 2 : 1;
      if (k % 6 == 5) r.unsendable = xb::Unsendable::VesselUnqualified;
      ui::g.m.canLoad = k % 3 == 1;  // sendable + ready: no "why" line
      ui::g.recipe = r;
      ui::g.haveRecipe = true;
      ui::go(ui::Scr::Detail);
      ui::detailUpdate();
      lv_refr_now(nullptr);
      char what[96], msg[256];
      std::snprintf(what, sizeof what, "%s detail \"%s\"", lang == i18n::Lang::Ko ? "KO" : "EN", names[k].c_str());
      lv_obj_t* col = nullptr;
      for (uint32_t i = 0; i < lv_obj_get_child_cnt(ui::g_screen); ++i)
        if (lv_obj_has_flag(lv_obj_get_child(ui::g_screen, i), LV_OBJ_FLAG_SCROLLABLE) &&
            lv_obj_get_child_cnt(lv_obj_get_child(ui::g_screen, i)) > 4)
          col = lv_obj_get_child(ui::g_screen, i);
      TEST_ASSERT_NOT_NULL_MESSAGE(col, what);
      TEST_ASSERT_EQUAL_MESSAGE(LV_SCROLLBAR_MODE_OFF, lv_obj_get_scrollbar_mode(col), what);
      TEST_ASSERT_TRUE_MESSAGE(lv_obj_get_scroll_bottom(col) > 0, what);  // scrollable: the edge arc shows
      // z-order: the scrolling column is the bottom sibling; the edge rim (full-panel box) and the
      // scroll arc are later siblings of the screen (drawn on top), never children of the scroller,
      // and they are not clickable (no clickable descendants), so input passes through to the column
      checkRimAbove(col, what);
      // the first view is the column's first child; the secondary section (POURS ..) starts below it
      lv_obj_t* hero = lv_obj_get_child(col, 0);
      lv_area_t ha;
      lv_obj_get_coords(hero, &ha);
      int poursY = 480 * 4;
      for (uint32_t i = 0; i < lv_obj_get_child_cnt(col); ++i) {
        lv_obj_t* c = lv_obj_get_child(col, i);
        if (lv_obj_check_type(c, &lv_label_class) && labelShows(c, i18n::tr("POURS"))) {
          lv_area_t a;
          lv_obj_get_coords(c, &a);
          poursY = a.y1;
        }
      }
      TEST_ASSERT_TRUE_MESSAGE(poursY > ha.y2 && poursY < 480 * 4, what);
      checkView(ui::g_screen, 0, ha.y2, what);
      // the title (the one sans28 label) shows two lines at most
      std::vector<lv_obj_t*> heroLabels, heroBtns;
      collectByClass(hero, &lv_label_class, heroLabels);
      collectByClass(hero, &lv_btn_class, heroBtns);
      lv_obj_t* star = nullptr;  // XS-8: the favorite toggle beside the cup tag, not an action
      for (size_t i = 0; i < heroBtns.size(); ++i)
        if (reinterpret_cast<uintptr_t>(lv_obj_get_user_data(heroBtns[i])) == 0xFA71) {
          star = heroBtns[i];
          heroBtns.erase(heroBtns.begin() + long(i));
          break;
        }
      TEST_ASSERT_NOT_NULL_MESSAGE(star, what);
      lv_obj_t* title = nullptr;
      for (lv_obj_t* l : heroLabels)
        if (lv_obj_get_style_text_font(l, LV_PART_MAIN) == theme::sans28()) title = l;
      TEST_ASSERT_NOT_NULL_MESSAGE(title, what);
      TEST_ASSERT_TRUE_MESSAGE(lv_obj_get_height(title) <= 2 * 34 + 4, what);
      // major first-view blocks in order: title, figures row, "why" line (if any), SEND
      std::vector<std::pair<const char*, lv_area_t>> blocks;
      lv_obj_t* send = heroBtns.empty() ? nullptr : heroBtns[0];
      lv_obj_t* noGrind = heroBtns.size() > 1 ? heroBtns[1] : nullptr;
      TEST_ASSERT_NOT_NULL_MESSAGE(send, what);
      lv_area_t ta;
      lv_obj_get_coords(title, &ta);
      blocks.push_back({"title", ta});
      {  // the star: above the title, inside the circle clear of the rim, off every label
        lv_area_t st;
        lv_obj_get_coords(star, &st);
        std::snprintf(msg, sizeof msg, "%s: star %d,%d..%d,%d vs title top %d", what, st.x1, st.y1, st.x2, st.y2, ta.y1);
        TEST_ASSERT_TRUE_MESSAGE(st.y2 < ta.y1, msg);
        for (int cx : {int(st.x1), int(st.x2)})
          for (int cy : {int(st.y1), int(st.y2)})
            TEST_ASSERT_TRUE_MESSAGE(std::hypot(cx - 240, cy - 240) <= 236 - 6, msg);
        for (lv_obj_t* l : heroLabels) {
          lv_area_t a, x;
          lv_obj_get_coords(l, &a);
          TEST_ASSERT_FALSE_MESSAGE(*lv_label_get_text(l) && _lv_area_intersect(&x, &a, &st), msg);
        }
        TEST_ASSERT_EQUAL_MESSAGE(LV_OPA_TRANSP, lv_obj_get_style_bg_opa(star, LV_PART_MAIN), msg);  // no pill
      }
      // the figures row: the hero descendant with three children that each show Doto 72 / 32 digits
      int figRows = 0;
      lv_obj_t* figs = nullptr;
      std::vector<lv_obj_t*> objs;
      collectByClass(hero, &lv_obj_class, objs);
      for (lv_obj_t* c : objs) {
        if (lv_obj_check_type(c, &lv_label_class) || lv_obj_get_child_cnt(c) != 3) continue;
        bool all = true;
        for (uint32_t i = 0; i < 3; ++i)
          all = all && (hasFont(lv_obj_get_child(c, i), theme::dotoHero()) ||
                        hasFont(lv_obj_get_child(c, i), theme::dotoValue()));
        if (!all) continue;
        ++figRows;
        figs = c;
        // large digits; only a 4-digit water total may step down to Doto 32 to stay in the circle
        if (xb::totalPourMl(r) < 1000) TEST_ASSERT_TRUE_MESSAGE(hasFont(c, theme::dotoHero()), what);
      }
      TEST_ASSERT_NOT_NULL_MESSAGE(figs, what);
      lv_area_t fa, sa;
      lv_obj_get_coords(figs, &fa);
      blocks.push_back({"figures", fa});
      // the "why" line: a shown label between the figures and SEND (not inside a button)
      lv_obj_get_coords(send, &sa);
      for (lv_obj_t* l : heroLabels) {
        lv_area_t a;
        lv_obj_get_coords(l, &a);
        if (*lv_label_get_text(l) && a.y1 > fa.y2 && a.y2 < sa.y1 && !lv_obj_check_type(lv_obj_get_parent(l), &lv_btn_class))
          blocks.push_back({"why", a});
      }
      TEST_ASSERT_TRUE_MESSAGE(blocks.size() <= 3, what);
      blocks.push_back({"send", sa});
      // the figures sit in the wide middle band, nothing of the first view below the panel
      TEST_ASSERT_TRUE_MESSAGE(fa.y1 > ta.y2 && fa.y1 >= 120 && fa.y2 <= 300, what);
      TEST_ASSERT_EQUAL_MESSAGE(1, figRows, what);
      TEST_ASSERT_TRUE_MESSAGE(blocks.size() >= 3, what);
      for (size_t i = 1; i < blocks.size(); ++i) {
        const int gapPx = blocks[i].second.y1 - blocks[i - 1].second.y2 - 1;
        std::snprintf(msg, sizeof msg, "%s: %s -> %s gap %d px < %d", what, blocks[i - 1].first, blocks[i].first, gapPx,
                      kMinGap);
        TEST_ASSERT_TRUE_MESSAGE(gapPx >= kMinGap, msg);
      }
      // NO GRIND only for a grinder recipe, and as a small text button below SEND (not a 2nd pill)
      TEST_ASSERT_EQUAL_MESSAGE(r.grinderOn, noGrind != nullptr, what);
      if (noGrind) {
        lv_area_t s, n;
        lv_obj_get_coords(send, &s);
        lv_obj_get_coords(noGrind, &n);
        TEST_ASSERT_TRUE_MESSAGE(n.y1 > s.y2 + 4 && lv_obj_get_height(noGrind) < lv_obj_get_height(send), what);
        TEST_ASSERT_EQUAL_MESSAGE(LV_OPA_TRANSP, lv_obj_get_style_bg_opa(noGrind, LV_PART_MAIN), what);
      }
      if (k % 7 == 5) {  // RT is shown as "RT" / "상온", never as a 20° heat target
        const char* rt = i18n::tr("RT");
        TEST_ASSERT_TRUE_MESSAGE(labelShows(hero, rt), what);  // the TEMP figure (RT carries most water)
        int rtRows = 0;
        for (uint32_t i = 0; i < lv_obj_get_child_cnt(col); ++i) {
          lv_obj_t* c = lv_obj_get_child(col, i);
          if (reinterpret_cast<uintptr_t>(lv_obj_get_user_data(c)) == 0x9042 && labelShows(c, rt)) ++rtRows;
        }
        TEST_ASSERT_EQUAL_MESSAGE(int(r.pourCount) - 1, rtRows, what);
        TEST_ASSERT_FALSE_MESSAGE(labelShows(col, "20\xC2\xB0"), what);
        TEST_ASSERT_EQUAL_STRING(g_lang == i18n::Lang::Ko ? "\xEC\x83\x81\xEC\x98\xA8" : "RT", rt);  // 상온
      }
      // nothing below the fold is a chip box
      for (uint32_t i = 1; i < lv_obj_get_child_cnt(col); ++i)
        TEST_ASSERT_FALSE_MESSAGE(lv_obj_get_style_bg_opa(lv_obj_get_child(col, i), LV_PART_MAIN) > 0, what);
      // every pour row, scrolled to the middle of the screen, is inside the circle
      int pours = 0;
      for (uint32_t i = 0; i < lv_obj_get_child_cnt(col); ++i) {
        lv_obj_t* c = lv_obj_get_child(col, i);
        if (reinterpret_cast<uintptr_t>(lv_obj_get_user_data(c)) != 0x9042) continue;
        ++pours;
        TEST_ASSERT_TRUE_MESSAGE(lv_obj_has_flag(c, LV_OBJ_FLAG_CLICKABLE) && lv_obj_get_height(c) >= 56, what);
        lv_area_t a;
        scrollToMiddle(col, c, a);
        std::snprintf(msg, sizeof msg, "%s: pour %d not centred (y %d..%d)", what, pours, int(a.y1), int(a.y2));
        TEST_ASSERT_TRUE_MESSAGE(std::abs((a.y1 + a.y2) / 2 - 240) <= 2, msg);  // even the last one
        checkView(c, a.y1, a.y2, what);
        checkView(ui::g_screen, a.y1, a.y2, what);
        checkHitsColumn(col, (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2, c, what);  // pour tap reaches the row
      }
      TEST_ASSERT_EQUAL_MESSAGE(int(r.pourCount), pours, what);
      // the other below-the-fold rows (details, warning line, POURS header), scrolled to the middle
      for (uint32_t i = 1; i < lv_obj_get_child_cnt(col); ++i) {
        lv_obj_t* c = lv_obj_get_child(col, i);
        if (!hasLabels(c)) continue;
        lv_area_t a;
        scrollToMiddle(col, c, a);
        checkView(ui::g_screen, a.y1, a.y2, what);
      }
      if (k == 5) {  // RT pours: the first view and the pour list
        lv_obj_scroll_to_y(col, 0, LV_ANIM_OFF);
        dump(lang == i18n::Lang::Ko ? "detail_rt_ko" : "detail_rt_en");
        lv_obj_scroll_to_y(col, poursY - 100 - ha.y1, LV_ANIM_OFF);
        dump(lang == i18n::Lang::Ko ? "detail_rt_pours_ko" : "detail_rt_pours_en");
      }
      if (k == 0) {  // the busiest first view: grinder (NO GRIND), blocked ("why" line), bypass
        lv_obj_scroll_to_y(col, 0, LV_ANIM_OFF);
        dump(lang == i18n::Lang::Ko ? "detail_grind_ko" : "detail_grind_en");
      }
      if (k == 7) {
        lv_obj_scroll_to_y(col, 0, LV_ANIM_OFF);  // the first view, as opened
        dump(lang == i18n::Lang::Ko ? "detail_ko" : "detail_en");
        lv_obj_scroll_to_y(col, poursY - 100 - ha.y1, LV_ANIM_OFF);  // POURS header in the upper third
        dump(lang == i18n::Lang::Ko ? "detail_pours_ko" : "detail_pours_en");
        // mid-scroll: the title passes under the top of the ring; the ring is still drawn on top
        lv_obj_scroll_to_y(col, 70, LV_ANIM_OFF);
        lv_obj_update_layout(col);
        lv_area_t ta2;
        lv_obj_get_coords(title, &ta2);
        TEST_ASSERT_TRUE_MESSAGE(ta2.y1 < 60, what);  // the title is in the ring's band at its ends
        checkHitsColumn(col, 240, 12, nullptr, what);  // a drag starting under the ring still scrolls
        dump(lang == i18n::Lang::Ko ? "detail_scroll_ko" : "detail_scroll_en");
      }
    }
  }
  ui::g.m.canLoad = false;
}

// The progress rim sits flush on the physical panel edge (outer radius 240, stroke inward, 3..4 px),
// and the right-edge scroll arc sits just inside it with a small visible gap (never one thick line).
static void test_rim_flush_geometry() {
  TEST_ASSERT_EQUAL(theme::kCenter, theme::kRimOuter);
  TEST_ASSERT_EQUAL(240, theme::kRimOuter);
  TEST_ASSERT_TRUE(theme::kRimWidth >= 3 && theme::kRimWidth <= 4);
  const int rimInner = theme::kRimOuter - theme::kRimWidth;  // 236
  const int gap = rimInner - ui::kScrollArcR;                 // scroll arc outer radius vs rim inner
  TEST_ASSERT_TRUE_MESSAGE(gap >= 2 && gap <= 4, "scroll arc 2..4 px inside the rim");
  TEST_ASSERT_TRUE(ui::kScrollArcW >= 2 && ui::kScrollArcR - ui::kScrollArcW > 200);
}

// ---------------------------------------------------------------- XS-6 replace
static lv_obj_t* findBtnShowing(lv_obj_t* o, const char* t) {
  if (lv_obj_check_type(o, &lv_btn_class) && labelShows(o, t) && !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return o;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i)
    if (lv_obj_t* r = findBtnShowing(lv_obj_get_child(o, i), t)) return r;
  return nullptr;
}

static void armedSnapshot(uint32_t loadedId) {
  ui::g.m = MachineSnapshot{};
  ui::g.m.link = LinkUi::Ready;
  ui::g.m.stateKnown = true;
  ui::g.m.state = 0x1F;
  ui::g.m.load = xb::LoadState::Armed;
  ui::g.m.canOverride = true;
  ui::g.m.loadedRecipeId = loadedId;
}
static xb::Recipe grinderRecipe(uint32_t id, const char* name) {
  xb::Recipe r = recipe(id, name, 2);
  r.grinderOn = true;
  r.grind = 55;
  r.rpm = 100;
  for (int i = 0; i < r.pourCount; ++i) { r.pours[i].tempC = 93; r.pours[i].flow10 = 30; r.pours[i].pattern = 2; }
  return r;
}
static lv_obj_t* labelWith(lv_obj_t* o, const char* t) {
  if (lv_obj_check_type(o, &lv_label_class) && std::strstr(lv_label_get_text(o), t)) return o;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i)
    if (lv_obj_t* r = labelWith(lv_obj_get_child(o, i), t)) return r;
  return nullptr;
}

// Armed (0x1F) with a recipe that has not started: SEND reads REPLACE / 바꾸기 and is the SAME pill
// (same size, colours, position); tapping opens the full Replace screen - nothing posted yet. The
// Replace screen: caption, the question in the title font, the armed recipe (struck through) and
// the new one, REPLACE exactly where SEND is (same pill), CANCEL exactly where NO GRIND is (same
// quiet button). REPLACE posts LoadRecipe(replace) and switches to Approve; CANCEL goes back.
// Brewing (not overridable) keeps MACHINE BUSY / 머신 사용 중 on the detail screen.
static void test_detail_replace() {
  for (i18n::Lang lang : {i18n::Lang::Ko, i18n::Lang::En}) {
    g_lang = lang;
    const bool ko = lang == i18n::Lang::Ko;
    g_store.clear();
    g_store.push_back(grinderRecipe(41, "Hario Neo Light"));  // armed on the machine
    const xb::Recipe r = grinderRecipe(700, "Colombia Potosi Tres Dragones");
    g_store.push_back(r);
    ui::g.recipe = r;
    ui::g.haveRecipe = true;
    // the normal detail first, for the reference geometry of SEND / NO GRIND
    ui::g.m = MachineSnapshot{};
    ui::g.m.link = LinkUi::Ready;
    ui::g.m.stateKnown = true;
    ui::g.m.state = 0x01;
    ui::g.m.canLoad = true;
    ui::go(ui::Scr::Detail);
    ui::detailUpdate();
    lv_refr_now(nullptr);
    lv_obj_t* sendRef = findBtnShowing(ui::g_screen, i18n::tr("SEND"));
    lv_obj_t* ngRef = findBtnShowing(ui::g_screen, i18n::tr("NO GRIND"));
    TEST_ASSERT_NOT_NULL(sendRef);
    TEST_ASSERT_NOT_NULL(ngRef);
    lv_area_t sendA, ngA;
    lv_obj_get_coords(sendRef, &sendA);
    lv_obj_get_coords(ngRef, &ngA);
    const lv_color_t sendBg = lv_obj_get_style_bg_color(sendRef, LV_PART_MAIN);
    // armed: the same pill reads REPLACE
    armedSnapshot(41);
    ui::detailUpdate();
    lv_refr_now(nullptr);
    const char* rep = i18n::tr("REPLACE");
    TEST_ASSERT_EQUAL_STRING(ko ? "\xEB\xB0\x94\xEA\xBE\xB8\xEA\xB8\xB0" : "REPLACE", rep);  // 바꾸기
    lv_obj_t* send = findBtnShowing(ui::g_screen, rep);
    TEST_ASSERT_EQUAL_PTR(sendRef, send);  // the very same SEND pill, only its label changed
    TEST_ASSERT_FALSE(lv_obj_has_state(send, LV_STATE_DISABLED));
    TEST_ASSERT_FALSE(labelShows(ui::g_screen, i18n::tr("MACHINE BUSY")));
    dump(ko ? "detail_replace_ko" : "detail_replace_en");
    const int loads0 = g_loads;
    lv_event_send(send, LV_EVENT_CLICKED, nullptr);
    TEST_ASSERT_EQUAL(loads0, g_loads);
    TEST_ASSERT_EQUAL(int(ui::Scr::Replace), int(ui::current()));
    // ---- the Replace screen
    ui::replaceUpdate();
    lv_refr_now(nullptr);
    const char* q = i18n::tr("Replace the loaded recipe?");
    TEST_ASSERT_EQUAL_STRING(ko ? "\xEC\x98\xAC\xEB\xA0\xA4\xEB\x91\x94 \xEB\xA0\x88\xEC\x8B\x9C\xED\x94\xBC\xEB\xA5\xBC "
                                  "\xEB\xB0\x94\xEA\xBF\x80\xEA\xB9\x8C\xEC\x9A\x94?" : "Replace the loaded recipe?", q);
    lv_obj_t* ql = labelWith(ui::g_screen, q);
    TEST_ASSERT_NOT_NULL(ql);
    TEST_ASSERT_EQUAL_PTR(theme::sans28(), lv_obj_get_style_text_font(ql, LV_PART_MAIN));  // the title font
    TEST_ASSERT_TRUE(labelShows(ui::g_screen, i18n::tr("ON THE MACHINE")));
    lv_obj_t* was = labelWith(ui::g_screen, "Hario Neo Light");
    TEST_ASSERT_NOT_NULL(was);
    TEST_ASSERT_EQUAL(LV_TEXT_DECOR_STRIKETHROUGH, lv_obj_get_style_text_decor(was, LV_PART_MAIN));
    TEST_ASSERT_TRUE(labelShows(ui::g_screen, "Colombia Potosi"));
    lv_obj_t* prim = findBtnShowing(ui::g_screen, rep);
    lv_obj_t* canc = findBtnShowing(ui::g_screen, i18n::tr("CANCEL"));
    TEST_ASSERT_NOT_NULL(prim);
    TEST_ASSERT_NOT_NULL(canc);
    lv_area_t pa, ca;
    lv_obj_get_coords(prim, &pa);
    lv_obj_get_coords(canc, &ca);
    char msg[160];
    std::snprintf(msg, sizeof msg, "REPLACE %d,%d..%d,%d vs SEND %d,%d..%d,%d", pa.x1, pa.y1, pa.x2, pa.y2, sendA.x1,
                  sendA.y1, sendA.x2, sendA.y2);
    TEST_ASSERT_TRUE_MESSAGE(_lv_area_is_equal(&pa, &sendA), msg);  // exactly where SEND is
    std::snprintf(msg, sizeof msg, "CANCEL %d,%d..%d,%d vs NO GRIND %d,%d..%d,%d", ca.x1, ca.y1, ca.x2, ca.y2, ngA.x1,
                  ngA.y1, ngA.x2, ngA.y2);
    TEST_ASSERT_TRUE_MESSAGE(_lv_area_is_equal(&ca, &ngA), msg);  // exactly where NO GRIND is
    TEST_ASSERT_EQUAL_HEX16(sendBg.full, lv_obj_get_style_bg_color(prim, LV_PART_MAIN).full);  // same pill
    TEST_ASSERT_EQUAL(LV_OPA_TRANSP, lv_obj_get_style_bg_opa(canc, LV_PART_MAIN));       // quiet text button
    TEST_ASSERT_FALSE(lv_obj_has_state(prim, LV_STATE_DISABLED));
    checkView(ui::g_screen, 0, 479, ko ? "KO replace screen" : "EN replace screen");  // inside 220, no overlap
    // the shared '<' is there (backAllowed: '<' / swipe right = back = cancel)
    bool chevron = false;
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(ui::g_screen); ++i)
      chevron |= reinterpret_cast<uintptr_t>(lv_obj_get_user_data(lv_obj_get_child(ui::g_screen, i))) == 0xED6E;
    TEST_ASSERT_TRUE(chevron);
    dump(ko ? "detail_replace_confirm_ko" : "detail_replace_confirm_en");
    // CANCEL: back, nothing posted
    const int backs0 = ui::g_backs;
    lv_event_send(canc, LV_EVENT_CLICKED, nullptr);
    TEST_ASSERT_EQUAL(backs0 + 1, ui::g_backs);
    TEST_ASSERT_EQUAL(loads0, g_loads);
    // REPLACE: LoadRecipe(replace = true), then Approve (no history entry for the question)
    const int rep0 = g_replaces;
    ui::g_replacedTo = -1;
    lv_event_send(prim, LV_EVENT_CLICKED, nullptr);
    TEST_ASSERT_EQUAL(loads0 + 1, g_loads);
    TEST_ASSERT_EQUAL(rep0 + 1, g_replaces);
    TEST_ASSERT_EQUAL(int(ui::Scr::Approve), ui::g_replacedTo);
    // the machine moved on while the question was open: REPLACE disabled, busy line, nothing posted
    ui::go(ui::Scr::Replace);
    ui::g.m.canOverride = false;
    ui::g.m.state = 0x23;
    ui::replaceUpdate();
    prim = findBtnShowing(ui::g_screen, rep);
    TEST_ASSERT_TRUE(lv_obj_has_state(prim, LV_STATE_DISABLED));
    TEST_ASSERT_TRUE(labelShows(ui::g_screen, i18n::tr("MACHINE BUSY")));
    lv_event_send(prim, LV_EVENT_CLICKED, nullptr);
    TEST_ASSERT_EQUAL(loads0 + 1, g_loads);
    // unknown armed recipe (dial / phone): a generic name, still struck through
    armedSnapshot(0);
    ui::go(ui::Scr::Replace);
    lv_obj_t* gen = labelWith(ui::g_screen, i18n::tr("RECIPE ON THE MACHINE"));
    TEST_ASSERT_NOT_NULL(gen);
    TEST_ASSERT_EQUAL(LV_TEXT_DECOR_STRIKETHROUGH, lv_obj_get_style_text_decor(gen, LV_PART_MAIN));
    // brewing on the detail screen: the existing busy message, the normal label
    ui::g.m.canOverride = false;
    ui::g.m.state = 0x23;
    ui::g.m.load = xb::LoadState::Brewing;
    ui::go(ui::Scr::Detail);
    ui::detailUpdate();
    TEST_ASSERT_TRUE(labelShows(ui::g_screen, i18n::tr("MACHINE BUSY")));
    TEST_ASSERT_NULL(findBtnShowing(ui::g_screen, rep));
    lv_obj_t* normal = findBtnShowing(ui::g_screen, i18n::tr("SEND"));
    TEST_ASSERT_NOT_NULL(normal);
    TEST_ASSERT_TRUE(lv_obj_has_state(normal, LV_STATE_DISABLED));
  }
  ui::g.m = MachineSnapshot{};
  g_store.clear();
}

// XS-7: standby (0x0A) is recovered by the SEND itself - the snapshot keeps canLoad true, so the
// detail SEND is the normal enabled 머신으로 전송 / SEND with no reason line; a running brew (0x23)
// reads MACHINE BUSY / 머신 사용 중, a fault keeps MACHINE NOT IDLE (NO WATER).
static void test_detail_standby_and_busy_wording() {
  for (i18n::Lang lang : {i18n::Lang::Ko, i18n::Lang::En}) {
    g_lang = lang;
    xb::Recipe r = recipe(800, "Light Roast No grind", 1);
    for (int i = 0; i < r.pourCount; ++i) { r.pours[i].tempC = 93; r.pours[i].flow10 = 30; r.pours[i].pattern = 2; }
    ui::g.recipe = r;
    ui::g.haveRecipe = true;
    ui::g.m = MachineSnapshot{};
    ui::g.m.link = LinkUi::Ready;
    ui::g.m.stateKnown = true;
    ui::g.m.state = 0x0A;
    ui::g.m.canLoad = true;  // machine task: sendRecoverable(NotIdle, 0x0A) -> SEND recovers first
    ui::go(ui::Scr::Detail);
    ui::detailUpdate();
    lv_obj_t* send = findBtnShowing(ui::g_screen, i18n::tr("SEND TO MACHINE"));
    TEST_ASSERT_NOT_NULL(send);
    TEST_ASSERT_FALSE(lv_obj_has_state(send, LV_STATE_DISABLED));
    TEST_ASSERT_FALSE(labelShows(ui::g_screen, i18n::tr("MACHINE NOT IDLE")));
    TEST_ASSERT_FALSE(labelShows(ui::g_screen, i18n::tr("MACHINE BUSY")));
    const int loads0 = g_loads;
    lv_event_send(send, LV_EVENT_CLICKED, nullptr);
    TEST_ASSERT_EQUAL(loads0 + 1, g_loads);  // a normal SEND (not a replace)
    // brewing: busy wording
    ui::g.m.canLoad = false;
    ui::g.m.loadBlock = uint8_t(xb::LoadFail::NotIdle);
    ui::g.m.state = 0x23;
    ui::go(ui::Scr::Detail);
    ui::detailUpdate();
    TEST_ASSERT_TRUE(labelShows(ui::g_screen, i18n::tr("MACHINE BUSY")));
    TEST_ASSERT_TRUE(lv_obj_has_state(findBtnShowing(ui::g_screen, i18n::tr("SEND TO MACHINE")), LV_STATE_DISABLED));
    // no water: the fault keeps its name
    ui::g.m.state = 0x0C;
    ui::detailUpdate();
    TEST_ASSERT_TRUE(labelShows(ui::g_screen, i18n::tr("NO WATER")));
    TEST_ASSERT_FALSE(labelShows(ui::g_screen, i18n::tr("MACHINE BUSY")));
  }
  TEST_ASSERT_EQUAL_STRING("\xEB\x8C\x80\xEA\xB8\xB0 \xED\x99\x94\xEB\xA9\xB4", i18n::translate(i18n::Lang::Ko, "STANDBY"));  // 대기 화면
  ui::g.m = MachineSnapshot{};
}

// ---------------------------------------------------------------- favorites (XS-8)
static void pump() {
  for (int i = 0; i < 5; ++i) {
    s_ms += 20;
    lv_tick_inc(20);
    lv_timer_handler();
  }
  lv_refr_now(nullptr);
}
static std::vector<lv_obj_t*> favCards(lv_obj_t* cont, std::vector<lv_obj_t*>* stars) {
  std::vector<lv_obj_t*> cards;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(cont); ++i) {
    lv_obj_t* c = lv_obj_get_child(cont, i);
    if (!isCard(c)) continue;
    cards.push_back(c);
    std::vector<lv_obj_t*> btns;
    collectByClass(c, &lv_btn_class, btns);
    lv_obj_t* star = nullptr;
    for (lv_obj_t* b : btns)
      if (reinterpret_cast<uintptr_t>(lv_obj_get_user_data(b)) == 0xFA70) star = b;
    TEST_ASSERT_NOT_NULL_MESSAGE(star, "remove star on a favorites row");
    if (stars) stars->push_back(star);
  }
  return cards;
}

// The STARRED / 즐겨찾기 tile, the favorites list (brief info line, a quiet remove star per row,
// newest first, missing recipes hidden), removal from the list, and the empty state.
static void test_favorites_tile_list_remove_and_empty() {
  for (i18n::Lang lang : {i18n::Lang::Ko, i18n::Lang::En}) {
    const bool ko = lang == i18n::Lang::Ko;
    g_lang = lang;
    fixture();
    fakeNvs().ns.clear();
    favs::begin("uifav");
    g_store[6].needsBypassAck = true;  // Hot Bloom: the badge and the star share the top row
    favs::set(6, true);       // Colombia Potosi Tres Dragones (grinder: GRIND 62)
    favs::set(424242, true);  // a recipe no longer / not yet in the store: hidden, not a row
    favs::set(7, true);       // Hot Bloom (bypass badge) - newest first
    ui::go(ui::Scr::Categories);
    lv_refr_now(nullptr);
    checkCategoryGrid(ko ? "KO categories (favorites)" : "EN categories (favorites)");
    lv_obj_t* tile = lv_obj_get_child(ui::g_screen, 4);
    TEST_ASSERT_TRUE(labelShows(tile, ko ? "\xEC\xA6\x90\xEA\xB2\xA8\xEC\xB0\xBE\xEA\xB8\xB0" : "STARRED"));  // 즐겨찾기
    TEST_ASSERT_EQUAL_STRING("2", lv_label_get_text(lv_obj_get_child(tile, 0)));  // only the ones in the store
    dump(ko ? "cats_ko" : "cats_en");
    pickRow(4);
    TEST_ASSERT_EQUAL(int(ui::Scr::Recipes), int(ui::current()));
    lv_obj_t* cont = listContainer();
    TEST_ASSERT_NOT_NULL(cont);
    TEST_ASSERT_TRUE(labelShows(cont, ko ? "\xEC\xA6\x90\xEA\xB2\xA8\xEC\xB0\xBE\xEA\xB8\xB0" : "STARRED"));  // header
    std::vector<lv_obj_t*> stars;
    std::vector<lv_obj_t*> cards = favCards(cont, &stars);
    TEST_ASSERT_EQUAL(2, int(cards.size()));
    TEST_ASSERT_TRUE(labelShows(cards[0], "Hot Bloom"));
    TEST_ASSERT_TRUE(labelShows(cards[1], "Colombia"));
    // the brief info line under the name: dose / ratio / grind, like every list row
    TEST_ASSERT_TRUE(labelShows(cards[1], "15G"));
    TEST_ASSERT_TRUE(labelShows(cards[1], "1:13"));
    TEST_ASSERT_TRUE(labelShows(cards[1], ko ? "\xEB\xB6\x84\xEC\x87\x84 62" : "GRIND 62"));  // 분쇄 62
    for (size_t i = 0; i < cards.size(); ++i) {
      checkCardText(cards[i]);
      lv_area_t ca, st;  // the star: inside the card, off every label, no fill (not a pill)
      lv_obj_get_coords(cards[i], &ca);
      lv_obj_get_coords(stars[i], &st);
      TEST_ASSERT_TRUE(st.x1 >= ca.x1 && st.x2 <= ca.x2 && st.y1 >= ca.y1 && st.y2 <= ca.y2);
      std::vector<lv_obj_t*> labels;
      collectLabels(cards[i], labels);
      for (lv_obj_t* l : labels) {
        lv_area_t a, x;
        lv_obj_get_coords(l, &a);
        char m[200];
        std::snprintf(m, sizeof m, "star %d,%d..%d,%d meets \"%s\" %d,%d..%d,%d", st.x1, st.y1, st.x2, st.y2,
                      lv_label_get_text(l), a.x1, a.y1, a.x2, a.y2);
        TEST_ASSERT_FALSE_MESSAGE(_lv_area_intersect(&x, &a, &st), m);
      }
      TEST_ASSERT_EQUAL(LV_OPA_TRANSP, lv_obj_get_style_bg_opa(stars[i], LV_PART_MAIN));
    }
    lv_obj_scroll_to_view(cards[0], LV_ANIM_OFF);  // both rows visible around the centre
    lv_obj_scroll_by(cont, 0, -70, LV_ANIM_OFF);
    lv_refr_now(nullptr);
    dump(ko ? "fav_list_ko" : "fav_list_en");
    // remove the newest from the list: unfavorited, never deleted from the store
    const size_t storeBefore = g_store.size();
    const int navBefore = int(ui::g_nav.size());
    lv_event_send(stars[0], LV_EVENT_CLICKED, nullptr);
    pump();
    TEST_ASSERT_FALSE(favs::has(7));
    TEST_ASSERT_TRUE(favs::has(6));
    TEST_ASSERT_EQUAL(storeBefore, g_store.size());
    TEST_ASSERT_EQUAL(navBefore, int(ui::g_nav.size()));  // the tap did not open the recipe
    cont = listContainer();
    cards = favCards(cont, nullptr);
    TEST_ASSERT_EQUAL(1, int(cards.size()));
    TEST_ASSERT_TRUE(labelShows(cards[0], "Colombia"));
    // ... and the last one: the calm empty line, nothing else
    stars.clear();
    favCards(cont, &stars);
    lv_event_send(stars[0], LV_EVENT_CLICKED, nullptr);
    pump();
    TEST_ASSERT_EQUAL(0u, favs::count() - favs::has(424242));
    cont = listContainer();
    TEST_ASSERT_EQUAL(0, cont ? int(favCards(cont, nullptr).size()) : 0);
    const char* empty = ko ? "\xEC\xA6\x90\xEA\xB2\xA8\xEC\xB0\xBE\xEA\xB8\xB0\xED\x95\x9C \xEB\xA0\x88\xEC\x8B\x9C\xED\x94\xBC\xEA\xB0\x80 "
                             "\xEC\x97\x86\xEC\x96\xB4\xEC\x9A\x94"  // 즐겨찾기한 레시피가 없어요
                           : "No starred recipes yet";
    TEST_ASSERT_TRUE_MESSAGE(labelShows(ui::g_screen, empty), "empty favorites line");
    checkView(ui::g_screen, 0, 479, "favorites empty");
    dump(ko ? "fav_empty_ko" : "fav_empty_en");
    TEST_ASSERT_EQUAL(storeBefore, g_store.size());
    // persisted: a "reboot" still has only the hidden id
    favs::begin("uifav");
    TEST_ASSERT_TRUE(favs::has(424242));
    TEST_ASSERT_FALSE(favs::has(6) || favs::has(7));
  }
}

// The detail's star beside the cup tag: outline = not a favorite, filled = favorite, toggles in
// place (no screen change, no machine command), persisted.
static void test_detail_favorite_toggle() {
  for (i18n::Lang lang : {i18n::Lang::Ko, i18n::Lang::En}) {
    const bool ko = lang == i18n::Lang::Ko;
    g_lang = lang;
    fixture();
    ui::g.m = MachineSnapshot();
    ui::g.m.canLoad = true;
    ui::g.recipe = g_store[5];  // Colombia Potosi Tres Dragones, grinder on: SEND + NO GRIND
    ui::g.recipe.pourCount = 3;
    ui::g.recipe.pours[0].ml = 40; ui::g.recipe.pours[1].ml = 60; ui::g.recipe.pours[2].ml = 80;
    for (int i = 0; i < 3; ++i) { ui::g.recipe.pours[i].tempC = 92; ui::g.recipe.pours[i].flow10 = 35; }
    ui::g.haveRecipe = true;
    ui::go(ui::Scr::Detail);
    ui::detailUpdate();
    lv_refr_now(nullptr);
    std::vector<lv_obj_t*> btns;
    collectByClass(ui::g_screen, &lv_btn_class, btns);
    lv_obj_t* star = nullptr;
    for (lv_obj_t* b : btns)
      if (reinterpret_cast<uintptr_t>(lv_obj_get_user_data(b)) == 0xFA71) star = b;
    TEST_ASSERT_NOT_NULL(star);
    TEST_ASSERT_FALSE(favs::has(6));
    dump(ko ? "detail_fav_off_ko" : "detail_fav_off_en");
    const int loads = g_loads, nav = int(ui::g_nav.size());
    lv_event_send(star, LV_EVENT_CLICKED, nullptr);
    lv_refr_now(nullptr);
    TEST_ASSERT_TRUE(favs::has(6));
    dump(ko ? "detail_fav_on_ko" : "detail_fav_on_en");
    TEST_ASSERT_EQUAL(nav, int(ui::g_nav.size()));
    TEST_ASSERT_EQUAL(loads, g_loads);
    bool logged = false;
    for (auto& l : g_log) logged = logged || l.find("[ui] favorite 6 on (detail)") != std::string::npos;
    TEST_ASSERT_TRUE(logged);
    favs::begin("uifav");  // persisted
    TEST_ASSERT_TRUE(favs::has(6));
    ui::go(ui::Scr::Detail);  // rebuilt: still filled; a second tap removes it
    btns.clear();
    collectByClass(ui::g_screen, &lv_btn_class, btns);
    for (lv_obj_t* b : btns)
      if (reinterpret_cast<uintptr_t>(lv_obj_get_user_data(b)) == 0xFA71) star = b;
    lv_event_send(star, LV_EVENT_CLICKED, nullptr);
    TEST_ASSERT_FALSE(favs::has(6));
    TEST_ASSERT_EQUAL(loads, g_loads);
  }
}

// ---------------------------------------------------------------- wireless update (XS-10)
static lv_obj_t* findTagged(lv_obj_t* o, uintptr_t tag) {
  if (reinterpret_cast<uintptr_t>(lv_obj_get_user_data(o)) == tag) return o;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(o); ++i)
    if (lv_obj_t* f = findTagged(lv_obj_get_child(o, i), tag)) return f;
  return nullptr;
}

// The OTA screen: opening it asks the Net task to open the window (only when the gate allows),
// it shows the code / host / countdown in the detail language inside the circle, follows the
// upload, and leaving it closes the window (unless the update is done and restarting).
static void test_ota_screen() {
  for (i18n::Lang lang : {i18n::Lang::Ko, i18n::Lang::En}) {
    const bool ko = lang == i18n::Lang::Ko;
    g_lang = lang;
    ui::g.m = MachineSnapshot();
    ui::g.n = NetSnapshot();
    ui::g.n.haveWifiCreds = true;
    g_net.clear();
    ui::go(ui::Scr::Ota);
    TEST_ASSERT_EQUAL(1, int(g_net.size()));
    TEST_ASSERT_EQUAL(int(NetCmdType::OtaOpen), int(g_net[0]));
    ui::g.n.otaState = 2;  // Waiting
    std::snprintf(ui::g.n.otaCode, sizeof ui::g.n.otaCode, "7KQ2-M9XZ");
    std::snprintf(ui::g.n.staIp, sizeof ui::g.n.staIp, "192.0.2.42");
    ui::g.n.otaLeftS = 581;
    ui::otaUpdate();
    lv_refr_now(nullptr);
    lv_obj_t* code = findTagged(ui::g_screen, 0x07A1);
    TEST_ASSERT_NOT_NULL(code);
    TEST_ASSERT_EQUAL_STRING("7KQ2-M9XZ", lv_label_get_text(code));
    TEST_ASSERT_TRUE(labelShows(ui::g_screen, "192.0.2.42"));
    TEST_ASSERT_TRUE(labelShows(ui::g_screen, ko ? "9:41 \xED\x9B\x84 \xEB\x8B\xAB\xED\x9E\x98" : "CLOSES IN 9:41"));  // 후 닫힘
    TEST_ASSERT_TRUE(labelShows(ui::g_screen, ko ? "\xEB\xAC\xB4\xEC\x84\xA0 \xEC\x97\x85\xEB\x8D\xB0\xEC\x9D\xB4\xED\x8A\xB8"
                                                 : "WIRELESS UPDATE"));  // 무선 업데이트
    checkView(ui::g_screen, 0, 479, ko ? "KO ota" : "EN ota");
    dump(ko ? "ota_ko" : "ota_en");
    // NEW CODE while waiting
    std::vector<lv_obj_t*> btns;
    collectByClass(ui::g_screen, &lv_btn_class, btns);
    lv_obj_t* action = nullptr;
    for (lv_obj_t* b : btns)
      if (reinterpret_cast<uintptr_t>(lv_obj_get_user_data(b)) != 0xED6E) action = b;  // not the '<'
    TEST_ASSERT_NOT_NULL(action);
    lv_event_send(action, LV_EVENT_CLICKED, nullptr);
    TEST_ASSERT_EQUAL(int(NetCmdType::OtaNewCode), int(g_net.back()));
    // receiving: the percentage, no action, the code still shown
    ui::g.n.otaState = 3;
    ui::g.n.otaPct = 42;
    ui::otaUpdate();
    lv_refr_now(nullptr);
    TEST_ASSERT_TRUE(labelShows(ui::g_screen, "42%"));
    TEST_ASSERT_TRUE(lv_obj_has_flag(action, LV_OBJ_FLAG_HIDDEN));
    checkView(ui::g_screen, 0, 479, ko ? "KO ota receiving" : "EN ota receiving");
    if (ko) dump("ota_receiving_ko");
    // leaving closes the window ...
    g_net.clear();
    ui::otaLeave();
    TEST_ASSERT_EQUAL(1, int(g_net.size()));
    TEST_ASSERT_EQUAL(int(NetCmdType::OtaClose), int(g_net[0]));
    // ... but not a finished update (it restarts into the new app)
    ui::g.n.otaState = 4;
    g_net.clear();
    ui::otaLeave();
    TEST_ASSERT_TRUE(g_net.empty());
    // closed: the code is gone, OPEN AGAIN reopens
    ui::g.n.otaState = 0;
    std::snprintf(ui::g.n.otaMsg, sizeof ui::g.n.otaMsg, "Window closed (10 min)");
    ui::otaUpdate();
    TEST_ASSERT_EQUAL_STRING("----:----", lv_label_get_text(code));
    TEST_ASSERT_FALSE(lv_obj_has_flag(action, LV_OBJ_FLAG_HIDDEN));
    lv_event_send(action, LV_EVENT_CLICKED, nullptr);
    TEST_ASSERT_EQUAL(int(NetCmdType::OtaOpen), int(g_net.back()));
  }
}

// The window never opens while brewing, while our recipe is being sent or sits armed, without
// Wi-Fi, or while Wi-Fi / web setup is open.
static void test_ota_gate_refuses() {
  struct Case { const char* what; void (*set)(); } cases[] = {
      {"brewing", [] { ui::g.m.brew.active = true; }},
      {"paused", [] { ui::g.m.brew.paused = true; }},
      {"sending", [] { ui::g.m.load = xb::LoadState::StageDose; }},
      {"armed", [] { ui::g.m.load = xb::LoadState::Armed; }},
      {"no wifi", [] { ui::g.n.haveWifiCreds = false; }},
      {"web setup", [] { ui::g.n.webSetup = true; }},
  };
  for (auto& c : cases) {
    ui::g.m = MachineSnapshot();
    ui::g.n = NetSnapshot();
    ui::g.n.haveWifiCreds = true;
    c.set();
    TEST_ASSERT_NOT_EQUAL_MESSAGE(int(otagate::Refuse::None), int(ui::otaGateNow()), c.what);
    g_net.clear();
    ui::go(ui::Scr::Ota);
    for (NetCmdType t : g_net) TEST_ASSERT_NOT_EQUAL_MESSAGE(int(NetCmdType::OtaOpen), int(t), c.what);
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
  RUN_TEST(test_rim_flush_geometry);
  RUN_TEST(test_detail_replace);
  RUN_TEST(test_detail_standby_and_busy_wording);
  RUN_TEST(test_favorites_tile_list_remove_and_empty);
  RUN_TEST(test_detail_favorite_toggle);
  RUN_TEST(test_ota_screen);
  RUN_TEST(test_ota_gate_refuses);
  return UNITY_END();
}
