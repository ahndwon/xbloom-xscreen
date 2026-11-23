// ble_link.h — NimBLE central for the xBloom Studio (PLAN.md §4.1).
//
// BleLink::send() is the ONLY GATT write call site in the firmware. It overrides the private
// xb::Transport::send, which only xb::TxGate (friend) can call: the Transport reference handed
// to the gate at start-up cannot be used to bypass it. tools/check_forbidden_opcodes.py checks
// that there is exactly one write site and one Transport implementation.
//
// Every notification is queued as one record: [gen u32 LE][arrival ms u32 LE][value bytes].
// `gen` is the connection generation, so records drained after a reconnect can be discarded.
#pragma once
#include <freertos/FreeRTOS.h>
#include <freertos/message_buffer.h>
#include <stdint.h>

#include "xb_txgate.h"

constexpr size_t kRxRecordHeader = 8;

enum class AttachFail : uint8_t { None, NoService, NoCommandChar, NoStatusChar, NoCccd, SubscribeRejected };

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
  uint32_t rxEpoch() const;
  void noteRxDrained(uint32_t epoch) { drainedEpoch_ = epoch; }
  uint32_t generation() const;       // generation of the current (or last) connection
  AttachFail lastAttachFail() const { return attachFail_; }
  xb::Transport& gateTransport() { return *this; }

 private:
  bool send(const uint8_t* data, size_t len, bool requireDrainedRx) override;
  bool attach();
  uint16_t mtu_ = 23;
  uint32_t drainedEpoch_ = 1;  // an odd epoch cannot authorize a state-dependent write
  AttachFail attachFail_ = AttachFail::None;
};
