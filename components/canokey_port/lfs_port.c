/*
 * VeriKey LittleFS Port (16-Byte Flash-Encryption-Safe Alignment + AES-256-GCM Record Wrapper)
 *
 * - Partition "canokey_lfs" (data, subtype 0x83, 256 KB) stays UNFLAGGED at the
 *   raw flash layer so ESP32-S3 XTS-AES Flash Encryption never corrupts NOR
 *   1->0 appends on erased 0xFF pages.
 * - read_size = 16, prog_size = 16, block_size = 4096, cache_size = LFS_CACHE_SIZE (512).
 * - Sensitive records are authenticated-encrypted with AES-256-GCM keyed from a
 *   256-bit master key stored in nvs_keys-protected NVS ("vk_lfs" / "lfs_mk").
 */

#include "verikey_canokey_port.h"

#include <string.h>
#include "esp_log.h"
#include "esp_partition.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "psa/crypto.h"
#include "mbedtls/platform_util.h"

#include <apdu.h>
#include <applets.h>
#include <ctap.h>
#include <device-config.h>
#include <fs.h>
#include <lfs.h>
#include <platform-config.h>
#include <rand.h>

static const char *TAG = "vk_lfs";

#define VK_LFS_PARTITION_LABEL  "canokey_lfs"
#define VK_LFS_PARTITION_SUBTYPE 0x83
#define VK_LFS_NVS_NS           "vk_lfs"
#define VK_LFS_NVS_MK           "lfs_mk"
#define VK_LFS_NVS_PLAT_CFG     "plat_cfg"
#define VK_LFS_GCM_NONCE_LEN    12
#define VK_LFS_GCM_TAG_LEN      16
#define VK_LFS_REC_MAGIC_0      'V'
#define VK_LFS_REC_MAGIC_1      'K'
#define VK_LFS_REC_VERSION      0x01

static const esp_partition_t *s_lfs_part = NULL;
static uint8_t s_lfs_master_key[32];
static bool s_lfs_mounted = false;
static uint8_t s_plat_cfg_page[PLATFORM_CONFIG_PAGE_SIZE];
static bool s_plat_cfg_loaded = false;

/* ---------- canokey-core/include/platform-config.h NVS Backing ---------- */

