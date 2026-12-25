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
 * - BTN_UP / BTN_DOWN / BTN_BACK are compiled in only when VK_CFG_NAV_BUTTONS == 1.
 * - Enforces Fresh-Edge UP (40 ms debounce): a button already held down before
 *   the prompt opens MUST be released before a new press edge can confirm.
 */

typedef enum {
    VK_BTN_NONE = 0,
    VK_BTN_OK   = 1,
    VK_BTN_UP   = 2,
    VK_BTN_DOWN = 3,
    VK_BTN_BACK = 4,
} vk_btn_t;

vk_err_t vk_mod_buttons_init(void);
vk_btn_t vk_mod_buttons_poll(void);
bool vk_mod_button_ok_is_pressed(void);

vk_up_result_t vk_mod_buttons_wait_up(uint32_t timeout_ms,
                                      vk_up_poll_cb_t poll_cb,
                                      void *poll_ctx);

#ifdef __cplusplus
}
#endif

#endif /* VK_MOD_BUTTONS_H */
