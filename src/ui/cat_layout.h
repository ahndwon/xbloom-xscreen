// cat_layout.h — geometry of the recipe category screen on the ROUND 480x480 panel. Shared with
// the native test (test_native_font_chain) that checks every button corner stays inside a 200 px
// radius of the centre, rows never overlap, and each label + count fits on one line.
#pragma once

namespace catlayout {
constexpr int kRows = 5;       // xPod, Brewers, Tea, Other, All
constexpr int kW = 240;        // button width
constexpr int kH = 52;         // button height (>= kMinTouch is not required: 52 px is a full-width pill)
constexpr int kGap = 10;       // vertical gap
constexpr int kPadX = 22;      // label inset from the pill ends
constexpr int kCountW = 50;    // right-aligned count column ("999" + gap)
constexpr int kMaxRadius = 200;
// Vertical centre offset of row i from the screen centre.
constexpr int y(int i) { return -((kRows * kH + (kRows - 1) * kGap) / 2) + kH / 2 + i * (kH + kGap); }
// Category id shown in row i (1 xPod, 2 Omni/brewers, 3 Tea, 4 Other, 0 All).
constexpr int category(int i) { return i == kRows - 1 ? 0 : i + 1; }
// One short label per row, per language (no two-line text).
constexpr const char* kEn[kRows] = {"XPOD", "BREWERS", "TEA", "OTHER", "ALL"};
constexpr const char* kKo[kRows] = {"xPod", "\xEB\xB8\x8C\xEB\xA3\xA8\xEC\x96\xB4", "Tea", "\xEA\xB8\xB0\xED\x83\x80",
                                    "\xEC\xA0\x84\xEC\xB2\xB4"};  // 브루어, 기타, 전체
}  // namespace catlayout
