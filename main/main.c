/*
 * VeriKey Main Entry Point (Phase 1: Bare ESP32-S3 USB Composite, CanoKey Core & 0.92" UI)
 *
 * Boot sequence:
 *   1. Register shutdown handler to zeroize DRAM applet PIN caches on panic/reset.
 *   2. Initialize NVS (backing envelope MAC key & AES-256-GCM LittleFS master key).
 *   3. Initialize VeriKey Crypto HAL (PSA Crypto + SAR ADC RNG mutex + standalone Ed25519).
 *   4. Mount 16-byte aligned LittleFS ("canokey_lfs") and install applets (admin excluded).
 *   5. Initialize UI (0.92" OLED on I2C0 or UART0 headless stub), buttons, and power manager.
 *   6. Initialize CanoKey core and start USB Composite (usb_task on CPU0).
 *   7. Spawn canokey_task on CPU1 and mark OTA app valid (cancel rollback).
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
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "nvs_flash.h"

#include "board_pins.h"
#include "verikey_crypto_hal.h"
#include "verikey_ui.h"
#include "verikey_canokey_port.h"
#include "verikey_usb.h"

#include <applets.h>

static const char *TAG = "verikey";

static void verikey_shutdown_handler(void)
{
    verikey_zeroize_session_ram();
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
        verikey_canokey_task_step();

        /* Defer OTA rollback cancellation until canokey_task runs cleanly and
         * USB enumerates (when VBUS is present) so a broken USB/core image
         * automatically rolls back to the previous slot on reset. */
        if (!ota_rollback_cancelled) {
            if (healthy_passes < 10U) {
                healthy_passes++;
            }
            const bool vbus_present = verikey_power_is_vbus_present();
            if (healthy_passes >= 10U && (!vbus_present || verikey_usb_is_mounted())) {
                esp_err_t ota_err = esp_ota_mark_app_valid_cancel_rollback();
                if (ota_err == ESP_OK) {
                    ESP_LOGI(TAG, "OTA boot health confirmed (vbus=%d, usb_mounted=%d)",
                             (int)vbus_present, (int)verikey_usb_is_mounted());
                }
                ota_rollback_cancelled = true;
            }
        }

        /* Poll local buttons when idle (menu/status refresh in full hardware mode) */
        verikey_btn_t btn = verikey_buttons_poll();
        if (btn != VERIKEY_BTN_NONE) {
            verikey_oled_show_status(verikey_usb_is_mounted() ? "USB Connected" : "Ready",
                                     verikey_power_get_vbat_mv(),
                                     verikey_power_is_vbus_present());
        }

        /* Guarantee >= 1 tick sleep so IDLE1 feeds the Task WDT even at 100 Hz (10 ms/tick) */
        const TickType_t poll_ticks = pdMS_TO_TICKS(5);
        vTaskDelay(poll_ticks > 0 ? poll_ticks : 1);
    }
}

void app_main(void)
{
    /* 1. Register shutdown/panic handler to zeroize DRAM applet PIN caches */
    ESP_ERROR_CHECK(esp_register_shutdown_handler(verikey_shutdown_handler));

    esp_chip_info_t chip_info;
    esp_chip_info(&chip_info);
    uint32_t flash_size = 0;
    (void)esp_flash_get_size(NULL, &flash_size);

    ESP_LOGI(TAG, "VeriKey Phase 1 booting (ESP-IDF %s, profile=%s)",
             esp_get_idf_version(),
#if CONFIG_VERIKEY_HEADLESS_DEVKIT
             "HEADLESS_DEVKIT"
#else
             "FULL_HARDWARE"
#endif
    );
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

    /* 3. Crypto HAL (PSA + standalone Ed25519 + SAR ADC RNG mutex) */
    ESP_ERROR_CHECK(verikey_crypto_hal_init());

    /* 4. 16B-aligned LittleFS + AES-256-GCM record wrapper */
    ESP_ERROR_CHECK(verikey_lfs_init());

    /* 5. OLED (I2C0 or UART0 stub), buttons (4-btn or GPIO0 BOOT), & power manager */
    (void)verikey_oled_init();
    ESP_ERROR_CHECK(verikey_buttons_init());
    ESP_ERROR_CHECK(verikey_power_init(verikey_idle_poweroff_cb));

    /* 6. CanoKey Core & USB Composite (dedicated usb_task on CPU0) */
    ESP_ERROR_CHECK(verikey_canokey_init());
    ESP_ERROR_CHECK(verikey_usb_init());

    /* 7. Spawn canokey_task on CPU1 with generous stack for RSA/ECC/CBOR */
    BaseType_t ok = xTaskCreatePinnedToCore(canokey_task, "canokey_task",
                                            16384, NULL, 5, NULL, 1);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "Failed to create canokey_task");
        esp_restart();
    }

    /* Boot health / OTA rollback cancellation is deferred into canokey_task()
     * once the core loop is healthy and USB mounts (when VBUS is present). */
    verikey_oled_show_status("Ready",
                             verikey_power_get_vbat_mv(),
                             verikey_power_is_vbus_present());
}
