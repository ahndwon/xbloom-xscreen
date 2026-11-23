// cat_layout.h — geometry of the recipe category screen on the ROUND 480x480 panel. Shared with
// the native test (test_native_font_chain) that checks every button corner stays inside a 200 px
// radius of the centre, rows never overlap, and each label + count fits on one line.
#pragma once

namespace catlayout {
constexpr int kRows = 5;       // xPod, Brewers, Tea, Other, All
constexpr int kW = 280;        // button width (the two-word brewer names need it)
constexpr int kH = 48;         // button height (>= kMinTouch is not required: 48 px is a full-width pill)
constexpr int kGap = 8;        // vertical gap
constexpr int kAllGap = 16;    // slightly larger gap before the last row (ALL), same pill style
constexpr int kPadX = 18;      // label inset from the pill ends
constexpr int kCountW = 50;    // right-aligned count column ("999" + gap)
constexpr int kMaxRadius = 200;
// Vertical centre offset of row i from the screen centre.
constexpr int kTotalH = kRows * kH + (kRows - 2) * kGap + kAllGap;
constexpr int y(int i) { return -(kTotalH / 2) + kH / 2 + i * (kH + kGap) + (i == kRows - 1 ? kAllGap - kGap : 0); }
// Category id shown in row i (1 xPod, 2 Omni/brewers, 3 Tea, 4 Other, 0 All).
constexpr int category(int i) { return i == kRows - 1 ? 0 : i + 1; }
// One short label per row, per language (no two-line text).
constexpr const char* kEn[kRows] = {"XPOD", "OMNI BREWER", "TEA", "OTHER BREWERS", "ALL"};
constexpr const char* kKo[kRows] = {"xPod", "\xEC\x98\xB4\xEB\x8B\x88 \xEB\xB8\x8C\xEB\xA3\xA8\xEC\x96\xB4", "Tea",
                                    "\xEA\xB8\xB0\xED\x83\x80 \xEB\xB8\x8C\xEB\xA3\xA8\xEC\x96\xB4",
                                    "\xEC\xA0\x84\xEC\xB2\xB4"};  // 옴니 브루어, 기타 브루어, 전체
}  // namespace catlayout
