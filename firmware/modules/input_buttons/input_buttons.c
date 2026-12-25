/*
 * VeriKey Pure-C Input Buttons & Fresh-Edge User Presence Driver (vk_hal_bus.h)
 *
 * - Zero SDK includes (works identically on ESP-IDF, Zephyr, and host-sim).
 * - Active-low momentary switches with 40 ms debounce.
 * - Pre-held BTN_OK at prompt open never auto-confirms (must release first).
 */

#include "vk_mod_buttons.h"
#include "vk_config.h"
#include "vk_core.h"
#include "vk_hal_bus.h"
#include "vk_hal_platform.h"

static const char *TAG = "vk_btn";

#define VK_BTN_DEBOUNCE_US  (40ULL * 1000ULL)
#define VK_BTN_BLINK_US     (200ULL * 1000ULL)

typedef struct {
    vk_gpio_pin_t pin;
    vk_btn_t      id;
    bool          stable_pressed;
    bool          last_raw;
    uint64_t      last_change_us;
} vk_btn_state_t;

static vk_btn_state_t s_btns[] = {
    { .pin = VK_PIN_BTN_OK,   .id = VK_BTN_OK },
#if defined(VK_CFG_NAV_BUTTONS) && (VK_CFG_NAV_BUTTONS == 1)
    { .pin = VK_PIN_BTN_UP,   .id = VK_BTN_UP },
    { .pin = VK_PIN_BTN_DOWN, .id = VK_BTN_DOWN },
    { .pin = VK_PIN_BTN_BACK, .id = VK_BTN_BACK },
#endif
};

static bool read_active_low(vk_gpio_pin_t pin)
{
    bool high = true;
    if (vk_gpio_read(pin, &high) != VK_OK) {
        return false;
    }
    return !high;
}

vk_err_t vk_mod_buttons_init(void)
{
    const vk_gpio_cfg_t cfg = {
        .dir = VK_GPIO_DIR_INPUT,
        .pull = VK_GPIO_PULL_UP,
        .initial_high = true,
    };

    for (size_t i = 0; i < sizeof(s_btns) / sizeof(s_btns[0]); ++i) {
        vk_err_t err = vk_gpio_config(s_btns[i].pin, &cfg);
        if (err != VK_OK) {
            return err;
        }
    }

    const uint64_t now = vk_time_us();
    for (size_t i = 0; i < sizeof(s_btns) / sizeof(s_btns[0]); ++i) {
        bool pressed = read_active_low(s_btns[i].pin);
        s_btns[i].stable_pressed = pressed;
        s_btns[i].last_raw = pressed;
        s_btns[i].last_change_us = now;
    }

#if defined(VK_CFG_NAV_BUTTONS) && (VK_CFG_NAV_BUTTONS == 1)
    vk_log_i(TAG, "4-button navigation initialized (BTN_OK + UP/DOWN/BACK)");
#else
    vk_log_i(TAG, "Single mandatory BTN_OK initialized (Fresh-Edge UP)");
#endif
    return VK_OK;
}

bool vk_mod_button_ok_is_pressed(void)
{
    return read_active_low(VK_PIN_BTN_OK);
}

vk_btn_t vk_mod_buttons_poll(void)
{
    const uint64_t now = vk_time_us();
    for (size_t i = 0; i < sizeof(s_btns) / sizeof(s_btns[0]); ++i) {
        bool raw = read_active_low(s_btns[i].pin);
        if (raw != s_btns[i].last_raw) {
            s_btns[i].last_raw = raw;
            s_btns[i].last_change_us = now;
        } else if (raw != s_btns[i].stable_pressed &&
                   now >= s_btns[i].last_change_us &&
                   (now - s_btns[i].last_change_us) >= VK_BTN_DEBOUNCE_US) {
            s_btns[i].stable_pressed = raw;
            if (raw) {
                vk_ui_record_activity();
                return s_btns[i].id;
            }
        }
    }
    return VK_BTN_NONE;
}

