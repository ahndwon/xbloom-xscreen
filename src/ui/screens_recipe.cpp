// Recipe list (round snap carousel of accent cards) and Recipe detail (pour ring) — PLAN.md §7.
#include <Arduino.h>
#include <math.h>
#include <stdio.h>

#include "app/settings.h"
#include "net/recipe_store.h"
#include "i18n.h"
#include "ui.h"

namespace ui {

// ======================================================================== Recipe list
namespace list {
constexpr int kMaxCards = 60;  // rendered per page; PREVIOUS / NEXT pages through the whole store
lv_obj_t *s_cont, *s_rim;
uint32_t s_cardIds[kMaxCards];
lv_color_t s_cardColor[kMaxCards];
lv_color_t s_cardBg[kMaxCards];
uint8_t s_cardFade[kMaxCards];
int16_t s_cardShift[kMaxCards];
int s_rimCard = -1;  // card the rim currently shows (the arc is redrawn only when it changes)
int s_cards = 0;
uint32_t s_version = 0;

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
  lv_obj_t* c = lv_obj_create(s_cont);
  lv_obj_remove_style_all(c);
  lv_obj_set_size(c, theme::kSafe, 150);
  lv_obj_set_style_radius(c, 28, 0);
  setBgColor(c, ok ? ac : theme::raised());
  lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
  // No clip_corner: it forces a masked layer for every redraw of the card while scrolling.
  lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SNAPPABLE);
  lv_obj_add_event_cb(c, open, LV_EVENT_CLICKED, reinterpret_cast<void*>(uintptr_t(r.id)));
  const lv_color_t ink = ok ? theme::onAccent() : theme::text();
  // pour count as a large tone-on-tone numeral ([XB-APP] tile idiom)
  char n[4];
  snprintf(n, sizeof n, "%u", r.pourCount);
  lv_obj_t* num = label(c, n, theme::dotoHero(), ink);
  lv_obj_set_style_text_opa(num, 38, 0);  // ~15 %
  lv_obj_align(num, LV_ALIGN_RIGHT_MID, -14, 0);
  lv_obj_t* tag = micro(c, cupName(r.cupType), ink);
  lv_obj_set_style_text_opa(tag, LV_OPA_70, 0);
  lv_obj_align(tag, LV_ALIGN_TOP_LEFT, 22, 14);
  lv_obj_t* name = label(c, r.name, theme::sans28(), ink);
  lv_obj_set_width(name, 250);
  lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
  lv_obj_set_height(name, 34);
  lv_obj_align(name, LV_ALIGN_TOP_LEFT, 22, 38);
  char meta[64], ratio[12];
  fmtRatio(ratio, sizeof ratio, xb::totalPourMl(r), r.doseG);
  if (r.grinderOn) snprintf(meta, sizeof meta, i18n::tr("%uG \xC2\xB7 %s \xC2\xB7 GRIND %u"), r.doseG, ratio, r.grind);
  else snprintf(meta, sizeof meta, i18n::tr("%uG \xC2\xB7 %s \xC2\xB7 NO GRIND"), r.doseG, ratio);
  lv_obj_t* m = micro(c, meta, ink);
  lv_obj_align(m, LV_ALIGN_TOP_LEFT, 22, 80);
  // badge: the one most important chip
  const char* badge = !ok ? xb::unsendableText(r.unsendable) : r.bypassMl ? "BYPASS NOT SENT" : nullptr;
  if (badge) {
    lv_obj_t* b = chip(c, badge, ok ? theme::text() : theme::warn());
    lv_obj_align(b, LV_ALIGN_BOTTOM_LEFT, 18, -12);
  }
  if (s_cards < kMaxCards) {
    s_cardIds[s_cards] = r.id;
    s_cardColor[s_cards] = ok ? ac : theme::muted();
    s_cardBg[s_cards] = ok ? ac : theme::raised();
    s_cardFade[s_cards] = 0xFF;  // forces the first onScroll to style it
    s_cardShift[s_cards] = -1;
    ++s_cards;
  }
}

// Neighbours dim and follow the circle (lv_example_scroll_6 technique). Dimming mixes the card's
// background toward black instead of setting the object's opa: opa < 255 makes LVGL render the
// whole card into an intermediate layer and blend it, on every frame of the scroll, which was the
// main cost of the list. Styles are only touched when the quantized value changes.
void onScroll(lv_event_t*) {
  lv_area_t ca;
  lv_obj_get_coords(s_cont, &ca);
  const int cy = ca.y1 + lv_area_get_height(&ca) / 2;
  const int cnt = lv_obj_get_child_cnt(s_cont);
  int best = -1, bestD = 100000, cardIdx = -1, bestCard = 0;
  for (int i = 0; i < cnt; ++i) {
    lv_obj_t* ch = lv_obj_get_child(s_cont, i);
    if (!lv_obj_has_flag(ch, LV_OBJ_FLAG_SNAPPABLE)) continue;
    ++cardIdx;
    lv_area_t a;
    lv_obj_get_coords(ch, &a);
    const int d = abs((a.y1 + lv_area_get_height(&a) / 2) - cy);
    const float r = theme::kCenter;
    const float dx = d >= r ? r : r - sqrtf(r * r - float(d) * float(d));
    const int shift = int(dx * 0.6f);
    constexpr int fadeDistance = theme::scale(200);
    const int keep = d > fadeDistance ? LV_OPA_40 : 255 - d * 160 / fadeDistance;  // 95..255
    const uint8_t fade = uint8_t((255 - keep) / 8);                                    // 0..20 steps
    if (cardIdx < s_cards) {
      if (s_cardShift[cardIdx] != shift) {
        s_cardShift[cardIdx] = int16_t(shift);
        lv_obj_set_style_translate_x(ch, shift, 0);
      }
      if (s_cardFade[cardIdx] != fade) {
        s_cardFade[cardIdx] = fade;
        setBgColor(ch, lv_color_mix(s_cardBg[cardIdx], theme::base(), lv_opa_t(255 - fade * 8)));
      }
    } else {
      lv_obj_set_style_translate_x(ch, shift, 0);
    }
    if (d < bestD) { bestD = d; best = i; bestCard = cardIdx; }
  }
  if (best >= 0 && s_cards && bestCard != s_rimCard) {
    s_rimCard = bestCard;
    RimSeg seg = {1.0f, s_cardColor[bestCard < s_cards ? bestCard : 0], false};
    rimSet(s_rim, &seg, 1, float(bestCard + 1) / float(s_cards), -1, -1, theme::text());
  }
}

