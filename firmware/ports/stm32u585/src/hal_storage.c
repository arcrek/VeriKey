/*
 * VeriKey STM32U585 Storage HAL (128-bit ECC Internal Flash LittleFS + Independent ZMS KV)
 *
 * CRITICAL ARCHITECTURAL INVARIANTS:
 *   1. LittleFS (`canokey_lfs_partition`) uses read_size=16, prog_size=16,
 *      block_size=8192 matching STM32U585 128-bit ECC quad-word flash + 8 KB erase pages.
 *   2. Pre-mount KV store (`vk_kv_*`) and 512B `vk_plat_cfg_*` live strictly in
 *      dedicated `kv_partition` via Zephyr Memory Storage (ZMS, CONFIG_ZMS_NO_DOUBLE_WRITE=y),
 *      NEVER backed by `canokey_lfs` (eliminating circular boot dependency).
 *   3. Fail closed on flash/ZMS I/O error (zero silent ephemeral RAM fallback).
 */

#include "vk_hal_storage.h"
#include "vk_hal_platform.h"

#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/fs/zms.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/flash_map.h>

LOG_MODULE_REGISTER(vk_stm32_stor, LOG_LEVEL_INF);

#define VK_STM32_FLASH_ALIGN     16u    /* STM32U5 128-bit ECC quad-word write granularity */
#define VK_STM32_FLASH_PAGE_SIZE 8192u  /* STM32U5 8 KB flash erase page */
#define VK_KV_MAX_NS_LEN         32u
#define VK_KV_MAX_KEY_LEN        32u
#define VK_KV_MAX_VAL_LEN        600u   /* Fits 512B plat_cfg + header comfortably */
#define VK_KV_RECORD_HDR_LEN     2u

#define VK_PLAT_CFG_KV_NS        "vk_lfs"
#define VK_PLAT_CFG_KV_KEY       "plat_cfg"

/* ---------- Raw Internal Flash Block Backend for LittleFS ---------- */

static const struct flash_area *s_lfs_fa = NULL;
static uint32_t s_lfs_block_size = VK_STM32_FLASH_PAGE_SIZE;
static uint32_t s_lfs_block_count = 0u;

vk_err_t vk_flash_init(vk_flash_cfg_t *out_cfg)
{
    if (out_cfg == NULL) {
        return VK_ERR_INVALID_ARG;
    }

    if (s_lfs_fa == NULL) {
        int rc = flash_area_open(FIXED_PARTITION_ID(canokey_lfs_partition), &s_lfs_fa);
        if (rc != 0 || s_lfs_fa == NULL) {
            LOG_ERR("Failed to open canokey_lfs_partition: %d", rc);
            return VK_ERR_FLASH;
        }
    }

    const struct device *flash_dev = flash_area_get_device(s_lfs_fa);
    if (flash_dev == NULL || !device_is_ready(flash_dev)) {
        LOG_ERR("STM32 internal flash device not ready");
        return VK_ERR_FLASH;
    }

    struct flash_pages_info page_info;
    if (flash_get_page_info_by_offs(flash_dev, s_lfs_fa->fa_off, &page_info) == 0 &&
        page_info.size >= 4096u) {
        s_lfs_block_size = (uint32_t)page_info.size;
    } else {
        s_lfs_block_size = VK_STM32_FLASH_PAGE_SIZE;
    }

    const size_t wbs = flash_get_write_block_size(flash_dev);
    const uint32_t prog_align = (wbs >= VK_STM32_FLASH_ALIGN) ? (uint32_t)wbs : VK_STM32_FLASH_ALIGN;

    if ((s_lfs_fa->fa_size % s_lfs_block_size) != 0u) {
        LOG_ERR("canokey_lfs_partition size (0x%x) not aligned to erase page (%u)",
                (unsigned)s_lfs_fa->fa_size, (unsigned)s_lfs_block_size);
        return VK_ERR_FLASH;
    }

    s_lfs_block_count = (uint32_t)(s_lfs_fa->fa_size / s_lfs_block_size);

    out_cfg->read_size = prog_align;
    out_cfg->prog_size = prog_align;
    out_cfg->block_size = s_lfs_block_size;
    out_cfg->block_count = s_lfs_block_count;
    out_cfg->block_cycles = 500u;

    LOG_INF("LittleFS flash ready: %u blocks x %u B (prog_align=%u B)",
            (unsigned)out_cfg->block_count, (unsigned)out_cfg->block_size,
            (unsigned)out_cfg->prog_size);
    return VK_OK;
}

