/*
 * VeriKey ESP32-S3 Platform & Power HAL (ESP-IDF v6.1.1 / FreeRTOS)
 */

#include "vk_hal_platform.h"
#include "vk_hal_crypto.h"
#include "vk_hw_cfg.h"
#include "board_pins.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "mbedtls/platform_util.h"

static const char *TAG = "vk_esp_plat";

/* ---------- Time, Delay & One-Shot Timeout ---------- */

static portMUX_TYPE s_timeout_mux = portMUX_INITIALIZER_UNLOCKED;
static esp_timer_handle_t s_timeout_timer = NULL;
static vk_timeout_cb_t s_timeout_cb = NULL;

uint64_t vk_time_us(void)
{
    int64_t t = esp_timer_get_time();
    return (t > 0) ? (uint64_t)t : 0ULL;
}

uint32_t vk_time_ms(void)
{
    return (uint32_t)(vk_time_us() / 1000ULL);
}

void vk_delay_ms(uint32_t ms)
{
    if (ms == 0u) {
        return;
    }
    TickType_t ticks = pdMS_TO_TICKS(ms);
    vTaskDelay(ticks > 0 ? ticks : 1);
}

static void timeout_timer_cb(void *arg)
{
    (void)arg;
    portENTER_CRITICAL(&s_timeout_mux);
    vk_timeout_cb_t cb = s_timeout_cb;
    s_timeout_cb = NULL;
    portEXIT_CRITICAL(&s_timeout_mux);
    if (cb != NULL) {
        cb();
    }
}

vk_err_t vk_timeout_set(vk_timeout_cb_t cb, uint16_t timeout_ms)
{
    if (s_timeout_timer == NULL) {
        const esp_timer_create_args_t args = {
            .callback = timeout_timer_cb,
            .name = "vk_oneshot",
        };
        if (esp_timer_create(&args, &s_timeout_timer) != ESP_OK) {
            return VK_ERR_NO_MEM;
        }
    }
    (void)esp_timer_stop(s_timeout_timer);
    portENTER_CRITICAL(&s_timeout_mux);
    s_timeout_cb = cb;
    portEXIT_CRITICAL(&s_timeout_mux);
    if (cb != NULL && timeout_ms > 0u) {
        if (esp_timer_start_once(s_timeout_timer, (uint64_t)timeout_ms * 1000ULL) != ESP_OK) {
            return VK_ERR_STATE;
        }
    }
    return VK_OK;
}

/* ---------- Secure Zeroization ---------- */

void vk_zeroize(void *buf, size_t len)
{
    if (buf != NULL && len > 0u) {
        mbedtls_platform_zeroize(buf, len);
    }
}

/* ---------- Mutex ---------- */

struct vk_mutex {
    SemaphoreHandle_t handle;
};

