/*
 * VeriKey Input Buttons & Edge-Triggered User Presence Prompt
 *
 * - Full hardware mode (CONFIG_VERIKEY_HEADLESS_DEVKIT=n):
 *     4 active-low buttons on GPIO1 (BTN_OK), GPIO2 (BTN_UP),
 *     GPIO4 (BTN_DOWN), GPIO7 (BTN_BACK) with internal/external pull-ups.
 * - Bare-devkit mode (CONFIG_VERIKEY_HEADLESS_DEVKIT=y):
 *     Maps BTN_OK to onboard BOOT button (GPIO0, input-only + pull-up,
 *     never driven as output). Requires a fresh debounced press edge (40 ms)
 *     AFTER the prompt opens so an already-held button never auto-confirms.
 */

#include "verikey_ui.h"
#include "board_pins.h"

#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "vk_btn";

#define BTN_DEBOUNCE_MS 40

typedef struct {
    gpio_num_t gpio;
    verikey_btn_t id;
    bool stable_pressed;
    bool last_raw;
    int64_t last_change_us;
} btn_state_t;

static btn_state_t s_btns[] = {
    { .gpio = VERIKEY_PIN_BTN_OK,   .id = VERIKEY_BTN_OK },
#if !CONFIG_VERIKEY_HEADLESS_DEVKIT
    { .gpio = VERIKEY_PIN_BTN_UP,   .id = VERIKEY_BTN_UP },
    { .gpio = VERIKEY_PIN_BTN_DOWN, .id = VERIKEY_BTN_DOWN },
    { .gpio = VERIKEY_PIN_BTN_BACK, .id = VERIKEY_BTN_BACK },
#endif
};

static bool read_active_low(gpio_num_t pin)
{
    return gpio_get_level(pin) == 0;
}

esp_err_t verikey_buttons_init(void)
{
    uint64_t mask = 0;
    for (size_t i = 0; i < sizeof(s_btns) / sizeof(s_btns[0]); ++i) {
        mask |= (1ULL << s_btns[i].gpio);
    }

    gpio_config_t io = {
        .pin_bit_mask = mask,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&io);
    if (err != ESP_OK) {
        return err;
    }

    int64_t now = esp_timer_get_time();
    for (size_t i = 0; i < sizeof(s_btns) / sizeof(s_btns[0]); ++i) {
        bool pressed = read_active_low(s_btns[i].gpio);
        s_btns[i].stable_pressed = pressed;
        s_btns[i].last_raw = pressed;
        s_btns[i].last_change_us = now;
    }

#if CONFIG_VERIKEY_HEADLESS_DEVKIT
    ESP_LOGI(TAG, "HEADLESS_DEVKIT mode: BTN_OK mapped to onboard BOOT (GPIO%d, input-only)",
             (int)VERIKEY_PIN_BTN_OK);
#else
    ESP_LOGI(TAG, "4-button navigation initialized (OK=%d, UP=%d, DOWN=%d, BACK=%d)",
             (int)VERIKEY_PIN_BTN_OK, (int)VERIKEY_PIN_BTN_UP,
             (int)VERIKEY_PIN_BTN_DOWN, (int)VERIKEY_PIN_BTN_BACK);
#endif
    return ESP_OK;
}

bool verikey_button_ok_is_pressed(void)
{
    return read_active_low(VERIKEY_PIN_BTN_OK);
}

verikey_btn_t verikey_buttons_poll(void)
{
    int64_t now = esp_timer_get_time();
    for (size_t i = 0; i < sizeof(s_btns) / sizeof(s_btns[0]); ++i) {
        bool raw = read_active_low(s_btns[i].gpio);
        if (raw != s_btns[i].last_raw) {
            s_btns[i].last_raw = raw;
            s_btns[i].last_change_us = now;
        } else if (raw != s_btns[i].stable_pressed &&
                   (now - s_btns[i].last_change_us) >= ((int64_t)BTN_DEBOUNCE_MS * 1000)) {
            s_btns[i].stable_pressed = raw;
            if (raw) {
                verikey_power_record_activity();
                return s_btns[i].id;
            }
        }
    }
    return VERIKEY_BTN_NONE;
}

verikey_up_result_t verikey_ui_prompt_confirm(const char *action_title,
                                              const char *detail_line,
                                              uint32_t timeout_ms,
                                              verikey_up_poll_cb_t poll_cb,
                                              void *poll_ctx)
{
    if (timeout_ms == 0) {
        timeout_ms = CONFIG_VERIKEY_UP_TIMEOUT_MS;
    }

#if CONFIG_VERIKEY_HEADLESS_DEVKIT
    verikey_oled_show_3lines(action_title ? action_title : "Confirm?",
                             detail_line ? detail_line : "Press BOOT (GPIO0)",
                             "[BOOT=OK]");
#else
    verikey_oled_show_3lines(action_title ? action_title : "Confirm?",
                             detail_line ? detail_line : "Touch required",
                             "[OK] / [BACK]");
#endif

    /* Snapshot initial state: if BTN_OK is already held when the prompt opens,
     * require release first so an already-held button can NEVER auto-confirm. */
    bool waiting_for_release = read_active_low(VERIKEY_PIN_BTN_OK);
    bool saw_press_edge = false;
    int64_t edge_start_us = 0;
    const int64_t start_us = esp_timer_get_time();
    const int64_t deadline_us = start_us + ((int64_t)timeout_ms * 1000);
    bool led_state = false;
    int64_t last_blink_us = start_us;

    while (esp_timer_get_time() < deadline_us) {
        int64_t now = esp_timer_get_time();

        if (poll_cb != NULL && poll_cb(poll_ctx)) {
            verikey_oled_set_activity_led(false);
            return VERIKEY_UP_RESULT_REJECTED;
        }

        if ((now - last_blink_us) >= 200000) {
            last_blink_us = now;
            led_state = !led_state;
            verikey_oled_set_activity_led(led_state);
        }

        bool ok_pressed = read_active_low(VERIKEY_PIN_BTN_OK);
        if (waiting_for_release) {
            if (!ok_pressed) {
                waiting_for_release = false;
                saw_press_edge = false;
            }
        } else {
            if (ok_pressed) {
                if (!saw_press_edge) {
                    saw_press_edge = true;
                    edge_start_us = now;
                } else if ((now - edge_start_us) >= ((int64_t)BTN_DEBOUNCE_MS * 1000)) {
                    verikey_oled_set_activity_led(false);
                    verikey_power_record_activity();
                    return VERIKEY_UP_RESULT_CONFIRMED;
                }
            } else {
                saw_press_edge = false;
            }
        }

#if !CONFIG_VERIKEY_HEADLESS_DEVKIT
        if (read_active_low(VERIKEY_PIN_BTN_BACK)) {
            vTaskDelay(pdMS_TO_TICKS(BTN_DEBOUNCE_MS));
            if (read_active_low(VERIKEY_PIN_BTN_BACK)) {
                verikey_oled_set_activity_led(false);
                verikey_power_record_activity();
                return VERIKEY_UP_RESULT_REJECTED;
            }
        }
#endif

        vTaskDelay(pdMS_TO_TICKS(10));
    }

    verikey_oled_set_activity_led(false);
    return VERIKEY_UP_RESULT_TIMEOUT;
}
