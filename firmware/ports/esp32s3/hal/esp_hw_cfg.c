/*
 * VeriKey ESP32-S3 Runtime Hardware Configuration Partition Loader (`hw_cfg`)
 *
 * Reads the 64-byte `vk_hw_cfg_v1_t` header from the unencrypted `hw_cfg`
 * data partition (subtype 0x84 at 0x460000, size 4 KB), validates magic,
 * version, size, CRC-32, flags, and ESP32-S3 GPIO safety constraints, and
 * installs the active runtime config. Any missing, blank (0xFF), or invalid
 * partition fails closed to the safe headless fallback (BTN_OK=GPIO0, all
 * optional peripherals disabled).
 */

#include "board_pins.h"
#include "vk_hw_cfg.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_log.h"
#include "esp_partition.h"

static const char *TAG = "vk_esp_hwcfg";

static bool is_all_erased(const uint8_t *buf, size_t len)
{
    for (size_t i = 0u; i < len; ++i) {
        if (buf[i] != 0xFFu) {
            return false;
        }
    }
    return true;
}

static void log_hw_cfg_summary(const vk_hw_cfg_v1_t *cfg, bool from_partition)
{
    const bool oled_en = (cfg->flags & VK_HW_FLAG_OLED_EN) != 0u;
    const bool nav_en  = (cfg->flags & VK_HW_FLAG_NAV_EN) != 0u;
    const bool bat_en  = (cfg->flags & VK_HW_FLAG_BATTERY_EN) != 0u;
    const bool led_en  = (cfg->flags & VK_HW_FLAG_LED_EN) != 0u;
    const bool led_al  = (cfg->flags & VK_HW_FLAG_LED_ACTIVE_LOW) != 0u;

    ESP_LOGI(TAG,
             "Active hw_cfg v%u (%s): BTN_OK=GPIO%u OLED=%s(128x%u xoff=%u addr=0x%02X SDA=%u SCL=%u) "
             "NAV=%s(U=%u D=%u B=%u) BAT=%s(ADC=%u VBUS=%u) LED=%s(GPIO=%u %s)",
             (unsigned)cfg->version,
             from_partition ? "partition" : "headless-fallback",
             (unsigned)cfg->pin_btn_ok,
             oled_en ? "ON" : "OFF",
             (unsigned)cfg->oled_height,
             (unsigned)cfg->oled_x_offset,
             (unsigned)cfg->oled_i2c_addr,
             (unsigned)cfg->pin_oled_sda,
             (unsigned)cfg->pin_oled_scl,
             nav_en ? "ON" : "OFF",
             (unsigned)cfg->pin_btn_up,
             (unsigned)cfg->pin_btn_down,
             (unsigned)cfg->pin_btn_back,
             bat_en ? "ON" : "OFF",
             (unsigned)cfg->pin_vbat_adc,
             (unsigned)cfg->pin_vbus_sense,
             led_en ? "ON" : "OFF",
             (unsigned)cfg->pin_status_led,
             led_al ? "active-low" : "active-high");
}

void vk_esp_hw_cfg_init(void)
{
    vk_hw_cfg_v1_t cfg;

    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA,
        (esp_partition_subtype_t)VK_HW_CFG_PARTITION_SUBTYPE,
        VK_HW_CFG_PARTITION_LABEL);

    if (part == NULL || part->size < sizeof(vk_hw_cfg_v1_t)) {
        ESP_LOGW(TAG, "Partition '%s' (subtype 0x%02X) not found; using safe headless fallback",
                 VK_HW_CFG_PARTITION_LABEL, (unsigned)VK_HW_CFG_PARTITION_SUBTYPE);
        vk_hw_cfg_default_headless(&cfg);
        vk_hw_cfg_set_active(&cfg, false);
        log_hw_cfg_summary(&cfg, false);
        return;
    }

    esp_err_t err = esp_partition_read(part, 0, &cfg, sizeof(cfg));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Failed to read '%s' partition (%s); using safe headless fallback",
                 VK_HW_CFG_PARTITION_LABEL, esp_err_to_name(err));
        vk_hw_cfg_default_headless(&cfg);
        vk_hw_cfg_set_active(&cfg, false);
        log_hw_cfg_summary(&cfg, false);
        return;
    }

    if (is_all_erased((const uint8_t *)&cfg, sizeof(cfg))) {
        ESP_LOGI(TAG, "Partition '%s' is blank (0xFF); using safe headless fallback (BTN_OK=GPIO0)",
                 VK_HW_CFG_PARTITION_LABEL);
        vk_hw_cfg_default_headless(&cfg);
        vk_hw_cfg_set_active(&cfg, false);
        log_hw_cfg_summary(&cfg, false);
        return;
    }

    vk_hw_cfg_err_t verr = vk_hw_cfg_validate_esp32s3(&cfg);
    if (verr != VK_HW_CFG_OK) {
        ESP_LOGW(TAG, "Invalid '%s' block (%s); falling back to safe headless default (BTN_OK=GPIO0)",
                 VK_HW_CFG_PARTITION_LABEL, vk_hw_cfg_err_to_name(verr));
        vk_hw_cfg_default_headless(&cfg);
        vk_hw_cfg_set_active(&cfg, false);
        log_hw_cfg_summary(&cfg, false);
        return;
    }

    vk_hw_cfg_set_active(&cfg, true);
    log_hw_cfg_summary(&cfg, true);
}
