#include "theme.h"

#include "font_chain.h"

namespace theme {

// lv_font_t descriptors are tiny; copies let us attach a fallback to LVGL's built-in Montserrat
// and to the generated Doto fonts without touching their (flash-resident) glyph tables.
namespace {
// Copies of the font descriptors with a fallback attached (glyph tables stay in flash).
#define XB_DEFINE_FONT(name, base, fb) const lv_font_t name = xbWithFallback(base, fb);
XB_FONT_CHAIN(XB_DEFINE_FONT)
#undef XB_DEFINE_FONT
}  // namespace

const lv_font_t* dotoLabel() { return &kDoto20; }
const lv_font_t* dotoValue() { return &kDoto32; }
const lv_font_t* dotoHero() { return &kDoto72; }
const lv_font_t* sans20() { return &kSans20; }
const lv_font_t* sans28() { return &kSans28; }


// Low-saturation cool / neutral tones (no orange): used only for thin lines, rings and dots.
static const uint32_t kAccents[8] = {0xA9BCCB, 0xB3C4B5, 0xBCB6CC, 0xA9C4C2, 0xC2C2B6, 0xB0BFD0, 0xB8C7BB, 0xC0BACF};
static const uint32_t kTea[4] = {0xB9C4A6, 0xC4C1AA, 0xB4C2AE, 0xC4BDB6};

lv_color_t accent(uint8_t i) { return lv_color_hex(kAccents[i % 8]); }
lv_color_t teaAccent(uint8_t i) { return lv_color_hex(kTea[i % 4]); }

lv_color_t cupLineFor(lv_color_t a) {
  // Complementary hue at similar lightness (behaviour of XBRW cupLineFor; own implementation).
  lv_color_hsv_t h = lv_color_to_hsv(a);
  h.h = uint16_t((h.h + 180) % 360);
  if (h.s < 35) h.s = 35;
  if (h.v < 80) h.v = 80;
  return lv_color_hsv_to_rgb(h.h, h.s, h.v);
}

void apply() {
  lv_disp_t* d = lv_disp_get_default();
  lv_theme_t* t = lv_theme_default_init(d, accentSoft(), danger(), true, sans20());
  lv_disp_set_theme(d, t);
  lv_obj_set_style_bg_color(lv_scr_act(), base(), 0);
}

}  // namespace theme
