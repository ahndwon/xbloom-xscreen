// pins.h — LilyGO T-Display-S3-AMOLED-1.43-1.75 V1.0, panel H0175Y003AM (CO5300 + CST9217).
// Pin numbers are facts from the LilyGO repo libraries/Mylibrary/pin_config.h (MIT); PLAN.md §1.
#pragma once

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
#define XB_PIN_BAT_ADC 4
#define XB_PIN_BOOT 0         // the only user button

#define XB_I2C_TOUCH 0x5A
#define XB_I2C_SY6970 0x6A

#ifndef XB_QSPI_HZ
#define XB_QSPI_HZ (40 * 1000 * 1000)  // qualified on the panel in M0; the LilyGO example uses 8 MHz
#endif
