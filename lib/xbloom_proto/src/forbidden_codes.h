// forbidden_codes.h — the ONLY place in src/ and lib/ where the brew-start / commit,
// pause and resume codes may be written down (PLAN.md §0). They exist here solely so the
// static_assert in xb_allowlist.cpp and the negative native tests can prove they are
// absent from the allowlist. tools/check_forbidden_opcodes.py fails the build if these
// literals appear in any other file under src/ or lib/.
//
// Nothing in this repository builds a frame with these codes.
#pragma once
#include <cstdint>

namespace xb {
namespace forbidden {

constexpr uint16_t COMMIT = 0x1F42;  // 8002  commit: goes straight to grinding (never sent)
constexpr uint16_t PAUSE  = 0x9E46;  // 40518 "start" in xbloom-ble, Pause on hardware (never sent)
constexpr uint16_t RESUME = 0x9E4C;  // 40524 resume: restarts water flow (never sent)
// Tea execute (starts an uploaded tea recipe): XBRW library/machine/Machine.ts brewOnce sends it
// as the tea commit; docs/machine-integration/ble-protocol.md "Tea Recipe Make (Execute)" and the
// 2026-10-16 three-steep capture ("command 4512 executed it"). A start code: never sent.
constexpr uint16_t TEA_EXECUTE = 0x11A0;  // 4512

// Also never sent by the product (not part of v1): FreeSolo, grinder, brewer-enter,
// slot write and mode write.
constexpr uint16_t FREESOLO_A   = 0x1F53;  // 8019
constexpr uint16_t FREESOLO_B   = 0x1F55;  // 8021
constexpr uint16_t FREESOLO_C   = 0x119A;  // 4506
constexpr uint16_t GRINDER      = 0x0DAC;  // 3500
constexpr uint16_t BREWER_ENTER = 0x1F47;  // 8007
constexpr uint16_t SLOT_WRITE   = 0x2CF6;  // 11510
constexpr uint16_t MODE_WRITE   = 0x2CF7;  // 11511

constexpr uint16_t ALL[] = {COMMIT,     PAUSE,      RESUME,  TEA_EXECUTE,  FREESOLO_A,   FREESOLO_B,
                            FREESOLO_C, GRINDER,    BREWER_ENTER, SLOT_WRITE, MODE_WRITE};

}  // namespace forbidden
}  // namespace xb
