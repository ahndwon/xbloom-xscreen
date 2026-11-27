#include "xb_blob.h"

#include "xb_commands.h"

namespace xb {

int ratioByteCeil(uint32_t totalMl, uint32_t doseG) {
  if (doseG == 0) return -1;
  const uint32_t v = (10u * totalMl + doseG - 1u) / doseG;
  return v > 255u ? -1 : int(v);
}

int ratioByteFor(const Recipe& r) {
  const int ceil10 = ratioByteCeil(totalPourMl(r), r.doseG);
  if (isTea(r)) {
    if (r.ratioDisplayX10) return r.ratioDisplayX10 > 255 ? 255 : r.ratioDisplayX10;
    if (r.doseG == 0) return -1;
    return ceil10 < 0 ? 255 : ceil10;
  }
  if (ceil10 < 0 && r.doseG && !r.grinderOn) return 255;  // no grinding: saturate like XBRW
  return ceil10;
}

void teaSteepBytes(uint32_t seconds, uint8_t out[2]) {
  out[0] = uint8_t((0u - (seconds % 60u)) & 0xFFu);
  out[1] = uint8_t(((seconds / 60u) * 32u) & 0xFFu);
}

size_t segmentBytesFor(const Pour* pours, size_t n) {
  size_t bytes = 0;
  for (size_t i = 0; i < n; ++i) {
    uint32_t ml = pours[i].ml;
    while (ml > 127) {
      bytes += 4;
      ml -= 127;
    }
    bytes += 8;
  }
  return bytes;
}

BlobErr encodeBlob(const Recipe& r, uint8_t* out, size_t cap, size_t& len) {
  len = 0;
  if (r.pourCount == 0 || r.pourCount > kMaxPours) return BlobErr::NoPours;
  const size_t seg = segmentBytesFor(r.pours, r.pourCount);
  if (seg > kMaxBlobSegmentBytes) return BlobErr::TooLong;
  const int ratio = ratioByteFor(r);
  if (ratio < 0) return BlobErr::Ratio;
  if (cap < seg + 3) return BlobErr::Capacity;
  size_t o = 0;
  out[o++] = uint8_t(seg);
  for (size_t i = 0; i < r.pourCount; ++i) {
    const Pour& p = r.pours[i];
    uint32_t ml = p.ml;
    while (ml > 127) {
      out[o++] = 127;
      out[o++] = p.tempC;
      out[o++] = p.pattern;
      out[o++] = p.vib;
      ml -= 127;
    }
    out[o++] = uint8_t(ml);
    out[o++] = p.tempC;
    out[o++] = p.pattern;
    out[o++] = p.vib;
    out[o++] = uint8_t((256 - p.pauseS) & 0xFF);
    out[o++] = 0x00;
    out[o++] = (i == 0 && r.grinderOn) ? r.rpm : 0;  // grinder speed: first pour only
    out[o++] = p.flow10;
  }
  out[o++] = r.grinderOn ? r.grind : kGrindOffWire;
  out[o++] = uint8_t(ratio);
  len = o;
  return BlobErr::Ok;
}

size_t LoadFrames::maxLen() const {
  size_t m = 0;
  for (const auto& f : frames)
    if (f.len > m) m = f.len;
  return m;
}

BlobErr encodeTeaBlob(const Recipe& r, uint8_t* out, size_t cap, size_t& len) {
  len = 0;
  if (r.pourCount == 0 || r.pourCount > kMaxPours) return BlobErr::NoPours;
  const size_t seg = segmentBytesFor(r.pours, r.pourCount);
  if (seg > kMaxBlobSegmentBytes) return BlobErr::TooLong;
  const int ratio = ratioByteFor(r);
  if (ratio < 0) return BlobErr::Ratio;
  if (cap < seg + 3) return BlobErr::Capacity;
  size_t o = 0;
  out[o++] = uint8_t(seg);
  for (size_t i = 0; i < r.pourCount; ++i) {
    const Pour& p = r.pours[i];
    uint32_t ml = p.ml;
    while (ml > 127) {
      out[o++] = 127;
      out[o++] = p.tempC;
      out[o++] = p.pattern;
      out[o++] = p.vib;
      ml -= 127;
    }
    uint8_t steep[2];
    teaSteepBytes(p.pauseS, steep);
    out[o++] = uint8_t(ml);
    out[o++] = p.tempC;
    out[o++] = p.pattern;
    out[o++] = p.vib;
    out[o++] = steep[0];
    out[o++] = steep[1];
    out[o++] = i == 0 ? kTeaFirstPourByte : 0;
    out[o++] = p.flow10;
  }
  out[o++] = kGrindOffWire;
  out[o++] = uint8_t(ratio);
  len = o;
  return BlobErr::Ok;
}

BlobErr buildLoadFrames(const Recipe& r, LoadFrames& out) {
  uint8_t blob[kMaxBlobSegmentBytes + 3];
  size_t n = 0;
  if (isTea(r)) {
    const BlobErr e = encodeTeaBlob(r, blob, sizeof blob, n);
    if (e != BlobErr::Ok) return e;
    buildHandshake(out.frames[0]);
    buildBypassDose(out.frames[1], r.doseG);  // "Tea sends no bypass at all" (XBRW brewOnce)
    out.frames[2].len = 0;                     // no cup frame for tea: skipped by the load FSM
    buildTeaUpload(out.frames[3], blob, n);
    return BlobErr::Ok;
  }
  const BlobErr e = encodeBlob(r, blob, sizeof blob, n);
  if (e != BlobErr::Ok) return e;
  buildHandshake(out.frames[0]);
  // the bypass travels only when it is part of what is sent (not on the "brew without bypass"
  // acknowledgement path of XB_ALLOW_BYPASS_ACK builds)
  const bool bypass = r.bypassMl > 0 && !r.needsBypassAck;
  buildBypassDose(out.frames[1], r.doseG, bypass ? r.bypassMl : 0, bypass ? r.bypassTempC : 0);
  buildSetCup(out.frames[2]);
  buildPours(out.frames[3], r.grinderOn, blob, n);
  return BlobErr::Ok;
}

}  // namespace xb