static void ensure_plat_cfg_loaded(void)
{
    if (s_plat_cfg_loaded) return;
    memset(s_plat_cfg_page, 0xFF, sizeof(s_plat_cfg_page));
    nvs_handle_t h;
    if (nvs_open(VK_LFS_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        size_t len = sizeof(s_plat_cfg_page);
        (void)nvs_get_blob(h, VK_LFS_NVS_PLAT_CFG, s_plat_cfg_page, &len);
        nvs_close(h);
    }
    s_plat_cfg_loaded = true;
}

int platform_config_page_read(size_t off, void *buf, size_t len)
{
    if (buf == NULL || off > PLATFORM_CONFIG_PAGE_SIZE || len > PLATFORM_CONFIG_PAGE_SIZE - off) {
        return -1;
    }
    ensure_plat_cfg_loaded();
    if (len > 0) {
        memcpy(buf, s_plat_cfg_page + off, len);
    }
    return 0;
}

int platform_config_page_write(const void *page, size_t len)
{
    if (page == NULL || len != PLATFORM_CONFIG_PAGE_SIZE) {
        return -1;
    }
    memcpy(s_plat_cfg_page, page, PLATFORM_CONFIG_PAGE_SIZE);
    s_plat_cfg_loaded = true;

    nvs_handle_t h;
    esp_err_t err = nvs_open(VK_LFS_NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return -1;
    }
    err = nvs_set_blob(h, VK_LFS_NVS_PLAT_CFG, s_plat_cfg_page, PLATFORM_CONFIG_PAGE_SIZE);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return (err == ESP_OK) ? 0 : -1;
}

static uint8_t s_read_buf[LFS_CACHE_SIZE];
static uint8_t s_prog_buf[LFS_CACHE_SIZE];
static uint8_t s_lookahead_buf[32];

static int lfs_part_read(const struct lfs_config *c, lfs_block_t block,
                         lfs_off_t off, void *buffer, lfs_size_t size)
{
    const esp_partition_t *part = (const esp_partition_t *)c->context;
    size_t addr = (size_t)block * c->block_size + off;
    return (esp_partition_read(part, addr, buffer, size) == ESP_OK) ? LFS_ERR_OK : LFS_ERR_IO;
}

static int lfs_part_prog(const struct lfs_config *c, lfs_block_t block,
                         lfs_off_t off, const void *buffer, lfs_size_t size)
{
    const esp_partition_t *part = (const esp_partition_t *)c->context;
    size_t addr = (size_t)block * c->block_size + off;
    return (esp_partition_write(part, addr, buffer, size) == ESP_OK) ? LFS_ERR_OK : LFS_ERR_IO;
}

static int lfs_part_erase(const struct lfs_config *c, lfs_block_t block)
{
    const esp_partition_t *part = (const esp_partition_t *)c->context;
    size_t addr = (size_t)block * c->block_size;
    return (esp_partition_erase_range(part, addr, c->block_size) == ESP_OK) ? LFS_ERR_OK : LFS_ERR_IO;
}

static int lfs_part_sync(const struct lfs_config *c)
{
    (void)c;
    return LFS_ERR_OK;
}

static struct lfs_config s_lfs_cfg = {
    .read = lfs_part_read,
    .prog = lfs_part_prog,
    .erase = lfs_part_erase,
    .sync = lfs_part_sync,
    .read_size = 16,
    .prog_size = 16,
    .block_size = 4096,
    .block_count = 0,
    .block_cycles = 500,
    .cache_size = LFS_CACHE_SIZE,
    .lookahead_size = sizeof(s_lookahead_buf),
    .read_buffer = s_read_buf,
    .prog_buffer = s_prog_buf,
    .lookahead_buffer = s_lookahead_buf,
};

static esp_err_t load_or_create_lfs_master_key(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(VK_LFS_NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    size_t len = sizeof(s_lfs_master_key);
    err = nvs_get_blob(h, VK_LFS_NVS_MK, s_lfs_master_key, &len);
    if (err != ESP_OK || len != sizeof(s_lfs_master_key)) {
        random_buffer(s_lfs_master_key, sizeof(s_lfs_master_key));
        err = nvs_set_blob(h, VK_LFS_NVS_MK, s_lfs_master_key, sizeof(s_lfs_master_key));
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
    }
    nvs_close(h);
    return err;
}

/* Phase 1-3 development FIDO2 attestation key/cert (canokey-core virt-card test cert;
 * replaced by per-device NXP SE050 hardware attestation in Phase 4). */
static void ensure_fido_dev_attestation(void)
{
    if (get_file_size("ctap_cert") > 0) {
        return;
    }

    static const uint8_t dev_priv_key[32] = {
        0x46, 0x5b, 0x44, 0x5d, 0x8e, 0x78, 0x34, 0x53, 0xf7, 0x4b, 0x90,
        0x00, 0xd2, 0x20, 0x32, 0x51, 0x99, 0x5e, 0x12, 0xdc, 0xd1, 0x21,
        0xa1, 0x9c, 0xea, 0x09, 0x5a, 0xfc, 0xf8, 0xe9, 0xeb, 0x75
    };
    static const uint8_t dev_cert[] = {
        0x30, 0x82, 0x02, 0x77, 0x30, 0x82, 0x01, 0x5f, 0xa0, 0x03, 0x02, 0x01, 0x02, 0x02, 0x01, 0x15, 0x30, 0x0d, 0x06,
        0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b, 0x05, 0x00, 0x30, 0x31, 0x31, 0x2f, 0x30, 0x2d, 0x06,
        0x03, 0x55, 0x04, 0x03, 0x0c, 0x26, 0x43, 0x61, 0x6e, 0x6f, 0x4b, 0x65, 0x79, 0x73, 0x20, 0x46, 0x49, 0x44, 0x4f,
        0x20, 0x41, 0x74, 0x74, 0x65, 0x73, 0x74, 0x61, 0x74, 0x69, 0x6f, 0x6e, 0x20, 0x52, 0x6f, 0x6f, 0x74, 0x20, 0x43,
        0x41, 0x20, 0x4e, 0x6f, 0x2e, 0x31, 0x30, 0x1e, 0x17, 0x0d, 0x32, 0x31, 0x31, 0x30, 0x32, 0x37, 0x31, 0x36, 0x33,
        0x31, 0x31, 0x39, 0x5a, 0x17, 0x0d, 0x33, 0x31, 0x30, 0x37, 0x32, 0x37, 0x31, 0x36, 0x33, 0x31, 0x31, 0x39, 0x5a,
        0x30, 0x66, 0x31, 0x20, 0x30, 0x1e, 0x06, 0x03, 0x55, 0x04, 0x03, 0x0c, 0x17, 0x43, 0x61, 0x6e, 0x6f, 0x4b, 0x65,
        0x79, 0x20, 0x53, 0x65, 0x72, 0x69, 0x61, 0x6c, 0x20, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x22,
        0x30, 0x20, 0x06, 0x03, 0x55, 0x04, 0x0b, 0x0c, 0x19, 0x41, 0x75, 0x74, 0x68, 0x65, 0x6e, 0x74, 0x69, 0x63, 0x61,
        0x74, 0x6f, 0x72, 0x20, 0x41, 0x74, 0x74, 0x65, 0x73, 0x74, 0x61, 0x74, 0x69, 0x6f, 0x6e, 0x31, 0x11, 0x30, 0x0f,
        0x06, 0x03, 0x55, 0x04, 0x0a, 0x0c, 0x08, 0x43, 0x61, 0x6e, 0x6f, 0x4b, 0x65, 0x79, 0x73, 0x31, 0x0b, 0x30, 0x09,
        0x06, 0x03, 0x55, 0x04, 0x06, 0x13, 0x02, 0x43, 0x4e, 0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce,
        0x3d, 0x02, 0x01, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00, 0x04, 0x2c, 0x11,
        0x4a, 0x50, 0x45, 0x41, 0x4a, 0x6b, 0x22, 0x8c, 0x0c, 0xc4, 0xf7, 0x7a, 0x18, 0xfc, 0x5d, 0x1c, 0x6e, 0x97, 0x54,
        0xe7, 0xaf, 0x94, 0x72, 0x44, 0xfe, 0xc7, 0x60, 0x7c, 0xed, 0x5a, 0xc8, 0xa0, 0x3a, 0x74, 0xe3, 0x80, 0x86, 0xb1,
        0xb5, 0xf2, 0xd7, 0x2e, 0x5d, 0x2a, 0xcf, 0x51, 0x77, 0x38, 0x2e, 0x2f, 0x60, 0x76, 0xe5, 0x25, 0xe7, 0x9a, 0x92,
        0xa5, 0xa1, 0xa6, 0x0b, 0x2c, 0xa3, 0x30, 0x30, 0x2e, 0x30, 0x09, 0x06, 0x03, 0x55, 0x1d, 0x13, 0x04, 0x02, 0x30,
        0x00, 0x30, 0x21, 0x06, 0x0b, 0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0xe5, 0x1c, 0x01, 0x01, 0x04, 0x04, 0x12, 0x04,
        0x10, 0x24, 0x4e, 0xb2, 0x9e, 0xe0, 0x90, 0x4e, 0x49, 0x81, 0xfe, 0x1f, 0x20, 0xf8, 0xd3, 0xb8, 0xf4, 0x30, 0x0d,
        0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b, 0x05, 0x00, 0x03, 0x82, 0x01, 0x01, 0x00, 0x7c,
        0x28, 0x27, 0x67, 0x06, 0x65, 0xd6, 0x31, 0x78, 0xda, 0xe8, 0x9e, 0xc0, 0xac, 0x93, 0xc1, 0xb5, 0xd2, 0x56, 0xaf,
        0xf6, 0x1d, 0x0b, 0x01, 0x5d, 0xc1, 0x1a, 0x04, 0xf5, 0xc2, 0xf7, 0x00, 0x9b, 0xac, 0xf6, 0xaf, 0xe0, 0xc9, 0x23,
        0x93, 0xb4, 0x9f, 0xe0, 0x7e, 0xb1, 0x22, 0xd8, 0xbe, 0x0f, 0xa8, 0x9d, 0x32, 0x5f, 0x53, 0x78, 0xe4, 0x11, 0x90,
        0xb2, 0x58, 0xa1, 0x0c, 0x0f, 0x0d, 0x07, 0x68, 0xdb, 0xea, 0x4e, 0xb5, 0x0c, 0xff, 0x7e, 0x7a, 0x93, 0x80, 0xcc,
        0x51, 0xa0, 0x6d, 0x49, 0x1b, 0x28, 0x34, 0x57, 0xb5, 0xcd, 0xf0, 0xc3, 0x1c, 0x32, 0x9e, 0xcb, 0x5a, 0x9d, 0x32,
        0x44, 0xd0, 0x6b, 0x9a, 0x7b, 0x7b, 0x56, 0xfe, 0x6f, 0xac, 0xb7, 0xa8, 0x51, 0x55, 0x57, 0x39, 0x5d, 0xe2, 0x0e,
        0xba, 0xdd, 0xe8, 0x25, 0x64, 0x72, 0x9f, 0x88, 0xfc, 0x93, 0x1b, 0xff, 0x62, 0x3e, 0xf2, 0xd3, 0x1c, 0x6f, 0xd4,
        0xf7, 0xbe, 0xfc, 0xea, 0x51, 0x86, 0xbd, 0xff, 0x78, 0xda, 0xef, 0x92, 0x3b, 0xc2, 0x3e, 0xe5, 0x5c, 0xb9, 0x3c,
        0x4c, 0xf2, 0xff, 0x09, 0xf8, 0x77, 0xa7, 0x2d, 0x87, 0x7e, 0x8d, 0x3a, 0x08, 0xa2, 0xec, 0x1d, 0xf4, 0x5c, 0xb9,
        0x7c, 0x8b, 0x86, 0xda, 0xc0, 0xfb, 0x5b, 0xb9, 0x22, 0x80, 0x19, 0x18, 0x31, 0xe4, 0x69, 0xa2, 0x92, 0xa4, 0x7e,
        0x83, 0x75, 0xd0, 0x60, 0x5d, 0x7d, 0x41, 0x9c, 0xbf, 0x56, 0x74, 0xcb, 0x6a, 0xc4, 0x48, 0x96, 0x8c, 0x8a, 0x63,
        0xdf, 0xe2, 0x1c, 0xaf, 0x49, 0xb9, 0x3d, 0xaf, 0x29, 0x86, 0x0a, 0x7a, 0xc7, 0x8c, 0x4e, 0x73, 0x05, 0xa9, 0x8d,
        0x1d, 0xb4, 0xd4, 0x33, 0x6c, 0x0b, 0x64, 0xaf, 0x3a, 0xb1, 0xe1, 0xb7, 0x29, 0xde, 0x3b, 0xe6, 0x6b, 0xdb, 0xf2,
        0x59, 0xa4, 0x60, 0x4c, 0x68, 0x72, 0x47, 0x7a
    };

    uint8_t rbuf[16];
    CAPDU capdu = {0};
    RAPDU rapdu = { .data = rbuf, .len = 0, .sw = 0 };

    capdu.data = (uint8_t *)dev_priv_key;
    capdu.lc = sizeof(dev_priv_key);
    (void)ctap_install_private_key(&capdu, &rapdu);

    capdu.data = (uint8_t *)dev_cert;
    capdu.lc = sizeof(dev_cert);
    (void)ctap_install_cert(&capdu, &rapdu);

    ESP_LOGI(TAG, "Provisioned Phase 1-3 FIDO2 dev attestation key & X.509 cert (%u bytes)",
             (unsigned)sizeof(dev_cert));
}

esp_err_t verikey_lfs_init(void)
{
    if (s_lfs_mounted) {
        return ESP_OK;
    }

    s_lfs_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                          (esp_partition_subtype_t)VK_LFS_PARTITION_SUBTYPE,
                                          VK_LFS_PARTITION_LABEL);
    if (s_lfs_part == NULL) {
        ESP_LOGE(TAG, "Partition '%s' (subtype 0x%02X) not found",
                 VK_LFS_PARTITION_LABEL, VK_LFS_PARTITION_SUBTYPE);
        return ESP_ERR_NOT_FOUND;
    }

    esp_err_t err = load_or_create_lfs_master_key();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "NVS LFS master key unavailable (%s), using ephemeral RAM key",
                 esp_err_to_name(err));
        random_buffer(s_lfs_master_key, sizeof(s_lfs_master_key));
    }

    s_lfs_cfg.context = (void *)s_lfs_part;
    s_lfs_cfg.block_count = s_lfs_part->size / s_lfs_cfg.block_size;

    int lfs_err = fs_mount(&s_lfs_cfg);
    if (lfs_err != LFS_ERR_OK || !device_config_is_initialized()) {
        ESP_LOGW(TAG, "Formatting '%s' (%u blocks, 16B aligned; mount=%d init=%u)",
                 VK_LFS_PARTITION_LABEL, (unsigned)s_lfs_cfg.block_count,
                 lfs_err, (unsigned)device_config_is_initialized());
        lfs_err = fs_format(&s_lfs_cfg);
        if (lfs_err != LFS_ERR_OK) {
            ESP_LOGE(TAG, "fs_format failed: %d", lfs_err);
            return ESP_FAIL;
        }
        lfs_err = fs_mount(&s_lfs_cfg);
        if (lfs_err != LFS_ERR_OK) {
            ESP_LOGE(TAG, "fs_mount after format failed: %d", lfs_err);
            return ESP_FAIL;
        }
        if (applets_install() != 0) {
            ESP_LOGE(TAG, "applets_install failed after fresh format");
            return ESP_FAIL;
        }
        if (device_config_mark_initialized() != 0) {
            ESP_LOGE(TAG, "device_config_mark_initialized failed");
            return ESP_FAIL;
        }
    } else if (applets_install() != 0) {
        ESP_LOGE(TAG, "applets_install failed");
        return ESP_FAIL;
    }

    ensure_fido_dev_attestation();
    s_lfs_mounted = true;
    ESP_LOGI(TAG, "LittleFS mounted (%u KiB total, %u KiB used)",
             (unsigned)get_fs_size(), (unsigned)get_fs_usage());
    return ESP_OK;
}

