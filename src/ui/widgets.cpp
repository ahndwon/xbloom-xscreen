#include "widgets.h"

#include "i18n.h"

#include "lvgl_port.h"

#include <math.h>
#include <string.h>

namespace ui {

// ---------------------------------------------------------------- basics
lv_obj_t* screenBase() {
  lv_obj_t* s = lv_obj_create(nullptr);
  lv_obj_set_style_bg_color(s, theme::base(), 0);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
  lv_obj_clear_flag(s, LV_OBJ_FLAG_SCROLLABLE);
  return s;
}

lv_obj_t* box(lv_obj_t* p, int w, int h) {
  lv_obj_t* b = lv_obj_create(p);
  lv_obj_remove_style_all(b);
  lv_obj_set_size(b, w, h);
  lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
  return b;
}

// Every label goes through the i18n table (EN literal -> current language) and the glyph
// sanitizer (undrawable codepoints are replaced by ASCII look-alikes or dropped, never boxes).
static char s_txt[384];

lv_obj_t* label(lv_obj_t* p, const char* txt, const lv_font_t* f, lv_color_t c) {
  lv_obj_t* l = lv_label_create(p);
  lv_label_set_text(l, i18n::display(txt, f, s_txt, sizeof s_txt));
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, c, 0);
  return l;
}

// Line metrics of a font chain: LVGL places every glyph on the PRIMARY font's baseline, so a
// fallback glyph (Pretendard for Hangul) can rise above or hang below the primary line box.
// Pads and line spacing are sized from the tallest ascent / deepest descent in the chain.
CardText cardTextMetrics(const lv_font_t* f) {
  const int asc = f->line_height - f->base_line, desc = f->base_line;
  int maxAsc = asc, maxDesc = desc;
  for (const lv_font_t* fb = f->fallback; fb; fb = fb->fallback) {
    maxAsc = LV_MAX(maxAsc, fb->line_height - fb->base_line);
    maxDesc = LV_MAX(maxDesc, fb->base_line);
  }
  return CardText{maxAsc - asc, maxDesc - desc, f->line_height, (maxAsc + maxDesc) - f->line_height};
}

// A label of fixed width that takes 1..maxLines lines (measured), with LONG_DOT past that.
lv_obj_t* fitLabel(lv_obj_t* p, const char* txt, const lv_font_t* f, lv_color_t c, int w, int maxLines, int tracking) {
  lv_obj_t* l = label(p, txt, f, c);
  const CardText m = cardTextMetrics(f);
  lv_obj_set_style_text_letter_space(l, tracking, 0);
  lv_obj_set_style_text_line_space(l, m.space, 0);
  lv_obj_set_style_pad_top(l, m.padTop, 0);
  lv_obj_set_style_pad_bottom(l, m.padBottom, 0);
  lv_obj_set_width(l, w);
  lv_point_t sz;
  lv_txt_get_size(&sz, lv_label_get_text(l), f, tracking, m.space, w, LV_TEXT_FLAG_NONE);
  int lines = (sz.y + m.space) / (m.lineH + m.space);
  lines = lines < 1 ? 1 : lines > maxLines ? maxLines : lines;
  lv_obj_set_height(l, m.padTop + lines * m.lineH + (lines - 1) * m.space + m.padBottom);
  lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
  return l;
}

lv_obj_t* micro(lv_obj_t* p, const char* txt, lv_color_t c) {
  lv_obj_t* l = label(p, txt, theme::dotoLabel(), c);
  lv_obj_set_style_text_letter_space(l, 2, 0);
  return l;
}

// A centred one-line label inside a pill / chip: pads from the font chain so a Pretendard glyph
// (taller than Doto) stays inside the label's own box.
static lv_obj_t* innerLabel(lv_obj_t* p, const char* txt, lv_color_t c) {
  lv_obj_t* l = micro(p, txt, c);
  const CardText m = cardTextMetrics(theme::dotoLabel());
  lv_obj_set_style_pad_top(l, m.padTop, 0);
  lv_obj_set_style_pad_bottom(l, m.padBottom, 0);
  lv_obj_center(l);
  return l;
}

static lv_obj_t* pillBase(lv_obj_t* p, int w, int h, lv_event_cb_t cb, void* ud) {
  lv_obj_t* b = lv_btn_create(p);
  lv_obj_set_size(b, LV_MAX(w, theme::kMinTouch), LV_MAX(h, theme::kMinTouch));
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_style_transform_width(b, -4, LV_STATE_PRESSED);  // 120 ms feedback
  lv_obj_set_style_transform_height(b, -4, LV_STATE_PRESSED);
  static lv_style_transition_dsc_t tr;
  static const lv_style_prop_t props[] = {LV_STYLE_TRANSFORM_WIDTH, LV_STYLE_TRANSFORM_HEIGHT, LV_STYLE_PROP_INV};
  lv_style_transition_dsc_init(&tr, props, lv_anim_path_ease_out, theme::kFeedbackMs, 0, nullptr);
  lv_obj_set_style_transition(b, &tr, 0);
  if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
  return b;
}