vk_err_t vk_flash_read(uint32_t block, uint32_t off, void *buf, size_t size)
{
    if (s_lfs_fa == NULL || buf == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    if (block >= s_lfs_block_count || off > s_lfs_block_size || size > s_lfs_block_size - off) {
        return VK_ERR_INVALID_ARG;
    }
    off_t addr = (off_t)((size_t)block * (size_t)s_lfs_block_size + (size_t)off);
    return (flash_area_read(s_lfs_fa, addr, buf, size) == 0) ? VK_OK : VK_ERR_FLASH;
}

vk_err_t vk_flash_prog(uint32_t block, uint32_t off, const void *buf, size_t size)
{
    if (s_lfs_fa == NULL || buf == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    /* Guard STM32U5 128-bit ECC quad-word alignment strictly */
    if ((off % VK_STM32_FLASH_ALIGN) != 0u || (size % VK_STM32_FLASH_ALIGN) != 0u) {
        LOG_ERR("Unaligned 128-bit ECC flash prog (off=%u, size=%u)",
                (unsigned)off, (unsigned)size);
        return VK_ERR_INVALID_ARG;
    }
    if (block >= s_lfs_block_count || off > s_lfs_block_size || size > s_lfs_block_size - off) {
        return VK_ERR_INVALID_ARG;
    }
    off_t addr = (off_t)((size_t)block * (size_t)s_lfs_block_size + (size_t)off);
    return (flash_area_write(s_lfs_fa, addr, buf, size) == 0) ? VK_OK : VK_ERR_FLASH;
}

vk_err_t vk_flash_erase(uint32_t block)
{
    if (s_lfs_fa == NULL) {
        return VK_ERR_STATE;
    }
    if (block >= s_lfs_block_count) {
        return VK_ERR_INVALID_ARG;
    }
    off_t addr = (off_t)((size_t)block * (size_t)s_lfs_block_size);
    return (flash_area_erase(s_lfs_fa, addr, s_lfs_block_size) == 0) ? VK_OK : VK_ERR_FLASH;
}

vk_err_t vk_flash_sync(void)
{
    return VK_OK;
}

/* ---------- Independent Pre-Mount ZMS KV Store (`kv_partition`) ---------- */

static struct zms_fs s_zms;
static bool s_zms_ready = false;
static K_MUTEX_DEFINE(s_kv_mutex);
static uint8_t s_kv_rec_buf[VK_KV_RECORD_HDR_LEN + VK_KV_MAX_NS_LEN + VK_KV_MAX_KEY_LEN + VK_KV_MAX_VAL_LEN];

static vk_err_t ensure_zms_mounted(void)
{
    if (s_zms_ready) {
        return VK_OK;
    }

    const struct device *flash_dev = FIXED_PARTITION_DEVICE(kv_partition);
    if (flash_dev == NULL || !device_is_ready(flash_dev)) {
        LOG_ERR("kv_partition flash device not ready");
        return VK_ERR_FLASH;
    }

    struct flash_pages_info page_info;
    off_t kv_off = FIXED_PARTITION_OFFSET(kv_partition);
    size_t kv_size = FIXED_PARTITION_SIZE(kv_partition);

    int rc = flash_get_page_info_by_offs(flash_dev, kv_off, &page_info);
    if (rc != 0 || page_info.size == 0u) {
        LOG_ERR("Failed to query kv_partition page geometry: %d", rc);
        return VK_ERR_FLASH;
    }

    memset(&s_zms, 0, sizeof(s_zms));
    s_zms.flash_device = flash_dev;
    s_zms.offset = kv_off;
    s_zms.sector_size = (uint32_t)page_info.size;
    s_zms.sector_count = (uint32_t)(kv_size / page_info.size);

    if (s_zms.sector_count < 2u) {
        LOG_ERR("kv_partition requires at least 2 erase sectors (found %u)",
                (unsigned)s_zms.sector_count);
        return VK_ERR_FLASH;
    }

    rc = zms_mount(&s_zms);
    if (rc != 0) {
        LOG_ERR("zms_mount on kv_partition failed: %d (failing closed)", rc);
        return VK_ERR_FLASH;
    }

    s_zms_ready = true;
    LOG_INF("Pre-mount ZMS KV store ready (%u sectors x %u B at 0x%lx)",
            (unsigned)s_zms.sector_count, (unsigned)s_zms.sector_size,
            (unsigned long)s_zms.offset);
    return VK_OK;
}

static uint32_t kv_hash_id(const char *ns, const char *key)
{
    uint32_t h = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)ns; *p != '\0'; ++p) {
        h ^= (uint32_t)*p;
        h *= 16777619u;
    }
    h ^= (uint32_t)':';
    h *= 16777619u;
    for (const unsigned char *p = (const unsigned char *)key; *p != '\0'; ++p) {
        h ^= (uint32_t)*p;
        h *= 16777619u;
    }
    /* Avoid ZMS reserved sentinel ID 0xFFFFFFFFu */
    if (h == 0xFFFFFFFFu) {
        h = 0xFFFFFFFEu;
    }
    return h;
}

