// SPDX-License-Identifier: MIT
#pragma once
#include <esp_lcd_panel_rgb.h>

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t xb_lcd_new_rgb_panel(const esp_lcd_rgb_panel_config_t *config,
                               esp_lcd_panel_handle_t *panel);

#ifdef __cplusplus
}
#endif
