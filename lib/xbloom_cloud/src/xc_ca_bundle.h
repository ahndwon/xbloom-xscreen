#pragma once

#include <cstddef>
#include <cstdint>

#include "xc_forms.h"

namespace xc {

struct CertValidity {
  CertTime from;
  CertTime to;
};

// Compact ESP-IDF trust bundle with a date record for each entry, in bundle order.
class CaBundle {
 public:
  CaBundle(const uint8_t* data, size_t size);

  // Size of the Arduino-ESP32 bundle prefix, or zero for malformed bundles.
  size_t trustSize() const { return trustSize_; }
  bool validityForIssuer(const uint8_t* issuer, size_t size, CertValidity& out) const;

 private:
  const uint8_t* data_;
  size_t trustSize_ = 0;
  uint16_t count_ = 0;
};

}  // namespace xc
