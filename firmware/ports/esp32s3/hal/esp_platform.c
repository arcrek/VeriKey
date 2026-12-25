/*
 * VeriKey ESP32-S3 Platform & Power HAL (ESP-IDF v6.1.1 / FreeRTOS)
 */

#include "vk_hal_platform.h"
#include "vk_hal_crypto.h"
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
#define VBAT_ADC_CHANNEL        ADC_CHANNEL_4 /* GPIO5 = ADC1_CH4 */

static uint64_t s_last_vbat_sample_us = 0;
static uint16_t s_vbat_mv = 5000u;

#if defined(CONFIG_VERIKEY_HEADLESS_LED_GPIO) && (CONFIG_VERIKEY_HEADLESS_LED_GPIO >= 0)
static bool s_led_configured = false;
#endif

#if defined(CONFIG_VERIKEY_HAS_BATTERY_SENSE) && (CONFIG_VERIKEY_HAS_BATTERY_SENSE == 1)
static adc_oneshot_unit_handle_t s_adc1_handle = NULL;
#endif

static void init_peripheral_enable_pins(void)
{
    rtc_gpio_hold_dis(VERIKEY_PIN_SE050_ENA);
    rtc_gpio_hold_dis(VERIKEY_PIN_TRF_EN);
    gpio_hold_dis(VERIKEY_PIN_ZW_PWR_EN);

    gpio_config_t out_cfg = {
        .pin_bit_mask = VERIKEY_DEEP_SLEEP_HOLD_MASK,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    (void)gpio_config(&out_cfg);
    gpio_set_level(VERIKEY_PIN_SE050_ENA, 0);
    gpio_set_level(VERIKEY_PIN_TRF_EN, 0);
    gpio_set_level(VERIKEY_PIN_ZW_PWR_EN, 0);
}

vk_err_t vk_power_hal_init(void)
{
    init_peripheral_enable_pins();
    s_last_vbat_sample_us = 0;

#if defined(CONFIG_VERIKEY_HEADLESS_LED_GPIO) && (CONFIG_VERIKEY_HEADLESS_LED_GPIO >= 0)
    gpio_config_t led_io = {
        .pin_bit_mask = (1ULL << CONFIG_VERIKEY_HEADLESS_LED_GPIO),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    if (gpio_config(&led_io) == ESP_OK) {
        gpio_set_level((gpio_num_t)CONFIG_VERIKEY_HEADLESS_LED_GPIO, 0);
        s_led_configured = true;
    }
#endif

#if defined(CONFIG_VERIKEY_HAS_BATTERY_SENSE) && (CONFIG_VERIKEY_HAS_BATTERY_SENSE == 1)
    s_vbat_mv = 4200u;
    gpio_config_t vbus_cfg = {
        .pin_bit_mask = (1ULL << VERIKEY_PIN_VBUS_SENSE),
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
        err = adc_oneshot_new_unit(&unit_cfg, &s_adc1_handle);
        if (err == ESP_OK) {
            adc_oneshot_chan_cfg_t chan_cfg = {
                .atten = ADC_ATTEN_DB_12,
                .bitwidth = ADC_BITWIDTH_DEFAULT,
            };
            err = adc_oneshot_config_channel(s_adc1_handle, VBAT_ADC_CHANNEL, &chan_cfg);
        }
        vk_rng_unlock_after_adc();
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "ADC1_CH4 init failed (%s)", esp_err_to_name(err));
    }
#else
    s_vbat_mv = 5000u;
    ESP_LOGI(TAG, "Battery sense disabled: USB-C bus-powered mode");
#endif
    return VK_OK;
}

bool vk_power_is_vbus_present(void)
{
#if defined(CONFIG_VERIKEY_HAS_BATTERY_SENSE) && (CONFIG_VERIKEY_HAS_BATTERY_SENSE == 1)
    return gpio_get_level(VERIKEY_PIN_VBUS_SENSE) != 0;
#else
    return true;
#endif
}

uint16_t vk_power_get_vbat_mv(void)
{
#if defined(CONFIG_VERIKEY_HAS_BATTERY_SENSE) && (CONFIG_VERIKEY_HAS_BATTERY_SENSE == 1)
    uint64_t now = vk_time_us();
    if (s_adc1_handle != NULL &&
        (s_last_vbat_sample_us == 0ULL || (now - s_last_vbat_sample_us) >= VBAT_SAMPLE_INTERVAL_US)) {
        s_last_vbat_sample_us = now;
        if (vk_rng_lock_for_adc(200u) == VK_OK) {
            int raw = 0;
            esp_err_t err = adc_oneshot_read(s_adc1_handle, VBAT_ADC_CHANNEL, &raw);
            vk_rng_unlock_after_adc();
            if (err == ESP_OK) {
                s_vbat_mv = (uint16_t)((raw * 6200UL) / 4095UL);
            }
        }
    }
#endif
    return s_vbat_mv;
}

vk_err_t vk_power_enter_sleep(uint32_t wake_sources_mask)
{
    (void)wake_sources_mask;
#if defined(CONFIG_VERIKEY_HAS_BATTERY_SENSE) && (CONFIG_VERIKEY_HAS_BATTERY_SENSE == 1)
    ESP_LOGI(TAG, "Entering deep sleep (ext0 BTN_OK=GPIO%d low, ext1 VBUS=GPIO%d high)",
             (int)VERIKEY_PIN_BTN_OK, (int)VERIKEY_PIN_VBUS_SENSE);

    gpio_set_level(VERIKEY_PIN_SE050_ENA, 0);
    gpio_set_level(VERIKEY_PIN_TRF_EN, 0);
    gpio_set_level(VERIKEY_PIN_ZW_PWR_EN, 0);
    rtc_gpio_hold_en(VERIKEY_PIN_SE050_ENA);
    rtc_gpio_hold_en(VERIKEY_PIN_TRF_EN);
    gpio_hold_en(VERIKEY_PIN_ZW_PWR_EN);
    gpio_deep_sleep_hold_en();

    rtc_gpio_pullup_en(VERIKEY_PIN_BTN_OK);
    rtc_gpio_pulldown_dis(VERIKEY_PIN_BTN_OK);
    esp_sleep_enable_ext0_wakeup(VERIKEY_PIN_BTN_OK, 0);

    rtc_gpio_pulldown_en(VERIKEY_PIN_VBUS_SENSE);
    rtc_gpio_pullup_dis(VERIKEY_PIN_VBUS_SENSE);
    esp_sleep_enable_ext1_wakeup_io(1ULL << VERIKEY_PIN_VBUS_SENSE, ESP_EXT1_WAKEUP_ANY_HIGH);

    esp_deep_sleep_start();
    return VK_OK;
#else
    return VK_ERR_NOT_SUPPORTED;
#endif
}

void vk_power_set_activity_led(bool on)
{
#if defined(CONFIG_VERIKEY_HEADLESS_LED_GPIO) && (CONFIG_VERIKEY_HEADLESS_LED_GPIO >= 0)
    if (s_led_configured) {
        gpio_set_level((gpio_num_t)CONFIG_VERIKEY_HEADLESS_LED_GPIO, on ? 1 : 0);
    }
#else
    (void)on;
#endif
}
