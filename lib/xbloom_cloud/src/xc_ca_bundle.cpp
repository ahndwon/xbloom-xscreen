#include "xc_ca_bundle.h"

#include <algorithm>
#include <cstring>

namespace xc {
namespace {
constexpr size_t kDateSize = 7;
constexpr size_t kValiditySize = 2 * kDateSize;
constexpr size_t kEntryHeaderSize = 4;

uint16_t read16(const uint8_t* p) { return uint16_t(p[0]) << 8 | p[1]; }

CertTime readDate(const uint8_t* p) {
  return {read16(p), p[2], p[3], p[4], p[5], p[6]};
}
}  // namespace

CaBundle::CaBundle(const uint8_t* data, size_t size) : data_(data) {
  if (!data || size < 2) return;
  count_ = read16(data);
  if (!count_ || count_ > (size - 2) / (kEntryHeaderSize + kValiditySize)) return;
  const size_t limit = size - size_t(count_) * kValiditySize;
  size_t off = 2;
  const uint8_t* previous = nullptr;
  size_t previousSize = 0;
  for (uint16_t i = 0; i < count_; ++i) {
    if (limit - off < kEntryHeaderSize) return;
    const size_t nameSize = read16(data + off);
    const size_t keySize = read16(data + off + 2);
    off += kEntryHeaderSize;
    if (!nameSize || !keySize || nameSize + keySize > limit - off) return;
    if (previous) {
      const int cmp = std::memcmp(previous, data + off, std::min(previousSize, nameSize));
      if (cmp > 0 || (cmp == 0 && previousSize >= nameSize)) return;
    }
    previous = data + off;
    previousSize = nameSize;
    off += nameSize + keySize;
  }
  if (off == limit) trustSize_ = off;
}

bool CaBundle::validityForIssuer(const uint8_t* issuer, size_t size, CertValidity& out) const {
  if (!trustSize_ || !issuer || !size) return false;
  size_t off = 2;
  for (uint16_t i = 0; i < count_; ++i) {
    const size_t nameSize = read16(data_ + off);
    const size_t keySize = read16(data_ + off + 2);
    off += kEntryHeaderSize;
    if (size == nameSize && std::memcmp(data_ + off, issuer, size) == 0) {
      const uint8_t* dates = data_ + trustSize_ + size_t(i) * kValiditySize;
      out = {readDate(dates), readDate(dates + kDateSize)};
      return true;
    }
    off += nameSize + keySize;
  }
  return false;
}
bool CaBundle::anchorForSubjectKey(const uint8_t* subject, size_t subjectSize, const uint8_t* spki,
                                   size_t spkiSize, CertValidity& out) const {
  if (!trustSize_ || !subject || !subjectSize || !spki || !spkiSize) return false;
  size_t off = 2;
  for (uint16_t i = 0; i < count_; ++i) {
    const size_t nameSize = read16(data_ + off);
    const size_t keySize = read16(data_ + off + 2);
    off += kEntryHeaderSize;
    if (subjectSize == nameSize && std::memcmp(data_ + off, subject, subjectSize) == 0) {
      if (spkiSize != keySize || std::memcmp(data_ + off + nameSize, spki, spkiSize) != 0) return false;
      const uint8_t* dates = data_ + trustSize_ + size_t(i) * kValiditySize;
      out = {readDate(dates), readDate(dates + kDateSize)};
      return true;
    }
    off += nameSize + keySize;
  }
  return false;
}
}  // namespace xc
