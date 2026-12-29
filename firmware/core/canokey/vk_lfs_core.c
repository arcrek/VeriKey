/*
 * VeriKey LittleFS Core Port (Pure C, SDK-agnostic)
 *
 * - Mounts canokey_lfs using vk_hal_storage.h raw flash geometry (16B alignment
 *   on ESP32-S3 XTS-AES & STM32U585 128-bit ECC).
 * - Implements platform_config_page_{read,write} via independent vk_plat_cfg_*
 *   (never backed by canokey_lfs).
 * - Delegates AES-256-GCM record encryption/decryption directly to managed
 *   vk_crypto_lfs_{encrypt,decrypt}() so raw lfs_mk never enters core/NS RAM.
 * - Fails closed on storage or crypto initialization error (zero ephemeral fallback).
 */

#include "vk_core.h"
#include "vk_config.h"
#include "vk_hal_crypto.h"
#include "vk_hal_platform.h"
#include "vk_hal_storage.h"

#include <stdio.h>
#include <string.h>

#include <apdu.h>
#include <applets.h>
#include <cose-key.h>
#include <ctap.h>
#include <ctap-internal.h>
#include <device-config.h>
#include <fs.h>
#include <lfs.h>
#include <platform-config.h>

static const char *TAG = "vk_lfs";

_Static_assert(VK_PLAT_CFG_PAGE_SIZE == PLATFORM_CONFIG_PAGE_SIZE,
               "VK_PLAT_CFG_PAGE_SIZE must match PLATFORM_CONFIG_PAGE_SIZE (512B)");

static bool s_lfs_mounted = false;
static bool s_flash_ready = false;

static uint8_t s_read_buf[LFS_CACHE_SIZE];
static uint8_t s_prog_buf[LFS_CACHE_SIZE];
static uint8_t s_lookahead_buf[32];

/* ---------- canokey-core/include/platform-config.h Hooks ---------- */

int platform_config_page_read(size_t off, void *buf, size_t len)
{
    if (buf == NULL || off > PLATFORM_CONFIG_PAGE_SIZE || len > PLATFORM_CONFIG_PAGE_SIZE - off) {
        return -1;
    }
    return (vk_plat_cfg_read(off, buf, len) == VK_OK) ? 0 : -1;
}

int platform_config_page_write(const void *page, size_t len)
{
    if (page == NULL || len != PLATFORM_CONFIG_PAGE_SIZE) {
        return -1;
    }
    return (vk_plat_cfg_write(page, len) == VK_OK) ? 0 : -1;
}

/* ---------- LittleFS Block Device Callbacks ---------- */

static int lfs_hal_read(const struct lfs_config *c, lfs_block_t block,
                        lfs_off_t off, void *buffer, lfs_size_t size)
{
    (void)c;
    return (vk_flash_read((uint32_t)block, (uint32_t)off, buffer, (size_t)size) == VK_OK)
               ? LFS_ERR_OK
               : LFS_ERR_IO;
}

static int lfs_hal_prog(const struct lfs_config *c, lfs_block_t block,
                        lfs_off_t off, const void *buffer, lfs_size_t size)
{
    (void)c;
    return (vk_flash_prog((uint32_t)block, (uint32_t)off, buffer, (size_t)size) == VK_OK)
               ? LFS_ERR_OK
               : LFS_ERR_IO;
}

static int lfs_hal_erase(const struct lfs_config *c, lfs_block_t block)
{
    (void)c;
    return (vk_flash_erase((uint32_t)block) == VK_OK) ? LFS_ERR_OK : LFS_ERR_IO;
}

static int lfs_hal_sync(const struct lfs_config *c)
{
    (void)c;
    return (vk_flash_sync() == VK_OK) ? LFS_ERR_OK : LFS_ERR_IO;
}

static struct lfs_config s_lfs_cfg = {
    .read = lfs_hal_read,
    .prog = lfs_hal_prog,
    .erase = lfs_hal_erase,
    .sync = lfs_hal_sync,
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

#if defined(VK_CFG_DEV_ATTESTATION) && (VK_CFG_DEV_ATTESTATION == 1)
/* Development-only FIDO2 attestation key/cert (canokey-core virt-card test cert;
 * gated off in production/hardware-RoT builds via VK_CFG_DEV_ATTESTATION=0). */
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

    vk_log_i(TAG, "Provisioned dev FIDO2 attestation key & X.509 cert (%u bytes)",
             (unsigned)sizeof(dev_cert));
}
#else
static void ensure_fido_dev_attestation(void) {}
#endif

