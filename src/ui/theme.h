// theme.h — design tokens (PLAN.md "Design references"). Palette and type scale re-implemented from
// the XBRW++ design system (constants/colors.ts, MIT for its design-system parts); no literals in screens.
#pragma once
#include <lvgl.h>
#include "pins.h"

LV_FONT_DECLARE(xb_font_doto_20)
LV_FONT_DECLARE(xb_font_doto_32)
LV_FONT_DECLARE(xb_font_doto_72)

namespace theme {

// Palette
inline lv_color_t base() { return lv_color_hex(0x000000); }
inline lv_color_t surface() { return lv_color_hex(0x101010); }
inline lv_color_t raised() { return lv_color_hex(0x161616); }
inline lv_color_t line() { return lv_color_hex(0x262626); }
inline lv_color_t control() { return lv_color_hex(0x2E2E2E); }
inline lv_color_t text() { return lv_color_hex(0xFFFFFF); }
inline lv_color_t dim() { return lv_color_hex(0xA3A3A3); }
inline lv_color_t muted() { return lv_color_hex(0x6E6E6E); }
inline lv_color_t success() { return lv_color_hex(0x5DDC8A); }
inline lv_color_t warn() { return lv_color_hex(0xF0C24A); }
inline lv_color_t danger() { return lv_color_hex(0xFF6B5E); }
inline lv_color_t info() { return lv_color_hex(0x7FB4FF); }
inline lv_color_t dangerFaint() { return lv_color_hex(0x8A625E); }
inline lv_color_t onAccent() { return lv_color_hex(0x0C0C0C); }
lv_color_t accent(uint8_t i);      // coffee accents (8)
lv_color_t teaAccent(uint8_t i);   // tea accents (4)
lv_color_t cupLineFor(lv_color_t accent);  // complement for the cup-weight tick

// Fonts
inline const lv_font_t* dotoLabel() { return &xb_font_doto_20; }   // UPPERCASE micro-labels, status line
inline const lv_font_t* dotoValue() { return &xb_font_doto_32; }   // values
inline const lv_font_t* dotoHero() { return &xb_font_doto_72; }    // hero numeral
inline const lv_font_t* sans20() { return &lv_font_montserrat_20; }
inline const lv_font_t* sans28() { return &lv_font_montserrat_28; }

// Reference artwork and layout were sized for the 466 px panel.
constexpr int kDesignDiameter = 466;
constexpr int kSize = XB_LCD_W;
constexpr int scale(int px) { return (px * kSize + kDesignDiameter / 2) / kDesignDiameter; }
constexpr int kCenter = kSize / 2;
constexpr int kSafe = kSize * 7071 / 10000;  // floor of diameter / sqrt(2)
constexpr int kRimOuter = kCenter - scale(4);
constexpr int kRimWidth = scale(16);
constexpr int kDotRingRadius = kCenter - scale(14);
constexpr int kMinTouch = 64;

// Motion
constexpr uint32_t kFeedbackMs = 120;
constexpr uint32_t kTransitionMs = 240;
constexpr uint32_t kCeremonyMs = 400;

void apply();  // screen defaults

}  // namespace theme
