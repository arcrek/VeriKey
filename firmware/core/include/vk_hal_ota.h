#ifndef VK_HAL_OTA_H
#define VK_HAL_OTA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "vk_config.h"
#include "vk_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * VeriKey OTA HAL & WebUSB OTA_INFO (0x30) v2 Contract (Pure C, SDK-agnostic)
 *
 * Backward-Compatible 76-Byte OTA_INFO (0x30) v2 Wire Layout:
 *   Bytes  0..39: Identical to v1 (components/verikey_usb/verikey_ota.c:558-595)
 *     [0]     : running_slot       (u8: 0=slot0/ota_0, 1=slot1/ota_1, 0xFF=unknown)
 *     [1]     : sig_required       (u8: 1=Ed25519 sig mandatory, 0=dev unsigned allowed)
 *     [2..3]  : max_chunk_size     (LE u16: 2048)
 *     [4..7]  : part_size          (LE u32: max image/slot size in bytes)
 *     [8..39] : fw_version[32]     (ASCII, NUL-padded)
 *   Bytes 40..75: v2 Multi-MCU & Capability Extension
 *     [40]    : ext_version        (u8: 0x02)
 *     [41]    : mcu_id             (u8: 0x01=ESP32-S3, 0x02=STM32U585)
 *     [42]    : ota_format         (u8: 0x01=ESP_IDF, 0x02=MCUBOOT)
 *     [43]    : flags              (u8: 0, reserved)
 *     [44..47]: compiled_features  (LE u32: VK_FEAT_* bitmask)
 *     [48..51]: detected_features  (LE u32: VK_FEAT_* bitmask, atomically updated at boot)
 *     [52..75]: board_preset[24]   (ASCII, NUL-padded, e.g. "esp32s3-full", "stm32u585-full")
 *
 * Domain-Separated OTA v2 Signature Preimage (72 bytes):
 *   preimage = "VeriKey-OTA-v2" (14B) || mcu_id (1B) || ota_format (1B)
 *              || board_preset[24] (24B, NUL-padded) || SHA256(image_bin) (32B)
 *   Ed25519 signs and verifies SHA256(preimage) (32 bytes) to prevent cross-MCU
 *   and cross-preset firmware substitution.
 */

#define VK_OTA_INFO_V1_LEN          40u
#define VK_OTA_INFO_V2_LEN          76u
#define VK_OTA_INFO_EXT_VERSION_V2  0x02u

#define VK_OTA_FORMAT_UNKNOWN       0x00u
#define VK_OTA_FORMAT_ESP_IDF       0x01u
#define VK_OTA_FORMAT_MCUBOOT       0x02u

#define VK_OTA_VERSION_STR_LEN      32u
#define VK_OTA_BOARD_PRESET_LEN     24u
#define VK_OTA_MAX_CHUNK_SIZE       2048u
#define VK_OTA_BEGIN_PAYLOAD_LEN    100u /* LE u32 total_size + sha256[32] + ed25519_sig[64] */

#define VK_OTA_SIG_DOMAIN_V2        "VeriKey-OTA-v2"
#define VK_OTA_SIG_DOMAIN_V2_LEN    14u
#define VK_OTA_SIG_V2_PREIMAGE_LEN  72u

_Static_assert(VK_OTA_SIG_DOMAIN_V2_LEN + 1u + 1u + VK_OTA_BOARD_PRESET_LEN + 32u ==
               VK_OTA_SIG_V2_PREIMAGE_LEN,
               "Domain-separated OTA v2 preimage must be exactly 72 bytes");

typedef struct __attribute__((packed)) {
    uint8_t  running_slot;
    uint8_t  sig_required;
    uint16_t max_chunk_size_le;
    uint32_t part_size_le;
    char     fw_version[VK_OTA_VERSION_STR_LEN];
    uint8_t  ext_version;
    uint8_t  mcu_id;
    uint8_t  ota_format;
    uint8_t  flags;
    uint32_t compiled_features_le;
    uint32_t detected_features_le;
    char     board_preset[VK_OTA_BOARD_PRESET_LEN];
} vk_ota_info_v2_t;

_Static_assert(sizeof(vk_ota_info_v2_t) == VK_OTA_INFO_V2_LEN,
               "vk_ota_info_v2_t must be exactly 76 bytes");
_Static_assert(offsetof(vk_ota_info_v2_t, ext_version) == VK_OTA_INFO_V1_LEN,
               "OTA_INFO v2 extension must start immediately after 40-byte v1 header");
_Static_assert(offsetof(vk_ota_info_v2_t, board_preset) == 52u,
               "OTA_INFO v2 board_preset must start at byte 52");

/**
 * Static + runtime backend descriptor provided by the platform OTA HAL.
 */
typedef struct {
    uint8_t  running_slot;
    uint8_t  mcu_id;
    uint8_t  ota_format;
    uint8_t  flags;
    uint32_t max_image_size;
    uint32_t min_header_size;
    char     fw_version[VK_OTA_VERSION_STR_LEN];
    char     board_preset[VK_OTA_BOARD_PRESET_LEN];
} vk_ota_backend_info_t;

vk_err_t vk_ota_get_backend_info(vk_ota_backend_info_t *out_info);
vk_err_t vk_ota_begin(uint32_t total_size);
vk_err_t vk_ota_write(const uint8_t *data, size_t len);

/**
 * Platform-specific header / magic / anti-downgrade validation run before commit
 * (e.g. esp_app_desc_t magic + version check on ESP32-S3, or MCUboot TLV header
 * magic/version check on STM32U585).
 */
vk_err_t vk_ota_verify_header(const uint8_t *header_buf, size_t header_len, uint32_t total_size);

/**
 * Finalize the written secondary slot and mark it pending for next boot
 * (with automatic rollback until vk_ota_confirm_boot_health() succeeds).
 */
vk_err_t vk_ota_commit(void);
void vk_ota_abort(void);

/**
 * Confirm the currently booted OTA image healthy and cancel automatic rollback.
 * Caller MUST NOT invoke this solely on `!vbus_present`; require USB mount or
 * explicit physical BTN_OK confirmation on battery boot.
 */
vk_err_t vk_ota_confirm_boot_health(void);

#ifdef __cplusplus
}
#endif

#endif /* VK_HAL_OTA_H */
