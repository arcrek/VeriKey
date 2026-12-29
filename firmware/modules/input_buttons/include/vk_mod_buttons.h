#ifndef VK_MOD_BUTTONS_H
#define VK_MOD_BUTTONS_H

#include <stdbool.h>
#include <stdint.h>

#include "vk_core.h"
#include "vk_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * VeriKey Input Buttons & Fresh-Edge User Presence Module (Pure C on vk_hal_bus.h)
 *
 * - BTN_OK is unconditionally mandatory across all targets/presets.
 * - BTN_UP / BTN_DOWN / BTN_BACK are compiled in when VK_CFG_NAV_BUTTONS == 1
 *   and dynamically enabled/disabled at runtime via vk_hw_cfg_nav_enabled().
 * - Enforces Fresh-Edge UP (40 ms debounce): a button already held down before
 *   the prompt opens MUST be released before a new press edge can confirm.
 */

vk_err_t vk_mod_buttons_init(void);
vk_btn_t vk_mod_buttons_poll(void);
bool vk_mod_button_ok_is_pressed(void);

vk_up_result_t vk_mod_buttons_wait_up(uint32_t timeout_ms,
                                      vk_up_poll_cb_t poll_cb,
                                      void *poll_ctx);

vk_up_result_t vk_mod_buttons_wait_up_ex(uint32_t timeout_ms,
                                         vk_up_poll_cb_t poll_cb,
                                         void *poll_ctx,
                                         vk_up_nav_cb_t nav_cb,
                                         void *nav_ctx);

#ifdef __cplusplus
}
#endif

#endif /* VK_MOD_BUTTONS_H */
