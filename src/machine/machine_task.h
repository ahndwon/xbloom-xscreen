// machine_task.h — Machine task (core 1, prio 3): BLE link, session FSM, pacing, brew tracker.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace machine {

void start();

struct TxLogEntry {
  uint32_t ms;
  uint16_t code;
  uint8_t len;
  uint8_t result;  // xb::TxResult
};
// Outbound-write log (PLAN.md §0 M3 gate): copies up to n newest entries, returns count.
size_t txLog(TxLogEntry* out, size_t n);

struct RxLogEntry {
  uint32_t ms;
  uint16_t code;
  uint8_t len;
  uint8_t bytes[16];  // info frames are stored with the serial bytes masked
};
size_t rxLog(RxLogEntry* out, size_t n);

}  // namespace machine
