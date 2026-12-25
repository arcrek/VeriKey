#ifndef VK_MOD_OLED_H
#define VK_MOD_OLED_H

#include <stdbool.h>
#include <stdint.h>

#include "vk_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * VeriKey Hybrid Optional 0.92" SSD1306/SH1106 OLED Module (Pure C on vk_hal_bus.h)
 *
 * - Compile-time disabled when VK_CFG_OLED == 0 (logs to vk_log_i).
 * - When VK_CFG_OLED == 1, probes VK_I2C_BUS_OLED at boot (50 ms timeout).
 *   On NACK/timeout, atomically clears VK_FEAT_OLED in detected_features and
 *   degrades gracefully to UART logs without blocking USB/crypto.
 */

vk_err_t vk_mod_oled_init(void);
bool vk_mod_oled_is_present(void);
void vk_mod_oled_clear(void);
void vk_mod_oled_show_3lines(const char *line0, const char *line1, const char *line2);
void vk_mod_oled_show_status(const char *status_line, uint16_t vbat_mv, bool vbus_present);
void vk_mod_oled_power_off(void);

#ifdef __cplusplus
}
#endif

#endif /* VK_MOD_OLED_H */