vk_err_t vk_mutex_create(vk_mutex_t *out_mutex)
{
    if (out_mutex == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    struct vk_mutex *m = (struct vk_mutex *)calloc(1u, sizeof(struct vk_mutex));
    if (m == NULL) {
        return VK_ERR_NO_MEM;
    }
    m->handle = xSemaphoreCreateMutex();
    if (m->handle == NULL) {
        free(m);
        return VK_ERR_NO_MEM;
    }
    *out_mutex = m;
    return VK_OK;
}

void vk_mutex_destroy(vk_mutex_t mutex)
{
    if (mutex == NULL) {
        return;
    }
    if (mutex->handle != NULL) {
        vSemaphoreDelete(mutex->handle);
    }
    free(mutex);
}

vk_err_t vk_mutex_lock(vk_mutex_t mutex, uint32_t timeout_ms)
{
    if (mutex == NULL || mutex->handle == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    TickType_t ticks = (timeout_ms == UINT32_MAX) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    return (xSemaphoreTake(mutex->handle, ticks) == pdTRUE) ? VK_OK : VK_ERR_TIMEOUT;
}

void vk_mutex_unlock(vk_mutex_t mutex)
{
    if (mutex != NULL && mutex->handle != NULL) {
        (void)xSemaphoreGive(mutex->handle);
    }
}

/* ---------- Logging ---------- */

void vk_log_write(vk_log_level_t level, const char *tag, const char *fmt, ...)
{
    if (fmt == NULL) {
        return;
    }
    esp_log_level_t esp_lvl = ESP_LOG_INFO;
    switch (level) {
    case VK_LOG_ERROR: esp_lvl = ESP_LOG_ERROR; break;
    case VK_LOG_WARN:  esp_lvl = ESP_LOG_WARN;  break;
    case VK_LOG_INFO:  esp_lvl = ESP_LOG_INFO;  break;
    case VK_LOG_DEBUG: esp_lvl = ESP_LOG_DEBUG; break;
    default:           esp_lvl = ESP_LOG_INFO;  break;
    }

    const char *tag_str = tag ? tag : "vk";
    if (esp_lvl > esp_log_level_get(tag_str)) {
        return;
    }

    char msg[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);

    ESP_LOG_LEVEL(esp_lvl, tag_str, "%s", msg);
}

/* ---------- Lifecycle, Device UID & Shutdown ---------- */

void vk_reboot(void)
{
    esp_restart();
}

vk_err_t vk_get_device_uid(uint8_t *out_uid, size_t max_len, size_t *out_len)
{
    if (out_uid == NULL || max_len < 6u) {
        return VK_ERR_INVALID_ARG;
    }
    if (esp_read_mac(out_uid, ESP_MAC_BASE) != ESP_OK) {
        return VK_ERR_IO;
    }
    if (out_len != NULL) {
        *out_len = 6u;
    }
    return VK_OK;
}

vk_err_t vk_register_shutdown_cb(vk_shutdown_cb_t cb)
{
    if (cb == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    return (esp_register_shutdown_handler(cb) == ESP_OK) ? VK_OK : VK_ERR_STATE;
}

/* ---------- Power Management, VBAT ADC & Status LED ---------- */

#define VBAT_SAMPLE_INTERVAL_US (60ULL * 1000000ULL)

static uint64_t s_last_vbat_sample_us = 0;
static uint16_t s_vbat_mv = 5000u;

static bool s_led_configured = false;
static gpio_num_t s_led_gpio = GPIO_NUM_NC;
static bool s_led_active_low = false;

static adc_oneshot_unit_handle_t s_adc1_handle = NULL;
static adc_channel_t s_vbat_adc_chan = ADC_CHANNEL_4;
static bool s_vbat_adc_ready = false;
static gpio_num_t s_vbus_gpio = GPIO_NUM_NC;

static bool is_hw_cfg_active_pin(const vk_hw_cfg_v1_t *hc, gpio_num_t pin)
{
    const uint8_t p = (uint8_t)pin;
    if (hc->pin_btn_ok == p) {
        return true;
    }
    if (vk_hw_cfg_oled_enabled() && (hc->pin_oled_sda == p || hc->pin_oled_scl == p)) {
        return true;
    }
    if (vk_hw_cfg_nav_enabled() &&
        (hc->pin_btn_up == p || hc->pin_btn_down == p || hc->pin_btn_back == p)) {
        return true;
    }
    if (vk_hw_cfg_battery_enabled() && (hc->pin_vbat_adc == p || hc->pin_vbus_sense == p)) {
        return true;
    }
    if (vk_hw_cfg_led_enabled() && hc->pin_status_led == p) {
        return true;
    }
    return false;
}

static void init_peripheral_enable_pins(const vk_hw_cfg_v1_t *hc)
{
    /* Unconditionally release any prior deep-sleep pad holds first so a newly
     * flashed hw_cfg repurposing GPIO10/16/38 never remains latched low. */
    rtc_gpio_hold_dis(VERIKEY_PIN_SE050_ENA);
    rtc_gpio_hold_dis(VERIKEY_PIN_TRF_EN);
    gpio_hold_dis(VERIKEY_PIN_ZW_PWR_EN);

    uint64_t mask = 0ULL;
    if (!is_hw_cfg_active_pin(hc, VERIKEY_PIN_SE050_ENA)) {
        mask |= (1ULL << VERIKEY_PIN_SE050_ENA);
    }
    if (!is_hw_cfg_active_pin(hc, VERIKEY_PIN_TRF_EN)) {
        mask |= (1ULL << VERIKEY_PIN_TRF_EN);
    }
    if (!is_hw_cfg_active_pin(hc, VERIKEY_PIN_ZW_PWR_EN)) {
        mask |= (1ULL << VERIKEY_PIN_ZW_PWR_EN);
    }

    if (mask == 0ULL) {
        return;
    }

    gpio_config_t out_cfg = {
        .pin_bit_mask = mask,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    (void)gpio_config(&out_cfg);

    if ((mask & (1ULL << VERIKEY_PIN_SE050_ENA)) != 0ULL) {
        gpio_set_level(VERIKEY_PIN_SE050_ENA, 0);
    }
    if ((mask & (1ULL << VERIKEY_PIN_TRF_EN)) != 0ULL) {
        gpio_set_level(VERIKEY_PIN_TRF_EN, 0);
    }
    if ((mask & (1ULL << VERIKEY_PIN_ZW_PWR_EN)) != 0ULL) {
        gpio_set_level(VERIKEY_PIN_ZW_PWR_EN, 0);
    }
}

vk_err_t vk_power_hal_init(void)
{
    const vk_hw_cfg_v1_t *hc = vk_hw_cfg_get_active();

    init_peripheral_enable_pins(hc);
    s_last_vbat_sample_us = 0;
    s_led_configured = false;
    s_led_gpio = GPIO_NUM_NC;
    s_led_active_low = false;
    s_vbat_adc_ready = false;
    s_vbus_gpio = GPIO_NUM_NC;

    if (vk_hw_cfg_led_enabled() && hc->pin_status_led >= 1u && hc->pin_status_led <= 48u) {
        const gpio_num_t led_pin = (gpio_num_t)hc->pin_status_led;
        const bool active_low = vk_hw_cfg_led_active_low();
        gpio_config_t led_io = {
            .pin_bit_mask = (1ULL << led_pin),
            .mode = GPIO_MODE_OUTPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        if (gpio_config(&led_io) == ESP_OK) {
            gpio_set_level(led_pin, active_low ? 1 : 0);
            s_led_gpio = led_pin;
            s_led_active_low = active_low;
            s_led_configured = true;
        }
    }

    if (vk_hw_cfg_battery_enabled() &&
        hc->pin_vbat_adc >= 1u && hc->pin_vbat_adc <= 10u &&
        hc->pin_vbus_sense >= 1u && hc->pin_vbus_sense <= 21u) {
        s_vbat_mv = 4200u;
        s_vbus_gpio = (gpio_num_t)hc->pin_vbus_sense;
        s_vbat_adc_chan = (adc_channel_t)(hc->pin_vbat_adc - 1u);

        gpio_config_t vbus_cfg = {
            .pin_bit_mask = (1ULL << s_vbus_gpio),
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_ENABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        if (gpio_config(&vbus_cfg) != ESP_OK) {
            return VK_ERR_IO;
        }

        adc_oneshot_unit_init_cfg_t unit_cfg = {
            .unit_id = ADC_UNIT_1,
            .ulp_mode = ADC_ULP_MODE_DISABLE,
        };
        esp_err_t err = ESP_FAIL;
        /* Serialize ADC1 initialization against bootloader_random_enable() so SAR ADC
         * hardware RNG entropy is never silently disabled or corrupted at boot. */
        if (vk_rng_lock_for_adc(1000u) == VK_OK) {
            if (s_adc1_handle == NULL) {
                err = adc_oneshot_new_unit(&unit_cfg, &s_adc1_handle);
            } else {
                err = ESP_OK;
            }
            if (err == ESP_OK) {
                adc_oneshot_chan_cfg_t chan_cfg = {
                    .atten = ADC_ATTEN_DB_12,
                    .bitwidth = ADC_BITWIDTH_DEFAULT,
                };
                err = adc_oneshot_config_channel(s_adc1_handle, s_vbat_adc_chan, &chan_cfg);
            }
            vk_rng_unlock_after_adc();
        }
        if (err == ESP_OK) {
            s_vbat_adc_ready = true;
        } else {
            ESP_LOGW(TAG, "ADC1_CH%d (GPIO%u) init failed (%s)",
                     (int)s_vbat_adc_chan, (unsigned)hc->pin_vbat_adc, esp_err_to_name(err));
        }
    } else {
        s_vbat_mv = 5000u;
        ESP_LOGI(TAG, "Battery sense disabled in hw_cfg: USB-C bus-powered mode");
    }
    return VK_OK;
}

bool vk_power_is_vbus_present(void)
{
    if (vk_hw_cfg_battery_enabled() && s_vbus_gpio != GPIO_NUM_NC) {
        return gpio_get_level(s_vbus_gpio) != 0;
    }
    return true;
}

uint16_t vk_power_get_vbat_mv(void)
{
    if (vk_hw_cfg_battery_enabled() && s_adc1_handle != NULL && s_vbat_adc_ready) {
        uint64_t now = vk_time_us();
        if (s_last_vbat_sample_us == 0ULL || (now - s_last_vbat_sample_us) >= VBAT_SAMPLE_INTERVAL_US) {
            s_last_vbat_sample_us = now;
            if (vk_rng_lock_for_adc(200u) == VK_OK) {
                int raw = 0;
                esp_err_t err = adc_oneshot_read(s_adc1_handle, s_vbat_adc_chan, &raw);
                vk_rng_unlock_after_adc();
                if (err == ESP_OK) {
                    s_vbat_mv = (uint16_t)((raw * 6200UL) / 4095UL);
                }
            }
        }
    }
    return s_vbat_mv;
}

vk_err_t vk_power_enter_sleep(uint32_t wake_sources_mask)
{
    (void)wake_sources_mask;
    const vk_hw_cfg_v1_t *hc = vk_hw_cfg_get_active();
    if (!vk_hw_cfg_battery_enabled() ||
        hc->pin_btn_ok < 1u || hc->pin_btn_ok > 21u ||
        hc->pin_vbus_sense < 1u || hc->pin_vbus_sense > 21u) {
        return VK_ERR_NOT_SUPPORTED;
    }

    const gpio_num_t btn_ok_gpio = (gpio_num_t)hc->pin_btn_ok;
    const gpio_num_t vbus_gpio = (gpio_num_t)hc->pin_vbus_sense;

    ESP_LOGI(TAG, "Entering deep sleep (ext0 BTN_OK=GPIO%d low, ext1 VBUS=GPIO%d high)",
             (int)btn_ok_gpio, (int)vbus_gpio);

    if (!is_hw_cfg_active_pin(hc, VERIKEY_PIN_SE050_ENA)) {
        gpio_set_level(VERIKEY_PIN_SE050_ENA, 0);
        rtc_gpio_hold_en(VERIKEY_PIN_SE050_ENA);
    }
    if (!is_hw_cfg_active_pin(hc, VERIKEY_PIN_TRF_EN)) {
        gpio_set_level(VERIKEY_PIN_TRF_EN, 0);
        rtc_gpio_hold_en(VERIKEY_PIN_TRF_EN);
    }
    if (!is_hw_cfg_active_pin(hc, VERIKEY_PIN_ZW_PWR_EN)) {
        gpio_set_level(VERIKEY_PIN_ZW_PWR_EN, 0);
        gpio_hold_en(VERIKEY_PIN_ZW_PWR_EN);
    }
    gpio_deep_sleep_hold_en();

    rtc_gpio_pullup_en(btn_ok_gpio);
    rtc_gpio_pulldown_dis(btn_ok_gpio);
    esp_sleep_enable_ext0_wakeup(btn_ok_gpio, 0);

    rtc_gpio_pulldown_en(vbus_gpio);
    rtc_gpio_pullup_dis(vbus_gpio);
    esp_sleep_enable_ext1_wakeup_io(1ULL << vbus_gpio, ESP_EXT1_WAKEUP_ANY_HIGH);

    esp_deep_sleep_start();
    return VK_OK;
}

void vk_power_set_activity_led(bool on)
{
    if (s_led_configured && s_led_gpio != GPIO_NUM_NC) {
        int level = s_led_active_low ? (on ? 0 : 1) : (on ? 1 : 0);
        gpio_set_level(s_led_gpio, level);
    }
}
