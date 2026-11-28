// widgets.h — reusable LVGL pieces for the round panel: labels in the two type voices, pills,
// chips, figures, our own 9x9 dot-matrix icons, the dotted ring, the segmented rim arc and the
// hold-to-confirm button (PLAN.md "Adaptation to the 466x466 round AMOLED").
#pragma once
#include <lvgl.h>

#include "theme.h"

namespace ui {

lv_obj_t* screenBase();
lv_obj_t* box(lv_obj_t* p, int w, int h);  // transparent, no scroll, no border
lv_obj_t* label(lv_obj_t* p, const char* txt, const lv_font_t* f, lv_color_t c);
lv_obj_t* micro(lv_obj_t* p, const char* txt, lv_color_t c);  // Doto 20, UPPERCASE, tracking 2
// Line metrics of a font chain (fallback glyphs sit on the primary baseline): extra top / bottom
// padding so the tallest fallback glyph stays inside the label, the primary line height, and the
// line spacing that keeps two lines of mixed glyphs apart.
struct CardText {
  int padTop, padBottom, lineH, space;
};
CardText cardTextMetrics(const lv_font_t* f);
// Fixed-width label measured to 1..maxLines lines (explicit height), ellipsis past that.
lv_obj_t* fitLabel(lv_obj_t* p, const char* txt, const lv_font_t* f, lv_color_t c, int w, int maxLines, int tracking);
lv_obj_t* pill(lv_obj_t* p, const char* txt, lv_color_t fill, lv_color_t ink, int w, int h, lv_event_cb_t cb,
               void* ud);
lv_obj_t* outlinePill(lv_obj_t* p, const char* txt, lv_color_t c, int w, int h, lv_event_cb_t cb, void* ud);
lv_obj_t* chip(lv_obj_t* p, const char* txt, lv_color_t c);
void setPillEnabled(lv_obj_t* pill, bool en);

// Change-guarded setters for code that runs on every UI tick (10 Hz). LVGL invalidates (redraws)
// an object on every lv_label_set_text / lv_obj_set_style_* / add_flag(HIDDEN) call even when the
// value is unchanged; these only touch the object when something actually changes.
void setText(lv_obj_t* label, const char* txt);
void setTextColor(lv_obj_t* o, lv_color_t c);
void setBgColor(lv_obj_t* o, lv_color_t c);
void setBorderColor(lv_obj_t* o, lv_color_t c);
void setHidden(lv_obj_t* o, bool hidden);

struct Figure {
  lv_obj_t* box;
  lv_obj_t* value;
};
Figure figure(lv_obj_t* p, const char* lbl, const char* value, lv_color_t valueColor, const lv_font_t* f, int w);

enum class Icon : uint8_t {
  Bloom, Machine, Wifi, User, Battery, Back, Close, Refresh, Settings, Check, Error, Status, Brew, Keyboard,
  PourCenter, PourRing, PourSpiral, Agitate, Star, StarOutline, Water,
};
lv_obj_t* dotIcon(lv_obj_t* p, Icon ic, int pitch, lv_color_t c);
void dotIconSet(lv_obj_t* o, Icon ic, lv_color_t c);
Icon pourIcon(uint8_t pattern);

// 24-dot ring on the rim (boot/connect/arming). lit dots use floor rounding.
lv_obj_t* dotRing(lv_obj_t* p, int dots);
void dotRingSet(lv_obj_t* o, float fraction, lv_color_t on, uint8_t opa = LV_OPA_COVER);

// Segmented rim arc: start 135°, sweep 270°, 3° gaps, length ∝ weight.
struct RimSeg {
  float weight;
  lv_color_t color;   // filled colour
  bool dimmed;        // pause / estimate: drawn at 40 % opacity
};
lv_obj_t* rimArc(lv_obj_t* p);
// fill: 0..1 of the total weight drawn in seg colours; the rest in `line`. highlight = segment
// index drawn full-opacity even if not filled (-1 none). tick: 0..1 position of a small marker (-1 none).
void rimSet(lv_obj_t* o, const RimSeg* segs, int n, float fill, int highlight, float tick, lv_color_t tickColor);
// Minimal scroll indicator for `target` (which gets LV_SCROLLBAR_MODE_OFF): a short 3 px arc on
// the round edge at 3 o'clock, thumb angle tracks the scroll. Created on the screen `scr`.
// Outer radius 233 (r = 230..233): just inside the flush rim (236..240) with a 3 px gap, so the
// two strokes never merge into one thick line where both are drawn (Detail).
constexpr int kScrollArcR = theme::kRimOuter - theme::kRimWidth - 3;
constexpr int kScrollArcW = 3;
lv_obj_t* scrollArc(lv_obj_t* scr, lv_obj_t* target);
void scrollArcRefresh(lv_obj_t* arc);  // after refilling the target's content
// Thin full ring in a state colour.
lv_obj_t* stateRing(lv_obj_t* p, lv_color_t c, int width);
void stateRingSet(lv_obj_t* o, lv_color_t c);

// Destructive control: outlined danger pill; fires on completion of a hold, aborts if the finger
// slides off or lifts early (PLAN.md "Touch").
using HoldFn = void (*)(void* ctx);
lv_obj_t* holdButton(lv_obj_t* p, const char* txt, uint32_t holdMs, HoldFn fire, void* ctx,
                     lv_color_t color = theme::danger());

// Back-style edge control: a small left-pointing '<' (12x22 V, 3 px round-capped line in
// theme::dim()) at the left edge, vertically centred, inside an invisible 56x88 tap target. Created
// on the screen (never inside a scroller) by attachBackChevron() after the screen is built, so it
// draws above scrolled content. `action` runs on a tap, but not on the release of a swipe that
// started on it (the swipe already did its job). The button carries user_data kBackChevronTag.
constexpr uintptr_t kBackChevronTag = 0xED6E;
constexpr int kBackChevronW = 56, kBackChevronH = 88;
constexpr int kBackChevronX = 6;       // tap box left edge: its corners stay inside the r=240 panel
constexpr int kBackChevronGlyphX = 10; // glyph left: visible '<' spans x ~10..23, centre ~16
lv_obj_t* backChevron(lv_obj_t* scr, void (*action)());

// Places a child at polar position (angle deg, 0 = 3 o'clock, clockwise) and radius from centre.
void polar(lv_obj_t* o, float angleDeg, float radius);

}  // namespace ui
