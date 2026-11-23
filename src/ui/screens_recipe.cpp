// Recipe categories, recipe list (straight snap list of accent cards) and Recipe detail (pour ring) — PLAN.md §7.
#include <Arduino.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "app/settings.h"
#include "xb_codes.h"
#include "net/recipe_store.h"
#include "cat_layout.h"
#include "i18n.h"
#include "ui.h"

namespace ui {

// ======================================================================== Recipe categories
namespace cats {
// Category of a recipe from its cupType (1 xPod, 2 xDripper/Omni, 3 other, 4 tea, 0 unknown).
const char* const kNames[] = {"ALL RECIPES", "XPOD", "OMNI BREWER", "TEA", "OTHER BREWERS"};
}  // namespace cats
int recipeCategory(const xb::Recipe& r) {
  switch (r.cupType) {
    case 1: return 1;
    case 2: return 2;
    case 4: return 3;
    default: return 4;  // 3 other, 0 unknown
  }
}
int g_recipeCat = 0;  // 0 = all; the list shows only this category

namespace cats {
// Five single-line pills, centred, every corner within 200 px of the centre (cat_layout.h, checked
// by test_native_font_chain). Name left, count small and right-aligned; no scrolling, no title.
lv_obj_t* s_root;
lv_obj_t* s_counts[catlayout::kRows];
uint32_t s_version = 0;

void pick(lv_event_t* e) {
  g_recipeCat = int(intptr_t(lv_event_get_user_data(e)));
  go(Scr::Recipes);
}

void fill() {
  const bool orig = settings::ui().showOriginal;
  unsigned counts[5] = {0, 0, 0, 0, 0};
  const size_t n = store::count(orig);
  xb::Recipe r;
  for (size_t i = 0; i < n; ++i)
    if (store::at(i, orig, r)) ++counts[recipeCategory(r)];
  counts[0] = unsigned(n);
  char m[8];
  for (int i = 0; i < catlayout::kRows; ++i) {
    snprintf(m, sizeof m, "%u", counts[catlayout::category(i)]);
    setText(s_counts[i], m);
  }
  s_version = store::version();
}

void build(lv_obj_t* scr) {
  using namespace catlayout;
  s_root = scr;
  lv_obj_add_event_cb(scr, [](lv_event_t*) { s_root = nullptr; }, LV_EVENT_DELETE, nullptr);
  const bool ko = i18n::lang() == i18n::Lang::Ko;
  for (int i = 0; i < kRows; ++i) {
    // every row, ALL included, is the same quiet grey pill with a 1 px outline
    lv_obj_t* b = pill(scr, "", theme::card(), theme::text(), kW, kH, pick, reinterpret_cast<void*>(intptr_t(category(i))));
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, theme::cardEdge(), 0);
    lv_obj_set_size(b, kW, kH);  // exact (pill() enforces a 64 px minimum touch height)
    lv_obj_align(b, LV_ALIGN_CENTER, 0, y(i));
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* name = lv_obj_get_child(b, 0);  // the pill's own label
    setText(name, ko ? kKo[i] : kEn[i]);
    lv_label_set_long_mode(name, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(name, kW - 2 * kPadX - kCountW);
    lv_obj_align(name, LV_ALIGN_LEFT_MID, kPadX, 0);
    s_counts[i] = label(b, "", theme::dotoLabel(), theme::dim());
    lv_obj_align(s_counts[i], LV_ALIGN_RIGHT_MID, -kPadX, 0);
  }
  fill();
}
void update() {
  if (s_root && store::version() != s_version) fill();
}
}  // namespace cats

// ======================================================================== Recipe list
// A straight vertical list (no arc path, no rim). Neighbours get slightly narrower and darker by
// distance from the centre in three quantized levels; a style is only touched when a card's level
// changes, so a scroll frame redraws just the scroll container (no full-screen objects, no
// translate, no layer opacity). Position is a tiny low-contrast thumb at the right edge.
namespace list {
// Card geometry on the ROUND 480 panel: the centred card may be wider than the inscribed square
// (its corners at +-~75 px from the centre stay well inside the circle); neighbours shrink and
// fade towards black with distance, so the circle edge is a soft fade, never a flat cut (the list
// box spans the full panel height). Text keeps one fixed width (kTextW) at every level, so a level
// change only restyles the card box and never re-wraps a title.
constexpr int kMaxCards = 60;  // rendered per page; PREVIOUS / NEXT pages through the category
constexpr int kCardW = 400;
constexpr int kLevelsN = 4;
constexpr int kInset[kLevelsN] = {0, 20, 40, 56};
constexpr int kPadX = 16, kPadY = 10;
constexpr int kTextW = kCardW - kInset[kLevelsN - 1] - 2 * kPadX;  // 312
constexpr int kContW = kCardW + 16;
constexpr int kListH = XB_LCD_H;  // full height: the round edge fades cards, nothing is clipped flat
constexpr int kTrackH = 56, kThumbH = 14;
constexpr uintptr_t kCardTag = 0xCA4D;  // lv_obj user_data marking a recipe card
lv_obj_t *s_cont, *s_thumb, *s_empty, *s_refresh;
uint32_t s_cardIds[kMaxCards];
lv_color_t s_cardBg[kMaxCards];
uint8_t s_cardLevel[kMaxCards];
int s_cards = 0;
int s_thumbY = -1;
uint32_t s_version = 0;
bool s_syncShown = false;

void open(lv_event_t* e) {
  const uint32_t id = uint32_t(uintptr_t(lv_event_get_user_data(e)));
  if (loadRecipe(id)) go(Scr::Detail);
}
void sync(lv_event_t*) {
  if (g.n.loggedIn) {
    postNet(NetCmdType::SyncRecipes);
    toast("Syncing...");
  } else {
    go(Scr::Setup);
  }
}

void card(const xb::Recipe& r) {
  const bool ok = xb::recipeSendable(r);
  const lv_color_t ac = recipeAccent(r);
  (void)ac;
  const lv_color_t bg = theme::card();  // monochrome surface; the accent is only the centred outline
  lv_obj_t* c = lv_obj_create(s_cont);
  lv_obj_remove_style_all(c);
  lv_obj_set_user_data(c, reinterpret_cast<void*>(kCardTag));
  lv_obj_set_size(c, kCardW, LV_SIZE_CONTENT);
  lv_obj_set_style_radius(c, 24, 0);
  setBgColor(c, bg);
  lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(c, 1, 0);
  lv_obj_set_style_border_color(c, theme::cardEdge(), 0);
  lv_obj_set_style_pad_hor(c, kPadX, 0);
  lv_obj_set_style_pad_ver(c, kPadY, 0);
  lv_obj_set_style_pad_row(c, 2, 0);
  lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SNAPPABLE);
  lv_obj_add_event_cb(c, open, LV_EVENT_CLICKED, reinterpret_cast<void*>(uintptr_t(r.id)));
  const lv_color_t ink = ok ? theme::text() : theme::dim();
  const lv_font_t* small = theme::dotoLabel();
  const CardText sm = cardTextMetrics(small);
  const int rowH = sm.padTop + sm.lineH + sm.padBottom + 2;
  // row 1: cup / pours on the left, optional badge on the right (same row: nothing can stack)
  lv_obj_t* top = box(c, kTextW, rowH);
  lv_obj_clear_flag(top, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(top, LV_OBJ_FLAG_EVENT_BUBBLE);
  const char* badge = !ok ? xb::unsendableText(r.unsendable) : r.bypassMl ? "BYPASS NOT SENT" : nullptr;
  int badgeW = 0;
  if (badge) {
    lv_obj_t* b = chip(top, badge, ok ? theme::dim() : theme::warn());
    setBgColor(b, theme::control());
    lv_obj_set_height(b, rowH);
    lv_obj_t* bl = lv_obj_get_child(b, 0);
    lv_label_set_long_mode(bl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_max_width(b, kTextW / 2, 0);
    lv_obj_set_style_max_width(bl, kTextW / 2 - 20, 0);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_update_layout(b);
    badgeW = lv_obj_get_width(b) + 8;
  }
  char tagTxt[32];
  snprintf(tagTxt, sizeof tagTxt, "%s \xC2\xB7 %u", i18n::tr(cupName(r.cupType)), unsigned(r.pourCount));
  lv_obj_t* tag = fitLabel(top, tagTxt, small, theme::dim(), kTextW - badgeW, 1, 2);
  lv_obj_align(tag, LV_ALIGN_LEFT_MID, 0, 0);
  // row 2: the title, full text width, up to two lines
  lv_obj_t* name = fitLabel(c, r.name, theme::sans28(), ink, kTextW, 2, 0);
  lv_obj_add_flag(name, LV_OBJ_FLAG_EVENT_BUBBLE);
  // row 3: dose / ratio / grind
  char meta[64], ratio[12];
  fmtRatio(ratio, sizeof ratio, xb::totalPourMl(r), r.doseG);
  if (r.grinderOn) snprintf(meta, sizeof meta, i18n::tr("%uG \xC2\xB7 %s \xC2\xB7 GRIND %u"), r.doseG, ratio, r.grind);
  else snprintf(meta, sizeof meta, i18n::tr("%uG \xC2\xB7 %s \xC2\xB7 NO GRIND"), r.doseG, ratio);
  fitLabel(c, meta, small, theme::dim(), kTextW, 1, 2);
  if (s_cards < kMaxCards) {
    s_cardIds[s_cards] = r.id;
    s_cardBg[s_cards] = ok ? recipeAccent(r) : theme::muted();  // centred-card outline colour
    s_cardLevel[s_cards] = 0xFF;  // forces the first onScroll to style it
    ++s_cards;
  }
}

bool isCard(lv_obj_t* o) { return reinterpret_cast<uintptr_t>(lv_obj_get_user_data(o)) == kCardTag; }

void onScroll(lv_event_t*) {
  lv_area_t ca;
  lv_obj_get_coords(s_cont, &ca);
  const int cy = ca.y1 + lv_area_get_height(&ca) / 2;
  const int cnt = lv_obj_get_child_cnt(s_cont);
  int cardIdx = -1;
  for (int i = 0; i < cnt; ++i) {
    lv_obj_t* ch = lv_obj_get_child(s_cont, i);
    if (!isCard(ch)) continue;
    if (++cardIdx >= s_cards) break;
    lv_area_t a;
    lv_obj_get_coords(ch, &a);
    const int h = lv_area_get_height(&a);
    const int d = abs((a.y1 + h / 2) - cy);
    const uint8_t level = d < h / 2 ? 0 : d < h * 3 / 2 ? 1 : d < h * 5 / 2 ? 2 : 3;
    if (s_cardLevel[cardIdx] == level) continue;
    s_cardLevel[cardIdx] = level;
    // Centred: lighter grey, full width, thin soft-accent outline. Neighbours: narrower, surface
    // and text fade towards black with distance (text_opa is inherited by the card's labels).
    static const lv_opa_t kSurface[kLevelsN] = {255, 220, 150, 90};
    static const lv_opa_t kText[kLevelsN] = {255, 190, 120, 70};
    lv_obj_set_width(ch, kCardW - kInset[level]);
    setBgColor(ch, level == 0 ? theme::cardLit() : lv_color_mix(theme::card(), theme::base(), kSurface[level]));
    lv_obj_set_style_text_opa(ch, kText[level], 0);
    lv_obj_set_style_border_width(ch, level == 0 ? 2 : 1, 0);
    lv_obj_set_style_border_color(ch, level == 0 ? s_cardBg[cardIdx] : theme::cardEdge(), 0);
    lv_obj_set_style_border_opa(ch, level == 0 ? LV_OPA_COVER : kSurface[level], 0);
  }
  // tiny position thumb
  const lv_coord_t top = lv_obj_get_scroll_top(s_cont), bottom = lv_obj_get_scroll_bottom(s_cont);
  const lv_coord_t total = top + bottom;
  const int y = total > 0 ? int(int32_t(top < 0 ? 0 : top) * (kTrackH - kThumbH) / total) : 0;
  if (s_thumb && y != s_thumbY) {
    s_thumbY = y;
    lv_obj_set_y(s_thumb, y < 0 ? 0 : y > kTrackH - kThumbH ? kTrackH - kThumbH : y);
  }
}

size_t s_page = 0;
void fill();
void fillAsync(void*) { if (s_cont) fill(); }
void pagePrev(lv_event_t*) {
  if (s_page) --s_page;
  lv_async_call(fillAsync, nullptr);
}
void pageNext(lv_event_t*) {
  ++s_page;
  lv_async_call(fillAsync, nullptr);
}

// Only cards may snap: LVGL sets SNAPPABLE on every new object, so spacers, the header, page pills
// and the empty label have it cleared (otherwise the "first card" was the top spacer).
lv_obj_t* fixed(lv_obj_t* o) {
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SNAPPABLE);
  return o;
}

void refreshLook() {
  if (!s_refresh) return;
  s_syncShown = g.n.syncing;
  dotIconSet(lv_obj_get_child(s_refresh, 0), Icon::Refresh, g.n.syncing ? theme::accentSoft() : theme::muted());
}

void fill() {
  lv_obj_clean(s_cont);
  if (s_empty) {
    lv_obj_del(s_empty);
    s_empty = nullptr;
  }
  s_cards = 0;
  s_thumbY = -1;
  const bool orig = settings::ui().showOriginal;
  const int cat = g_recipeCat;
  const char* catName = cats::kNames[cat < 0 || cat > 4 ? 0 : cat];
  fixed(box(s_cont, 10, 70));  // with the refresh button and header: the first card reaches the centre
  // low-emphasis refresh: a small icon-only round button above the header (sync when logged in,
  // setup otherwise); it scrolls with the list
  s_refresh = fixed(lv_btn_create(s_cont));
  lv_obj_remove_style_all(s_refresh);
  lv_obj_set_size(s_refresh, 48, 48);
  lv_obj_set_style_radius(s_refresh, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(s_refresh, theme::raised(), LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(s_refresh, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_set_ext_click_area(s_refresh, 8);
  lv_obj_add_event_cb(s_refresh, sync, LV_EVENT_CLICKED, nullptr);
  lv_obj_center(dotIcon(s_refresh, Icon::Refresh, 3, theme::muted()));
  lv_obj_t* head = fixed(micro(s_cont, catName, theme::muted()));  // quiet category header
  lv_obj_set_style_pad_bottom(head, 4, 0);
  const size_t total = store::count(orig);
  xb::Recipe r;
  size_t n = 0;  // recipes in this category
  for (size_t i = 0; i < total; ++i)
    if (cat == 0 || (store::at(i, orig, r) && recipeCategory(r) == cat)) ++n;
  const size_t pages = n ? (n + kMaxCards - 1) / kMaxCards : 1;
  if (s_page >= pages) s_page = pages - 1;
  const size_t first = s_page * kMaxCards;
  char m[48];
  if (s_page > 0) {
    snprintf(m, sizeof m, i18n::tr("PREVIOUS %u-%u"), unsigned(first - kMaxCards + 1), unsigned(first));
    fixed(outlinePill(s_cont, m, theme::dim(), 240, theme::kMinTouch, pagePrev, nullptr));
  }
  size_t k = 0;
  for (size_t i = 0; i < total && s_cards < kMaxCards; ++i) {
    if (!store::at(i, orig, r)) continue;
    if (cat != 0 && recipeCategory(r) != cat) continue;
    if (k++ < first) continue;
    card(r);
  }
  char firstName[40] = "";
  if (s_cards) {
    xb::Recipe fr;
    if (store::byId(s_cardIds[0], fr)) snprintf(firstName, sizeof firstName, "%s", fr.name);
  }
  if (s_page + 1 < pages) {
    const size_t nf = first + kMaxCards;
    snprintf(m, sizeof m, i18n::tr("NEXT %u-%u OF %u"), unsigned(nf + 1), unsigned(nf + kMaxCards < n ? nf + kMaxCards : n),
             unsigned(n));
    fixed(outlinePill(s_cont, m, theme::dim(), 240, theme::kMinTouch, pageNext, nullptr));
  }
  fixed(box(s_cont, 10, 170));  // lets the last card reach the centre
  s_version = store::version();
  if (s_cards) {
    Serial.printf("[ui] list cat=%s items=%u shown=%d first=%s\n", catName, unsigned(n), s_cards, firstName);
  } else {
    // Centred on the screen (not in the scroll column), so an empty category is never blank.
    Serial.printf("[ui] list empty: cat=%s has 0 of %u recipes%s\n", catName, unsigned(total),
                  total ? "" : " (store empty - sync or log in)");
    s_empty = label(lv_obj_get_parent(s_cont), "No recipes", theme::sans28(), theme::dim());
    lv_obj_center(s_empty);
  }
  lv_obj_update_layout(s_cont);
  if (s_cards) {
    const int cnt = lv_obj_get_child_cnt(s_cont);
    for (int i = 0; i < cnt; ++i)
      if (isCard(lv_obj_get_child(s_cont, i))) {
        lv_obj_scroll_to_view(lv_obj_get_child(s_cont, i), LV_ANIM_OFF);
        break;
      }
  }
  onScroll(nullptr);
  refreshLook();
}

void build(lv_obj_t* scr) {
  s_cont = lv_obj_create(scr);
  lv_obj_add_event_cb(s_cont, [](lv_event_t* e) {
    // Only forget the pointers if they still belong to this (deleted) list: a newer list screen
    // may already have been built while this one finished its fade-out.
    if (lv_event_get_target(e) == s_cont) {
      s_cont = nullptr;
      s_thumb = nullptr;
      s_empty = nullptr;
      s_refresh = nullptr;
    }
  }, LV_EVENT_DELETE, nullptr);
  lv_obj_remove_style_all(s_cont);
  // Short box: a scroll frame redraws only this (416x352), not the whole panel.
  lv_obj_set_size(s_cont, kContW, kListH);
  lv_obj_center(s_cont);
  lv_obj_set_flex_flow(s_cont, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(s_cont, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(s_cont, 10, 0);
  lv_obj_set_scroll_dir(s_cont, LV_DIR_VER);
  lv_obj_set_scroll_snap_y(s_cont, LV_SCROLL_SNAP_CENTER);
  lv_obj_set_scrollbar_mode(s_cont, LV_SCROLLBAR_MODE_OFF);
  lv_obj_add_event_cb(s_cont, onScroll, LV_EVENT_SCROLL, nullptr);
  // right-edge indicator: 3 px track, vertically centred, low contrast
  lv_obj_t* track = box(scr, 3, kTrackH);
  setBgColor(track, theme::line());
  lv_obj_set_style_bg_opa(track, LV_OPA_60, 0);
  lv_obj_set_style_radius(track, 2, 0);
  lv_obj_align(track, LV_ALIGN_RIGHT_MID, -theme::scale(8), 0);
  lv_obj_clear_flag(track, LV_OBJ_FLAG_CLICKABLE);
  s_thumb = box(track, 3, kThumbH);
  setBgColor(s_thumb, theme::dim());
  lv_obj_set_style_bg_opa(s_thumb, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(s_thumb, 2, 0);
  fill();
}

void update() {
  if (!s_cont) return;
  if (store::version() != s_version && !lv_obj_is_scrolling(s_cont)) fill();
  else if (g.n.syncing != s_syncShown) refreshLook();
}
}  // namespace list



// ======================================================================== Recipe detail
namespace detail {
lv_obj_t *s_rim, *s_send, *s_noGrind, *s_reason, *s_tv, *s_rows;
int s_highlight = -1;

void drawRim() {
  const xb::Recipe& r = g.recipe;
  RimSeg segs[xb::kMaxPours + 1];
  int n = 0;
  for (int i = 0; i < r.pourCount; ++i) segs[n++] = RimSeg{float(r.pours[i].ml), recipeAccent(r), false};
  if (r.bypassMl) segs[n++] = RimSeg{float(r.bypassMl), theme::info(), true};
  rimSet(s_rim, segs, n, 1.0f, s_highlight, -1, theme::text());
}

bool s_pendingNoGrind = false;  // which button opened the bypass dialog

void doSend() {
  g.sendNoGrind = s_pendingNoGrind && g.recipe.grinderOn;
  postMachine(MachineCmdType::LoadRecipe, g.recipe.id, g.recipe.needsBypassAck, xb::recipeFingerprint(g.recipe),
              g.sendNoGrind);
  go(Scr::Approve);
}

#if XB_ALLOW_BYPASS_ACK
void ackCb(lv_event_t* e) {
  lv_obj_t* mb = lv_event_get_current_target(e);
  const uint16_t btn = lv_msgbox_get_active_btn(mb);
  lv_msgbox_close(mb);
  if (btn == 0) doSend();
}
#endif

void send(lv_event_t* e) {
  if (!xb::recipeSendable(g.recipe)) return;
  s_pendingNoGrind = lv_event_get_user_data(e) != nullptr;
#if XB_ALLOW_BYPASS_ACK
  if (g.recipe.needsBypassAck) {
    static const char* btns[] = {"BREW WITHOUT", "CANCEL", ""};
    char msg[200];
    snprintf(msg, sizeof msg,
             "This recipe adds %u ml bypass water. xbloom-screen cannot send bypass yet - the machine will brew "
             "WITHOUT it (about %u g less in the cup).",
             g.recipe.bypassMl, g.recipe.bypassMl);
    lv_obj_t* mb = lv_msgbox_create(nullptr, "BYPASS", msg, btns, false);
    lv_obj_set_width(mb, 340);
    lv_obj_center(mb);
    lv_obj_add_event_cb(mb, ackCb, LV_EVENT_VALUE_CHANGED, nullptr);
    return;
  }
#endif
  doSend();
}

void rowTap(lv_event_t* e) {
  s_highlight = int(intptr_t(lv_event_get_user_data(e)));
  drawRim();
}

void build(lv_obj_t* scr) {
  const xb::Recipe& r = g.recipe;
  s_highlight = -1;
  s_rim = rimArc(scr);
  drawRim();
  s_tv = lv_tileview_create(scr);
  lv_obj_set_size(s_tv, theme::scale(400), theme::scale(400));
  lv_obj_center(s_tv);
  lv_obj_set_style_bg_opa(s_tv, LV_OPA_TRANSP, 0);
  lv_obj_set_scrollbar_mode(s_tv, LV_SCROLLBAR_MODE_OFF);
  lv_obj_t* t0 = lv_tileview_add_tile(s_tv, 0, 0, LV_DIR_BOTTOM);
  lv_obj_t* t1 = lv_tileview_add_tile(s_tv, 0, 1, LV_DIR_TOP);
  lv_obj_add_flag(t0, LV_OBJ_FLAG_GESTURE_BUBBLE);
  lv_obj_add_flag(t1, LV_OBJ_FLAG_GESTURE_BUBBLE);

  // --- tile 0: summary
  lv_obj_t* tag = micro(t0, cupName(r.cupType), theme::dim());
  lv_obj_align(tag, LV_ALIGN_TOP_MID, 0, 12);
  lv_obj_t* name = label(t0, r.name, theme::sans28(), theme::text());
  lv_obj_set_width(name, 300);
  lv_label_set_long_mode(name, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_max_height(name, 70, 0);
  lv_obj_align(name, LV_ALIGN_TOP_MID, 0, 40);
  char v[32];
  lv_obj_t* row1 = box(t0, theme::kSafe, LV_SIZE_CONTENT);
  lv_obj_align(row1, LV_ALIGN_CENTER, 0, -45);
  lv_obj_set_flex_flow(row1, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row1, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  snprintf(v, sizeof v, "%uG", r.doseG);
  figure(row1, "DOSE", v, theme::text(), theme::dotoValue(), 100);
  snprintf(v, sizeof v, r.grinderOn ? "%u" : "OFF", r.grind);
  figure(row1, "GRIND", v, theme::text(), theme::dotoValue(), 100);
  snprintf(v, sizeof v, r.grinderOn ? "%u" : "\xE2\x80\x93", r.rpm);
  figure(row1, "RPM", v, theme::text(), theme::dotoValue(), 100);
  lv_obj_t* row2 = box(t0, theme::kSafe, LV_SIZE_CONTENT);
  lv_obj_align(row2, LV_ALIGN_CENTER, 0, 30);
  lv_obj_set_flex_flow(row2, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row2, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  fmtRatio(v, sizeof v, xb::totalPourMl(r), r.doseG);
  figure(row2, "RATIO", v, theme::text(), theme::dotoValue(), 100);
  snprintf(v, sizeof v, "%lu", (unsigned long)xb::totalPourMl(r));
  figure(row2, "WATER ML", v, theme::text(), theme::dotoValue(), 110);
  uint32_t est = 0;
  for (int i = 0; i < r.pourCount; ++i)
    est += r.pours[i].flow10 ? (r.pours[i].ml * 10 * 1000 / r.pours[i].flow10) + r.pours[i].pauseS * 1000 : 0;
  char tm[16];
  fmtTime(tm, sizeof tm, est, true);
  snprintf(v, sizeof v, "~%s", tm);
  figure(row2, "TIME", v, theme::dim(), theme::dotoValue(), 100);
  // chips (every remap / omission is visible before sending)
  lv_obj_t* chips = box(t0, theme::kSafe, LV_SIZE_CONTENT);
  lv_obj_align(chips, LV_ALIGN_CENTER, 0, 92);
  lv_obj_set_flex_flow(chips, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_flex_align(chips, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_gap(chips, 6, 0);
  if (r.bpRemapped) chip(chips, "BP AS 95\xC2\xB0", theme::text());
  if (r.rpmDefaulted) chip(chips, "RPM 120 (DEFAULT)", theme::text());
  if (!r.grinderOn) chip(chips, "GRINDER OFF", theme::text());
  if (r.bypassMl) {
    snprintf(v, sizeof v, i18n::tr("BYPASS %u ML"), r.bypassMl);
    chip(chips, v, theme::info());
  }
  if (r.model == 2) chip(chips, "ORIGINAL", theme::warn());
  s_reason = micro(t0, "", theme::warn());
  lv_obj_align(s_reason, LV_ALIGN_BOTTOM_MID, 0, -96);
  if (r.grinderOn) {
    // Second, one-shot option: same recipe with the grinder off (pre-ground coffee).
    // Two pills side by side (278 px), lifted a little so both stay inside the round panel.
    s_send = pill(t0, "SEND", theme::text(), theme::onAccent(), 160, 68, send, nullptr);
    lv_obj_align(s_send, LV_ALIGN_BOTTOM_MID, -59, -34);
    s_noGrind = outlinePill(t0, "NO GRIND", theme::text(), 110, 68, send, reinterpret_cast<void*>(1));
    lv_obj_align(s_noGrind, LV_ALIGN_BOTTOM_MID, 84, -34);
  } else {
    s_noGrind = nullptr;
    s_send = pill(t0, "SEND TO MACHINE", theme::text(), theme::onAccent(), 240, 68, send, nullptr);
    lv_obj_align(s_send, LV_ALIGN_BOTTOM_MID, 0, -22);
  }
  lv_obj_t* hint = micro(t0, "SWIPE UP FOR POURS", theme::muted());
  lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, 6);

  // --- tile 1: pour table
  s_rows = lv_obj_create(t1);
  lv_obj_remove_style_all(s_rows);
  lv_obj_set_size(s_rows, theme::kSafe, theme::kSafe);
  lv_obj_center(s_rows);
  lv_obj_set_flex_flow(s_rows, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(s_rows, 6, 0);
  lv_obj_set_style_pad_top(s_rows, 20, 0);
  micro(s_rows, "POURS", theme::dim());
  for (int i = 0; i < r.pourCount; ++i) {
    const xb::Pour& p = r.pours[i];
    lv_obj_t* row = box(s_rows, theme::scale(320), theme::kMinTouch);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(row, rowTap, LV_EVENT_CLICKED, reinterpret_cast<void*>(intptr_t(i)));
    snprintf(v, sizeof v, "%02d", i + 1);
    lv_obj_t* idx = label(row, v, theme::dotoLabel(), theme::dim());
    lv_obj_align(idx, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t* ic = dotIcon(row, pourIcon(p.pattern), 3, recipeAccent(r));
    lv_obj_align(ic, LV_ALIGN_LEFT_MID, 36, 0);
    if (p.vib) {
      lv_obj_t* ag = dotIcon(row, Icon::Agitate, 2, theme::dim());
      lv_obj_align(ag, LV_ALIGN_LEFT_MID, 68, 0);
    }
    char t[48];
    snprintf(t, sizeof t, "%uML  %u\xC2\xB0  ||%u", p.ml, p.tempC, p.pauseS);
    lv_obj_t* tl = label(row, t, theme::dotoLabel(), theme::text());
    lv_obj_align(tl, LV_ALIGN_LEFT_MID, 96, 0);
  }
}

void update() {
  const bool ok = xb::recipeSendable(g.recipe);
  const char* why = nullptr;
  if (!ok) why = xb::unsendableText(g.recipe.unsendable);
  else if (g.m.load != xb::LoadState::None) why = "MACHINE BUSY";
  else if (!g.m.canLoad) {
    switch (xb::LoadFail(g.m.loadBlock)) {
      case xb::LoadFail::MtuTooSmall: why = "LINK NOT SUPPORTED"; break;
      case xb::LoadFail::NotIdle: why = g.m.stateKnown ? "MACHINE NOT IDLE" : "STATE UNKNOWN"; break;
      case xb::LoadFail::Busy: why = "BUSY"; break;
      default: why = g.m.link == LinkUi::Ready ? "WIFI SETUP OPEN" : "NOT CONNECTED"; break;
    }
  }
  // Known non-idle: name the state so the refusal is actionable (e.g. finish / cancel on the machine).
  static char whyBuf[64];
  if (why && !strcmp(why, "MACHINE NOT IDLE")) {
    const char* sn = xb::stateName(g.m.state);
    char st[16];
    if (!sn) { snprintf(st, sizeof st, "0x%02X", g.m.state); sn = st; }
    snprintf(whyBuf, sizeof whyBuf, i18n::tr("MACHINE NOT IDLE (%s)"), sn);
    why = whyBuf;
  }
  setPillEnabled(s_send, why == nullptr);
  if (s_noGrind) setPillEnabled(s_noGrind, why == nullptr);
  setText(s_reason, why ? why : "");
}
}  // namespace detail

void recipesBuild(lv_obj_t* s) { list::build(s); }
void recipesUpdate() { list::update(); }
void categoriesBuild(lv_obj_t* s) { cats::build(s); }
void categoriesUpdate() { cats::update(); }
void detailBuild(lv_obj_t* s) { detail::build(s); }
void detailUpdate() { detail::update(); }

}  // namespace ui
