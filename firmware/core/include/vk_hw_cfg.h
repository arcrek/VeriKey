#ifndef VK_HW_CFG_H
#define VK_HW_CFG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * VeriKey Runtime Hardware Configuration Block (hw_cfg v1 — Pure C, SDK-agnostic)
 *
 * Stored in an unencrypted 4 KB flash partition (`hw_cfg`, subtype 0x84 at
 * 0x460000 on ESP32-S3, padded to 4096 bytes with 0xFF). Contains ONLY public
 * hardware pin/module settings (zero cryptographic secrets).
 *
 * Binary layout (64 bytes, all multi-byte integers little-endian):
 *   [0..3]   magic[4]       = {'V','K','H','C'}
 *   [4..5]   version        = 1
 *   [6..7]   struct_size    = 64
 *   [8..11]  flags          = VK_HW_FLAG_* bitmask
 *   [12]     oled_height    = 32 or 64 (0 when OLED disabled -> treated as 32)
 *   [13]     oled_x_offset  = 0..4 (0=SSD1306, 2=SH1106)
 *   [14]     oled_i2c_addr  = 0x3C or 0x3D
 *   [15]     pin_oled_sda   = GPIO 0..48 or 0xFF
 *   [16]     pin_oled_scl   = GPIO 0..48 or 0xFF
 *   [17]     pin_btn_ok     = GPIO 0..48 (mandatory; 0 allowed as input-only BOOT)
 *   [18]     pin_btn_up     = GPIO 0..48 or 0xFF
 *   [19]     pin_btn_down   = GPIO 0..48 or 0xFF
 *   [20]     pin_btn_back   = GPIO 0..48 or 0xFF
 *   [21]     pin_vbat_adc   = GPIO 1..10 (ESP32-S3 ADC1) or 0xFF
 *   [22]     pin_vbus_sense = GPIO 1..21 (ESP32-S3 RTC GPIO) or 0xFF
 *   [23]     pin_status_led = GPIO 1..48 or 0xFF
 *   [24..59] reserved[36]   = 0x00 (reserved for future optional modules)
 *   [60..63] crc32_le       = IEEE 802.3 CRC-32 over bytes [0..59]
 */

#define VK_HW_CFG_MAGIC_0           'V'
#define VK_HW_CFG_MAGIC_1           'K'
#define VK_HW_CFG_MAGIC_2           'H'
#define VK_HW_CFG_MAGIC_3           'C'
#define VK_HW_CFG_VERSION_V1        1u
#define VK_HW_CFG_STRUCT_SIZE_V1    64u
#define VK_HW_CFG_PARTITION_SIZE    4096u
#define VK_HW_CFG_PARTITION_OFFSET  0x460000u
#define VK_HW_CFG_PARTITION_LABEL   "hw_cfg"
#define VK_HW_CFG_PARTITION_SUBTYPE 0x84u
#define VK_HW_CFG_PIN_NONE          0xFFu

/* Feature & polarity flags */
#define VK_HW_FLAG_OLED_EN          (1u << 0)
#define VK_HW_FLAG_NAV_EN           (1u << 1)
#define VK_HW_FLAG_BATTERY_EN       (1u << 2)
#define VK_HW_FLAG_LED_EN           (1u << 3)
#define VK_HW_FLAG_LED_ACTIVE_LOW   (1u << 4)
#define VK_HW_FLAG_KNOWN_MASK       (VK_HW_FLAG_OLED_EN | VK_HW_FLAG_NAV_EN | \
                                     VK_HW_FLAG_BATTERY_EN | VK_HW_FLAG_LED_EN | \
                                     VK_HW_FLAG_LED_ACTIVE_LOW)

typedef struct __attribute__((packed)) {
    uint8_t  magic[4];
    uint16_t version;
    uint16_t struct_size;
    uint32_t flags;
    uint8_t  oled_height;
    uint8_t  oled_x_offset;
    uint8_t  oled_i2c_addr;
    uint8_t  pin_oled_sda;
    uint8_t  pin_oled_scl;
    uint8_t  pin_btn_ok;
    uint8_t  pin_btn_up;
    uint8_t  pin_btn_down;
    uint8_t  pin_btn_back;
    uint8_t  pin_vbat_adc;
    uint8_t  pin_vbus_sense;
    uint8_t  pin_status_led;
    uint8_t  reserved[36];
    uint32_t crc32_le;
} vk_hw_cfg_v1_t;

_Static_assert(sizeof(vk_hw_cfg_v1_t) == VK_HW_CFG_STRUCT_SIZE_V1,
               "vk_hw_cfg_v1_t must be exactly 64 bytes");
_Static_assert(offsetof(vk_hw_cfg_v1_t, crc32_le) == 60u,
               "vk_hw_cfg_v1_t.crc32_le must start at byte 60");

typedef enum {
    VK_HW_CFG_OK = 0,
    VK_HW_CFG_ERR_NULL,
    VK_HW_CFG_ERR_MAGIC,
    VK_HW_CFG_ERR_VERSION,
    VK_HW_CFG_ERR_SIZE,
    VK_HW_CFG_ERR_CRC,
    VK_HW_CFG_ERR_UNKNOWN_FLAGS,
    VK_HW_CFG_ERR_NAV_WITHOUT_OLED,
    VK_HW_CFG_ERR_OLED_PARAMS,
    VK_HW_CFG_ERR_FORBIDDEN_PIN,
    VK_HW_CFG_ERR_PIN_ROLE,
    VK_HW_CFG_ERR_PIN_CONFLICT,
} vk_hw_cfg_err_t;

/* Pure-C IEEE 802.3 CRC-32 helper */
uint32_t vk_hw_cfg_crc32(const uint8_t *data, size_t len);

/* Build safe fallback headless config (BTN_OK=GPIO0, all optional modules off) */
void vk_hw_cfg_default_headless(vk_hw_cfg_v1_t *out_cfg);

/* Build compile-time static config from VK_CFG_* defaults (for STM32U585 / host_sim) */
void vk_hw_cfg_from_compile_defaults(vk_hw_cfg_v1_t *out_cfg);

/* Finalize magic/version/struct_size/reserved and compute crc32_le */
void vk_hw_cfg_finalize(vk_hw_cfg_v1_t *cfg);

/* Strict ESP32-S3 hardware validator (checks magic, CRC, pins, ADC1, RTC, conflicts) */
vk_hw_cfg_err_t vk_hw_cfg_validate_esp32s3(const vk_hw_cfg_v1_t *cfg);
const char *vk_hw_cfg_err_to_name(vk_hw_cfg_err_t err);

/* Global active runtime hardware configuration (defaults to compile-time VK_CFG_*) */
void vk_hw_cfg_set_active(const vk_hw_cfg_v1_t *cfg, bool from_partition);
const vk_hw_cfg_v1_t *vk_hw_cfg_get_active(void);
bool vk_hw_cfg_is_loaded_from_partition(void);

/* Convenience runtime queries (safe on both ESP32-S3 runtime & STM32U585 static) */
bool vk_hw_cfg_oled_enabled(void);
bool vk_hw_cfg_nav_enabled(void);
bool vk_hw_cfg_battery_enabled(void);
bool vk_hw_cfg_led_enabled(void);
bool vk_hw_cfg_led_active_low(void);
uint8_t vk_hw_cfg_oled_height(void);
uint8_t vk_hw_cfg_oled_x_offset(void);
uint8_t vk_hw_cfg_oled_i2c_addr(void);

#ifdef __cplusplus
}
#endif

#endif /* VK_HW_CFG_H */
