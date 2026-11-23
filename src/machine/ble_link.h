// ble_link.h — NimBLE central for the xBloom Studio (PLAN.md §4.1).
//
// BleLink::send() is the ONLY call site of NimBLE writeValue in the firmware, and it is private:
// the only way to reach it is the xb::Transport reference handed to the TxGate once at start-up
// (machine_task.cpp). tools/check_forbidden_opcodes.py verifies there is exactly one writeValue.
#pragma once
#include <freertos/FreeRTOS.h>
#include <freertos/message_buffer.h>
#include <stdint.h>

#include "xb_txgate.h"

class BleLink : private xb::Transport {
 public:
  bool begin(MessageBufferHandle_t rx);
  // Blocking (<= ~12 s): direct connect to a remembered address, else scan for XBLOOM* / service UUID.
  bool connect(const char* rememberedMac, uint8_t addrType, char* macOut, size_t macCap, uint8_t& typeOut,
               bool& found);
  bool connected() const;
  bool takeDisconnected();   // true once after the link dropped
  void disconnect();
  void restartStack();       // NimBLEDevice::deinit / init (after repeated failures)
  uint16_t mtu() const { return mtu_; }
  int8_t rssi();
  uint32_t rxOverflow() const;
  xb::Transport& gateTransport() { return *this; }

 private:
  bool send(const uint8_t* data, size_t len) override;
  bool attach();
  uint16_t mtu_ = 23;
};