size_t s_page = 0;
void fill();
void fillAsync(void*) { fill(); }
// Page buttons live inside s_cont, which fill() cleans: rebuild asynchronously, never from
// inside the clicked object's own event.
void pagePrev(lv_event_t*) {
  if (s_page) --s_page;
  lv_async_call(fillAsync, nullptr);
}
void pageNext(lv_event_t*) {
  ++s_page;
  lv_async_call(fillAsync, nullptr);
}

void fill() {
  lv_obj_clean(s_cont);
  s_cards = 0;
  s_rimCard = -1;
  const bool orig = settings::ui().showOriginal;
  box(s_cont, 10, 150);  // lets the first card reach the centre
  lv_obj_t* head = outlinePill(s_cont, g.n.loggedIn ? (g.n.syncing ? "SYNCING..." : "SYNC") : "LOG IN / SET UP",
                               theme::dim(), 220, theme::kMinTouch, sync, nullptr);
  (void)head;
  const size_t n = store::count(orig);
  const size_t pages = n ? (n + kMaxCards - 1) / kMaxCards : 1;
  if (s_page >= pages) s_page = pages - 1;
  const size_t first = s_page * kMaxCards;
  char m[48];
  if (s_page > 0) {
    snprintf(m, sizeof m, i18n::tr("PREVIOUS %u-%u"), unsigned(first - kMaxCards + 1), unsigned(first));
    outlinePill(s_cont, m, theme::dim(), 240, theme::kMinTouch, pagePrev, nullptr);
  }
  xb::Recipe r;
  for (size_t i = first; i < n && s_cards < kMaxCards; ++i)
    if (store::at(i, orig, r)) card(r);
  if (n == 0) label(s_cont, "No recipes yet", theme::sans20(), theme::dim());
  if (s_page + 1 < pages) {
    const size_t nf = first + kMaxCards;
    snprintf(m, sizeof m, i18n::tr("NEXT %u-%u OF %u"), unsigned(nf + 1), unsigned(nf + kMaxCards < n ? nf + kMaxCards : n),
             unsigned(n));
    outlinePill(s_cont, m, theme::dim(), 240, theme::kMinTouch, pageNext, nullptr);
  }
  box(s_cont, 10, 150);
  s_version = store::version();
  lv_obj_update_layout(s_cont);
  if (s_cards) lv_obj_scroll_to_view(lv_obj_get_child(s_cont, s_page > 0 ? 3 : 2), LV_ANIM_OFF);
  onScroll(nullptr);
}

void build(lv_obj_t* scr) {
  s_rim = rimArc(scr);
  s_cont = lv_obj_create(scr);
  lv_obj_remove_style_all(s_cont);
  lv_obj_set_size(s_cont, theme::scale(400), theme::kSize);
  lv_obj_center(s_cont);
  lv_obj_set_flex_flow(s_cont, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(s_cont, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(s_cont, 14, 0);
  lv_obj_set_scroll_dir(s_cont, LV_DIR_VER);
  lv_obj_set_scroll_snap_y(s_cont, LV_SCROLL_SNAP_CENTER);
  lv_obj_set_scrollbar_mode(s_cont, LV_SCROLLBAR_MODE_OFF);
  lv_obj_add_event_cb(s_cont, onScroll, LV_EVENT_SCROLL, nullptr);
  fill();
}

void update() {
  if (store::version() != s_version && !lv_obj_is_scrolling(s_cont)) fill();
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
    s_send = pill(t0, "SEND", recipeAccent(r), theme::onAccent(), 160, 68, send, nullptr);
    lv_obj_align(s_send, LV_ALIGN_BOTTOM_MID, -59, -34);
    s_noGrind = outlinePill(t0, "NO GRIND", theme::text(), 110, 68, send, reinterpret_cast<void*>(1));
    lv_obj_align(s_noGrind, LV_ALIGN_BOTTOM_MID, 84, -34);
  } else {
    s_noGrind = nullptr;
    s_send = pill(t0, "SEND TO MACHINE", recipeAccent(r), theme::onAccent(), 240, 68, send, nullptr);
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
  setPillEnabled(s_send, why == nullptr);
  if (s_noGrind) setPillEnabled(s_noGrind, why == nullptr);
  setText(s_reason, why ? why : "");
}
}  // namespace detail

void recipesBuild(lv_obj_t* s) { list::build(s); }
void recipesUpdate() { list::update(); }
void detailBuild(lv_obj_t* s) { detail::build(s); }
void detailUpdate() { detail::update(); }

}  // namespace ui
