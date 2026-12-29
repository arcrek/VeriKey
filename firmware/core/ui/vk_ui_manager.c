/*
 * VeriKey Core UI Manager & Atomic Hardware Capability Registry (Pure C)
 *
 * - Owns atomic compiled_features / detected_features bitmasks reported in
 *   76-byte OTA_INFO (0x30) v2.
 * - Coordinates optional OLED module (boot-probe fallback), mandatory Fresh-Edge
 *   BTN_OK User Presence prompts, 5-minute idle applet PIN-cache clearing, and
 *   optional battery deep sleep via vk_hal_platform.h.
 */

#include "vk_core.h"
#include "vk_config.h"
#include "vk_hal_platform.h"
#include "vk_mod_buttons.h"
#include "vk_mod_oled.h"

static const char *TAG = "vk_ui";

static volatile uint32_t s_compiled_features = VK_COMPILED_FEATURES_MASK;
static volatile uint32_t s_detected_features = VK_COMPILED_FEATURES_MASK;

static vk_idle_poweroff_cb_t s_idle_poweroff_cb = NULL;
static volatile uint32_t s_last_activity_ms = 0;
static volatile bool s_idle_cleared = false;

/* ---------- Atomic Hardware Capability Registry ---------- */

void vk_features_init(void)
{
    const uint32_t mask = VK_COMPILED_FEATURES_MASK;
    vk_atomic_store_u32(&s_compiled_features, mask);
    vk_atomic_store_u32(&s_detected_features, mask);
}

uint32_t vk_features_get_compiled(void)
{
    return vk_atomic_load_u32(&s_compiled_features);
}

uint32_t vk_features_get_detected(void)
{
    return vk_atomic_load_u32(&s_detected_features);
}

void vk_features_set_detected(uint32_t feat_bit, bool present)
{
    uint32_t cur = vk_atomic_load_u32(&s_detected_features);
    for (;;) {
        uint32_t next = present ? (cur | feat_bit) : (cur & ~feat_bit);
        if (vk_atomic_cas_u32(&s_detected_features, cur, next)) {
            break;
        }
        cur = vk_atomic_load_u32(&s_detected_features);
    }
}

/* ---------- UI & Power Session Coordination ---------- */

vk_err_t vk_ui_init(vk_idle_poweroff_cb_t idle_poweroff_cb)
{
    s_idle_poweroff_cb = idle_poweroff_cb;
    vk_atomic_store_u32(&s_last_activity_ms, vk_time_ms());
    vk_atomic_store_bool(&s_idle_cleared, false);

    vk_features_init();

    vk_err_t err = vk_power_hal_init();
    if (err != VK_OK) {
        vk_log_w(TAG, "Power HAL init warning: %s", vk_err_to_name(err));
    }

    /* Hybrid OLED boot-probe: failure degrades gracefully to UART logs */
    (void)vk_mod_oled_init();

    /* Mandatory BTN_OK (plus optional Nav buttons when VK_CFG_NAV_BUTTONS == 1) */
    err = vk_mod_buttons_init();
    if (err != VK_OK) {
        vk_log_e(TAG, "Mandatory button init failed: %s", vk_err_to_name(err));
        return err;
    }

    return VK_OK;
}

void vk_ui_clear(void)
{
    vk_mod_oled_clear();
}

void vk_ui_show_3lines(const char *line0, const char *line1, const char *line2)
{
    vk_mod_oled_show_3lines(line0, line1, line2);
}

void vk_ui_show_status(const char *status_line, uint16_t vbat_mv, bool vbus_present)
{
    vk_mod_oled_show_status(status_line, vbat_mv, vbus_present);
}

void vk_ui_set_activity_led(bool on)
{
    vk_power_set_activity_led(on);
}

void vk_ui_power_off(void)
{
    vk_mod_oled_power_off();
    vk_power_set_activity_led(false);
}

vk_up_result_t vk_ui_prompt_confirm(const char *action_title,
                                    const char *detail_line,
                                    uint32_t timeout_ms,
                                    vk_up_poll_cb_t poll_cb,
                                    void *poll_ctx)
{
    if (timeout_ms == 0u) {
        timeout_ms = VK_CFG_UP_TIMEOUT_MS;
    }

#if defined(VK_CFG_NAV_BUTTONS) && (VK_CFG_NAV_BUTTONS == 1)
    const char *hint = vk_mod_oled_is_present() ? "[OK] / [BACK]" : "[Press OK]";
#else
    const char *hint = "[Press OK]";
#endif

    vk_ui_show_3lines(action_title ? action_title : "Confirm?",
                      detail_line ? detail_line : "Touch required",
                      hint);

    vk_up_result_t res = vk_mod_buttons_wait_up(timeout_ms, poll_cb, poll_ctx);
    vk_ui_set_activity_led(false);
    if (res == VK_UP_RESULT_CONFIRMED) {
        vk_ui_record_activity();
    }
    return res;
}

void vk_ui_record_activity(void)
{
    vk_atomic_store_u32(&s_last_activity_ms, vk_time_ms());
    vk_atomic_store_bool(&s_idle_cleared, false);
}

void vk_ui_service(void)
{
    /* Load last activity BEFORE current time and use signed delta so a concurrent
     * vk_ui_record_activity() on another thread/core cannot underflow to ~49.7d,
     * while preserving wrap-safe 32-bit ms arithmetic up to ~24.8 days. */
    const uint32_t last = vk_atomic_load_u32(&s_last_activity_ms);
    const uint32_t now = vk_time_ms();
    const int32_t idle_ms = (int32_t)(now - last);

    /* 1. 5-minute idle applet PIN-cache clear (active on both USB and battery) */
    const int32_t pin_clear_ms = (int32_t)((uint32_t)VK_CFG_IDLE_PIN_CLEAR_SEC * 1000u);
    if (!vk_atomic_load_bool(&s_idle_cleared) && idle_ms >= pin_clear_ms) {
        vk_atomic_store_bool(&s_idle_cleared, true);
        if (s_idle_poweroff_cb != NULL) {
            vk_log_i(TAG, "Idle %us reached — clearing cached applet PINs",
                     (unsigned)VK_CFG_IDLE_PIN_CLEAR_SEC);
            s_idle_poweroff_cb();
        }
    }

    /* 2. Battery-only deep sleep (skipped when battery sense is disabled or VBUS=1) */
#if defined(VK_CFG_HAS_BATTERY_SENSE) && (VK_CFG_HAS_BATTERY_SENSE == 1)
    const int32_t sleep_ms = (int32_t)((uint32_t)VK_CFG_IDLE_SLEEP_SEC * 1000u);
    if (!vk_power_is_vbus_present() && idle_ms >= sleep_ms) {
        vk_ui_power_off();
        if (s_idle_poweroff_cb != NULL) {
            s_idle_poweroff_cb();
        }
        (void)vk_power_enter_sleep(VK_WAKE_SRC_BTN_OK | VK_WAKE_SRC_VBUS);
    }
#endif
}