lv_obj_t* pill(lv_obj_t* p, const char* txt, lv_color_t fill, lv_color_t ink, int w, int h, lv_event_cb_t cb,
               void* ud) {
  lv_obj_t* b = pillBase(p, w, h, cb, ud);
  lv_obj_set_style_bg_color(b, fill, 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(b, theme::control(), LV_STATE_DISABLED);
  lv_obj_t* l = innerLabel(b, txt, ink);
  lv_obj_set_style_text_color(l, theme::muted(), LV_STATE_DISABLED);
  return b;
}

lv_obj_t* outlinePill(lv_obj_t* p, const char* txt, lv_color_t c, int w, int h, lv_event_cb_t cb, void* ud) {
  lv_obj_t* b = pillBase(p, w, h, cb, ud);
  lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_color(b, c, 0);
  lv_obj_set_style_border_width(b, theme::kOutlineWidth, 0);
  innerLabel(b, txt, c);
  return b;
}

// Compares the object's own (local, default-state) value, not the inherited/theme one, so the
// result is exactly what the unguarded lv_obj_set_style_*(o, c, 0) would have produced.
static bool localColorIs(lv_obj_t* o, lv_style_prop_t prop, lv_color_t c) {
  lv_style_value_t v;
  return lv_obj_get_local_style_prop(o, prop, &v, 0) == LV_RES_OK && v.color.full == c.full;
}

void setText(lv_obj_t* l, const char* txt) {
  if (!l) return;
  const char* t = i18n::display(txt ? txt : "", lv_obj_get_style_text_font(l, LV_PART_MAIN), s_txt, sizeof s_txt);
  const char* cur = lv_label_get_text(l);
  if (cur && strcmp(cur, t) == 0) return;
  lv_label_set_text(l, t);
}

void setTextColor(lv_obj_t* o, lv_color_t c) {
  if (localColorIs(o, LV_STYLE_TEXT_COLOR, c)) return;
  lv_obj_set_style_text_color(o, c, 0);
}

void setBgColor(lv_obj_t* o, lv_color_t c) {
  if (localColorIs(o, LV_STYLE_BG_COLOR, c)) return;
  lv_obj_set_style_bg_color(o, c, 0);
}

void setBorderColor(lv_obj_t* o, lv_color_t c) {
  if (localColorIs(o, LV_STYLE_BORDER_COLOR, c)) return;
  lv_obj_set_style_border_color(o, c, 0);
}

void setHidden(lv_obj_t* o, bool hidden) {
  if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) == hidden) return;
  if (hidden) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
}

void setPillEnabled(lv_obj_t* b, bool en) {
  if (lv_obj_has_state(b, LV_STATE_DISABLED) == !en) return;
  if (en) lv_obj_clear_state(b, LV_STATE_DISABLED);
  else lv_obj_add_state(b, LV_STATE_DISABLED);
  lv_obj_t* l = lv_obj_get_child(b, 0);
  if (l) {
    if (en) lv_obj_clear_state(l, LV_STATE_DISABLED);
    else lv_obj_add_state(l, LV_STATE_DISABLED);
  }
}

