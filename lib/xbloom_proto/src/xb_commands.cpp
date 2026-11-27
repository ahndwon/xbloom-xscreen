#include "xb_commands.h"

#include "xb_codes.h"

namespace xb {

void buildHandshake(TxFrame& f) {
  static const uint8_t body[] = {0xB9, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00};
  buildFrame(CMD_HANDSHAKE, 1, body, sizeof body, f);
}

void buildStatusQuery(TxFrame& f) { buildFrame(CMD_STATUS_QUERY, 1, nullptr, 0, f); }

void buildInfoRequest(TxFrame& f) { buildFrame(CMD_INFO_REQUEST, 1, nullptr, 0, f); }

void buildBypassDose(TxFrame& f, uint32_t doseG, uint16_t bypassMl, uint8_t bypassTempC) {
  uint8_t body[12];
  const bool on = bypassMl > 0;  // no bypass: both 0 (the captured no-bypass form, unchanged)
  wrF32(body, on ? float(bypassMl) : 0.0f);                 // bypass volume, ml
  wrF32(body + 4, on ? float(bypassTempC) * 10.0f : 0.0f);  // bypass temperature, C x 10
  wrU32(body + 8, doseG);
  buildFrame(CMD_BYPASS_DOSE, 1, body, sizeof body, f);
}

void buildSetCup(TxFrame& f) {
  uint8_t body[8];
  wrF32(body, kCupA);
  wrF32(body + 4, kCupB);
  buildFrame(CMD_SET_CUP, 1, body, sizeof body, f);
}

void buildPours(TxFrame& f, bool grinderOn, const uint8_t* blob, size_t n) {
  buildFrame(grinderOn ? CMD_POURS_GRIND : CMD_POURS_NO_GRIND, 1, blob, n, f);
}

void buildTeaUpload(TxFrame& f, const uint8_t* blob, size_t n) { buildFrame(CMD_TEA_UPLOAD, 1, blob, n, f); }

void buildCancel(TxFrame& f) { buildFrame(CMD_CANCEL, 1, nullptr, 0, f); }

void buildCancelAlt(TxFrame& f) {
  uint8_t body[4];
  wrU32(body, 1);
  buildFrame(CMD_CANCEL, 1, body, sizeof body, f);
}

}  // namespace xb
