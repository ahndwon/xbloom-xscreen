// Native UI test: the real category screen + recipe list (src/ui/screens_recipe.cpp, widgets.cpp,
// theme.cpp) built on a headless 480x480 LVGL display with a fake recipe store. For every category
// that has recipes, the list must create cards, the centred card must be on screen, sized and
// visible (opa > 0); an empty category must show the "No recipes" label, never a blank screen.
#include <unity.h>

#include <cstdarg>
#include <cstdio>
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
static std::vector<Scr> g_nav;
static lv_obj_t* g_screen = nullptr;
static void show(Scr s) {
  lv_obj_t* scr = lv_obj_create(nullptr);
  if (s == Scr::Recipes) recipesBuild(scr);
  else if (s == Scr::Categories) categoriesBuild(scr);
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
lv_color_t recipeAccent(const xb::Recipe&) { return lv_color_hex(0xC08040); }
const char* cupName(uint8_t c) { return c == 1 ? "XPOD" : c == 2 ? "OMNI" : c == 3 ? "OTHER" : c == 4 ? "TEA" : "?"; }
const char* stateWord() { return "READY"; }
void fmtTime(char* out, size_t n, uint32_t, bool) { snprintf(out, n, "-"); }
}  // namespace ui

// ---------------------------------------------------------------- harness
static lv_color_t s_buf[480 * 40];
static void flush(lv_disp_drv_t* d, const lv_area_t*, lv_color_t*) { lv_disp_flush_ready(d); }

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

// Cards are the 132 px tall recipe tiles; every other child (spacers, header, pills, empty label)
// must not be snappable, or the snap/centre logic lands on them instead of a card.
static int s_snappable = 0;
static int countCards(lv_obj_t* cont, lv_obj_t** centred) {
  s_snappable = 0;
  lv_area_t ca;
  lv_obj_get_coords(cont, &ca);
  const int cy = (ca.y1 + ca.y2) / 2;
  int n = 0, best = 1 << 30;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(cont); ++i) {
    lv_obj_t* c = lv_obj_get_child(cont, i);
    if (lv_obj_has_flag(c, LV_OBJ_FLAG_SNAPPABLE)) ++s_snappable;
    if (lv_obj_get_height(c) != 132) continue;
    ++n;
    lv_area_t a;
    lv_obj_get_coords(c, &a);
    const int d = std::abs((a.y1 + a.y2) / 2 - cy);
    if (d < best) { best = d; *centred = c; }
  }
  return n;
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
  printf("%s\n", msg);
  TEST_ASSERT_TRUE_MESSAGE(a.y1 >= 0 && a.y2 < 480 && a.x1 >= 0 && a.x2 < 480, msg);
  const int mid = (a.y1 + a.y2) / 2;
  TEST_ASSERT_TRUE_MESSAGE(mid > 140 && mid < 340, msg);
  TEST_ASSERT_TRUE(lv_obj_is_visible(centred));
  TEST_ASSERT_TRUE(lv_obj_get_style_opa_recursive(centred, LV_PART_MAIN) > 0);
  TEST_ASSERT_TRUE(lv_obj_get_style_bg_opa(centred, LV_PART_MAIN) > 0);
  TEST_ASSERT_TRUE_MESSAGE(labelShows(centred, firstName), firstName);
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
  ++g_storeVersion;
}

static void test_each_category_shows_cards_en() {
  g_lang = i18n::Lang::En;
  fixture();
  checkCategory(0, 0, "");                  // xPod: none in the fixture -> "No recipes"
  checkCategory(1, 2, "Cold brew");         // brewers
  checkCategory(2, 2, "\xED\x98\xB8\xEC\xA7\x80\xEC\xB0\xA8");  // tea
  checkCategory(3, 1, "Light Roast");       // other (cupType 0)
  checkCategory(4, 5, "Cold brew");         // all
}

static void test_each_category_shows_cards_ko() {
  g_lang = i18n::Lang::Ko;
  fixture();
  checkCategory(1, 2, "Cold brew");
  checkCategory(4, 5, "Cold brew");
  checkCategory(0, 0, "");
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
  return UNITY_END();
}
