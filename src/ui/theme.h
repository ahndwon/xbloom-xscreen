// theme.h — design tokens (PLAN.md "Design references"). Palette and type scale re-implemented from
// the XBRW++ design system (constants/colors.ts, MIT for its design-system parts); no literals in screens.
#pragma once
#include <lvgl.h>
#include "pins.h"

LV_FONT_DECLARE(xb_font_doto_20)
LV_FONT_DECLARE(xb_font_doto_32)
LV_FONT_DECLARE(xb_font_doto_72)
LV_FONT_DECLARE(xb_font_kr_20)  // Pretendard SemiBold (OFL): Latin-1, punctuation, jamo, all Hangul syllables
LV_FONT_DECLARE(xb_font_kr_28)  // Pretendard Bold (OFL): same set but only the KS X 1001 2350 syllables

namespace theme {

// Palette
inline lv_color_t base() { return lv_color_hex(0x000000); }
inline lv_color_t surface() { return lv_color_hex(0x101010); }
inline lv_color_t raised() { return lv_color_hex(0x161616); }
inline lv_color_t line() { return lv_color_hex(0x262626); }
inline lv_color_t control() { return lv_color_hex(0x2E2E2E); }
// Calm monochrome surfaces: grey cards / pills on black with a 2 px outline. The (soft,
// desaturated) accent is only ever a thin outline or a small dot, never a fill.
inline lv_color_t card() { return lv_color_hex(0x262626); }      // recipe card / category pill surface
inline lv_color_t cardLit() { return lv_color_hex(0x303030); }   // the centred card
inline lv_color_t cardEdge() { return lv_color_hex(0x3C3C3C); }
inline lv_color_t accentSoft() { return lv_color_hex(0xA9BCCB); }  // muted steel blue-grey
inline lv_color_t text() { return lv_color_hex(0xFFFFFF); }
inline lv_color_t dim() { return lv_color_hex(0xA3A3A3); }
inline lv_color_t muted() { return lv_color_hex(0x6E6E6E); }
inline lv_color_t success() { return lv_color_hex(0x9CCBAA); }  // soft sage (status only)
inline lv_color_t warn() { return lv_color_hex(0xD8C58F); }
inline lv_color_t danger() { return lv_color_hex(0xE09A90); }
inline lv_color_t info() { return lv_color_hex(0xA3B9D4); }
inline lv_color_t dangerFaint() { return lv_color_hex(0x8A625E); }
inline lv_color_t onAccent() { return lv_color_hex(0x0C0C0C); }
lv_color_t accent(uint8_t i);      // coffee accents (8)
lv_color_t teaAccent(uint8_t i);   // tea accents (4)
lv_color_t cupLineFor(lv_color_t accent);  // complement for the cup-weight tick

// Fonts
// Every UI font falls back to Pretendard for glyphs it lacks (Korean names, SSIDs, Latin-1),
// so non-ASCII text renders instead of placeholder boxes. Glyph data stays const in flash.
const lv_font_t* dotoLabel();  // UPPERCASE micro-labels, status line
const lv_font_t* dotoValue();  // values
const lv_font_t* dotoHero();   // hero numeral
const lv_font_t* sans20();
const lv_font_t* sans28();

// Reference artwork and layout were sized for the 466 px panel.
constexpr int kDesignDiameter = 466;
constexpr int kSize = XB_LCD_W;
constexpr int scale(int px) { return (px * kSize + kDesignDiameter / 2) / kDesignDiameter; }
constexpr int kCenter = kSize / 2;
constexpr int kSafe = kSize * 7071 / 10000;  // floor of diameter / sqrt(2)
// Edge rings sit flush on the physical panel edge: kRimOuter is the OUTER radius (lv_draw_arc's
// radius; the stroke grows inward), so the rim covers r = 236..240 with no padding to the bezel.
constexpr int kRimOuter = kCenter;
constexpr int kRimWidth = 4;  // thin edge arcs, rounded ends
constexpr int kDotRingRadius = kCenter - scale(14);
constexpr int kMinTouch = 64;
// XS-19: the one stroke width for every outline pill / outline button / card (dividers stay 1 px).
// Integer width on integer object coords; LVGL's AA radius masks then keep the rounded stroke
// solid (worst point ~85 % of the stroke colour at 1:1, where 1 px fell to ~22 %, which read as
// gaps on this low-PPI panel). Checked by test_native_back_chevron outline coverage.
constexpr int kOutlineWidth = 2;

// Motion
constexpr uint32_t kFeedbackMs = 120;
constexpr uint32_t kTransitionMs = 240;
constexpr uint32_t kCeremonyMs = 400;

void apply();  // screen defaults

}  // namespace theme
