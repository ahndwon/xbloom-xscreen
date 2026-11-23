#pragma once

#if defined(XB_BOARD_TRGB21) == defined(XB_BOARD_AMOLED175)
#error "Select exactly one of XB_BOARD_TRGB21 and XB_BOARD_AMOLED175"
#endif

#define XB_PIN_BOOT 0
#define XB_PIN_BAT_ADC 4

#if defined(XB_BOARD_TRGB21)
// LilyGO T-RGB, utilities.h and T-RGB.pdf (MIT; see THIRD_PARTY.md).
#define XB_LCD_W 480
#define XB_LCD_H 480
#define XB_PIN_I2C_SDA 8
#define XB_PIN_I2C_SCL 48
#define XB_PIN_TP_INT 1
#define XB_PIN_LCD_HSYNC 47
#define XB_PIN_LCD_VSYNC 41
#define XB_PIN_LCD_DE 45
#define XB_PIN_LCD_PCLK 42
#define XB_PIN_LCD_BL 46

// IO numbers on the XL9535, distinct from the ESP32 GPIO numbering.
#define XB_I2C_EXPANDER 0x20
#define XB_IO_TP_RST 1
#define XB_IO_POWER_EN 2
#define XB_IO_LCD_CS 3
#define XB_IO_LCD_MOSI 4
#define XB_IO_LCD_SCK 5
#define XB_IO_LCD_RST 6

#ifndef XB_TRGB_INIT_I2C_HZ
#define XB_TRGB_INIT_I2C_HZ 400000
#endif

// ESP-IDF 4.4 data_gpio_nums order, D0 to D15.
#ifdef XB_TRGB_PANEL_REV2
#define XB_RGB_DATA_PINS {43, 7, 6, 5, 3, 14, 13, 12, 11, 10, 9, 44, 21, 18, 17, 16}
#ifndef XB_RGB_PCLK_HZ
#define XB_RGB_PCLK_HZ 10000000
#endif
#else
#define XB_RGB_DATA_PINS {7, 6, 5, 3, 2, 14, 13, 12, 11, 10, 9, 21, 18, 17, 16, 15}
#ifndef XB_RGB_PCLK_HZ
#define XB_RGB_PCLK_HZ 8000000
#endif
#endif

#ifndef XB_TOUCH_SWAP_XY
#define XB_TOUCH_SWAP_XY 0
#endif
#ifndef XB_TOUCH_MIRROR_X
#define XB_TOUCH_MIRROR_X 0
#endif
#ifndef XB_TOUCH_MIRROR_Y
#define XB_TOUCH_MIRROR_Y 0
#endif

#else
// T-Display-S3 AMOLED 1.75", H0175Y003AM, per LilyGO pin_config.h (MIT, PLAN.md §1).
#ifndef XB_PANEL_H0175Y003AM
#error "Only the 1.75\" H0175Y003AM panel is supported (build with -D XB_PANEL_H0175Y003AM)"
#endif

#define XB_LCD_W 466
#define XB_LCD_H 466
#define XB_LCD_COL_OFFSET 6
#define XB_LCD_ROW_OFFSET 0

#define XB_PIN_LCD_SDIO0 11
#define XB_PIN_LCD_SDIO1 13
#define XB_PIN_LCD_SDIO2 14
#define XB_PIN_LCD_SDIO3 15
#define XB_PIN_LCD_SCLK 12
#define XB_PIN_LCD_CS 10
#define XB_PIN_LCD_RST 17
#define XB_PIN_LCD_EN 16      // must be HIGH before the panel is initialised

#define XB_PIN_I2C_SDA 7      // shared: CST9217 (0x5A), SY6970 (0x6A), PCF8563 (0x51)
#define XB_PIN_I2C_SCL 6
#define XB_PIN_TP_INT 9       // shared with PCF8563_INT: RTC interrupts stay disabled

#define XB_I2C_TOUCH 0x5A
#define XB_I2C_SY6970 0x6A

#ifndef XB_QSPI_HZ
#define XB_QSPI_HZ (40 * 1000 * 1000)  // qualified on the panel in M0; the LilyGO example uses 8 MHz
#endif
#endif