vk_err_t vk_kv_get(const char *ns, const char *key, void *out_buf, size_t *inout_len)
{
    if (ns == NULL || key == NULL || out_buf == NULL || inout_len == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    const size_t ns_len = strlen(ns);
    const size_t key_len = strlen(key);
    if (ns_len == 0u || ns_len > VK_KV_MAX_NS_LEN ||
        key_len == 0u || key_len > VK_KV_MAX_KEY_LEN) {
        return VK_ERR_INVALID_ARG;
    }

    k_mutex_lock(&s_kv_mutex, K_FOREVER);
    vk_err_t err = ensure_zms_mounted();
    if (err != VK_OK) {
        k_mutex_unlock(&s_kv_mutex);
        return err;
    }

    const zms_id_t id = (zms_id_t)kv_hash_id(ns, key);

    ssize_t n = zms_read(&s_zms, id, s_kv_rec_buf, sizeof(s_kv_rec_buf));
    if (n == -ENOENT) {
        k_mutex_unlock(&s_kv_mutex);
        return VK_ERR_NOT_FOUND;
    }
    if (n < 0) {
        vk_zeroize(s_kv_rec_buf, sizeof(s_kv_rec_buf));
        k_mutex_unlock(&s_kv_mutex);
        return VK_ERR_FLASH;
    }

    const size_t hdr_total = VK_KV_RECORD_HDR_LEN + ns_len + key_len;
    if ((size_t)n < hdr_total ||
        s_kv_rec_buf[0] != (uint8_t)ns_len ||
        s_kv_rec_buf[1] != (uint8_t)key_len ||
        memcmp(s_kv_rec_buf + VK_KV_RECORD_HDR_LEN, ns, ns_len) != 0 ||
        memcmp(s_kv_rec_buf + VK_KV_RECORD_HDR_LEN + ns_len, key, key_len) != 0) {
        vk_zeroize(s_kv_rec_buf, sizeof(s_kv_rec_buf));
        k_mutex_unlock(&s_kv_mutex);
        return VK_ERR_FLASH;
    }

    const size_t val_len = (size_t)n - hdr_total;
    if (val_len > *inout_len) {
        vk_zeroize(s_kv_rec_buf, sizeof(s_kv_rec_buf));
        k_mutex_unlock(&s_kv_mutex);
        return VK_ERR_NO_MEM;
    }

    if (val_len > 0u) {
        memcpy(out_buf, s_kv_rec_buf + hdr_total, val_len);
    }
    *inout_len = val_len;
    vk_zeroize(s_kv_rec_buf, (size_t)n);
    k_mutex_unlock(&s_kv_mutex);
    return VK_OK;
}

vk_err_t vk_kv_set(const char *ns, const char *key, const void *buf, size_t len)
{
    if (ns == NULL || key == NULL || (buf == NULL && len != 0u)) {
        return VK_ERR_INVALID_ARG;
    }
    const size_t ns_len = strlen(ns);
    const size_t key_len = strlen(key);
    if (ns_len == 0u || ns_len > VK_KV_MAX_NS_LEN ||
        key_len == 0u || key_len > VK_KV_MAX_KEY_LEN ||
        len > VK_KV_MAX_VAL_LEN) {
        return VK_ERR_INVALID_ARG;
    }

    k_mutex_lock(&s_kv_mutex, K_FOREVER);
    vk_err_t err = ensure_zms_mounted();
    if (err != VK_OK) {
        k_mutex_unlock(&s_kv_mutex);
        return err;
    }

    const zms_id_t id = (zms_id_t)kv_hash_id(ns, key);
    const size_t hdr_total = VK_KV_RECORD_HDR_LEN + ns_len + key_len;

    /* Fail loud instead of silently overwriting a different (ns, key) on FNV-1a collision */
    ssize_t existing = zms_read(&s_zms, id, s_kv_rec_buf, sizeof(s_kv_rec_buf));
    if (existing >= 0) {
        const bool same_key = ((size_t)existing >= hdr_total &&
                               s_kv_rec_buf[0] == (uint8_t)ns_len &&
                               s_kv_rec_buf[1] == (uint8_t)key_len &&
                               memcmp(s_kv_rec_buf + VK_KV_RECORD_HDR_LEN, ns, ns_len) == 0 &&
                               memcmp(s_kv_rec_buf + VK_KV_RECORD_HDR_LEN + ns_len, key, key_len) == 0);
        vk_zeroize(s_kv_rec_buf, (size_t)existing);
        if (!same_key) {
            LOG_ERR("ZMS KV hash collision on id=0x%08x (%s:%s)", (unsigned)id, ns, key);
            k_mutex_unlock(&s_kv_mutex);
            return VK_ERR_FLASH;
        }
    } else if (existing != -ENOENT) {
        LOG_ERR("ZMS KV pre-write probe failed (%s:%s): %zd", ns, key, existing);
        vk_zeroize(s_kv_rec_buf, sizeof(s_kv_rec_buf));
        k_mutex_unlock(&s_kv_mutex);
        return VK_ERR_FLASH;
    }

    s_kv_rec_buf[0] = (uint8_t)ns_len;
    s_kv_rec_buf[1] = (uint8_t)key_len;
    memcpy(s_kv_rec_buf + VK_KV_RECORD_HDR_LEN, ns, ns_len);
    memcpy(s_kv_rec_buf + VK_KV_RECORD_HDR_LEN + ns_len, key, key_len);
    if (len > 0u) {
        memcpy(s_kv_rec_buf + hdr_total, buf, len);
    }

    ssize_t rc = zms_write(&s_zms, id, s_kv_rec_buf, hdr_total + len);
    vk_zeroize(s_kv_rec_buf, hdr_total + len);
    k_mutex_unlock(&s_kv_mutex);
    if (rc < 0) {
        LOG_ERR("zms_write failed (%s:%s): %zd", ns, key, rc);
        return VK_ERR_FLASH;
    }
    return VK_OK;
}

vk_err_t vk_kv_delete(const char *ns, const char *key)
{
    if (ns == NULL || key == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    const size_t ns_len = strlen(ns);
    const size_t key_len = strlen(key);
    if (ns_len == 0u || ns_len > VK_KV_MAX_NS_LEN ||
        key_len == 0u || key_len > VK_KV_MAX_KEY_LEN) {
        return VK_ERR_INVALID_ARG;
    }

    k_mutex_lock(&s_kv_mutex, K_FOREVER);
    vk_err_t err = ensure_zms_mounted();
    if (err != VK_OK) {
        k_mutex_unlock(&s_kv_mutex);
        return err;
    }

    const zms_id_t id = (zms_id_t)kv_hash_id(ns, key);
    const size_t hdr_total = VK_KV_RECORD_HDR_LEN + ns_len + key_len;
    ssize_t existing = zms_read(&s_zms, id, s_kv_rec_buf, sizeof(s_kv_rec_buf));
    if (existing == -ENOENT) {
        k_mutex_unlock(&s_kv_mutex);
        return VK_ERR_NOT_FOUND;
    }
    if (existing < 0) {
        vk_zeroize(s_kv_rec_buf, sizeof(s_kv_rec_buf));
        k_mutex_unlock(&s_kv_mutex);
        return VK_ERR_FLASH;
    }
    const bool same_key = ((size_t)existing >= hdr_total &&
                           s_kv_rec_buf[0] == (uint8_t)ns_len &&
                           s_kv_rec_buf[1] == (uint8_t)key_len &&
                           memcmp(s_kv_rec_buf + VK_KV_RECORD_HDR_LEN, ns, ns_len) == 0 &&
                           memcmp(s_kv_rec_buf + VK_KV_RECORD_HDR_LEN + ns_len, key, key_len) == 0);
    vk_zeroize(s_kv_rec_buf, (size_t)existing);
    if (!same_key) {
        k_mutex_unlock(&s_kv_mutex);
        return VK_ERR_NOT_FOUND;
    }

    int rc = zms_delete(&s_zms, id);
    k_mutex_unlock(&s_kv_mutex);
    if (rc == -ENOENT) {
        return VK_ERR_NOT_FOUND;
    }
    return (rc == 0) ? VK_OK : VK_ERR_FLASH;
}

/* ---------- Independent 512-Byte Platform Config Page (ZMS) ---------- */

static K_MUTEX_DEFINE(s_plat_cfg_mutex);
static uint8_t s_plat_cfg_page[VK_PLAT_CFG_PAGE_SIZE];
static bool s_plat_cfg_loaded = false;

static vk_err_t ensure_plat_cfg_loaded_locked(void)
{
    if (s_plat_cfg_loaded) {
        return VK_OK;
    }
    memset(s_plat_cfg_page, 0xFF, sizeof(s_plat_cfg_page));
    size_t len = sizeof(s_plat_cfg_page);
    vk_err_t err = vk_kv_get(VK_PLAT_CFG_KV_NS, VK_PLAT_CFG_KV_KEY, s_plat_cfg_page, &len);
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
    k_mutex_lock(&s_plat_cfg_mutex, K_FOREVER);
    vk_err_t err = ensure_plat_cfg_loaded_locked();
    if (err == VK_OK && len > 0u) {
        memcpy(buf, s_plat_cfg_page + off, len);
    }
    k_mutex_unlock(&s_plat_cfg_mutex);
    return err;
}

vk_err_t vk_plat_cfg_write(const void *page, size_t len)
{
    if (page == NULL || len != VK_PLAT_CFG_PAGE_SIZE) {
        return VK_ERR_INVALID_ARG;
    }
    k_mutex_lock(&s_plat_cfg_mutex, K_FOREVER);
    vk_err_t err = vk_kv_set(VK_PLAT_CFG_KV_NS, VK_PLAT_CFG_KV_KEY, page, VK_PLAT_CFG_PAGE_SIZE);
    if (err == VK_OK) {
        memcpy(s_plat_cfg_page, page, VK_PLAT_CFG_PAGE_SIZE);
        s_plat_cfg_loaded = true;
    }
    k_mutex_unlock(&s_plat_cfg_mutex);
    return err;
}
