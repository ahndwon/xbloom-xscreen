// xb_commands.h — builders for the complete product command set (PLAN.md §4.3).
// There is deliberately no builder for commit, pause, resume, slot or mode writes.
#pragma once
#include "xb_frame.h"

namespace xb {

void buildHandshake(TxFrame& f);     // 8100: body B9 00 00 00 01 00 00 00
void buildStatusQuery(TxFrame& f);   // 8022: no body
void buildInfoRequest(TxFrame& f);   // 40521: no body
// 8102: f32 bypassVol, f32 bypassTemp, u32 dose. Product builds always pass bypass = 0.
// 8102: [f32 bypass volume ml][f32 bypass temperature C x 10][u32 dose g]; bypass 0, 0 = none.
// Hardware-observed: XBRW frame log 2026-09-10 (docs/superpowers/specs/
// 2026-09-10-brew-bypass-display-design.md, "What the frame log established") decoded the arming
// frame as floats 5.0 ml and 850 -> 85 C, and the machine fired the bypass (event 40520). Same
// layout: XBRW library/machine/protocol.ts buildBypassDose + bypassTempValue("scaled"); HomoLand
// xbloom-studio-brew build_a6 (tests: bypass_temp_c 20 -> 200.0, 98 -> 980.0).
void buildBypassDose(TxFrame& f, uint32_t doseG, uint16_t bypassMl = 0, uint8_t bypassTempC = 0);
// 8104: f32 a, f32 b — compile-time constant (110, 90), PLAN.md §4.9 C3.
void buildSetCup(TxFrame& f);
void buildPours(TxFrame& f, bool grinderOn, const uint8_t* blob, size_t n);
// 4513 tea recipe upload with the tea blob (xb_blob.h encodeTeaBlob). Upload only.
void buildTeaUpload(TxFrame& f, const uint8_t* blob, size_t n);
// 40519 cancel. Primary: the app-captured 12-byte frame (no body). Alternate (single retry):
// 16-byte form with a u32 1 body.
void buildCancel(TxFrame& f);
void buildCancelAlt(TxFrame& f);

constexpr float kCupA = 110.0f;
constexpr float kCupB = 90.0f;

}  // namespace xb