esp_err_t verikey_lfs_format_and_reset(void)
{
    if (s_lfs_part == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    int lfs_err = fs_format(&s_lfs_cfg);
    if (lfs_err != LFS_ERR_OK) {
        return ESP_FAIL;
    }
    lfs_err = fs_mount(&s_lfs_cfg);
    if (lfs_err != LFS_ERR_OK) {
        return ESP_FAIL;
    }
    if (applets_install() != 0) {
        return ESP_FAIL;
    }
    ensure_fido_dev_attestation();
    s_lfs_mounted = true;
    return ESP_OK;
}

esp_err_t verikey_lfs_encrypt_record(const char *record_id,
                                     const uint8_t *plaintext, size_t pt_len,
                                     uint8_t *out_buf, size_t *out_len)
{
    if (record_id == NULL || plaintext == NULL || out_buf == NULL || out_len == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    /* Header: 3B ('V','K',ver) + 12B nonce + ciphertext + 16B GCM tag */
    const size_t overhead = 3 + VK_LFS_GCM_NONCE_LEN + VK_LFS_GCM_TAG_LEN;
    if (*out_len < pt_len + overhead) {
        return ESP_ERR_INVALID_SIZE;
    }

    out_buf[0] = VK_LFS_REC_MAGIC_0;
    out_buf[1] = VK_LFS_REC_MAGIC_1;
    out_buf[2] = VK_LFS_REC_VERSION;
    uint8_t *nonce = out_buf + 3;
    uint8_t *ct = nonce + VK_LFS_GCM_NONCE_LEN;
    random_buffer(nonce, VK_LFS_GCM_NONCE_LEN);

    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&attr, 256);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_ENCRYPT);
    psa_set_key_algorithm(&attr, PSA_ALG_GCM);

    psa_key_id_t id = 0;
    if (psa_import_key(&attr, s_lfs_master_key, sizeof(s_lfs_master_key), &id) != PSA_SUCCESS) {
        return ESP_FAIL;
    }
    size_t ct_len = 0;
    psa_status_t st = psa_aead_encrypt(id, PSA_ALG_GCM,
                                       nonce, VK_LFS_GCM_NONCE_LEN,
                                       (const uint8_t *)record_id, strlen(record_id),
                                       plaintext, pt_len,
                                       ct, pt_len + VK_LFS_GCM_TAG_LEN, &ct_len);
    psa_destroy_key(id);
    if (st != PSA_SUCCESS) {
        return ESP_FAIL;
    }
    *out_len = 3 + VK_LFS_GCM_NONCE_LEN + ct_len;
    return ESP_OK;
}

