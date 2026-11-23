/*
 * VeriKey Session Power Manager
 *
 * - 5-minute idle applet session auto-clear (applets_poweroff() clears cached
 *   OpenPGP PW1 / PIV PIN state in DRAM even while VBUS_SENSE == 1).
 * - Mutex-serialized VBAT_ADC (GPIO5 / ADC1_CH4) sampling once per 60 s via
 *   verikey_rng_lock_for_adc() / verikey_rng_unlock_after_adc().
 * - Deep sleep (only when VBUS_SENSE == 0 and idle timer expires):
 *     1. OLED 0xAE display off
 *     2. applets_poweroff()
 *     3. Hold peripheral enable pins low (GPIO10 SE050_ENA, GPIO16 TRF_EN,
 *        GPIO38 ZW_PWR_EN) backed by external 100 kOhm pull-downs
 *     4. Enable ext0 low wake on BTN_OK (GPIO1) with rtc_gpio_pullup_en
 *     5. Enable ext1 high wake on VBUS_SENSE (GPIO6) so plugging in USB wakes
 * - When CONFIG_VERIKEY_HEADLESS_DEVKIT=y, treats board as always USB-powered
 *   (skips floating GPIO5/GPIO6 reads and deep sleep) while keeping the 5-min
 *   idle applet PIN-cache clear active.
 */

#include "verikey_ui.h"
#include "verikey_crypto_hal.h"
#include "board_pins.h"

#include "sdkconfig.h"
#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "esp_timer.h"

static const char *TAG = "vk_pwr";

#define VBAT_SAMPLE_INTERVAL_US     (60LL * 1000000LL)
#define VBAT_ADC_CHANNEL            ADC_CHANNEL_4 /* GPIO5 = ADC1_CH4 on ESP32-S3 */

static portMUX_TYPE s_activity_mux = portMUX_INITIALIZER_UNLOCKED;
static verikey_idle_poweroff_cb_t s_idle_poweroff_cb = NULL;
static int64_t s_last_activity_us = 0;
static int64_t s_last_vbat_sample_us = 0;
static uint16_t s_vbat_mv = 4200;
static bool s_idle_cleared = false;

#if !CONFIG_VERIKEY_HEADLESS_DEVKIT
static adc_oneshot_unit_handle_t s_adc1_handle = NULL;
#endif

static void init_peripheral_enable_pins(void)
{
    /* Release any deep-sleep holds from a prior sleep cycle */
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
    gpio_config(&out_cfg);
    gpio_set_level(VERIKEY_PIN_SE050_ENA, 0);
    gpio_set_level(VERIKEY_PIN_TRF_EN, 0);
    gpio_set_level(VERIKEY_PIN_ZW_PWR_EN, 0);
}

esp_err_t verikey_power_init(verikey_idle_poweroff_cb_t idle_poweroff_cb)
{
    s_idle_poweroff_cb = idle_poweroff_cb;
    s_last_activity_us = esp_timer_get_time();
    s_last_vbat_sample_us = 0;
    s_idle_cleared = false;

    init_peripheral_enable_pins();

#if CONFIG_VERIKEY_HEADLESS_DEVKIT
    s_vbat_mv = 5000;
    ESP_LOGI(TAG, "HEADLESS_DEVKIT mode: always USB-powered (VBUS/VBAT sleep bypassed; %ds idle PIN clear active)",
             CONFIG_VERIKEY_IDLE_PIN_CLEAR_SEC);
    return ESP_OK;
#else
    /* Configure VBUS_SENSE (GPIO6) input */
    gpio_config_t vbus_cfg = {
        .pin_bit_mask = (1ULL << VERIKEY_PIN_VBUS_SENSE),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&vbus_cfg));

    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = ADC_UNIT_1,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    esp_err_t err = adc_oneshot_new_unit(&unit_cfg, &s_adc1_handle);
    if (err == ESP_OK) {
        adc_oneshot_chan_cfg_t chan_cfg = {
            .atten = ADC_ATTEN_DB_12,
            .bitwidth = ADC_BITWIDTH_DEFAULT,
        };
        err = adc_oneshot_config_channel(s_adc1_handle, VBAT_ADC_CHANNEL, &chan_cfg);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "ADC1_CH4 init failed (%s)", esp_err_to_name(err));
    }
    return ESP_OK;
#endif
}

void verikey_power_record_activity(void)
{
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&s_activity_mux);
    s_last_activity_us = now;
    s_idle_cleared = false;
    portEXIT_CRITICAL(&s_activity_mux);
}

bool verikey_power_is_vbus_present(void)
{
#if CONFIG_VERIKEY_HEADLESS_DEVKIT
    return true;
#else
    return gpio_get_level(VERIKEY_PIN_VBUS_SENSE) != 0;
#endif
}