lv_obj_t* chip(lv_obj_t* p, const char* txt, lv_color_t c) {
  lv_obj_t* b = lv_obj_create(p);
  lv_obj_remove_style_all(b);
  lv_obj_set_size(b, LV_SIZE_CONTENT, 30);
  lv_obj_set_style_bg_color(b, theme::raised(), 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(b, 8, 0);
  lv_obj_set_style_pad_hor(b, 10, 0);
  lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  innerLabel(b, txt, c);
  return b;
}

Figure figure(lv_obj_t* p, const char* lbl, const char* value, lv_color_t valueColor, const lv_font_t* f, int w) {
  Figure fg;
  fg.box = box(p, w, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(fg.box, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(fg.box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_clear_flag(fg.box, LV_OBJ_FLAG_CLICKABLE);
  // fixed-height rows sized from the font chains (Hangul labels sit taller than Doto)
  lv_obj_t* l = fitLabel(fg.box, lbl, theme::dotoLabel(), theme::dim(), w, 1, 2);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  fg.value = fitLabel(fg.box, value, f, valueColor, w, 1, 0);
  lv_obj_set_style_text_align(fg.value, LV_TEXT_ALIGN_CENTER, 0);
  return fg;
}

namespace {
void backChevronClicked(lv_event_t* e) {
  lv_indev_t* in = lv_indev_get_act();
  // LVGL sends CLICKED on release after a gesture when nothing scrolled: that swipe already ran
  if (in && lv_indev_get_gesture_dir(in) != LV_DIR_NONE) return;
  if (auto action = reinterpret_cast<void (*)()>(lv_event_get_user_data(e))) action();
}
}  // namespace

lv_obj_t* backChevron(lv_obj_t* scr, void (*action)()) {
  static const lv_point_t kLeft[3] = {{11, 2}, {2, 13}, {11, 24}};
  lv_obj_t* b = lv_btn_create(scr);
  lv_obj_remove_style_all(b);  // invisible: no fill, no shadow, no pressed transform
  lv_obj_set_size(b, kBackChevronW, kBackChevronH);
  // y-centred; the 88 px box at x >= 6 keeps all four corners inside the 240 px circle (~238)
  lv_obj_align(b, LV_ALIGN_LEFT_MID, kBackChevronX, 0);
  lv_obj_set_user_data(b, reinterpret_cast<void*>(kBackChevronTag));
  lv_obj_add_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);  // swipes from the chevron reach the screen
  lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(b, theme::raised(), LV_STATE_PRESSED);  // quiet touch feedback
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_add_event_cb(b, backChevronClicked, LV_EVENT_CLICKED, reinterpret_cast<void*>(action));
  lv_obj_t* l = lv_line_create(b);
  lv_line_set_points(l, kLeft, 3);
  lv_obj_set_size(l, 14, 27);
  lv_obj_set_style_line_width(l, 3, 0);
  lv_obj_set_style_line_rounded(l, true, 0);
  lv_obj_set_style_line_color(l, theme::dim(), 0);
  lv_obj_set_style_line_opa(l, LV_OPA_COVER, 0);
  lv_obj_add_flag(l, LV_OBJ_FLAG_EVENT_BUBBLE);
  lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_align(l, LV_ALIGN_LEFT_MID, kBackChevronGlyphX - kBackChevronX, 0);
  return b;
}

void polar(lv_obj_t* o, float a, float r) {
  const float rad = a * 3.14159265f / 180.0f;
  lv_obj_align(o, LV_ALIGN_CENTER, int(lroundf(r * cosf(rad))), int(lroundf(r * sinf(rad))));
}

// ---------------------------------------------------------------- dot icons (our own bitmaps)
namespace {
struct IconData {
  Icon icon;
  int pitch;
  lv_color_t color;
};

constexpr int iconCells(Icon ic) { return ic == Icon::Settings ? 15 : 9; }

// Square bitmaps, with the leftmost cell in the highest used bit.
const uint16_t* bitmap(Icon ic) {
  static const uint16_t bloom[9] = {0x028, 0x044, 0x092, 0x139, 0x07C, 0x139, 0x092, 0x044, 0x028};
  static const uint16_t machine[9] = {0x1FF, 0x101, 0x17D, 0x145, 0x17D, 0x101, 0x111, 0x101, 0x1FF};
  static const uint16_t wifi[9] = {0x07C, 0x082, 0x101, 0x038, 0x044, 0x000, 0x010, 0x000, 0x000};
  static const uint16_t user[9] = {0x038, 0x044, 0x044, 0x044, 0x038, 0x000, 0x07C, 0x082, 0x101};
  static const uint16_t battery[9] = {0x000, 0x1FC, 0x104, 0x177, 0x175, 0x177, 0x104, 0x1FC, 0x000};
  static const uint16_t back[9] = {0x010, 0x020, 0x040, 0x080, 0x1FF, 0x080, 0x040, 0x020, 0x010};
  static const uint16_t closeI[9] = {0x101, 0x082, 0x044, 0x028, 0x010, 0x028, 0x044, 0x082, 0x101};
  static const uint16_t refresh[9] = {0x07A, 0x086, 0x10E, 0x100, 0x100, 0x101, 0x082, 0x082, 0x07C};
  // 15x15 cog (XS-19, variant B): eight teeth (3x3 orthogonal, L-shaped diagonal) on a solid
  // two-cell ring around a 5x5 hollow centre. Drawn as full square cells so it reads as one shape.
  static const uint16_t settings[iconCells(Icon::Settings)] = {
      0x01C0, 0x01C0, 0x19CC, 0x1FFC, 0x0FF8, 0x0E38, 0x7C1F, 0x7C1F,
      0x7C1F, 0x0E38, 0x0FF8, 0x1FFC, 0x19CC, 0x01C0, 0x01C0};
  static const uint16_t check[9] = {0x000, 0x001, 0x002, 0x004, 0x108, 0x090, 0x060, 0x000, 0x000};
  static const uint16_t error[9] = {0x038, 0x038, 0x038, 0x038, 0x010, 0x010, 0x000, 0x038, 0x038};
  static const uint16_t status[9] = {0x038, 0x038, 0x000, 0x070, 0x030, 0x030, 0x030, 0x030, 0x078};
  static const uint16_t brew[9] = {0x1FF, 0x082, 0x044, 0x028, 0x010, 0x000, 0x010, 0x000, 0x07C};
  static const uint16_t keyboard[9] = {0x000, 0x1FF, 0x155, 0x101, 0x1AB, 0x101, 0x17D, 0x1FF, 0x000};
  static const uint16_t center[9] = {0x07C, 0x082, 0x101, 0x111, 0x139, 0x111, 0x101, 0x082, 0x07C};
  static const uint16_t ring[9] = {0x07C, 0x082, 0x101, 0x101, 0x101, 0x101, 0x101, 0x082, 0x07C};
  static const uint16_t spiral[9] = {0x07C, 0x082, 0x101, 0x139, 0x145, 0x105, 0x119, 0x082, 0x07C};
  static const uint16_t agitate[9] = {0x000, 0x092, 0x124, 0x092, 0x049, 0x092, 0x124, 0x092, 0x000};
  // XS-8 favorite: a filled star (favorited) and its outline (not)
  static const uint16_t star[9] = {0x010, 0x038, 0x038, 0x1FF, 0x0FE, 0x07C, 0x0FE, 0x0EE, 0x0C6};
  static const uint16_t starOutline[9] = {0x010, 0x028, 0x028, 0x1C7, 0x082, 0x044, 0x092, 0x0AA, 0x0C6};
  static const uint16_t water[9] = {0x010, 0x028, 0x028, 0x044, 0x054, 0x082, 0x092, 0x044, 0x038};
  switch (ic) {
    case Icon::Bloom: return bloom;
    case Icon::Machine: return machine;
    case Icon::Wifi: return wifi;
    case Icon::User: return user;
    case Icon::Battery: return battery;
    case Icon::Back: return back;
    case Icon::Close: return closeI;
    case Icon::Refresh: return refresh;
    case Icon::Settings: return settings;
    case Icon::Check: return check;
    case Icon::Error: return error;
    case Icon::Status: return status;
    case Icon::Brew: return brew;
    case Icon::Keyboard: return keyboard;
    case Icon::PourCenter: return center;
    case Icon::PourRing: return ring;
    case Icon::PourSpiral: return spiral;
    case Icon::Agitate: return agitate;
    case Icon::Star: return star;
    case Icon::StarOutline: return starOutline;
    case Icon::Water: return water;
  }
  return bloom;
}

void iconDraw(lv_event_t* e) {
  lv_obj_t* o = lv_event_get_target(e);
  auto* d = static_cast<IconData*>(lv_event_get_user_data(e));
  lv_draw_ctx_t* ctx = lv_event_get_draw_ctx(e);
  lv_area_t a;
  lv_obj_get_coords(o, &a);
  lv_draw_rect_dsc_t r;
  lv_draw_rect_dsc_init(&r);
  r.bg_color = d->color;
  const bool cog = d->icon == Icon::Settings;
  r.radius = cog ? 0 : LV_RADIUS_CIRCLE;
  const uint16_t* bm = bitmap(d->icon);
  const int cells = iconCells(d->icon);
  const int dot = cog ? d->pitch : LV_MAX(2, d->pitch * 3 / 4);
  for (int y = 0; y < cells; ++y)
    for (int x = 0; x < cells; ++x)
      if (bm[y] & (1U << (cells - 1 - x))) {
        lv_area_t c = {lv_coord_t(a.x1 + x * d->pitch), lv_coord_t(a.y1 + y * d->pitch),
                       lv_coord_t(a.x1 + x * d->pitch + dot - 1), lv_coord_t(a.y1 + y * d->pitch + dot - 1)};
        lv_draw_rect(ctx, &r, &c);
      }
}

void freeUserData(lv_event_t* e) { lv_mem_free(lv_event_get_user_data(e)); }
}  // namespace

lv_obj_t* dotIcon(lv_obj_t* p, Icon ic, int pitch, lv_color_t c) {
  const int size = pitch * iconCells(ic);
  lv_obj_t* o = box(p, size, size);
  auto* d = static_cast<IconData*>(lv_mem_alloc(sizeof(IconData)));
  d->icon = ic;
  d->pitch = pitch;
  d->color = c;
  lv_obj_add_event_cb(o, iconDraw, LV_EVENT_DRAW_MAIN, d);
  lv_obj_add_event_cb(o, freeUserData, LV_EVENT_DELETE, d);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
  return o;
}

void dotIconSet(lv_obj_t* o, Icon ic, lv_color_t c) {
  // user data of the first event callback (the draw callback)
  auto* d = static_cast<IconData*>(lv_obj_get_event_user_data(o, iconDraw));
  if (!d) return;
  if (d->icon == ic && d->color.full == c.full) return;
  if (iconCells(d->icon) != iconCells(ic)) {
    const int size = d->pitch * iconCells(ic);
    lv_obj_set_size(o, size, size);
  }
  d->icon = ic;
  d->color = c;
  lv_obj_invalidate(o);
}

Icon pourIcon(uint8_t pattern) {
  return pattern == 0 ? Icon::PourCenter : pattern == 1 ? Icon::PourRing : Icon::PourSpiral;
}

// ---------------------------------------------------------------- dot ring
namespace {
struct RingData {
  int dots;
  float frac;
  lv_color_t on;
  uint8_t opa;
};
lv_area_t dotArea(const lv_area_t& a, int i, int dots) {
  const int cx = a.x1 + theme::kCenter, cy = a.y1 + theme::kCenter;
  const float ang = (-90.0f + 360.0f * i / dots) * 3.14159265f / 180.0f;
  const int x = cx + int(lroundf(theme::kDotRingRadius * cosf(ang)));
  const int y = cy + int(lroundf(theme::kDotRingRadius * sinf(ang)));
  return {lv_coord_t(x - 5), lv_coord_t(y - 5), lv_coord_t(x + 5), lv_coord_t(y + 5)};
}
int litCount(float frac, int dots) { return int(floorf(frac * dots + 1e-4f)); }  // floor rounding (DotBloom)

void ringDraw(lv_event_t* e) {
  lv_obj_t* o = lv_event_get_target(e);
  auto* d = static_cast<RingData*>(lv_event_get_user_data(e));
  lv_draw_ctx_t* ctx = lv_event_get_draw_ctx(e);
  lv_area_t a;
  lv_obj_get_coords(o, &a);
  const int lit = litCount(d->frac, d->dots);
  lv_draw_rect_dsc_t r;
  lv_draw_rect_dsc_init(&r);
  r.radius = LV_RADIUS_CIRCLE;
  for (int i = 0; i < d->dots; ++i) {
    const lv_area_t c = dotArea(a, i, d->dots);
    if (!_lv_area_is_on(&c, ctx->clip_area)) continue;  // most bands of a frame hold no dot
    r.bg_color = i < lit ? d->on : theme::control();
    r.bg_opa = i < lit ? d->opa : LV_OPA_COVER;
    lv_draw_rect(ctx, &r, &c);
  }
}
}  // namespace

lv_obj_t* dotRing(lv_obj_t* p, int dots) {
  lv_obj_t* o = box(p, theme::kSize, theme::kSize);
  lv_obj_center(o);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
  auto* d = static_cast<RingData*>(lv_mem_alloc(sizeof(RingData)));
  d->dots = dots;
  d->frac = 0;
  d->on = theme::text();
  d->opa = LV_OPA_COVER;
  lv_obj_add_event_cb(o, ringDraw, LV_EVENT_DRAW_MAIN, d);
  lv_obj_add_event_cb(o, freeUserData, LV_EVENT_DELETE, d);
  return o;
}

void dotRingSet(lv_obj_t* o, float f, lv_color_t on, uint8_t opa) {
  auto* d = static_cast<RingData*>(lv_obj_get_event_user_data(o, ringDraw));
  if (!d) return;
  const float nf = f < 0 ? 0 : (f > 1 ? 1 : f);
  const int was = litCount(d->frac, d->dots), now = litCount(nf, d->dots);
  const bool styleChanged = d->on.full != on.full || d->opa != opa;
  d->frac = nf;
  if (was == now && !styleChanged) return;
  d->on = on;
  d->opa = opa;
  // The ring object covers the whole screen: invalidate only the dots that changed, never the
  // full 480x480 area (that was a full-screen redraw on every UI tick).
  lv_area_t a;
  lv_obj_get_coords(o, &a);
  const int lo = styleChanged ? 0 : (was < now ? was : now), hi = was < now ? now : was;
  for (int i = lo; i < hi && i < d->dots; ++i) {
    lv_area_t c = dotArea(a, i, d->dots);
    lv_obj_invalidate_area(o, &c);
  }
}

// ---------------------------------------------------------------- rim arc
namespace {
constexpr int kMaxSegs = 14;
struct RimData {
  int n;
  RimSeg segs[kMaxSegs];
  float fill;
  int highlight;
  float tick;
  lv_color_t tickColor;
};

void arcDraw(lv_draw_ctx_t* ctx, int cx, int cy, float a0, float a1, lv_color_t c, lv_opa_t opa) {
  if (a1 - a0 < 0.5f) return;
  lv_draw_arc_dsc_t d;
  lv_draw_arc_dsc_init(&d);
  d.color = c;
  d.width = theme::kRimWidth;
  d.opa = opa;
  d.rounded = 1;  // round ends on every segment / fill / tick
  lv_point_t ctr = {lv_coord_t(cx), lv_coord_t(cy)};
  int s = int(lroundf(a0)) % 360, e = int(lroundf(a1)) % 360;
  lv_draw_arc(ctx, &d, &ctr, theme::kRimOuter, uint16_t(s), uint16_t(e));
}

void rimDraw(lv_event_t* e) {
  lv_obj_t* o = lv_event_get_target(e);
  auto* d = static_cast<RimData*>(lv_event_get_user_data(e));
  lv_draw_ctx_t* ctx = lv_event_get_draw_ctx(e);
  lv_area_t a;
  lv_obj_get_coords(o, &a);
  const int cx = a.x1 + theme::kCenter, cy = a.y1 + theme::kCenter;
  const float start = 135.0f, sweep = 270.0f, gap = d->n > 1 ? 3.0f : 0.0f;
  float total = 0;
  for (int i = 0; i < d->n; ++i) total += d->segs[i].weight;
  if (d->n == 0 || total <= 0) {
    arcDraw(ctx, cx, cy, start, start + sweep, theme::line(), LV_OPA_COVER);
    return;
  }
  const float usable = sweep - gap * (d->n - 1);
  float pos = start, acc = 0;
  const float fillW = d->fill * total;
  for (int i = 0; i < d->n; ++i) {
    const float len = usable * d->segs[i].weight / total;
    const float segFill = fillW - acc;  // weight filled within this segment
    const float f = segFill <= 0 ? 0 : (segFill >= d->segs[i].weight ? 1 : segFill / d->segs[i].weight);
    const lv_opa_t opa = d->segs[i].dimmed ? LV_OPA_40 : LV_OPA_COVER;
    arcDraw(ctx, cx, cy, pos, pos + len, theme::line(), LV_OPA_COVER);
    if (i == d->highlight && f == 0) arcDraw(ctx, cx, cy, pos, pos + len, d->segs[i].color, LV_OPA_50);
    arcDraw(ctx, cx, cy, pos, pos + len * f, d->segs[i].color, opa);
    pos += len + gap;
    acc += d->segs[i].weight;
  }
  if (d->tick >= 0) {
    const float t = start + sweep * (d->tick > 1 ? 1 : d->tick);
    arcDraw(ctx, cx, cy, t - 1.0f, t + 1.0f, d->tickColor, LV_OPA_COVER);
  }
}
}  // namespace

lv_obj_t* rimArc(lv_obj_t* p) {
  lv_obj_t* o = box(p, theme::kSize, theme::kSize);
  lv_obj_center(o);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
  auto* d = static_cast<RimData*>(lv_mem_alloc(sizeof(RimData)));
  memset(d, 0, sizeof *d);
  d->highlight = -1;
  d->tick = -1;
  lv_obj_add_event_cb(o, rimDraw, LV_EVENT_DRAW_MAIN, d);
  lv_obj_add_event_cb(o, freeUserData, LV_EVENT_DELETE, d);
  return o;
}

void rimSet(lv_obj_t* o, const RimSeg* segs, int n, float fill, int highlight, float tick, lv_color_t tickColor) {
  auto* d = static_cast<RimData*>(lv_obj_get_event_user_data(o, rimDraw));
  if (!d) return;
  RimData nd;
  memset(&nd, 0, sizeof nd);  // padding too: compared with memcmp below
  nd.n = n > kMaxSegs ? kMaxSegs : n;
  for (int i = 0; i < nd.n; ++i) {
    nd.segs[i].weight = segs[i].weight;
    nd.segs[i].color = segs[i].color;
    nd.segs[i].dimmed = segs[i].dimmed;
  }
  // Quantize the fill to 1/540 of the sweep (half a degree): finer changes are invisible but would
  // still redraw the whole rim.
  const float fq = fill < 0 ? 0 : (fill > 1 ? 1 : fill);
  nd.fill = floorf(fq * 540.0f) / 540.0f;
  nd.highlight = highlight;
  nd.tick = tick < 0 ? tick : floorf(tick * 540.0f) / 540.0f;
  nd.tickColor = tickColor;
  if (memcmp(&nd, d, sizeof nd) == 0) return;
  memcpy(d, &nd, sizeof nd);
  lv_obj_invalidate(o);
}

// ---------------------------------------------------------------- edge scroll arc
// A short arc hugging the round panel's right edge: a 36 deg low-contrast track (centred on 3
// o'clock) and a brighter thumb arc whose angle follows the scroll position, both 3 px wide with
// rounded ends. The object is only the arc's bounding box (~24x154 px), so a scroll step redraws
// just that box, and only when the quantized thumb position changes.
namespace {
constexpr int kArcR = kScrollArcR;  // widgets.h: just inside the flush rim, 3 px gap
constexpr int kArcHalfDeg = 18;     // track: -18..+18 deg
constexpr int kArcW = kScrollArcW;
struct ScrollArcData {
  lv_obj_t* target;
  int16_t a0, a1;  // thumb angles (deg, -18..18); a0 > a1 = hidden
};
int arcBoxX() { return theme::kCenter + int(kArcR * cosf(kArcHalfDeg * 3.14159265f / 180)) - kArcW - 2; }
int arcBoxHalfH() { return int(kArcR * sinf(kArcHalfDeg * 3.14159265f / 180)) + kArcW + 2; }

void scrollArcDraw(lv_event_t* e) {
  lv_obj_t* o = lv_event_get_target(e);
  auto* d = static_cast<ScrollArcData*>(lv_event_get_user_data(e));
  if (d->a0 > d->a1) return;
  lv_draw_ctx_t* ctx = lv_event_get_draw_ctx(e);
  lv_area_t a;
  lv_obj_get_coords(o, &a);
  // centre of the panel in this box's coordinates
  lv_point_t c = {lv_coord_t(a.x1 - arcBoxX() + theme::kCenter), lv_coord_t(a.y1 + arcBoxHalfH())};
  lv_draw_arc_dsc_t ds;
  lv_draw_arc_dsc_init(&ds);
  ds.width = kArcW;
  ds.rounded = 1;
  ds.color = theme::line();
  lv_draw_arc(ctx, &ds, &c, kArcR, uint16_t(360 - kArcHalfDeg), uint16_t(kArcHalfDeg));
  ds.color = theme::dim();
  lv_draw_arc(ctx, &ds, &c, kArcR, uint16_t((360 + d->a0) % 360), uint16_t((360 + d->a1) % 360));
}

void scrollArcTrack(lv_event_t* e) {
  lv_obj_t* arc = static_cast<lv_obj_t*>(lv_event_get_user_data(e));
  if (lv_event_get_code(e) != LV_EVENT_DELETE) {
    scrollArcRefresh(arc);
    return;
  }
  // target goes first: forget it (the arc may outlive it by a few deletions on the same screen)
  auto* d = static_cast<ScrollArcData*>(lv_obj_get_event_user_data(arc, scrollArcDraw));
  if (d) d->target = nullptr;
}

// arc goes first: unhook the target's callbacks that point at it, then free the data
void scrollArcDelete(lv_event_t* e) {
  auto* d = static_cast<ScrollArcData*>(lv_event_get_user_data(e));
  if (d->target)
    while (lv_obj_remove_event_cb_with_user_data(d->target, scrollArcTrack, lv_event_get_target(e))) {
    }
  lv_mem_free(d);
}
}  // namespace

lv_obj_t* scrollArc(lv_obj_t* scr, lv_obj_t* target) {
  lv_obj_t* o = box(scr, theme::kSize - arcBoxX(), 2 * arcBoxHalfH());
  lv_obj_set_pos(o, arcBoxX(), theme::kCenter - arcBoxHalfH());
  lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SNAPPABLE);
  lv_obj_add_flag(o, LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_FLOATING);
  auto* d = static_cast<ScrollArcData*>(lv_mem_alloc(sizeof(ScrollArcData)));
  d->target = target;
  d->a0 = 1;
  d->a1 = 0;  // hidden until measured
  lv_obj_add_event_cb(o, scrollArcDraw, LV_EVENT_DRAW_MAIN, d);
  lv_obj_add_event_cb(o, scrollArcDelete, LV_EVENT_DELETE, d);
  lv_obj_set_scrollbar_mode(target, LV_SCROLLBAR_MODE_OFF);
  lv_obj_add_event_cb(target, scrollArcTrack, LV_EVENT_SCROLL, o);
  lv_obj_add_event_cb(target, scrollArcTrack, LV_EVENT_SIZE_CHANGED, o);
  lv_obj_add_event_cb(target, scrollArcTrack, LV_EVENT_SCROLL_END, o);
  lv_obj_add_event_cb(target, scrollArcTrack, LV_EVENT_DELETE, o);
  scrollArcRefresh(o);
  return o;
}

void scrollArcRefresh(lv_obj_t* o) {
  if (!o) return;
  auto* d = static_cast<ScrollArcData*>(lv_obj_get_event_user_data(o, scrollArcDraw));
  if (!d || !d->target) return;
  const int top = LV_MAX(0, int(lv_obj_get_scroll_top(d->target)));
  const int bottom = LV_MAX(0, int(lv_obj_get_scroll_bottom(d->target)));
  const int h = lv_obj_get_height(d->target);
  int16_t a0 = 1, a1 = 0;  // hidden: nothing to scroll
  if (top + bottom > 0 && h > 0) {
    const int span = 2 * kArcHalfDeg;
    int len = span * h / (h + top + bottom);
    len = LV_MAX(8, LV_MIN(span - 4, len));
    // screen y grows downwards and arc angles clockwise: the top of the content = upper end (-18)
    const int pos = (span - len) * top / (top + bottom);
    a0 = int16_t(-kArcHalfDeg + pos);
    a1 = int16_t(a0 + len);
  }
  if (a0 == d->a0 && a1 == d->a1) return;
  d->a0 = a0;
  d->a1 = a1;
  lv_obj_invalidate(o);
}

lv_obj_t* stateRing(lv_obj_t* p, lv_color_t c, int width) {
  lv_obj_t* r = lv_obj_create(p);
  lv_obj_remove_style_all(r);
  lv_obj_set_size(r, 2 * theme::kRimOuter, 2 * theme::kRimOuter);
  lv_obj_center(r);
  lv_obj_set_style_radius(r, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(r, width, 0);
  lv_obj_set_style_border_color(r, c, 0);
  lv_obj_set_style_border_opa(r, LV_OPA_COVER, 0);
  lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  return r;
}

void stateRingSet(lv_obj_t* o, lv_color_t c) { setBorderColor(o, c); }

// ---------------------------------------------------------------- hold button
namespace {
struct HoldData {
  uint32_t holdMs;
  uint32_t t0;
  HoldFn fire;
  void* ctx;
  lv_timer_t* timer;
  lv_obj_t* bar;
  bool fired;
};

void holdStop(HoldData* d) {
  if (d->timer) {
    lv_timer_del(d->timer);
    d->timer = nullptr;
  }
  lv_obj_set_width(d->bar, 0);
}

// The hold stays armed only while the finger is down *on* the visible control of the active
// screen. PRESS_LOCK is cleared on the button, and this is re-checked on every tick, so sliding
// off and keeping contact elsewhere disarms it (review #5).
bool holdStillOn(lv_obj_t* btn) {
  if (lv_obj_has_flag(btn, LV_OBJ_FLAG_HIDDEN) || !lv_obj_is_visible(btn)) return false;
  if (lv_obj_get_screen(btn) != lv_scr_act()) return false;  // navigation began
  lv_indev_t* in = hal::lvglTouchIndev();
  if (!in || in->proc.state != LV_INDEV_STATE_PRESSED) return false;
  lv_point_t pt;
  lv_indev_get_point(in, &pt);
  lv_area_t a;
  lv_obj_get_coords(btn, &a);
  return _lv_area_is_point_on(&a, &pt, 0);
}

void holdTick(lv_timer_t* t) {
  auto* d = static_cast<HoldData*>(t->user_data);
  const uint32_t el = lv_tick_elaps(d->t0);
  lv_obj_t* btn = lv_obj_get_parent(d->bar);
  if (!holdStillOn(btn)) {
    holdStop(d);
    return;
  }
  const int w = lv_obj_get_width(btn);
  lv_obj_set_width(d->bar, int(int64_t(w) * (el > d->holdMs ? d->holdMs : el) / d->holdMs));
  if (el >= d->holdMs && !d->fired) {
    d->fired = true;  // fires on completion, not on release
    holdStop(d);
    if (d->fire) d->fire(d->ctx);
  }
}

void holdEvent(lv_event_t* e) {
  auto* d = static_cast<HoldData*>(lv_event_get_user_data(e));
  switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
      d->fired = false;
      d->t0 = lv_tick_get();
      if (!d->timer) d->timer = lv_timer_create(holdTick, 30, d);
      break;
    case LV_EVENT_PRESS_LOST:  // finger slid off: abort
    case LV_EVENT_RELEASED:    // lifted early: abort
    case LV_EVENT_SCROLL_BEGIN:
      holdStop(d);
      break;
    case LV_EVENT_DELETE:
      if (d->timer) lv_timer_del(d->timer);
      lv_mem_free(d);
      break;
    default:
      break;
  }
}
}  // namespace

lv_obj_t* holdButton(lv_obj_t* p, const char* txt, uint32_t holdMs, HoldFn fire, void* ctx, lv_color_t color) {
  lv_obj_t* b = lv_obj_create(p);
  lv_obj_remove_style_all(b);
  lv_obj_set_size(b, 220, 72);
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_color(b, color, 0);
  lv_obj_set_style_border_width(b, theme::kOutlineWidth, 0);
  lv_obj_set_style_clip_corner(b, true, 0);
  // No PRESS_LOCK: LVGL then re-targets the pointer and sends PRESS_LOST when it leaves.
  lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_PRESS_LOCK);
  lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
  auto* d = static_cast<HoldData*>(lv_mem_alloc(sizeof(HoldData)));
  memset(d, 0, sizeof *d);
  d->holdMs = holdMs;
  d->fire = fire;
  d->ctx = ctx;
  d->bar = lv_obj_create(b);
  lv_obj_remove_style_all(d->bar);
  lv_obj_set_size(d->bar, 0, LV_PCT(100));
  lv_obj_set_style_bg_color(d->bar, color, 0);
  lv_obj_set_style_bg_opa(d->bar, LV_OPA_40, 0);
  lv_obj_clear_flag(d->bar, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_t* l = micro(b, txt, color);
  lv_obj_center(l);
  lv_obj_add_event_cb(b, holdEvent, LV_EVENT_ALL, d);
  return b;
}

}  // namespace ui
