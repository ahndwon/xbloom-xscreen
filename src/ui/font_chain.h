// font_chain.h — every UI font and its fallback chain, in one place. Used by theme.cpp and by the
// native test test_native_font_chain, which checks every Korean UI string and every synced recipe
// name against each chain with LVGL's own glyph lookup.
//
// Rule: every chain ends in the Korean fonts. kr_28 carries the 2,350 KS X 1001 syllables plus
// punctuation; anything else falls to kr_20 (all 11,172 syllables). Doto 32/72 lack letters or
// symbols Montserrat has, so they fall to Montserrat 28 first.
#pragma once
#include "lvgl.h"

LV_FONT_DECLARE(xb_font_kr_20)
LV_FONT_DECLARE(xb_font_kr_28)
LV_FONT_DECLARE(xb_font_doto_20)
LV_FONT_DECLARE(xb_font_doto_32)
LV_FONT_DECLARE(xb_font_doto_72)

// X(name, base font, fallback) — in dependency order.
#define XB_FONT_CHAIN(X)                                  \
  X(kKr28, xb_font_kr_28, &xb_font_kr_20)                 \
  X(kSans20, lv_font_montserrat_20, &xb_font_kr_20)       \
  X(kSans28, lv_font_montserrat_28, &kKr28)               \
  X(kDoto20, xb_font_doto_20, &kSans20)                   \
  X(kDoto32, xb_font_doto_32, &kSans28)                   \
  X(kDoto72, xb_font_doto_72, &kSans28)

inline lv_font_t xbWithFallback(const lv_font_t& f, const lv_font_t* fb) {
  lv_font_t c = f;
  c.fallback = fb;
  return c;
}
