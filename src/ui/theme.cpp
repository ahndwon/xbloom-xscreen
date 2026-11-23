#include "theme.h"

namespace theme {

// lv_font_t descriptors are tiny; copies let us attach a fallback to LVGL's built-in Montserrat
// and to the generated Doto fonts without touching their (flash-resident) glyph tables.
namespace {
lv_font_t withFallback(const lv_font_t& f, const lv_font_t* fb) {
  lv_font_t c = f;
  c.fallback = fb;
  return c;
}
// kr_28 carries only the 2,350 KS X 1001 syllables: anything else (e.g. 똠, 쀼, rare names) falls
// back to the 20 px font, which has all 11,172 — drawn smaller instead of as '?'.
const lv_font_t kKr28 = withFallback(xb_font_kr_28, &xb_font_kr_20);
const lv_font_t kSans20 = withFallback(lv_font_montserrat_20, &xb_font_kr_20);
const lv_font_t kSans28 = withFallback(lv_font_montserrat_28, &kKr28);
const lv_font_t kDoto20 = withFallback(xb_font_doto_20, &kSans20);
const lv_font_t kDoto32 = withFallback(xb_font_doto_32, &kKr28);
const lv_font_t kDoto72 = withFallback(xb_font_doto_72, &kKr28);
}  // namespace

const lv_font_t* dotoLabel() { return &kDoto20; }
const lv_font_t* dotoValue() { return &kDoto32; }
const lv_font_t* dotoHero() { return &kDoto72; }
const lv_font_t* sans20() { return &kSans20; }
const lv_font_t* sans28() { return &kSans28; }


static const uint32_t kAccents[8] = {0x9FC3F0, 0xF0B98E, 0xF0A0AB, 0xB4D6A8, 0x97D8C4, 0xBDB2E8, 0xA6D6E8, 0xE7A9C9};
static const uint32_t kTea[4] = {0xCFD6A3, 0xDCC194, 0xD9CF9A, 0xE0AEA6};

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
  lv_theme_t* t = lv_theme_default_init(d, accent(0), danger(), true, sans20());
  lv_disp_set_theme(d, t);
  lv_obj_set_style_bg_color(lv_scr_act(), base(), 0);
}

}  // namespace theme
