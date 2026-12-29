#ifndef VK_MOD_OLED_H
#define VK_MOD_OLED_H

#include <stdbool.h>
#include <stdint.h>

#include "vk_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * VeriKey Hybrid Optional 0.92"/0.96" SSD1306/SH1106 OLED Module (Pure C on vk_hal_bus.h)
 *
 * - Compile-time disabled when VK_CFG_OLED == 0 (logs to vk_log_i).
 * - When VK_CFG_OLED == 1, reads runtime enabled/height/x_offset/i2c_addr from
 *   vk_hw_cfg_* (defaulting to static VK_CFG_* on targets without hw_cfg).
 *   If disabled in hw_cfg or on I2C NACK/timeout (50 ms), atomically clears
 *   VK_FEAT_OLED in detected_features and degrades gracefully to UART logs.
 */

vk_err_t vk_mod_oled_init(void);
bool vk_mod_oled_is_present(void);
bool vk_mod_oled_is_powered(void);
uint8_t vk_mod_oled_get_pages(void);
void vk_mod_oled_set_power(bool on);
void vk_mod_oled_clear(void);
void vk_mod_oled_begin_frame(void);
void vk_mod_oled_draw_line(uint8_t page, const char *text, bool inverted);
void vk_mod_oled_draw_hline(uint8_t page, uint8_t bit_row);
void vk_mod_oled_flush(void);
void vk_mod_oled_show_3lines(const char *line0, const char *line1, const char *line2);
void vk_mod_oled_show_status(const char *status_line, uint16_t vbat_mv, bool vbus_present);
void vk_mod_oled_power_off(void);

#ifdef __cplusplus
}
#endif

#endif /* VK_MOD_OLED_H */
