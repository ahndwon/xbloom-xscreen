#include "ble_link.h"

#include <NimBLEDevice.h>
#include <string.h>

#include <atomic>

namespace {
const NimBLEUUID kService("0000e0ff-3c17-d293-8e48-14fe2e4da212");
const NimBLEUUID kCharCommand("0000ffe1-0000-1000-8000-00805f9b34fb");
const NimBLEUUID kCharStatus("0000ffe2-0000-1000-8000-00805f9b34fb");

MessageBufferHandle_t s_rx = nullptr;
NimBLEClient* s_client = nullptr;
NimBLERemoteCharacteristic* s_cmd = nullptr;
std::atomic<bool> s_disconnected{false};
std::atomic<uint32_t> s_rxOverflow{0};
std::atomic<uint32_t> s_rxEpoch{0};
std::atomic<uint32_t> s_gen{0};
std::atomic<uint16_t> s_maxRecord{514};
uint8_t s_rec[514 + kRxRecordHeader];  // used only from the NimBLE host task

// Runs in the NimBLE host task: copy only. No parsing, no LVGL, no blocking (PLAN.md §3).
void onNotify(NimBLERemoteCharacteristic*, uint8_t* data, size_t len, bool) {
  if (!s_rx || !len) return;
  ++s_rxEpoch;  // odd until the record, or its loss, has been published
  if (len > s_maxRecord) {
    ++s_rxOverflow;
    ++s_rxEpoch;
    return;
  }
  const uint32_t g = s_gen, ms = millis();
  for (int i = 0; i < 4; ++i) {
    s_rec[i] = uint8_t(g >> (8 * i));
    s_rec[4 + i] = uint8_t(ms >> (8 * i));
  }
  memcpy(s_rec + kRxRecordHeader, data, len);
  const size_t n = len + kRxRecordHeader;
  if (xMessageBufferSend(s_rx, s_rec, n, 0) != n) ++s_rxOverflow;  // new record lost
  ++s_rxEpoch;
}

class ClientCb : public NimBLEClientCallbacks {
  void onDisconnect(NimBLEClient*) override { s_disconnected = true; }
};
ClientCb s_cb;
}  // namespace

bool BleLink::begin(MessageBufferHandle_t rx) {
  s_rx = rx;
  NimBLEDevice::init("");
  NimBLEDevice::setMTU(517);
  NimBLEDevice::setPower(ESP_PWR_LVL_P9);
  return true;
}

void BleLink::restartStack() {
  disconnect();
  NimBLEDevice::deinit(true);
  s_client = nullptr;
  s_cmd = nullptr;
  delay(200);
  NimBLEDevice::init("");
  NimBLEDevice::setMTU(517);
}

bool BleLink::attach() {
  auto fail = [&](AttachFail f) {
    attachFail_ = f;
    return false;
  };
  NimBLERemoteService* svc = s_client->getService(kService);
  if (!svc) return fail(AttachFail::NoService);
  NimBLERemoteCharacteristic* cmd = svc->getCharacteristic(kCharCommand);
  NimBLERemoteCharacteristic* st = svc->getCharacteristic(kCharStatus);
  // FFE1 must accept write-without-response (the only write form we use, PLAN.md §4.1).
  if (!cmd || !cmd->canWriteNoResponse()) return fail(AttachFail::NoCommandChar);
  if (!st || !st->canNotify()) return fail(AttachFail::NoStatusChar);
  // NimBLE 1.4.3 subscribe() returns true when the CCCD is missing: require it explicitly.
  if (!st->getDescriptor(NimBLEUUID(uint16_t(0x2902)))) return fail(AttachFail::NoCccd);
  mtu_ = s_client->getMTU();
  s_maxRecord = mtu_ > 3 ? uint16_t(mtu_ - 3) : 20;
  if (s_maxRecord > 514) s_maxRecord = 514;
  // Acknowledged CCCD write (write request): a rejected subscription fails the connect.
  if (!st->subscribe(true, onNotify, true)) return fail(AttachFail::SubscribeRejected);
  s_cmd = cmd;
  attachFail_ = AttachFail::None;
  return true;
}

bool BleLink::connect(const char* rememberedMac, uint8_t addrType, char* macOut, size_t macCap, uint8_t& typeOut,
                      bool& found) {
  found = false;
  if (!s_client) {
    s_client = NimBLEDevice::createClient();
    s_client->setClientCallbacks(&s_cb, false);
    s_client->setConnectTimeout(8);
  }
  s_disconnected = false;
  NimBLEAddress target;
  bool haveTarget = false;
  if (rememberedMac && rememberedMac[0]) {
    target = NimBLEAddress(std::string(rememberedMac), addrType);
    haveTarget = true;
  } else {
    NimBLEScan* scan = NimBLEDevice::getScan();
    scan->setActiveScan(true);
    scan->setInterval(100);
    scan->setWindow(60);
    NimBLEScanResults res = scan->start(4, false);
    for (int i = 0; i < res.getCount(); ++i) {
      NimBLEAdvertisedDevice d = res.getDevice(i);
      const std::string name = d.getName();
      if (name.rfind("XBLOOM", 0) == 0 || d.isAdvertisingService(kService)) {
        target = d.getAddress();
        haveTarget = true;
        break;
      }
    }
    scan->clearResults();
  }
  if (!haveTarget) return false;
  found = true;
  attachFail_ = AttachFail::None;
  ++s_gen;  // new generation before any notification of this connection can arrive
  drainedEpoch_ = 1;
  if (!s_client->connect(target, true)) return false;
  if (!attach()) {
    s_client->disconnect();
    return false;
  }
  strlcpy(macOut, target.toString().c_str(), macCap);
  typeOut = target.getType();
  return s_client->isConnected();
}

bool BleLink::connected() const { return s_client && s_client->isConnected() && s_cmd; }

bool BleLink::takeDisconnected() {
  if (!s_disconnected.exchange(false)) return false;
  s_cmd = nullptr;
  return true;
}

void BleLink::disconnect() {
  if (s_client && s_client->isConnected()) s_client->disconnect();
  s_cmd = nullptr;
}

int8_t BleLink::rssi() { return connected() ? int8_t(s_client->getRssi()) : 0; }

uint32_t BleLink::rxOverflow() const { return s_rxOverflow; }

uint32_t BleLink::rxEpoch() const { return s_rxEpoch; }

uint32_t BleLink::generation() const { return s_gen; }

// THE single outbound write. Reached only through TxGate (allowlist already enforced).
// Write-without-response: the command characteristic rejects Write Requests (PLAN.md §4.1).
bool BleLink::send(const uint8_t* data, size_t len, bool requireDrainedRx) {
  if (!connected()) return false;
  if (requireDrainedRx && ((drainedEpoch_ & 1) || drainedEpoch_ != rxEpoch())) return false;
  return s_cmd->writeValue(data, len, false);
}
