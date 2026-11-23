#include "co5300.h"

#include <Arduino.h>
#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <esp_heap_caps.h>
#include <string.h>

#include "pins.h"

namespace hal {

namespace {
spi_device_handle_t s_dev = nullptr;
// Bounce buffer in internal DMA memory: LVGL renders into PSRAM, the SPI DMA reads from here.
constexpr size_t kBounceBytes = 16384;
constexpr size_t kHalf = kBounceBytes / 2;  // two halves: fill one while the other is sent
uint8_t* s_bounce = nullptr;

inline void csLow() { gpio_set_level((gpio_num_t)XB_PIN_LCD_CS, 0); }
inline void csHigh() { gpio_set_level((gpio_num_t)XB_PIN_LCD_CS, 1); }
}  // namespace

bool Co5300::begin() {
  pinMode(XB_PIN_LCD_EN, OUTPUT);
  digitalWrite(XB_PIN_LCD_EN, HIGH);  // LCD_EN before anything else (PLAN.md §1)
  pinMode(XB_PIN_LCD_CS, OUTPUT);
  digitalWrite(XB_PIN_LCD_CS, HIGH);
  pinMode(XB_PIN_LCD_RST, OUTPUT);
  digitalWrite(XB_PIN_LCD_RST, HIGH);
  delay(10);
  digitalWrite(XB_PIN_LCD_RST, LOW);
  delay(20);
  digitalWrite(XB_PIN_LCD_RST, HIGH);
  delay(200);  // reset recovery

  s_bounce = static_cast<uint8_t*>(heap_caps_malloc(kBounceBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  if (!s_bounce) return false;

  spi_bus_config_t bus = {};
  bus.mosi_io_num = XB_PIN_LCD_SDIO0;
  bus.miso_io_num = XB_PIN_LCD_SDIO1;
  bus.sclk_io_num = XB_PIN_LCD_SCLK;
  bus.quadwp_io_num = XB_PIN_LCD_SDIO2;
  bus.quadhd_io_num = XB_PIN_LCD_SDIO3;
  bus.max_transfer_sz = kHalf + 16;
  bus.flags = SPICOMMON_BUSFLAG_MASTER | SPICOMMON_BUSFLAG_QUAD;
  if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return false;

  spi_device_interface_config_t dev = {};
  dev.command_bits = 8;
  dev.address_bits = 24;
  dev.mode = 0;
  dev.clock_speed_hz = XB_QSPI_HZ;
  dev.spics_io_num = -1;  // CS by hand
  dev.flags = SPI_DEVICE_HALFDUPLEX;
  dev.queue_size = 2;
  if (spi_bus_add_device(SPI2_HOST, &dev, &s_dev) != ESP_OK) return false;

  // Init sequence (register values from the LilyGO H0175Y003AM example; PLAN.md §1).
  writeReg(0x11, nullptr, 0);  // sleep out
  delay(120);
  writeReg1(0xFE, 0x00);       // command page 0
  writeReg1(0xC4, 0x80);       // SPI mode control
  writeReg1(0x3A, 0x55);       // 16 bit/pixel
  writeReg1(0x53, 0x20);       // CTRL display 1: brightness control on
  writeReg1(0x63, 0xFF);       // HBM brightness
  writeReg1(0x51, 0x00);       // start dark; the UI ramps brightness
  writeReg(0x29, nullptr, 0);  // display on
  delay(20);
  ok_ = true;
  return true;
}

void Co5300::writeReg(uint8_t reg, const uint8_t* data, size_t n) {
  uint8_t tmp[8];
  if (n > sizeof tmp) n = sizeof tmp;
  if (n) memcpy(tmp, data, n);  // small, internal: DMA-safe via the driver's own path
  spi_transaction_t t = {};
  t.cmd = 0x02;
  t.addr = uint32_t(reg) << 8;
  t.length = n * 8;
  t.tx_buffer = n ? tmp : nullptr;
  csLow();
  spi_device_polling_transmit(s_dev, &t);
  csHigh();
}

void Co5300::setWindow(int x1, int y1, int x2, int y2) {
  x1 += XB_LCD_COL_OFFSET;
  x2 += XB_LCD_COL_OFFSET;
  y1 += XB_LCD_ROW_OFFSET;
  y2 += XB_LCD_ROW_OFFSET;
  const uint8_t c[4] = {uint8_t(x1 >> 8), uint8_t(x1), uint8_t(x2 >> 8), uint8_t(x2)};
  const uint8_t r[4] = {uint8_t(y1 >> 8), uint8_t(y1), uint8_t(y2 >> 8), uint8_t(y2)};
  writeReg(0x2A, c, 4);
  writeReg(0x2B, r, 4);
}

void Co5300::pushPixels(int x1, int y1, int x2, int y2, const uint16_t* px) {
  if (!ok_) return;
  setWindow(x1, y1, x2, y2);
  size_t remaining = size_t(x2 - x1 + 1) * size_t(y2 - y1 + 1) * 2;
  const uint8_t* src = reinterpret_cast<const uint8_t*>(px);
  spi_transaction_ext_t tr[2] = {};
  int inflight = 0, slot = 0;
  bool first = true;
  csLow();
  while (remaining) {
    const size_t n = remaining < kHalf ? remaining : kHalf;
    if (inflight == 2) {  // wait for the older half before overwriting it
      spi_transaction_t* done;
      spi_device_get_trans_result(s_dev, &done, portMAX_DELAY);
      --inflight;
    }
    uint8_t* buf = s_bounce + slot * kHalf;
    memcpy(buf, src, n);
    spi_transaction_ext_t& t = tr[slot];
    memset(&t, 0, sizeof t);
    t.base.flags = SPI_TRANS_MODE_QIO;
    if (first) {
      t.base.cmd = 0x32;
      t.base.addr = 0x002C00;  // RAMWR
    } else {
      t.base.flags |= SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR;
      t.command_bits = 0;
      t.address_bits = 0;
    }
    t.base.length = n * 8;
    t.base.tx_buffer = buf;
    spi_device_queue_trans(s_dev, &t.base, portMAX_DELAY);
    ++inflight;
    first = false;
    slot ^= 1;
    src += n;
    remaining -= n;
  }
  while (inflight--) {
    spi_transaction_t* done;
    spi_device_get_trans_result(s_dev, &done, portMAX_DELAY);
  }
  csHigh();
}

void Co5300::setBrightness(uint8_t level) {
  brightness_ = level;
  if (ok_) writeReg1(0x51, level);
}

void Co5300::sleep(bool on) {
  if (!ok_) return;
  if (on) {
    writeReg(0x28, nullptr, 0);
    writeReg(0x10, nullptr, 0);
    delay(120);
  } else {
    writeReg(0x11, nullptr, 0);
    delay(120);
    writeReg(0x29, nullptr, 0);
  }
}

}  // namespace hal
