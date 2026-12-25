/*
 * VeriKey ESP32-S3 Storage HAL (canokey_lfs Partition + Independent NVS Store)
 *
 * - canokey_lfs (data, subtype 0x83, 256 KB, 16-byte aligned for XTS-AES)
 * - vk_plat_cfg_{read,write} and vk_kv_{get,set,delete} live strictly in
 *   ESP-IDF NVS (never backed by canokey_lfs) and fail closed on I/O error.
 */

#include "vk_hal_storage.h"

#include <string.h>
#include "esp_log.h"
#include "esp_partition.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "vk_esp_stor";

#define VK_LFS_PARTITION_LABEL   "canokey_lfs"
#define VK_LFS_PARTITION_SUBTYPE 0x83
#define VK_PLAT_CFG_NVS_NS       "vk_lfs"
#define VK_PLAT_CFG_NVS_KEY      "plat_cfg"

static const esp_partition_t *s_lfs_part = NULL;
static uint32_t s_block_size = 4096u;
static uint8_t s_plat_cfg_page[VK_PLAT_CFG_PAGE_SIZE];
static bool s_plat_cfg_loaded = false;

/* ---------- Raw Block Flash for LittleFS ---------- */

vk_err_t vk_flash_init(vk_flash_cfg_t *out_cfg)
{
    if (out_cfg == NULL) {
        return VK_ERR_INVALID_ARG;
    }

    s_lfs_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                          (esp_partition_subtype_t)VK_LFS_PARTITION_SUBTYPE,
                                          VK_LFS_PARTITION_LABEL);
    if (s_lfs_part == NULL) {
        ESP_LOGE(TAG, "Partition '%s' (subtype 0x%02X) not found",
                 VK_LFS_PARTITION_LABEL, VK_LFS_PARTITION_SUBTYPE);
        return VK_ERR_NOT_FOUND;
    }

    s_block_size = 4096u;
    out_cfg->read_size = 16u;
    out_cfg->prog_size = 16u;
    out_cfg->block_size = s_block_size;
    out_cfg->block_count = s_lfs_part->size / s_block_size;
    out_cfg->block_cycles = 500u;
    return VK_OK;
}

vk_err_t vk_flash_read(uint32_t block, uint32_t off, void *buf, size_t size)
{
    if (s_lfs_part == NULL || buf == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    size_t addr = (size_t)block * s_block_size + off;
    return (esp_partition_read(s_lfs_part, addr, buf, size) == ESP_OK) ? VK_OK : VK_ERR_FLASH;
}

vk_err_t vk_flash_prog(uint32_t block, uint32_t off, const void *buf, size_t size)
{
    if (s_lfs_part == NULL || buf == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    size_t addr = (size_t)block * s_block_size + off;
    return (esp_partition_write(s_lfs_part, addr, buf, size) == ESP_OK) ? VK_OK : VK_ERR_FLASH;
}

vk_err_t vk_flash_erase(uint32_t block)
{
    if (s_lfs_part == NULL) {
        return VK_ERR_STATE;
    }
    size_t addr = (size_t)block * s_block_size;
    return (esp_partition_erase_range(s_lfs_part, addr, s_block_size) == ESP_OK) ? VK_OK : VK_ERR_FLASH;
}

vk_err_t vk_flash_sync(void)
{
    return VK_OK;
}

/* ---------- Independent 512-Byte Platform Config Page (NVS) ---------- */

static vk_err_t ensure_plat_cfg_loaded(void)
{
    if (s_plat_cfg_loaded) {
        return VK_OK;
    }
    memset(s_plat_cfg_page, 0xFF, sizeof(s_plat_cfg_page));
    size_t len = sizeof(s_plat_cfg_page);
    vk_err_t err = vk_kv_get(VK_PLAT_CFG_NVS_NS, VK_PLAT_CFG_NVS_KEY, s_plat_cfg_page, &len);
    if (err != VK_OK && err != VK_ERR_NOT_FOUND) {
        return err;
    }
    s_plat_cfg_loaded = true;
    return VK_OK;
}

vk_err_t vk_plat_cfg_read(size_t off, void *buf, size_t len)
{
    if (buf == NULL || off > VK_PLAT_CFG_PAGE_SIZE || len > VK_PLAT_CFG_PAGE_SIZE - off) {
        return VK_ERR_INVALID_ARG;
    }
    vk_err_t err = ensure_plat_cfg_loaded();
    if (err != VK_OK) {
        return err;
    }
    if (len > 0u) {
        memcpy(buf, s_plat_cfg_page + off, len);
    }
    return VK_OK;
}

vk_err_t vk_plat_cfg_write(const void *page, size_t len)
{
    if (page == NULL || len != VK_PLAT_CFG_PAGE_SIZE) {
        return VK_ERR_INVALID_ARG;
    }
    vk_err_t err = vk_kv_set(VK_PLAT_CFG_NVS_NS, VK_PLAT_CFG_NVS_KEY, page, VK_PLAT_CFG_PAGE_SIZE);
    if (err != VK_OK) {
        return err;
    }
    memcpy(s_plat_cfg_page, page, VK_PLAT_CFG_PAGE_SIZE);
    s_plat_cfg_loaded = true;
    return VK_OK;
}

/* ---------- Independent Pre-Mount NVS KV Store (Fail-Closed) ---------- */

vk_err_t vk_kv_get(const char *ns, const char *key, void *out_buf, size_t *inout_len)
{
    if (ns == NULL || key == NULL || out_buf == NULL || inout_len == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(ns, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return VK_ERR_NOT_FOUND;
    }
    if (err != ESP_OK) {
        return VK_ERR_FLASH;
    }

    size_t len = *inout_len;
    err = nvs_get_blob(h, key, out_buf, &len);
    nvs_close(h);

    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return VK_ERR_NOT_FOUND;
    }
    if (err == ESP_ERR_NVS_INVALID_LENGTH) {
        return VK_ERR_NO_MEM;
    }
    if (err != ESP_OK) {
        return VK_ERR_FLASH;
    }
    *inout_len = len;
    return VK_OK;
}

vk_err_t vk_kv_set(const char *ns, const char *key, const void *buf, size_t len)
{
    if (ns == NULL || key == NULL || (buf == NULL && len != 0u)) {
        return VK_ERR_INVALID_ARG;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(ns, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return VK_ERR_FLASH;
    }
    err = nvs_set_blob(h, key, buf, len);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return (err == ESP_OK) ? VK_OK : VK_ERR_FLASH;
}

vk_err_t vk_kv_delete(const char *ns, const char *key)
{
    if (ns == NULL || key == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(ns, NVS_READWRITE, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return VK_ERR_NOT_FOUND;
    }
    if (err != ESP_OK) {
        return VK_ERR_FLASH;
    }
    err = nvs_erase_key(h, key);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return VK_ERR_NOT_FOUND;
    }
    return (err == ESP_OK) ? VK_OK : VK_ERR_FLASH;
}
