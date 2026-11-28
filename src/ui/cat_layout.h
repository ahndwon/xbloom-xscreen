// cat_layout.h — geometry of the recipe category screen on the ROUND 480x480 panel: a 3x2 grid of
// rounded tiles (xPod, Omni brewer / Tea, Other brewers / Favorites, All), all the same size.
// Shared with the native test (test_native_font_chain) that checks every tile's rounded-rect
// farthest point stays within kMaxRadius of the centre (inside the flush rim, r 236..240), tiles
// never overlap, the left column clears the shared back chevron's tap box (x 6..61, y 196..283),
// and each name (<= 2 lines, words never split) + count fits its tile.
#pragma once
#include <stdint.h>

namespace catlayout {
constexpr int kRows = 6;         // tiles: xPod, Omni brewer, Tea, Other brewers, Favorites, All (child order)
constexpr int kW = 150;          // tile width
constexpr int kH = 104;          // tile height: a two-line name stays clear below the count
constexpr int kGap = 16;         // between tiles, both directions
constexpr int kRadius = 34;      // generous rounding: the look, and it keeps corners off the edge
constexpr int kPadX = 16, kPadY = 12;  // name / count inset from the tile edge
constexpr int kCountW = 50;      // the count ("999") sits top-right
constexpr int kMaxRadius = 220;  // farthest tile point from the centre (rim inner edge is 236)
constexpr int kTotalH = 3 * kH + 2 * kGap;
constexpr int kFavorites = 5;    // category id of the favorites tile (XS-8); not a cupType category
// The favorites tile leads with a large dot star (the detail / list star at pitch 4: 36 px) at the
// top-left, where the name column starts; the count stays top-right, the name bottom-left.
constexpr int kStarPitch = 4, kStarSize = 9 * kStarPitch;
constexpr int kStarX = kPadX, kStarY = kPadY;
constexpr uintptr_t kStarTag = 0xFA72;  // lv_obj user_data of the tile's star (the native test finds it)
// Tile i: centre offset from the screen centre, and width. Row-major: 0 1 / 2 3 / 4 5.
constexpr int w(int) { return kW; }
constexpr int x(int i) { return (i % 2 == 0 ? -1 : 1) * (kGap / 2 + kW / 2); }
constexpr int y(int i) { return -(kTotalH / 2) + kH / 2 + (i / 2) * (kH + kGap); }
constexpr int nameW(int i) { return w(i) - 2 * kPadX; }
// Category id shown on tile i (1 xPod, 2 Omni/brewers, 3 Tea, 4 Other, 5 Favorites, 0 All).
constexpr int category(int i) { return i == kRows - 1 ? 0 : i + 1; }
// One label per tile, per language; two-word names wrap to two lines on the small tiles.
constexpr const char* kEn[kRows] = {"XPOD", "OMNI BREWER", "TEA", "OTHER BREWERS", "STARRED", "ALL"};
constexpr const char* kKo[kRows] = {"xPod", "\xEC\x98\xB4\xEB\x8B\x88 \xEB\xB8\x8C\xEB\xA3\xA8\xEC\x96\xB4", "Tea",
                                    "\xEA\xB8\xB0\xED\x83\x80 \xEB\xB8\x8C\xEB\xA3\xA8\xEC\x96\xB4",
                                    "\xEC\xA6\x90\xEA\xB2\xA8\xEC\xB0\xBE\xEA\xB8\xB0",
                                    "\xEC\xA0\x84\xEC\xB2\xB4"};  // 옴니 브루어, 기타 브루어, 즐겨찾기, 전체
}  // namespace catlayout