vk_up_result_t vk_mod_buttons_wait_up(uint32_t timeout_ms,
                                      vk_up_poll_cb_t poll_cb,
                                      void *poll_ctx)
{
    if (timeout_ms == 0u) {
        timeout_ms = VK_CFG_UP_TIMEOUT_MS;
    }

    /* Anti-tape / pre-hold invariant: if BTN_OK is already held when prompt opens,
     * require a continuous debounced release (>= 40 ms) BEFORE accepting a fresh
     * debounced press edge so contact chatter cannot bypass Fresh-Edge UP. */
    bool waiting_for_release = read_active_low(VK_PIN_BTN_OK);
    bool saw_release_edge = false;
    uint64_t release_start_us = 0;
    bool saw_press_edge = false;
    uint64_t edge_start_us = 0;

    const uint64_t start_us = vk_time_us();
    const uint64_t deadline_us = start_us + ((uint64_t)timeout_ms * 1000ULL);
    bool led_state = false;
    uint64_t last_blink_us = start_us;

#if defined(VK_CFG_NAV_BUTTONS) && (VK_CFG_NAV_BUTTONS == 1)
    bool back_waiting_release = read_active_low(VK_PIN_BTN_BACK);
    bool back_saw_release = false;
    uint64_t back_release_us = 0;
    bool back_saw_edge = false;
    uint64_t back_edge_us = 0;
#endif

    while (vk_time_us() < deadline_us) {
        const uint64_t now = vk_time_us();

        if (poll_cb != NULL && poll_cb(poll_ctx)) {
            vk_power_set_activity_led(false);
            return VK_UP_RESULT_REJECTED;
        }

        if (now >= last_blink_us && (now - last_blink_us) >= VK_BTN_BLINK_US) {
            last_blink_us = now;
            led_state = !led_state;
            vk_power_set_activity_led(led_state);
        }

        bool ok_pressed = read_active_low(VK_PIN_BTN_OK);
        if (waiting_for_release) {
            if (!ok_pressed) {
                if (!saw_release_edge) {
                    saw_release_edge = true;
                    release_start_us = now;
                } else if (now >= release_start_us && (now - release_start_us) >= VK_BTN_DEBOUNCE_US) {
                    waiting_for_release = false;
                    saw_release_edge = false;
                    saw_press_edge = false;
                }
            } else {
                saw_release_edge = false;
            }
        } else {
            if (ok_pressed) {
                if (!saw_press_edge) {
                    saw_press_edge = true;
                    edge_start_us = now;
                } else if (now >= edge_start_us && (now - edge_start_us) >= VK_BTN_DEBOUNCE_US) {
                    vk_power_set_activity_led(false);
                    return VK_UP_RESULT_CONFIRMED;
                }
            } else {
                saw_press_edge = false;
            }
        }

#if defined(VK_CFG_NAV_BUTTONS) && (VK_CFG_NAV_BUTTONS == 1)
        bool back_pressed = read_active_low(VK_PIN_BTN_BACK);
        if (back_waiting_release) {
            if (!back_pressed) {
                if (!back_saw_release) {
                    back_saw_release = true;
                    back_release_us = now;
                } else if (now >= back_release_us && (now - back_release_us) >= VK_BTN_DEBOUNCE_US) {
                    back_waiting_release = false;
                    back_saw_release = false;
                    back_saw_edge = false;
                }
            } else {
                back_saw_release = false;
            }
        } else {
            if (back_pressed) {
                if (!back_saw_edge) {
                    back_saw_edge = true;
                    back_edge_us = now;
                } else if (now >= back_edge_us && (now - back_edge_us) >= VK_BTN_DEBOUNCE_US) {
                    vk_power_set_activity_led(false);
                    return VK_UP_RESULT_REJECTED;
                }
            } else {
                back_saw_edge = false;
            }
        }
#endif

        vk_delay_ms(10u);
    }

    vk_power_set_activity_led(false);
    return VK_UP_RESULT_TIMEOUT;
}
