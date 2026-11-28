// SPDX-License-Identifier: MIT
#pragma once
#include "pins.h"

namespace otaflash {

// Both OTA implementations call the SDK partition APIs on the Net task.
class Scope {
 public:
#ifdef XB_BOARD_TRGB21
  Scope();
  ~Scope();
  Scope(const Scope&) = delete;
  Scope& operator=(const Scope&) = delete;
#endif
};

}  // namespace otaflash
