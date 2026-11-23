#include <inttypes.h>
#include <stdio.h>

#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"

static const char *TAG = "verikey";

void app_main(void)
{
    esp_chip_info_t chip_info;
    esp_chip_info(&chip_info);

    uint32_t flash_size = 0;
    if (esp_flash_get_size(NULL, &flash_size) != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read flash size");
    }

    ESP_LOGI(TAG, "VeriKey initialized (ESP-IDF %s)", esp_get_idf_version());
    ESP_LOGI(TAG, "Target: ESP32-S3 rev v%d.%d, %d cores, %" PRIu32 " MB flash, PSRAM disabled",
             chip_info.revision / 100, chip_info.revision % 100,
             chip_info.cores, flash_size / (1024 * 1024));
    ESP_LOGI(TAG, "Free internal heap: %" PRIu32 " bytes", esp_get_free_heap_size());

    esp_ota_mark_app_valid_cancel_rollback();
}