esp_err_t verikey_lfs_decrypt_record(const char *record_id,
                                     const uint8_t *ciphertext, size_t ct_len,
                                     uint8_t *out_buf, size_t *out_len)
{
    const size_t overhead = 3 + VK_LFS_GCM_NONCE_LEN + VK_LFS_GCM_TAG_LEN;
    if (record_id == NULL || ciphertext == NULL || out_buf == NULL || out_len == NULL ||
        ct_len < overhead) {
        return ESP_ERR_INVALID_ARG;
    }
    if (ciphertext[0] != VK_LFS_REC_MAGIC_0 ||
        ciphertext[1] != VK_LFS_REC_MAGIC_1 ||
        ciphertext[2] != VK_LFS_REC_VERSION) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    const uint8_t *nonce = ciphertext + 3;
    const uint8_t *ct = nonce + VK_LFS_GCM_NONCE_LEN;
    const size_t enc_len = ct_len - (3 + VK_LFS_GCM_NONCE_LEN);

    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&attr, 256);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_DECRYPT);
    psa_set_key_algorithm(&attr, PSA_ALG_GCM);

    psa_key_id_t id = 0;
    if (psa_import_key(&attr, s_lfs_master_key, sizeof(s_lfs_master_key), &id) != PSA_SUCCESS) {
        return ESP_FAIL;
    }
    size_t pt_len = 0;
    psa_status_t st = psa_aead_decrypt(id, PSA_ALG_GCM,
                                       nonce, VK_LFS_GCM_NONCE_LEN,
                                       (const uint8_t *)record_id, strlen(record_id),
                                       ct, enc_len,
                                       out_buf, *out_len, &pt_len);
    psa_destroy_key(id);
    if (st != PSA_SUCCESS) {
        return ESP_ERR_INVALID_MAC;
    }
    *out_len = pt_len;
    return ESP_OK;
}
