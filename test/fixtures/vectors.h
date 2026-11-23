// Protocol test vectors. Provenance labels (PLAN.md §9.1):
//   CAPTURED    — bytes recorded from a real machine / the official app, as quoted by a ref
//   DERIVED     — produced by running xbloom-ble protocol.py (proves we match that implementation only)
//   SYNTHESIZED — written by us from the documented format
// Reference revisions: see test/fixtures/README.md.
#pragma once

// DERIVED (xbloom-ble build_session_start; identical in XBRW ble-protocol.md §D)
#define V_A4            "580101a41f1400000001b900000001000000bdd1"
// DERIVED (build_status_query)
#define V_STATUS_QUERY  "580101561f0c00000001c015"
// DERIVED (build_load_frames, dose 16)
#define V_A6_DOSE16     "580101a61f1800000001000000000000000010000000088c"
// DERIVED (build_load_frames, 110/90)
#define V_A8            "580101a81f14000000010000dc420000b44221a1"
// DERIVED (RECIPES["simple"]: 16 g, grind 62; 35 ml/90/40 s + 115 ml/90/5 s, spiral, rpm 100, 3.0)
#define V_41_SIMPLE     "580101411f1f0000000110235a0200d800641e735a0200fb00001e3e5e25bb"
// DERIVED (RECIPES["over_127ml"]: 18 g, grind 75; 45 ml agit + 235 ml @3.2)
#define V_41_OVER127    "580101411f2300000001142d5c0202e2005a1e7f5b02006c5b0200fb0000204b9c5ec0"
// CAPTURED (xbloom-ble test_commit_start_cancel_frames_match_capture)
#define V_CANCEL        "580101479e0c00000001553e"
// DERIVED with the unified builder
#define V_INFO_REQ      "580101499e0c0000000174b8"

// NEGATIVE fixtures: must be refused by the TX gate. commit is CAPTURED; pause/resume DERIVED.
#define V_NEG_COMMIT    "580101421f0c000000017fcf"
#define V_NEG_PAUSE     "580101469e10000000010100000065db"
#define V_NEG_RESUME    "5801014c9e100000000101000000edcc"
// DERIVED (test_set_mode_pro_byte_exact) — type-2 framing check, also a negative fixture.
#define V_NEG_MODE_PRO  "580102f72c1000000001000000002a90"

// CAPTURED (test_golden_captured_frames)
#define V_ST_ARMED      "580207571f10000000c11f000000ce5e"
#define V_ST_IDLE       "580207571f10000000c1010000002d33"
#define V_ST_AWAIT      "580207571f10000000c11e0000007542"
#define V_ACK_A6        "580207a61f0c000000c12b8f"
#define V_ACK_41        "580207411f0c000000c1ab6a"

// From xbloom-ble test_telemetry.py with the CRC bytes ZEROED by that test: rejection fixtures.
#define V_WATER_256_ZCRC "5802074b9e10000000c100007a480000"
#define V_CUP_22645_ZCRC "580207155010000000c12d7262430000"

// CAPTURED (XBRW ble-protocol.md "more than one frame"): mode event 11518 + water frame packed.
#define V_PACKED_MODE_WATER "580207fe2c10000000c19132785667745802074b9e10000000c100000000fd32"
