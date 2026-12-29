/*
 * VeriKey ESP32-S3 Main Entry Point (Unified Multi-MCU Core + ESP-IDF v6.1.1 Port)
 *
 * Boot sequence:
 *   1. Register shutdown handler to zeroize DRAM applet PIN caches on panic/reset.
 *   2. Initialize NVS (independent pre-mount store for crypto keys & plat_cfg).
 *   3. Initialize VeriKey Crypto HAL (fail-closed NVS keys, PSA, Ed25519, RNG mutex).
 *   4. Mount 16-byte aligned LittleFS ("canokey_lfs") and install applets (admin excluded).
 *   5. Load and validate runtime `hw_cfg` v1 partition (safe headless fallback on blank/error).
 *   6. Initialize hybrid UI (OLED with boot-probe fallback, mandatory BTN_OK, power).
 *   7. Initialize CanoKey core and start TinyUSB Composite (usb_task on CPU0).
 *   8. Spawn canokey_task on CPU1 and defer OTA boot-health rollback cancellation
 *      until USB mounts (or explicit physical BTN_OK press on battery boot — never
 *      auto-confirming on !vbus_present alone).
 */

#include <inttypes.h>
#include <stdio.h>

#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_system.h"
#include "nvs_flash.h"

#include "board_pins.h"
#include "tusb_adapter.h"
#include "vk_config.h"
#include "vk_core.h"
#include "vk_hal_crypto.h"
#include "vk_hal_ota.h"
#include "vk_hal_platform.h"
#include "vk_mod_buttons.h"
#include "vk_usb_core.h"

#include <applets.h>

static const char *TAG = "verikey";

static void verikey_shutdown_handler(void)
{
    vk_zeroize_session_ram();
}

static void verikey_idle_poweroff_cb(void)
{
    applets_poweroff();
}

static void canokey_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "canokey_task running on CPU%d", xPortGetCoreID());

    bool ota_rollback_cancelled = false;
    uint32_t healthy_passes = 0;

    while (1) {
        vk_canokey_task_step();

        /* Poll local buttons and route to pure-C UI state machine */
        vk_btn_t btn = vk_mod_buttons_poll();
        if (btn != VK_BTN_NONE) {
            vk_ui_handle_button(btn);
        }

        /* Defer OTA rollback cancellation until canokey_task runs cleanly AND
         * either USB mounts OR the user explicitly presses physical BTN_OK on
         * a battery boot (NEVER auto-confirm solely on !vbus_present). */
        if (!ota_rollback_cancelled) {
            if (healthy_passes < 10u) {
                healthy_passes++;
            }
            const bool vbus_present = vk_power_is_vbus_present();
            const bool usb_ok = vk_usb_is_mounted();
            const bool battery_user_confirmed = (!vbus_present && btn == VK_BTN_OK);

            if (healthy_passes >= 10u && (usb_ok || battery_user_confirmed)) {
                vk_err_t ota_err = vk_ota_confirm_boot_health();
                if (ota_err == VK_OK) {
                    ESP_LOGI(TAG, "OTA boot health confirmed (vbus=%d, usb=%d, btn_ok=%d)",
                             (int)vbus_present, (int)usb_ok, (int)battery_user_confirmed);
                }
                ota_rollback_cancelled = true;
            }
        }

        /* Guarantee >= 1 tick sleep so IDLE1 feeds the Task WDT even at 100 Hz */
        const TickType_t poll_ticks = pdMS_TO_TICKS(5);
        vTaskDelay(poll_ticks > 0 ? poll_ticks : 1);
    }
}

void app_main(void)
{
    /* 1. Register shutdown/panic handler to zeroize DRAM applet PIN caches */
    if (vk_register_shutdown_cb(verikey_shutdown_handler) != VK_OK) {
        ESP_LOGE(TAG, "Failed to register shutdown zeroization callback");
        esp_restart();
    }

    esp_chip_info_t chip_info;
    esp_chip_info(&chip_info);
    uint32_t flash_size = 0;
    (void)esp_flash_get_size(NULL, &flash_size);

    ESP_LOGI(TAG, "VeriKey booting (ESP-IDF %s, preset=%s)",
             esp_get_idf_version(), VK_CFG_BOARD_PRESET);
    ESP_LOGI(TAG, "ESP32-S3 rev v%d.%d, %d cores, %" PRIu32 " MB flash, PSRAM=OFF, heap=%" PRIu32 "B",
             chip_info.revision / 100, chip_info.revision % 100,
             chip_info.cores, flash_size / (1024 * 1024), esp_get_free_heap_size());

    /* 2. Initialize NVS */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "Erasing and reinitializing NVS");
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    /* 3. Crypto HAL (fail-closed NVS keys + PSA + standalone Ed25519 + RNG mutex) */
    if (vk_crypto_hal_init() != VK_OK) {
        ESP_LOGE(TAG, "Crypto HAL initialization failed — halting");
        abort();
    }

    /* 4. 16B-aligned LittleFS + managed AES-256-GCM record wrapper */
    if (vk_lfs_init() != VK_OK) {
        ESP_LOGE(TAG, "LittleFS initialization failed — halting");
        abort();
    }

    /* 5. Load runtime hardware configuration partition (`hw_cfg` v1) */
    vk_esp_hw_cfg_init();

    /* 6. Hybrid UI (OLED boot-probe fallback, mandatory BTN_OK, power manager) */
    if (vk_ui_init(verikey_idle_poweroff_cb) != VK_OK) {
        ESP_LOGE(TAG, "UI initialization failed — halting");
        abort();
    }

    /* 7. CanoKey Core & USB Composite (dedicated usb_task on CPU0) */
    if (vk_canokey_init() != VK_OK || vk_esp_usb_init() != VK_OK) {
        ESP_LOGE(TAG, "Core/USB initialization failed — halting");
        abort();
    }

    /* Render initial Ready status BEFORE spawning canokey_task so CPU1 is the
     * sole runtime owner of OLED framebuffer, I2C0 handles, and VBAT ADC reads. */
    vk_ui_show_status("Ready",
                      vk_power_get_vbat_mv(),
                      vk_power_is_vbus_present());

    /* 8. Spawn canokey_task on CPU1 with generous stack for RSA/ECC/CBOR */
    BaseType_t ok = xTaskCreatePinnedToCore(canokey_task, "canokey_task",
                                            16384, NULL, 5, NULL, 1);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "Failed to create canokey_task");
        esp_restart();
    }
}
