// Recipe categories, recipe list (straight snap list of accent cards) and Recipe detail (pour ring) — PLAN.md §7.
#include <Arduino.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "app/favorites.h"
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
const char* const kNames[] = {"ALL RECIPES", "XPOD", "OMNI BREWER", "TEA", "OTHER BREWERS", "STARRED"};
}  // namespace cats
int recipeCategory(const xb::Recipe& r) {
  switch (r.cupType) {
    case 1: return 1;
    case 2: return 2;
    case 4: return 3;
    default: return 4;  // 3 other, 0 unknown
  }
}
int g_recipeCat = 0;  // 0 = all; the list shows only this category (catlayout::kFavorites: the favorites)

// XS-8: favorites whose recipe is in the store, newest first (a favorite of a recipe that is not
// synced / was removed is hidden here, and pruned after the next completed sync).
size_t favoritesShown() {
  size_t n = 0;
  xb::Recipe r;
  for (size_t i = 0; i < favs::count(); ++i) n += store::byId(favs::at(i), r);
  return n;
}

namespace cats {
// A 3x2 grid of rounded tiles, FAVORITES and ALL in the last row (cat_layout.h, checked by
// test_native_font_chain): count small and dim top-right, name bottom-left (two lines only when a
// two-word name would not fit). Every tile the same quiet grey with a 1 px outline.
// No title, no scrolling. The shared back chevron (attached later by load()) stays clear on the left.
lv_obj_t* s_root;
lv_obj_t* s_counts[catlayout::kRows];
uint32_t s_version = 0, s_favVersion = 0;

void pick(lv_event_t* e) {
  g_recipeCat = int(intptr_t(lv_event_get_user_data(e)));
  go(Scr::Recipes);
}

void fill() {
  const bool orig = settings::ui().showOriginal;
  unsigned counts[6] = {0, 0, 0, 0, 0, 0};
  const size_t n = store::count(orig);
  xb::Recipe r;
  for (size_t i = 0; i < n; ++i)
    if (store::at(i, orig, r)) ++counts[recipeCategory(r)];
  counts[0] = unsigned(n);
  counts[catlayout::kFavorites] = unsigned(favoritesShown());
  char m[8];
  for (int i = 0; i < catlayout::kRows; ++i) {
    snprintf(m, sizeof m, "%u", counts[catlayout::category(i)]);
    setText(s_counts[i], m);
  }
  s_version = store::version();
  s_favVersion = favs::version();
}

void build(lv_obj_t* scr) {
  using namespace catlayout;
  s_root = scr;
  lv_obj_add_event_cb(scr, [](lv_event_t*) { s_root = nullptr; }, LV_EVENT_DELETE, nullptr);
  const bool ko = i18n::lang() == i18n::Lang::Ko;
  for (int i = 0; i < kRows; ++i) {  // screen children 0..5 in tile order
    lv_obj_t* b = lv_btn_create(scr);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w(i), kH);
    lv_obj_align(b, LV_ALIGN_CENTER, x(i), y(i));
    lv_obj_set_style_radius(b, kRadius, 0);
    setBgColor(b, theme::card());
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, theme::cardLit(), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, theme::cardEdge(), 0);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(b, pick, LV_EVENT_CLICKED, reinterpret_cast<void*>(intptr_t(category(i))));
    s_counts[i] = fitLabel(b, "", theme::dotoLabel(), theme::dim(), kCountW, 1, 2);
    lv_obj_set_style_text_align(s_counts[i], LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(s_counts[i], LV_ALIGN_TOP_RIGHT, -kPadX, kPadY);
    lv_obj_t* name = fitLabel(b, ko ? kKo[i] : kEn[i], theme::dotoLabel(), theme::text(), nameW(i), 2, 2);
    lv_obj_align(name, LV_ALIGN_BOTTOM_LEFT, kPadX, -kPadY);
    if (category(i) == kFavorites) {  // icon-led: the star reads as "favorites" before the name
      lv_obj_t* star = dotIcon(b, Icon::Star, kStarPitch, theme::text());
      lv_obj_set_user_data(star, reinterpret_cast<void*>(kStarTag));
      lv_obj_align(star, LV_ALIGN_TOP_LEFT, kStarX, kStarY);
    }
  }
  fill();
}
void update() {
  if (s_root && (store::version() != s_version || favs::version() != s_favVersion)) fill();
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
constexpr uintptr_t kCardTag = 0xCA4D;  // lv_obj user_data marking a recipe card
lv_obj_t *s_cont, *s_arc, *s_empty, *s_refresh;
uint32_t s_cardIds[kMaxCards];
lv_color_t s_cardBg[kMaxCards];
uint8_t s_cardLevel[kMaxCards];
int s_cards = 0;
uint32_t s_version = 0, s_favVersion = 0;
bool s_syncShown = false;
int s_focus = -1;  // card index to centre after a refill (the row that replaced a removed favorite)
constexpr uintptr_t kUnfavTag = 0xFA70;  // the favorites list's remove (filled star) button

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

void fillAsync(void*);
// XS-8: the filled star on a favorites row removes the favorite (never the recipe), no question
// asked; the list refills (async: this button is deleted by the refill) and centres the row that
// took its place.
void unfavorite(lv_event_t* e) {
  const uint32_t id = uint32_t(uintptr_t(lv_event_get_user_data(e)));
  favs::set(id, false);
  Serial.printf("[ui] favorite %u off (list)\n", unsigned(id));
  for (int i = 0; i < s_cards; ++i)
    if (s_cardIds[i] == id) s_focus = i;
  lv_async_call(fillAsync, nullptr);
}

// The quiet star toggle shared by the favorites rows and the detail: a 40 px invisible round
// button (faint highlight when pressed, 64 px touch target) around a 9x9 dot star.
lv_obj_t* starButton(lv_obj_t* parent, bool on, lv_color_t c, lv_event_cb_t cb, void* ud) {
  lv_obj_t* b = lv_btn_create(parent);
  lv_obj_remove_style_all(b);
  lv_obj_set_size(b, 40, 40);
  lv_obj_set_ext_click_area(b, (theme::kMinTouch - 40) / 2);
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(b, theme::raised(), LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
  lv_obj_center(dotIcon(b, on ? Icon::Star : Icon::StarOutline, 3, c));
  return b;
}

void card(const xb::Recipe& r, bool favRow) {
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
  const char* badge = !ok ? xb::unsendableText(r.unsendable) : r.needsBypassAck ? "BYPASS NOT SENT" : nullptr;
  int badgeW = 0, starW = 0;
  if (favRow) {  // the remove control: right end of the top row, drawn over the card's top pad
    lv_obj_add_flag(top, LV_OBJ_FLAG_OVERFLOW_VISIBLE);  // the 40 px button and its touch area
    lv_obj_t* sb = starButton(top, true, theme::dim(), unfavorite, reinterpret_cast<void*>(uintptr_t(r.id)));
    lv_obj_set_user_data(sb, reinterpret_cast<void*>(kUnfavTag));
    lv_obj_set_height(sb, rowH);  // never over the title; the touch area still reaches 64 px
    lv_obj_set_ext_click_area(sb, (theme::kMinTouch - rowH) / 2);
    lv_obj_align(sb, LV_ALIGN_RIGHT_MID, 8, 0);  // the star's dots end at the text edge
    starW = 46;  // the star box + a little air before a badge
  }
  if (badge) {
    lv_obj_t* b = chip(top, badge, ok ? theme::dim() : theme::warn());
    setBgColor(b, theme::control());
    lv_obj_set_height(b, rowH);
    lv_obj_t* bl = lv_obj_get_child(b, 0);
    lv_label_set_long_mode(bl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_max_width(b, kTextW / 2, 0);
    lv_obj_set_style_max_width(bl, kTextW / 2 - 20, 0);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, -starW, 0);
    lv_obj_update_layout(b);
    badgeW = lv_obj_get_width(b) + 8;
  }
  char tagTxt[32];
  snprintf(tagTxt, sizeof tagTxt, "%s \xC2\xB7 %u", i18n::tr(cupName(r.cupType)), unsigned(r.pourCount));
  lv_obj_t* tag = fitLabel(top, tagTxt, small, theme::dim(), kTextW - badgeW - starW, 1, 2);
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
  scrollArcRefresh(s_arc);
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
  const bool orig = settings::ui().showOriginal;
  const int cat = g_recipeCat;
  const bool fav = cat == catlayout::kFavorites;  // XS-8: the favorites, newest first
  const char* catName = cats::kNames[cat < 0 || cat > catlayout::kFavorites ? 0 : cat];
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
  if (fav) n = favoritesShown();
  else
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
  if (fav) {
    for (size_t i = 0; i < favs::count() && s_cards < kMaxCards; ++i) {
      if (!store::byId(favs::at(i), r)) continue;  // not in the store (yet): hidden
      if (k++ < first) continue;
      card(r, true);
    }
  } else {
    for (size_t i = 0; i < total && s_cards < kMaxCards; ++i) {
      if (!store::at(i, orig, r)) continue;
      if (cat != 0 && recipeCategory(r) != cat) continue;
      if (k++ < first) continue;
      card(r, false);
    }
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
  s_favVersion = favs::version();
  if (s_cards) {
    Serial.printf("[ui] list cat=%s items=%u shown=%d first=%s\n", catName, unsigned(n), s_cards, firstName);
  } else {
    // Centred on the screen (not in the scroll column), so an empty category is never blank.
    Serial.printf("[ui] list empty: cat=%s has 0 of %u recipes%s\n", catName, unsigned(total),
                  total ? "" : " (store empty - sync or log in)");
    if (fav) {  // a calm line, two at most, centred
      s_empty = fitLabel(lv_obj_get_parent(s_cont), i18n::tr("No starred recipes yet"), theme::sans28(), theme::dim(),
                         300, 2, 0);
      lv_obj_set_style_text_align(s_empty, LV_TEXT_ALIGN_CENTER, 0);
    } else {
      s_empty = label(lv_obj_get_parent(s_cont), "No recipes", theme::sans28(), theme::dim());
    }
    lv_obj_center(s_empty);
  }
  lv_obj_update_layout(s_cont);
  if (s_cards) {  // the first card, or after a removal the row that took the removed one's place
    const int want = s_focus < 0 ? 0 : s_focus < s_cards ? s_focus : s_cards - 1;
    const int cnt = lv_obj_get_child_cnt(s_cont);
    for (int i = 0, ci = 0; i < cnt; ++i)
      if (isCard(lv_obj_get_child(s_cont, i)) && ci++ == want) {
        lv_obj_scroll_to_view(lv_obj_get_child(s_cont, i), LV_ANIM_OFF);
        break;
      }
  }
  s_focus = -1;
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
      s_arc = nullptr;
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
  s_arc = scrollArc(scr, s_cont);  // minimal edge arc, follows the scroll
  fill();
}

void update() {
  if (!s_cont) return;
  const bool favChanged = g_recipeCat == catlayout::kFavorites && favs::version() != s_favVersion;
  if ((store::version() != s_version || favChanged) && !lv_obj_is_scrolling(s_cont)) fill();
  else if (g.n.syncing != s_syncShown) refreshLook();
}
}  // namespace list



// ======================================================================== Recipe detail
namespace detail {
lv_obj_t *s_rim, *s_send, *s_noGrind, *s_reason, *s_col, *s_arc, *s_star;
constexpr uintptr_t kFavTag = 0xFA71;  // the detail's favorite toggle (the native test finds it)

// XS-8: favorite on / off in place, no question asked: filled star = favorite, outline = not.
void toggleFavorite(lv_event_t*) {
  const bool was = favs::has(g.recipe.id);
  const bool on = favs::toggle(g.recipe.id);
  if (on == was) {  // adding to a full list (kMax): nothing changed
    Serial.printf("[ui] favorite %u not added: %u favorites is the maximum\n", unsigned(g.recipe.id), unsigned(favs::kMax));
    toast("Favorites full");
    return;
  }
  dotIconSet(lv_obj_get_child(s_star, 0), on ? Icon::Star : Icon::StarOutline, on ? theme::text() : theme::dim());
  Serial.printf("[ui] favorite %u %s (detail)\n", unsigned(g.recipe.id), on ? "on" : "off");
}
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
const char* s_sendText = "SEND";  // the SEND pill's own (EN) text; REPLACE while armed (XS-6)

void doSend(bool replace = false) {
  g.sendNoGrind = s_pendingNoGrind && g.recipe.grinderOn;
  postMachine(MachineCmdType::LoadRecipe, g.recipe.id, g.recipe.needsBypassAck, xb::recipeFingerprint(g.recipe),
              g.sendNoGrind, replace);
  go(Scr::Approve);
}

void send(lv_event_t* e) {
  if (g.m.userPaused) {  // XS-11: the pill reads RECONNECT - resume the link, then SEND again
    postMachine(MachineCmdType::UserReconnect);
    toast("Reconnecting...");
    return;
  }
  if (!xb::recipeSendable(g.recipe)) return;
  s_pendingNoGrind = lv_event_get_user_data(e) != nullptr;
  if (g.m.canOverride) {  // armed with a recipe that has not started: its own confirm screen
    g.sendNoGrind = s_pendingNoGrind && g.recipe.grinderOn;
    go(Scr::Replace);
    return;
  }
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

// One vertical scroll column on the round panel (no tiles), two parts:
//  - the first view: a full-panel box. Three large figures (dose, water, temperature; small labels
//    under them) anchored in the wide middle band; cup tag + title above, growing upwards; below,
//    the "why not" line, SEND and - only for a grinder recipe - a quiet NO GRIND text button.
//    Generous fixed gaps between the blocks.
//  - below the fold (scroll): ratio / grind / time as label-value rows, one muted line for
//    remaps and omissions, the pours, a trailing spacer.
// Every row has an explicit or measured height (fitLabel: Pretendard-aware pads), so nothing can
// stack. Checked by test_native_ui_list for every synced name in EN and KO (220 px circle, block
// gaps >= 14 px, no label overlap).
constexpr int kTitleW = 270, kRowW = 320, kKvW = 300, kGapBig = 20, kGapMid = 16, kGapSmall = 8;
constexpr int kPourH = 60, kFigTop = 180;  // figures at y 180..~269: the circle is >400 px wide there
constexpr uintptr_t kPourTag = 0x9042;  // lv_obj user_data marking a pour row (the native test finds them)

lv_obj_t* row(lv_obj_t* col, int w, int h) {
  lv_obj_t* r = box(col, w, h);
  lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(r, LV_OBJ_FLAG_GESTURE_BUBBLE);
  return r;
}
lv_obj_t* gap(lv_obj_t* col, int h) { return row(col, 1, h); }

// Large Doto 72 digits with a small unit on their baseline, a one-word dim label under them.
// The column is as wide as its widest line. figWidth() measures first: a row that would not fit
// the circle (4-digit water) drops to Doto 32 instead of being clipped.
constexpr int kUnitGap = 2, kFigGap = 20, kFigRowMax = 416;  // 3-digit water: ~415
int figWidth(const char* value, const char* unit, const char* lt, const lv_font_t* fv) {
  const lv_font_t* fl = theme::dotoLabel();
  return LV_MAX(lv_txt_get_width(value, strlen(value), fv, 0, LV_TEXT_FLAG_NONE) + kUnitGap +
                    lv_txt_get_width(unit, strlen(unit), fl, 0, LV_TEXT_FLAG_NONE) + 2,
                lv_txt_get_width(lt, strlen(lt), fl, 1, LV_TEXT_FLAG_NONE) + 4);
}
void bigFigure(lv_obj_t* p, const char* value, const char* unit, const char* lt, const lv_font_t* fv) {
  const lv_font_t* fl = theme::dotoLabel();
  const int vw = lv_txt_get_width(value, strlen(value), fv, 0, LV_TEXT_FLAG_NONE);
  const int uw = lv_txt_get_width(unit, strlen(unit), fl, 0, LV_TEXT_FLAG_NONE) + 2;
  const int w = figWidth(value, unit, lt, fv);
  lv_obj_t* c = row(p, w, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  const CardText mv = cardTextMetrics(fv), mu = cardTextMetrics(fl);
  const int vh = mv.padTop + mv.lineH + mv.padBottom, uh = mu.padTop + mu.lineH + mu.padBottom;
  lv_obj_t* vr = row(c, vw + kUnitGap + uw, vh);
  lv_obj_t* v = fitLabel(vr, value, fv, theme::text(), vw, 1, 0);
  lv_obj_align(v, LV_ALIGN_TOP_LEFT, 0, 0);
  // unit baseline = digit baseline (both boxes end at their font's descent + fallback pad)
  lv_obj_t* u = fitLabel(vr, unit, fl, theme::dim(), uw, 1, 0);
  lv_obj_align(u, LV_ALIGN_TOP_LEFT, vw + kUnitGap, vh - mv.padBottom - fv->base_line + fl->base_line + mu.padBottom - uh);
  lv_obj_t* l = fitLabel(c, lt, fl, theme::dim(), w, 1, 1);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
}

// The temperature that carries the most water (a recipe is usually one temperature; a hot bloom
// + cooler main pours shows the main one).
uint8_t mainTempC(const xb::Recipe& r) {
  uint8_t best = r.pourCount ? r.pours[0].tempC : 0;
  uint32_t bestMl = 0;
  for (int i = 0; i < r.pourCount; ++i) {
    uint32_t ml = 0;
    for (int j = 0; j < r.pourCount; ++j)
      if (r.pours[j].tempC == r.pours[i].tempC) ml += r.pours[j].ml;
    if (ml > bestMl) { bestMl = ml; best = r.pours[i].tempC; }
  }
  return best;
}

// Below the fold: dim label left, value right, one line each.
void kvRow(lv_obj_t* col, const char* k, const char* v, lv_color_t vc) {
  const lv_font_t* f = theme::dotoLabel();
  lv_obj_t* r = row(col, kKvW, 10);
  lv_obj_t* kl = fitLabel(r, k, f, theme::dim(), kKvW / 2 - 8, 1, 1);
  lv_obj_align(kl, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_t* vl = fitLabel(r, v, f, vc, kKvW / 2 - 8, 1, 1);
  lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_align(vl, LV_ALIGN_RIGHT_MID, 0, 0);
  lv_obj_set_height(r, LV_MAX(lv_obj_get_style_height(kl, 0), lv_obj_get_style_height(vl, 0)) + 14);  // airy rows
}

// The first view's fixed geometry, shared with the replace screen so its actions sit exactly where
// SEND / NO GRIND sit: head (caption, title) bottom-anchored kGapBig above a middle block of the
// figures' height at kFigTop, foot (reason slot, primary pill, quiet button) kGapMid below it.
int figuresHeight() {
  const CardText mv = cardTextMetrics(theme::dotoHero()), ml = cardTextMetrics(theme::dotoLabel());
  return (mv.padTop + mv.lineH + mv.padBottom) + (ml.padTop + ml.lineH + ml.padBottom);
}

// A quiet text action (NO GRIND, the replace screen's CANCEL): no fill, dim Doto label, a faint
// round highlight when pressed, 64 px touch target - never a second pill next to the primary one.
lv_obj_t* quietButton(lv_obj_t* parent, const char* text, lv_event_cb_t cb, void* ud) {
  lv_obj_t* b = lv_btn_create(parent);
  lv_obj_remove_style_all(b);
  lv_obj_set_size(b, 180, 40);
  lv_obj_set_ext_click_area(b, (theme::kMinTouch - 40) / 2);  // still a 64 px touch target
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(b, theme::raised(), LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
  lv_obj_t* l = fitLabel(b, i18n::tr(text), theme::dotoLabel(), theme::dim(), 172, 1, 2);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_color(l, theme::muted(), LV_STATE_DISABLED);
  lv_obj_center(l);
  return b;
}

void build(lv_obj_t* scr) {
  const xb::Recipe& r = g.recipe;
  s_highlight = -1;
  s_col = lv_obj_create(scr);
  lv_obj_remove_style_all(s_col);
  lv_obj_set_size(s_col, theme::kSize, theme::kSize);
  lv_obj_center(s_col);
  lv_obj_set_flex_flow(s_col, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(s_col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_scroll_dir(s_col, LV_DIR_VER);
  lv_obj_add_flag(s_col, LV_OBJ_FLAG_GESTURE_BUBBLE);

  // ---- first view: one full-panel box. The three figures (the widest block) sit at a fixed y in
  // the wide middle band of the circle; the title grows upwards from them, the actions hang below.
  lv_obj_t* hero = row(s_col, theme::kSize, theme::kSize);
  auto stack = [&](int w) {
    lv_obj_t* c = row(hero, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    return c;
  };
  lv_obj_t* head = stack(kTitleW);
  // small muted cup tag above the title (still centred), the quiet favorite star just right of it
  // (XS-8; centred alone when there is no tag): one row as tall as the tag, the star's 40 px
  // button / 64 px touch area spills over it (the row and the head draw and hit-test past their
  // boxes)
  const char* cup = cupName(r.cupType);
  const bool hasTag = strcmp(cup, "?") != 0;
  lv_obj_add_flag(head, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
  const CardText tm = cardTextMetrics(theme::dotoLabel());
  lv_obj_t* tagRow = row(head, kTitleW, tm.padTop + tm.lineH + tm.padBottom);
  lv_obj_add_flag(tagRow, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
  lv_obj_t* tag = nullptr;
  if (hasTag) {
    tag = fitLabel(tagRow, i18n::tr(cup), theme::dotoLabel(), theme::muted(), 140, 1, 2);
    lv_obj_set_width(tag, LV_SIZE_CONTENT);
    lv_obj_center(tag);
  }
  const bool fav = favs::has(r.id);
  s_star = list::starButton(tagRow, fav, fav ? theme::text() : theme::dim(), toggleFavorite, nullptr);
  lv_obj_set_user_data(s_star, reinterpret_cast<void*>(kFavTag));
  if (tag) {
    lv_obj_update_layout(tagRow);
    lv_obj_align_to(s_star, tag, LV_ALIGN_OUT_RIGHT_MID, 2, 0);
  } else {
    lv_obj_center(s_star);
  }
  gap(head, kGapSmall);
  // title: up to two centred lines, ellipsis after that
  lv_obj_t* name = fitLabel(head, r.name, theme::sans28(), theme::text(), kTitleW, 2, 0);
  lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
  char v[48];
  lv_obj_t* figs = row(hero, kFigRowMax + 16, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(figs, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(figs, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_column(figs, kFigGap, 0);
  struct Fig { char v[12]; const char* unit; char lbl[32]; } fig[3];
  snprintf(fig[0].v, sizeof fig[0].v, "%u", r.doseG);
  snprintf(fig[1].v, sizeof fig[1].v, "%lu", (unsigned long)xb::totalPourMl(r));
  const uint8_t mainT = mainTempC(r);
  fig[0].unit = "G";
  fig[1].unit = "ML";
  if (xb::isRoomTemp(mainT)) {  // the app's RT setting, not a 20 C heat target: "RT" / "상온"
    i18n::display("RT", theme::dotoHero(), fig[2].v, sizeof fig[2].v);
    fig[2].unit = "";
  } else {
    snprintf(fig[2].v, sizeof fig[2].v, "%u", mainT);
    fig[2].unit = "\xC2\xB0" "C";
  }
  const char* const lbls[3] = {"DOSE", "WATER", "TEMP"};
  const lv_font_t* fv = theme::dotoHero();
  int rowW = 2 * kFigGap;
  for (int i = 0; i < 3; ++i) {
    i18n::display(lbls[i], theme::dotoLabel(), fig[i].lbl, sizeof fig[i].lbl);
    rowW += figWidth(fig[i].v, fig[i].unit, fig[i].lbl, fv);
  }
  if (rowW > kFigRowMax) fv = theme::dotoValue();
  for (int i = 0; i < 3; ++i) bigFigure(figs, fig[i].v, fig[i].unit, fig[i].lbl, fv);
  lv_obj_t* foot = stack(300);
  // why sending is blocked (one line, fixed slot so the layout never jumps; empty when sendable)
  s_reason = fitLabel(foot, "", theme::dotoLabel(), theme::warn(), 300, 1, 1);
  lv_obj_set_style_text_align(s_reason, LV_TEXT_ALIGN_CENTER, 0);
  gap(foot, kGapMid);
  s_sendText = r.grinderOn ? "SEND" : "SEND TO MACHINE";
  s_send = pill(foot, i18n::tr(s_sendText), theme::text(), theme::onAccent(), 240, 64,
                send, nullptr);
  s_noGrind = nullptr;
  if (r.grinderOn) {
    // same recipe, grinder off, one shot: a quiet text button, never a second pill next to SEND
    gap(foot, kGapSmall);
    s_noGrind = quietButton(foot, "NO GRIND", send, reinterpret_cast<void*>(1));
  }
  lv_obj_align(figs, LV_ALIGN_TOP_MID, 0, kFigTop);
  lv_obj_update_layout(hero);
  lv_obj_align_to(head, figs, LV_ALIGN_OUT_TOP_MID, 0, -kGapBig);
  lv_obj_align_to(foot, figs, LV_ALIGN_OUT_BOTTOM_MID, 0, kGapMid);

  // ---- below the fold: details, one muted warning line, the pours
  gap(s_col, 24);
  fmtRatio(v, sizeof v, xb::totalPourMl(r), r.doseG);
  kvRow(s_col, i18n::tr("RATIO"), v, theme::text());
  if (r.grinderOn) {
    snprintf(v, sizeof v, "%u \xC2\xB7 %u RPM", r.grind, r.rpm);
    kvRow(s_col, i18n::tr("GRIND"), v, theme::text());
  }
  uint32_t est = 0;
  for (int i = 0; i < r.pourCount; ++i)
    est += r.pours[i].flow10 ? (r.pours[i].ml * 10 * 1000 / r.pours[i].flow10) + r.pours[i].pauseS * 1000 : 0;
  fmtTime(v, sizeof v, est, est > 0);  // an estimate: shown dim
  kvRow(s_col, i18n::tr("TIME"), v, theme::dim());
  // every remap / omission in one short muted line (nothing to say: no line at all)
  char warn[160] = "";
  auto add = [&](const char* t) {
    const size_t n = strlen(warn);
    snprintf(warn + n, sizeof warn - n, "%s%s", n ? " \xC2\xB7 " : "", t);
  };
  if (r.bpRemapped) add(i18n::tr("BP AS 99\xC2\xB0"));
  if (r.rpmDefaulted) add(i18n::tr("RPM 120 (DEFAULT)"));
  if (!r.grinderOn) add(i18n::tr("GRINDER OFF"));
  if (r.bypassMl) {
    snprintf(v, sizeof v, i18n::tr("BYPASS %u ML"), r.bypassMl);
    add(v);
  }
  if (r.model == 2) add(i18n::tr("ORIGINAL"));
  // tea is uploaded (4513) and never started by us; starting it from the machine is unverified
  if (r.cupType == 4) add(i18n::tr("TEA: START ON THE MACHINE (UNTESTED)"));
  if (*warn) {
    gap(s_col, kGapMid);
    lv_obj_t* w = fitLabel(s_col, warn, theme::dotoLabel(), theme::muted(), kKvW, 2, 1);
    lv_obj_set_style_text_align(w, LV_TEXT_ALIGN_CENTER, 0);
  }
  gap(s_col, 28);
  lv_obj_t* ph = fitLabel(s_col, i18n::tr("POURS"), theme::dotoLabel(), theme::muted(), 120, 1, 2);
  lv_obj_set_style_text_align(ph, LV_TEXT_ALIGN_CENTER, 0);
  // pour rows: number | pattern | ml | temp | pause, fixed columns, agitation as a small dot icon
  // at the far right (never over the text)
  for (int i = 0; i < r.pourCount; ++i) {
    const xb::Pour& p = r.pours[i];
    lv_obj_t* pr = row(s_col, kRowW, kPourH);
    lv_obj_set_user_data(pr, reinterpret_cast<void*>(kPourTag));
    lv_obj_add_flag(pr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(pr, 16, 0);
    lv_obj_set_style_bg_color(pr, theme::raised(), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(pr, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_event_cb(pr, rowTap, LV_EVENT_CLICKED, reinterpret_cast<void*>(intptr_t(i)));
    auto cell = [&](const char* t, lv_color_t c, int x, int w, lv_text_align_t al) {
      lv_obj_t* l = fitLabel(pr, t, theme::dotoLabel(), c, w, 1, 1);
      lv_obj_set_style_text_align(l, al, 0);
      lv_obj_align(l, LV_ALIGN_LEFT_MID, x, 0);
    };
    snprintf(v, sizeof v, "%02d", i + 1);
    cell(v, theme::muted(), 12, 28, LV_TEXT_ALIGN_LEFT);
    lv_obj_align(dotIcon(pr, pourIcon(p.pattern), 3, recipeAccent(r)), LV_ALIGN_LEFT_MID, 50, 0);
    snprintf(v, sizeof v, "%uML", p.ml);
    cell(v, theme::text(), 88, 76, LV_TEXT_ALIGN_RIGHT);
    if (xb::isRoomTemp(p.tempC)) snprintf(v, sizeof v, "%s", i18n::tr("RT"));
    else snprintf(v, sizeof v, "%u\xC2\xB0", p.tempC);
    cell(v, theme::text(), 176, 52, LV_TEXT_ALIGN_RIGHT);
    snprintf(v, sizeof v, "%uS", p.pauseS);  // the wait after this pour
    cell(v, theme::muted(), 236, 56, LV_TEXT_ALIGN_RIGHT);
    if (p.vib) lv_obj_align(dotIcon(pr, Icon::Agitate, 2, theme::dim()), LV_ALIGN_RIGHT_MID, -4, 0);
  }
  row(s_col, 10, theme::kCenter - kPourH / 2);  // lets the last pour scroll up to the middle
  // z-order: later siblings draw on top, so the edge rim and the scroll arc are created after the
  // column - scrolled labels / pours pass UNDER the ring. Both are non-clickable boxes without
  // clickable children, so LVGL's hit test passes through them: scrolling and pour taps still
  // reach s_col.
  s_rim = rimArc(scr);
  drawRim();
  s_arc = scrollArc(scr, s_col);
  lv_obj_update_layout(s_col);
  scrollArcRefresh(s_arc);
}

void update() {
  const bool ok = xb::recipeSendable(g.recipe);
  const char* why = nullptr;
  // XS-6: armed (0x1F) with a recipe that has not started - this one may replace it
  const bool replace = ok && g.m.canOverride;
  if (!ok) why = xb::unsendableText(g.recipe.unsendable);
  else if (g.m.userPaused) why = "Reconnect first";  // XS-11: never resumed behind the user's back
  else if (replace) why = nullptr;
  else if (g.m.load != xb::LoadState::None) why = "MACHINE BUSY";
  else if (!g.m.canLoad) {
    switch (xb::LoadFail(g.m.loadBlock)) {
      case xb::LoadFail::MtuTooSmall: why = "LINK NOT SUPPORTED"; break;
      case xb::LoadFail::NotIdle:
        // XS-7: a running brew / grinder / tea job is "MACHINE BUSY"; faults keep their name
        why = !g.m.stateKnown ? "STATE UNKNOWN"
              : xb::classifyState(g.m.state) == xb::StateClass::Busy || g.m.brew.active ? "MACHINE BUSY"
              : xb::classifyState(g.m.state) == xb::StateClass::Fault ? xb::stateName(g.m.state)  // NO WATER ...
                                                                       : "MACHINE NOT IDLE";
        break;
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
    snprintf(whyBuf, sizeof whyBuf, i18n::tr("MACHINE NOT IDLE (%s)"), i18n::tr(sn));  // the state name too
    why = whyBuf;
  }
  // XS-11: while the user's pause holds, the primary pill is RECONNECT (one tap resumes the link;
  // the user then taps SEND again); NO GRIND waits
  const bool paused = ok && g.m.userPaused;
  setText(lv_obj_get_child(s_send, 0), paused ? "RECONNECT" : replace ? "REPLACE" : s_sendText);
  setPillEnabled(s_send, why == nullptr || paused);
  if (s_noGrind) setPillEnabled(s_noGrind, why == nullptr);
  setText(s_reason, why ? why : "");
}
}  // namespace detail

// ======================================================================== Replace (XS-6)
// Full round screen in the detail first view's language: muted caption where the cup tag sits,
// the question in the title font where the name sits, the armed recipe (muted, struck through)
// above the new one where the figures sit, and the actions exactly where SEND / NO GRIND sit:
// the same white pill (REPLACE / 바꾸기) and the same quiet text button (CANCEL / 취소). The shared
// '<' and the right swipe are back (= cancel), like every backAllowed screen.
namespace replacescr {
using detail::kFigTop;
using detail::kGapBig;
using detail::kGapMid;
using detail::kGapSmall;
using detail::kTitleW;
lv_obj_t *s_primary = nullptr, *s_reason = nullptr;

void confirm(lv_event_t*) {
  if (!g.m.canOverride) return;  // the machine moved on (started / cleared) meanwhile
  postMachine(MachineCmdType::LoadRecipe, g.recipe.id, g.recipe.needsBypassAck, xb::recipeFingerprint(g.recipe),
              g.sendNoGrind, /*replace=*/true);
  replace(Scr::Approve);  // back from Approve returns to the recipe, not to this question
}
void cancel(lv_event_t*) { back(); }

void build(lv_obj_t* scr) {
  lv_obj_t* hero = detail::row(scr, theme::kSize, theme::kSize);
  lv_obj_center(hero);
  auto stack = [&](int w) {
    lv_obj_t* c = detail::row(hero, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    return c;
  };
  lv_obj_t* head = stack(kTitleW);
  lv_obj_t* cap = fitLabel(head, i18n::tr("ON THE MACHINE"), theme::dotoLabel(), theme::muted(), 300, 1, 2);
  lv_obj_set_style_text_align(cap, LV_TEXT_ALIGN_CENTER, 0);
  detail::gap(head, kGapSmall);
  lv_obj_t* q = fitLabel(head, i18n::tr("Replace the loaded recipe?"), theme::sans28(), theme::text(), kTitleW, 2, 0);
  lv_obj_set_style_text_align(q, LV_TEXT_ALIGN_CENTER, 0);
  // middle: the figures' block - the armed recipe (muted, struck through), then the new one
  lv_obj_t* mid = detail::row(hero, 320, detail::figuresHeight());
  lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(mid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(mid, kGapSmall, 0);
  xb::Recipe armed;
  const bool known = g.m.loadedRecipeId && store::byId(g.m.loadedRecipeId, armed);
  lv_obj_t* was = fitLabel(mid, known ? armed.name : i18n::tr("RECIPE ON THE MACHINE"), theme::sans20(), theme::muted(),
                           300, 1, 0);
  lv_obj_set_style_text_align(was, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_decor(was, LV_TEXT_DECOR_STRIKETHROUGH, 0);
  lv_obj_t* now = fitLabel(mid, g.recipe.name, theme::sans20(), theme::text(), 300, 1, 0);
  lv_obj_set_style_text_align(now, LV_TEXT_ALIGN_CENTER, 0);
  // foot: identical to the detail foot (reason slot, primary pill, quiet action)
  lv_obj_t* foot = stack(300);
  s_reason = fitLabel(foot, "", theme::dotoLabel(), theme::warn(), 300, 1, 1);
  lv_obj_set_style_text_align(s_reason, LV_TEXT_ALIGN_CENTER, 0);
  detail::gap(foot, kGapMid);
  s_primary = pill(foot, i18n::tr("REPLACE"), theme::text(), theme::onAccent(), 240, 64, confirm, nullptr);
  detail::gap(foot, kGapSmall);
  detail::quietButton(foot, "CANCEL", cancel, nullptr);
  lv_obj_align(mid, LV_ALIGN_TOP_MID, 0, kFigTop);
  lv_obj_update_layout(hero);
  lv_obj_align_to(head, mid, LV_ALIGN_OUT_TOP_MID, 0, -kGapBig);
  lv_obj_align_to(foot, mid, LV_ALIGN_OUT_BOTTOM_MID, 0, kGapMid);
  lv_obj_add_event_cb(scr, [](lv_event_t* e) {
    if (lv_event_get_target(e) == lv_event_get_current_target(e)) s_primary = s_reason = nullptr;
  }, LV_EVENT_DELETE, nullptr);
}

void update() {
  if (!s_primary) return;
  // the confirm stays possible only while the armed recipe is still unstarted
  const char* why = g.m.canOverride ? nullptr : g.m.overriding ? "REPLACING" : "MACHINE BUSY";
  setPillEnabled(s_primary, why == nullptr);
  setText(s_reason, why ? why : "");
}
}  // namespace replacescr

void recipesBuild(lv_obj_t* s) { list::build(s); }
void recipesUpdate() { list::update(); }
void categoriesBuild(lv_obj_t* s) { cats::build(s); }
void categoriesUpdate() { cats::update(); }
void detailBuild(lv_obj_t* s) { detail::build(s); }
void detailUpdate() { detail::update(); }
void replaceBuild(lv_obj_t* s) { replacescr::build(s); }
void replaceUpdate() { replacescr::update(); }

}  // namespace ui
