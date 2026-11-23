#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    VERIKEY_BTN_NONE = 0,
    VERIKEY_BTN_OK   = 1,
    VERIKEY_BTN_UP   = 2,
    VERIKEY_BTN_DOWN = 3,
    VERIKEY_BTN_BACK = 4,
} verikey_btn_t;

typedef enum {
    VERIKEY_UP_RESULT_CONFIRMED = 0,
    VERIKEY_UP_RESULT_REJECTED  = 1,
    VERIKEY_UP_RESULT_TIMEOUT   = 2,
} verikey_up_result_t;

/* Callback polled while waiting for user presence (e.g. CTAPHID keepalive & cancel check).
 * Returning true aborts the prompt immediately as VERIKEY_UP_RESULT_REJECTED. */
typedef bool (*verikey_up_poll_cb_t)(void *ctx);

/* Callback invoked when the 5-minute idle applet session timer expires (calls applets_poweroff). */
typedef void (*verikey_idle_poweroff_cb_t)(void);

/* OLED / Headless Status Output */
esp_err_t verikey_oled_init(void);
void verikey_oled_clear(void);
void verikey_oled_show_3lines(const char *line0, const char *line1, const char *line2);
void verikey_oled_show_status(const char *status_line, uint16_t vbat_mv, bool vbus_present);
void verikey_oled_set_activity_led(bool on);
void verikey_oled_power_off(void);

/* Buttons & User Presence Prompt */
esp_err_t verikey_buttons_init(void);
verikey_btn_t verikey_buttons_poll(void);
bool verikey_button_ok_is_pressed(void);

/**
 * Wait for physical User Presence confirmation.
 * Requires a fresh debounced press edge (30-50 ms) AFTER the prompt opens
 * (holding BTN_OK / GPIO0 BOOT before the prompt opens never auto-confirms).
 */
verikey_up_result_t verikey_ui_prompt_confirm(const char *action_title,
                                              const char *detail_line,
                                              uint32_t timeout_ms,
                                              verikey_up_poll_cb_t poll_cb,
                                              void *poll_ctx);

/* Session Power Manager (5-min idle PIN clear, mutex-serialized VBAT ADC, ext0/ext1 deep sleep) */
esp_err_t verikey_power_init(verikey_idle_poweroff_cb_t idle_poweroff_cb);
void verikey_power_record_activity(void);
bool verikey_power_is_vbus_present(void);
uint16_t verikey_power_get_vbat_mv(void);
void verikey_power_service(void);
void verikey_power_enter_deep_sleep(void);

#ifdef __cplusplus
}
#endif
