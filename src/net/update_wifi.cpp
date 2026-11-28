#include "wifi_mgr.h"

#include <atomic>
#include <esp_phy_init.h>
#include <esp_wifi.h>

namespace {
std::atomic<bool> s_volatileInit{false};
}

extern "C" esp_err_t __real_esp_wifi_init(const wifi_init_config_t* config);

// Arduino applies WiFi.persistent(false) after esp_wifi_init. Suppress driver NVS
// during init as well for a release check, with the original config for every other caller.
extern "C" esp_err_t __wrap_esp_wifi_init(const wifi_init_config_t* config) {
  if (!s_volatileInit.load() || !config) return __real_esp_wifi_init(config);
  auto ram = *config;
  ram.nvs_enable = 0;
  return __real_esp_wifi_init(&ram);
}

namespace wifi {

bool phyReadyForUpdate() { return esp_phy_is_initialized(); }

bool staConnectForUpdate(uint32_t timeoutMs, bool (*cancelled)()) {
  // The first PHY calibration can write calibration data to NVS. Normal BLE /
  // Wi-Fi boot work brings up the PHY, and OTA must never be its first caller.
  if (!phyReadyForUpdate()) return false;
  s_volatileInit.store(true);
  const bool connected = staConnect(timeoutMs, cancelled);
  s_volatileInit.store(false);
  return connected;
}

}  // namespace wifi
