// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace otaflash {

constexpr size_t kProgramChunk = 1024;

// Each program operation consumes a fresh VSYNC. The panel realigns its DMA at
// every edge, including the next edge after the final program or erase.
template <class Result, class WaitForVsync, class Write>
Result program(size_t offset, const void* data, size_t size, Result ok, Result timeout,
               WaitForVsync waitForVsync, Write write) {
  auto bytes = static_cast<const uint8_t*>(data);
  while (size) {
    const size_t chunk = size < kProgramChunk ? size : kProgramChunk;
    if (!waitForVsync()) return timeout;
    const Result result = write(offset, bytes, chunk);
    if (result != ok) return result;
    offset += chunk;
    bytes += chunk;
    size -= chunk;
  }
  return ok;
}

// Network reads can return short TLS fragments. Collect a full storage batch
// so those fragments don't each consume a frame and trigger an OTA erase.
template <class Reader>
int readBatch(Reader& reader, uint8_t* out, size_t capacity) {
  size_t used = 0;
  while (used < capacity) {
    const int got = reader.read(out + used, capacity - used);
    if (got < 0) return got;
    if (!got) break;
    used += size_t(got);
  }
  return int(used);
}

}  // namespace otaflash
