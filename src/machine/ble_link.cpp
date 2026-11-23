#include "ble_link.h"

#include <NimBLEDevice.h>
#include <string.h>

namespace {
const NimBLEUUID kService("0000e0ff-3c17-d293-8e48-14fe2e4da212");
const NimBLEUUID kCharCommand("0000ffe1-0000-1000-8000-00805f9b34fb");
const NimBLEUUID kCharStatus("0000ffe2-0000-1000-8000-00805f9b34fb");

MessageBufferHandle_t s_rx = nullptr;
NimBLEClient* s_client = nullptr;
NimBLERemoteCharacteristic* s_cmd = nullptr;
volatile bool s_disconnected = false;
volatile uint32_t s_rxOverflow = 0;
uint16_t s_maxRecord = 514;

// Runs in the NimBLE host task: copy only. No parsing, no LVGL, no blocking (PLAN.md §3).
void onNotify(NimBLERemoteCharacteristic*, uint8_t* data, size_t len, bool) {
  if (!s_rx || !len) return;
  if (len > s_maxRecord) len = s_maxRecord;  // bounded by MTU-3; a cut frame fails its LEN check later
  if (xMessageBufferSend(s_rx, data, len, 0) != len) s_rxOverflow = s_rxOverflow + 1;  // new record lost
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
  NimBLERemoteService* svc = s_client->getService(kService);
  if (!svc) return false;
  s_cmd = svc->getCharacteristic(kCharCommand);
  NimBLERemoteCharacteristic* st = svc->getCharacteristic(kCharStatus);
  if (!s_cmd || !st || !st->canNotify()) return false;
  mtu_ = s_client->getMTU();
  s_maxRecord = mtu_ > 3 ? uint16_t(mtu_ - 3) : 20;
  if (s_maxRecord > 514) s_maxRecord = 514;
  return st->subscribe(true, onNotify, false);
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
  if (!s_client->connect(target, true)) return false;
  if (!attach()) {
    s_client->disconnect();
    return false;
  }
  strlcpy(macOut, target.toString().c_str(), macCap);
  typeOut = target.getType();
  s_disconnected = false;
  return true;
}

bool BleLink::connected() const { return s_client && s_client->isConnected() && s_cmd; }

bool BleLink::takeDisconnected() {
  if (!s_disconnected) return false;
  s_disconnected = false;
  s_cmd = nullptr;
  return true;
}

void BleLink::disconnect() {
  if (s_client && s_client->isConnected()) s_client->disconnect();
  s_cmd = nullptr;
}

int8_t BleLink::rssi() { return connected() ? int8_t(s_client->getRssi()) : 0; }

uint32_t BleLink::rxOverflow() const { return s_rxOverflow; }

// THE single outbound write. Reached only through TxGate (allowlist already enforced).
// Write-without-response: the command characteristic rejects Write Requests (PLAN.md §4.1).
bool BleLink::send(const uint8_t* data, size_t len) {
  if (!connected()) return false;
  return s_cmd->writeValue(data, len, false);
}
