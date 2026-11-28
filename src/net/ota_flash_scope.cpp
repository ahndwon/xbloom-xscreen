// SPDX-License-Identifier: MIT
#include "ota_flash_scope.h"

#ifdef XB_BOARD_TRGB21
#include <atomic>
#include <esp_partition.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "ota_flash_pacing.h"
#include "st7701_rgb.h"

namespace {
std::atomic<TaskHandle_t> s_writer{nullptr};

bool shouldPace(const esp_partition_t* part) {
  if (!part) return false;
  if (part->type != ESP_PARTITION_TYPE_APP &&
      (part->type != ESP_PARTITION_TYPE_DATA ||
       (part->subtype != ESP_PARTITION_SUBTYPE_DATA_OTA &&
        part->subtype != ESP_PARTITION_SUBTYPE_DATA_SPIFFS &&
        part->subtype != ESP_PARTITION_SUBTYPE_DATA_FAT))) return false;
  const auto task = s_writer.load(std::memory_order_relaxed);
  return task && task == xTaskGetCurrentTaskHandle() && hal::St7701Rgb::vsyncAvailable();
}
}  // namespace

otaflash::Scope::Scope() {
  s_writer.store(xTaskGetCurrentTaskHandle(), std::memory_order_relaxed);
}

otaflash::Scope::~Scope() {
  s_writer.store(nullptr, std::memory_order_relaxed);
}

// Hook the shared SDK calls so ArduinoOTA's sector buffers and esp_ota_write's
// implicit erases are paced too. Keep the original partition validation and
// leave flash operations on other tasks alone.
extern "C" esp_err_t __real_esp_partition_write(const esp_partition_t*, size_t, const void*, size_t);
extern "C" esp_err_t __real_esp_partition_erase_range(const esp_partition_t*, size_t, size_t);

extern "C" esp_err_t __wrap_esp_partition_write(const esp_partition_t* part, size_t offset,
                                                 const void* data, size_t size) {
  if (!shouldPace(part) || !size || offset > part->size || size > part->size - offset ||
      (part->encrypted && ((offset | size) % 16))) {
    return __real_esp_partition_write(part, offset, data, size);
  }
  return otaflash::program(offset, data, size, ESP_OK, ESP_ERR_TIMEOUT, hal::St7701Rgb::waitForVsync,
                           [part](size_t at, const void* bytes, size_t count) {
                             return __real_esp_partition_write(part, at, bytes, count);
                           });
}

extern "C" esp_err_t __wrap_esp_partition_erase_range(const esp_partition_t* part, size_t offset,
                                                       size_t size) {
  // A sector or block erase can outlast vertical blank. It still starts at
  // VSYNC, and the IRAM handler keeps rearming the scanout while it runs.
  if (shouldPace(part) && size && !hal::St7701Rgb::waitForVsync()) return ESP_ERR_TIMEOUT;
  return __real_esp_partition_erase_range(part, offset, size);
}
#endif