vk_err_t vk_lfs_init(void)
{
    if (s_lfs_mounted) {
        return VK_OK;
    }

    vk_flash_cfg_t fcfg;
    vk_err_t err = vk_flash_init(&fcfg);
    if (err != VK_OK || fcfg.block_size == 0 || fcfg.block_count == 0) {
        vk_log_e(TAG, "Flash HAL init failed (%s)", vk_err_to_name(err));
        return (err != VK_OK) ? err : VK_ERR_FLASH;
    }

    s_lfs_cfg.read_size = fcfg.read_size;
    s_lfs_cfg.prog_size = fcfg.prog_size;
    s_lfs_cfg.block_size = fcfg.block_size;
    s_lfs_cfg.block_count = fcfg.block_count;
    s_lfs_cfg.block_cycles = (fcfg.block_cycles > 0) ? (int32_t)fcfg.block_cycles : 500;
    s_flash_ready = true;

    int lfs_err = fs_mount(&s_lfs_cfg);
    if (lfs_err != LFS_ERR_OK || !device_config_is_initialized()) {
        vk_log_w(TAG, "Formatting canokey_lfs (%u blocks, %uB aligned; mount=%d init=%u)",
                 (unsigned)s_lfs_cfg.block_count, (unsigned)s_lfs_cfg.prog_size,
                 lfs_err, (unsigned)device_config_is_initialized());
        lfs_err = fs_format(&s_lfs_cfg);
        if (lfs_err != LFS_ERR_OK) {
            vk_log_e(TAG, "fs_format failed: %d", lfs_err);
            return VK_ERR_FLASH;
        }
        lfs_err = fs_mount(&s_lfs_cfg);
        if (lfs_err != LFS_ERR_OK) {
            vk_log_e(TAG, "fs_mount after format failed: %d", lfs_err);
            return VK_ERR_FLASH;
        }
        if (applets_install() != 0) {
            vk_log_e(TAG, "applets_install failed after fresh format");
            return VK_ERR_FLASH;
        }
        if (device_config_mark_initialized() != 0) {
            vk_log_e(TAG, "device_config_mark_initialized failed");
            return VK_ERR_FLASH;
        }
    } else if (applets_install() != 0) {
        vk_log_e(TAG, "applets_install failed");
        return VK_ERR_FLASH;
    }

    ensure_fido_dev_attestation();
    s_lfs_mounted = true;
    vk_log_i(TAG, "LittleFS mounted (%u KiB total, %u KiB used)",
             (unsigned)get_fs_size(), (unsigned)get_fs_usage());
    return VK_OK;
}

vk_err_t vk_lfs_format_and_reset(void)
{
    if (!s_flash_ready) {
        return VK_ERR_STATE;
    }
    int lfs_err = fs_format(&s_lfs_cfg);
    if (lfs_err != LFS_ERR_OK) {
        return VK_ERR_FLASH;
    }
    lfs_err = fs_mount(&s_lfs_cfg);
    if (lfs_err != LFS_ERR_OK) {
        return VK_ERR_FLASH;
    }
    if (applets_install() != 0) {
        return VK_ERR_FLASH;
    }
    ensure_fido_dev_attestation();
    s_lfs_mounted = true;
    return VK_OK;
}

vk_err_t vk_lfs_encrypt_record(const char *record_id,
                               const uint8_t *plaintext, size_t pt_len,
                               uint8_t *out_buf, size_t *inout_len)
{
    return vk_crypto_lfs_encrypt(record_id, plaintext, pt_len, out_buf, inout_len);
}

vk_err_t vk_lfs_decrypt_record(const char *record_id,
                               const uint8_t *ciphertext, size_t ct_len,
                               uint8_t *out_buf, size_t *inout_len)
{
    return vk_crypto_lfs_decrypt(record_id, ciphertext, ct_len, out_buf, inout_len);
}

/* ---------- Read-Only FIDO2 Discoverable Credentials (Passkeys) ---------- */

#define VK_PASSKEYS_MAX_SLOTS 256u

static void copy_bounded_str(char *dst, size_t dst_cap, const char *src, size_t src_max)
{
    if (dst == NULL || dst_cap == 0u) {
        return;
    }
    if (src == NULL || src_max == 0u) {
        dst[0] = '\0';
        return;
    }
    size_t len = 0u;
    while (len < src_max && len + 1u < dst_cap && src[len] != '\0') {
        dst[len] = src[len];
        len++;
    }
    dst[len] = '\0';
}

