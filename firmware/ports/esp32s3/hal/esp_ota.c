/*
 * VeriKey ESP32-S3 OTA HAL (esp_ota_ops + esp_app_desc_t Anti-Downgrade)
 */

#include "vk_hal_ota.h"
#include "vk_config.h"

#include <inttypes.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_log.h"
#include "esp_ota_ops.h"

static const char *TAG = "vk_esp_ota";

#define ESP_OTA_APP_DESC_OFFSET (sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t))
#define ESP_OTA_MIN_HEADER_LEN  (ESP_OTA_APP_DESC_OFFSET + sizeof(esp_app_desc_t))

static esp_ota_handle_t s_ota_handle = 0;
static const esp_partition_t *s_update_part = NULL;

vk_err_t vk_ota_get_backend_info(vk_ota_backend_info_t *out_info)
{
    if (out_info == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    memset(out_info, 0, sizeof(*out_info));

    const esp_partition_t *running = esp_ota_get_running_partition();
    const esp_partition_t *next = esp_ota_get_next_update_partition(NULL);
    const esp_app_desc_t *desc = esp_app_get_description();

    out_info->running_slot = 0xFFu;
    if (running != NULL && running->subtype >= ESP_PARTITION_SUBTYPE_APP_OTA_MIN) {
        out_info->running_slot = (uint8_t)(running->subtype - ESP_PARTITION_SUBTYPE_APP_OTA_MIN);
    }
    out_info->mcu_id = VK_MCU_ESP32S3;
    out_info->ota_format = VK_OTA_FORMAT_ESP_IDF;
    out_info->flags = 0u;
    out_info->max_image_size = (next != NULL) ? next->size : 0u;
    out_info->min_header_size = (uint32_t)ESP_OTA_MIN_HEADER_LEN;

    if (desc != NULL) {
        memcpy(out_info->fw_version, desc->version, VK_OTA_VERSION_STR_LEN);
    }

    const char *preset = VK_CFG_BOARD_PRESET;
    if (preset != NULL) {
        size_t len = strlen(preset);
        if (len > VK_OTA_BOARD_PRESET_LEN) {
            len = VK_OTA_BOARD_PRESET_LEN;
        }
        memcpy(out_info->board_preset, preset, len);
    }
    return VK_OK;
}

vk_err_t vk_ota_begin(uint32_t total_size)
{
    const esp_partition_t *next = esp_ota_get_next_update_partition(NULL);
    if (next == NULL || total_size > next->size) {
        return VK_ERR_INVALID_ARG;
    }
    if (s_ota_handle != 0) {
        (void)esp_ota_abort(s_ota_handle);
        s_ota_handle = 0;
    }

    esp_err_t err = esp_ota_begin(next, OTA_WITH_SEQUENTIAL_WRITES, &s_ota_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_begin failed: %s", esp_err_to_name(err));
        s_ota_handle = 0;
        s_update_part = NULL;
        return VK_ERR_FLASH;
    }
    s_update_part = next;
    ESP_LOGI(TAG, "Opened OTA partition '%s' (size=%" PRIu32 ")", next->label, total_size);
    return VK_OK;
}

vk_err_t vk_ota_write(const uint8_t *data, size_t len)
{
    if (s_ota_handle == 0 || data == NULL || len == 0u) {
        return VK_ERR_STATE;
    }
    esp_err_t err = esp_ota_write(s_ota_handle, data, len);
    return (err == ESP_OK) ? VK_OK : VK_ERR_FLASH;
}

vk_err_t vk_ota_verify_header(const uint8_t *header_buf, size_t header_len, uint32_t total_size)
{
    (void)total_size;
    if (header_buf == NULL || header_len < ESP_OTA_MIN_HEADER_LEN) {
        return VK_ERR_INVALID_ARG;
    }

    esp_app_desc_t new_desc;
    memcpy(&new_desc, header_buf + ESP_OTA_APP_DESC_OFFSET, sizeof(new_desc));
    if (new_desc.magic_word != ESP_APP_DESC_MAGIC_WORD) {
        ESP_LOGE(TAG, "Invalid esp_app_desc_t magic: 0x%08" PRIX32, new_desc.magic_word);
        return VK_ERR_INVALID_ARG;
    }

    const esp_app_desc_t *running_desc = esp_app_get_description();
    if (running_desc != NULL && new_desc.secure_version < running_desc->secure_version) {
        ESP_LOGE(TAG, "OTA anti-downgrade rejected (new=%" PRIu32 " < current=%" PRIu32 ")",
                 new_desc.secure_version, running_desc->secure_version);
        return VK_ERR_AUTH;
    }
    return VK_OK;
}

vk_err_t vk_ota_commit(void)
{
    if (s_ota_handle == 0 || s_update_part == NULL) {
        return VK_ERR_STATE;
    }
    esp_err_t err = esp_ota_end(s_ota_handle);
    s_ota_handle = 0;
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_end failed: %s", esp_err_to_name(err));
        s_update_part = NULL;
        return VK_ERR_FLASH;
    }

    err = esp_ota_set_boot_partition(s_update_part);
    s_update_part = NULL;
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_set_boot_partition failed: %s", esp_err_to_name(err));
        return VK_ERR_FLASH;
    }
    return VK_OK;
}

void vk_ota_abort(void)
{
    if (s_ota_handle != 0) {
        (void)esp_ota_abort(s_ota_handle);
        s_ota_handle = 0;
    }
    s_update_part = NULL;
}

vk_err_t vk_ota_confirm_boot_health(void)
{
    esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
    return (err == ESP_OK) ? VK_OK : VK_ERR_FLASH;
}