static void sample_vbat_once(void)
{
#if CONFIG_VERIKEY_HEADLESS_DEVKIT
    s_vbat_mv = 5000;
#else
    if (s_adc1_handle == NULL) {
        return;
    }
    if (verikey_rng_lock_for_adc(200) != ESP_OK) {
        return;
    }
    int raw = 0;
    esp_err_t err = adc_oneshot_read(s_adc1_handle, VBAT_ADC_CHANNEL, &raw);
    verikey_rng_unlock_after_adc();

    if (err == ESP_OK) {
        /* 2x 470kOhm 1:2 divider -> ~3100 mV full-scale * 2 */
        s_vbat_mv = (uint16_t)((raw * 6200UL) / 4095UL);
    }
#endif
}

uint16_t verikey_power_get_vbat_mv(void)
{
    return s_vbat_mv;
}

void verikey_power_service(void)
{
    int64_t now = esp_timer_get_time();

    /* 1. 5-minute idle applet PIN-cache clear (active on both USB and battery) */
    bool should_clear = false;
    int64_t idle_us = 0;
    portENTER_CRITICAL(&s_activity_mux);
    idle_us = now - s_last_activity_us;
    if (!s_idle_cleared &&
        idle_us >= ((int64_t)CONFIG_VERIKEY_IDLE_PIN_CLEAR_SEC * 1000000LL)) {
        s_idle_cleared = true;
        should_clear = true;
    }
    portEXIT_CRITICAL(&s_activity_mux);

    if (should_clear && s_idle_poweroff_cb != NULL) {
        ESP_LOGI(TAG, "Idle %ds reached — clearing cached applet PINs",
                 CONFIG_VERIKEY_IDLE_PIN_CLEAR_SEC);
        s_idle_poweroff_cb();
    }

    /* 2. Periodic VBAT_ADC sample once per 60 s behind sar_adc_rng_mutex */
    if (s_last_vbat_sample_us == 0 || (now - s_last_vbat_sample_us) >= VBAT_SAMPLE_INTERVAL_US) {
        s_last_vbat_sample_us = now;
        sample_vbat_once();
    }

    /* 3. Battery-only deep sleep */
#if !CONFIG_VERIKEY_HEADLESS_DEVKIT
    if (!verikey_power_is_vbus_present() &&
        idle_us >= ((int64_t)CONFIG_VERIKEY_IDLE_SLEEP_SEC * 1000000LL)) {
        verikey_power_enter_deep_sleep();
    }
#endif
}

void verikey_power_enter_deep_sleep(void)
{
#if CONFIG_VERIKEY_HEADLESS_DEVKIT
    ESP_LOGW(TAG, "Deep sleep ignored in HEADLESS_DEVKIT mode");
    return;
#else
    ESP_LOGI(TAG, "Entering deep sleep (ext0 BTN_OK=GPIO%d low, ext1 VBUS=GPIO%d high)",
             (int)VERIKEY_PIN_BTN_OK, (int)VERIKEY_PIN_VBUS_SENSE);

    verikey_oled_power_off();
    if (s_idle_poweroff_cb != NULL) {
        s_idle_poweroff_cb();
    }

    /* Hold peripheral enable rails low across deep sleep */
    gpio_set_level(VERIKEY_PIN_SE050_ENA, 0);
    gpio_set_level(VERIKEY_PIN_TRF_EN, 0);
    gpio_set_level(VERIKEY_PIN_ZW_PWR_EN, 0);
    rtc_gpio_hold_en(VERIKEY_PIN_SE050_ENA);
    rtc_gpio_hold_en(VERIKEY_PIN_TRF_EN);
    gpio_hold_en(VERIKEY_PIN_ZW_PWR_EN);
    gpio_deep_sleep_hold_en();

    /* Wake on BTN_OK (GPIO1 active-low) */
    rtc_gpio_pullup_en(VERIKEY_PIN_BTN_OK);
    rtc_gpio_pulldown_dis(VERIKEY_PIN_BTN_OK);
    esp_sleep_enable_ext0_wakeup(VERIKEY_PIN_BTN_OK, 0);

    /* Wake on USB 5V plug-in (GPIO6 VBUS_SENSE active-high) */
    rtc_gpio_pulldown_en(VERIKEY_PIN_VBUS_SENSE);
    rtc_gpio_pullup_dis(VERIKEY_PIN_VBUS_SENSE);
    esp_sleep_enable_ext1_wakeup_io(1ULL << VERIKEY_PIN_VBUS_SENSE, ESP_EXT1_WAKEUP_ANY_HIGH);

    esp_deep_sleep_start();
#endif
}