static bool lookup_rp_id_by_hash(const uint8_t rp_id_hash[SHA256_DIGEST_LENGTH],
                                 char *out_rp_id, size_t out_cap)
{
    int meta_size = get_file_size(DC_META_FILE);
    if (meta_size <= 0) {
        return false;
    }
    size_t meta_slots = (size_t)meta_size / sizeof(CTAP_rp_meta);
    if (meta_slots > VK_PASSKEYS_MAX_SLOTS) {
        meta_slots = VK_PASSKEYS_MAX_SLOTS;
    }

    CTAP_rp_meta meta;
    for (size_t i = 0u; i < meta_slots; ++i) {
        int n = read_file(DC_META_FILE, &meta,
                          (lfs_soff_t)(i * sizeof(CTAP_rp_meta)),
                          sizeof(CTAP_rp_meta));
        if (n != (int)sizeof(CTAP_rp_meta)) {
            break;
        }
        if (meta.deleted || meta.live_count == 0u) {
            continue;
        }
        if (memcmp(meta.rp_id_hash, rp_id_hash, SHA256_DIGEST_LENGTH) == 0) {
            size_t rlen = meta.rp_id_len;
            if (rlen > MAX_STORED_RPID_LENGTH) {
                rlen = MAX_STORED_RPID_LENGTH;
            }
            copy_bounded_str(out_rp_id, out_cap, (const char *)meta.rp_id, rlen);
            return (out_rp_id[0] != '\0');
        }
    }
    return false;
}

size_t vk_passkeys_count(void)
{
    if (!s_lfs_mounted) {
        return 0u;
    }
    int dc_size = get_file_size(DC_FILE);
    if (dc_size <= 0) {
        return 0u;
    }
    size_t slots = (size_t)dc_size / sizeof(CTAP_discoverable_credential);
    if (slots > VK_PASSKEYS_MAX_SLOTS) {
        slots = VK_PASSKEYS_MAX_SLOTS;
    }

    size_t live = 0u;
    CTAP_discoverable_credential dc;
    for (size_t i = 0u; i < slots; ++i) {
        int n = read_file(DC_FILE, &dc,
                          (lfs_soff_t)(i * sizeof(CTAP_discoverable_credential)),
                          sizeof(CTAP_discoverable_credential));
        if (n != (int)sizeof(CTAP_discoverable_credential)) {
            break;
        }
        if (!dc.deleted) {
            live++;
        }
    }
    return live;
}

bool vk_passkeys_get(size_t index, vk_passkey_info_t *out_info)
{
    if (!s_lfs_mounted || out_info == NULL) {
        return false;
    }
    memset(out_info, 0, sizeof(*out_info));

    int dc_size = get_file_size(DC_FILE);
    if (dc_size <= 0) {
        return false;
    }
    size_t slots = (size_t)dc_size / sizeof(CTAP_discoverable_credential);
    if (slots > VK_PASSKEYS_MAX_SLOTS) {
        slots = VK_PASSKEYS_MAX_SLOTS;
    }

    size_t live = 0u;
    CTAP_discoverable_credential dc;
    for (size_t i = 0u; i < slots; ++i) {
        int n = read_file(DC_FILE, &dc,
                          (lfs_soff_t)(i * sizeof(CTAP_discoverable_credential)),
                          sizeof(CTAP_discoverable_credential));
        if (n != (int)sizeof(CTAP_discoverable_credential)) {
            break;
        }
        if (dc.deleted) {
            continue;
        }
        if (live == index) {
            if (!lookup_rp_id_by_hash(dc.credential_id.rp_id_hash,
                                      out_info->rp_id, sizeof(out_info->rp_id))) {
                snprintf(out_info->rp_id, sizeof(out_info->rp_id),
                         "rp:%02X%02X%02X%02X",
                         (unsigned)dc.credential_id.rp_id_hash[0],
                         (unsigned)dc.credential_id.rp_id_hash[1],
                         (unsigned)dc.credential_id.rp_id_hash[2],
                         (unsigned)dc.credential_id.rp_id_hash[3]);
            }
            copy_bounded_str(out_info->user_name, sizeof(out_info->user_name),
                             dc.user.name, USER_NAME_LIMIT);
            copy_bounded_str(out_info->display_name, sizeof(out_info->display_name),
                             dc.user.display_name, DISPLAY_NAME_LIMIT);
            out_info->alg_type = dc.credential_id.alg_type;
            return true;
        }
        live++;
    }
    return false;
}
