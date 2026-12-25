#ifndef VK_HAL_STORAGE_H
#define VK_HAL_STORAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "vk_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * VeriKey Storage HAL Contract (Pure C, SDK-agnostic)
 *
 * CRITICAL ARCHITECTURAL INVARIANTS (PRE-MOUNT & FAIL-CLOSED):
 *   1. `vk_kv_{get,set,delete}` MUST NEVER be backed by `canokey_lfs`!
 *      Backing KV on LittleFS creates a circular boot dependency (keys/config
 *      needed to mount/decrypt LittleFS cannot live inside LittleFS) and risks
 *      ephemeral fallback or accidental auto-format wipes.
 *      Valid independent pre-mount stores include:
 *        - ESP32-S3: encrypted ESP-IDF NVS partition (`nvs` + `nvs_keys`)
 *        - STM32U585 (TZEN=0): dedicated Zephyr NVS/ZMS internal flash partition
 *        - STM32U585 (TF-M /ns): TF-M ITS (for small secrets) + dedicated
 *          Non-Secure flash partition for general KV / `plat_cfg`
 *   2. `vk_plat_cfg_{read,write}` backs canokey-core's 512-byte
 *      `PLATFORM_CONFIG_PAGE_SIZE` independently of both `canokey_lfs` and
 *      TF-M ITS max asset size limits.
 *   3. All storage/KV backends MUST fail closed on I/O or integrity errors
 *      (returning `VK_ERR_FLASH` / `VK_ERR_IO`) rather than silently falling
 *      back to ephemeral RAM state or formatting user credentials.
 */

#define VK_PLAT_CFG_PAGE_SIZE   512u

/* ---------- Raw Block Flash Geometry for LittleFS (`canokey_lfs`) ---------- */

typedef struct {
    uint32_t read_size;     /* e.g. 16B on ESP32-S3 XTS-AES & STM32U585 128-bit ECC */
    uint32_t prog_size;     /* e.g. 16B on ESP32-S3 & STM32U585 128-bit quad-word */
    uint32_t block_size;    /* e.g. 4096B (ESP32-S3) or 8192B (STM32U585 flash page) */
    uint32_t block_count;
    uint32_t block_cycles;  /* Wear-leveling cycle threshold (e.g. 500) */
} vk_flash_cfg_t;

vk_err_t vk_flash_init(vk_flash_cfg_t *out_cfg);
vk_err_t vk_flash_read(uint32_t block, uint32_t off, void *buf, size_t size);
vk_err_t vk_flash_prog(uint32_t block, uint32_t off, const void *buf, size_t size);
vk_err_t vk_flash_erase(uint32_t block);
vk_err_t vk_flash_sync(void);

/* ---------- Independent 512-Byte Platform Config Page ---------- */

vk_err_t vk_plat_cfg_read(size_t off, void *buf, size_t len);
vk_err_t vk_plat_cfg_write(const void *page, size_t len);

/* ---------- Independent Pre-Mount Persistent Key-Value Store ---------- */

/**
 * Read a persistent blob from the pre-mount KV store (never backed by canokey_lfs).
 * On entry, *inout_len holds the capacity of out_buf; on VK_OK, *inout_len holds
 * the exact byte length read. Returns VK_ERR_NOT_FOUND if the key does not exist.
 */
vk_err_t vk_kv_get(const char *ns, const char *key, void *out_buf, size_t *inout_len);

/**
 * Atomically write and commit a persistent blob to the pre-mount KV store
 * (never backed by canokey_lfs). Fails closed on flash/store error.
 */
vk_err_t vk_kv_set(const char *ns, const char *key, const void *buf, size_t len);

/**
 * Delete a key from the pre-mount KV store. Returns VK_OK or VK_ERR_NOT_FOUND.
 */
vk_err_t vk_kv_delete(const char *ns, const char *key);

#ifdef __cplusplus
}
#endif

#endif /* VK_HAL_STORAGE_H */
