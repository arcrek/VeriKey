/*
 * VeriKey Runtime Hardware Configuration Block (hw_cfg v1 — Pure C)
 *
 * - Zero SDK includes (works identically on ESP-IDF, Zephyr, and host-sim).
 * - IEEE 802.3 CRC-32, canonical defaults, strict ESP32-S3 GPIO validator,
 *   and global active runtime configuration registry.
 */

#include "vk_hw_cfg.h"
#include "vk_config.h"

#include <string.h>

static vk_hw_cfg_v1_t s_active_cfg;
static bool s_active_initialized = false;
static bool s_loaded_from_partition = false;

/* ---------- Pure-C IEEE 802.3 CRC-32 ---------- */

uint32_t vk_hw_cfg_crc32(const uint8_t *data, size_t len)
{
    if (data == NULL || len == 0u) {
        return 0u;
    }

    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0u; i < len; ++i) {
        crc ^= (uint32_t)data[i];
        for (uint8_t bit = 0u; bit < 8u; ++bit) {
            if ((crc & 1u) != 0u) {
                crc = (crc >> 1) ^ 0xEDB88320u;
            } else {
                crc >>= 1;
            }
        }
    }
    return ~crc;
}

/* ---------- Constructors & Finalizer ---------- */

void vk_hw_cfg_finalize(vk_hw_cfg_v1_t *cfg)
{
    if (cfg == NULL) {
        return;
    }
    cfg->magic[0] = VK_HW_CFG_MAGIC_0;
    cfg->magic[1] = VK_HW_CFG_MAGIC_1;
    cfg->magic[2] = VK_HW_CFG_MAGIC_2;
    cfg->magic[3] = VK_HW_CFG_MAGIC_3;
    cfg->version = VK_HW_CFG_VERSION_V1;
    cfg->struct_size = VK_HW_CFG_STRUCT_SIZE_V1;
    memset(cfg->reserved, 0, sizeof(cfg->reserved));
    cfg->crc32_le = vk_hw_cfg_crc32((const uint8_t *)cfg,
                                    offsetof(vk_hw_cfg_v1_t, crc32_le));
}

void vk_hw_cfg_default_headless(vk_hw_cfg_v1_t *out_cfg)
{
    if (out_cfg == NULL) {
        return;
    }
    memset(out_cfg, 0, sizeof(*out_cfg));
    out_cfg->flags          = 0u;
    out_cfg->oled_height    = 32u;
    out_cfg->oled_x_offset  = 0u;
    out_cfg->oled_i2c_addr  = 0x3Cu;
    out_cfg->pin_oled_sda   = VK_HW_CFG_PIN_NONE;
    out_cfg->pin_oled_scl   = VK_HW_CFG_PIN_NONE;
    out_cfg->pin_btn_ok     = 0u; /* Onboard BOOT button (input-only) */
    out_cfg->pin_btn_up     = VK_HW_CFG_PIN_NONE;
    out_cfg->pin_btn_down   = VK_HW_CFG_PIN_NONE;
    out_cfg->pin_btn_back   = VK_HW_CFG_PIN_NONE;
    out_cfg->pin_vbat_adc   = VK_HW_CFG_PIN_NONE;
    out_cfg->pin_vbus_sense = VK_HW_CFG_PIN_NONE;
    out_cfg->pin_status_led = VK_HW_CFG_PIN_NONE;
    vk_hw_cfg_finalize(out_cfg);
}

void vk_hw_cfg_from_compile_defaults(vk_hw_cfg_v1_t *out_cfg)
{
    if (out_cfg == NULL) {
        return;
    }
    memset(out_cfg, 0, sizeof(*out_cfg));

    uint32_t flags = 0u;
#if defined(VK_CFG_OLED) && (VK_CFG_OLED == 1)
    flags |= VK_HW_FLAG_OLED_EN;
#endif
#if defined(VK_CFG_NAV_BUTTONS) && (VK_CFG_NAV_BUTTONS == 1)
    flags |= VK_HW_FLAG_NAV_EN;
#endif
#if defined(VK_CFG_HAS_BATTERY_SENSE) && (VK_CFG_HAS_BATTERY_SENSE == 1)
    flags |= VK_HW_FLAG_BATTERY_EN;
#endif

    out_cfg->flags          = flags;
    out_cfg->oled_height    = ((uint8_t)VK_CFG_OLED_HEIGHT == 64u) ? 64u : 32u;
    out_cfg->oled_x_offset  = ((uint8_t)VK_CFG_OLED_X_OFFSET <= 4u)
                                  ? (uint8_t)VK_CFG_OLED_X_OFFSET
                                  : 0u;
    out_cfg->oled_i2c_addr  = ((uint8_t)VK_CFG_OLED_I2C_ADDR == 0x3Du) ? 0x3Du : 0x3Cu;

    out_cfg->pin_oled_sda   = ((flags & VK_HW_FLAG_OLED_EN) != 0u) ? 8u : VK_HW_CFG_PIN_NONE;
    out_cfg->pin_oled_scl   = ((flags & VK_HW_FLAG_OLED_EN) != 0u) ? 9u : VK_HW_CFG_PIN_NONE;
    out_cfg->pin_btn_ok     = (flags != 0u) ? 1u : 0u;
    out_cfg->pin_btn_up     = ((flags & VK_HW_FLAG_NAV_EN) != 0u) ? 2u : VK_HW_CFG_PIN_NONE;
    out_cfg->pin_btn_down   = ((flags & VK_HW_FLAG_NAV_EN) != 0u) ? 4u : VK_HW_CFG_PIN_NONE;
    out_cfg->pin_btn_back   = ((flags & VK_HW_FLAG_NAV_EN) != 0u) ? 7u : VK_HW_CFG_PIN_NONE;
    out_cfg->pin_vbat_adc   = ((flags & VK_HW_FLAG_BATTERY_EN) != 0u) ? 5u : VK_HW_CFG_PIN_NONE;
    out_cfg->pin_vbus_sense = ((flags & VK_HW_FLAG_BATTERY_EN) != 0u) ? 6u : VK_HW_CFG_PIN_NONE;
    out_cfg->pin_status_led = VK_HW_CFG_PIN_NONE;

    vk_hw_cfg_finalize(out_cfg);
}

/* ---------- Strict ESP32-S3 Validator ---------- */

static bool is_forbidden_esp32s3_pin(uint8_t p)
{
    return (p == 3u) ||
           (p == 19u) ||
           (p == 20u) ||
           (p >= 26u && p <= 37u) ||
           (p == 45u) ||
           (p == 46u) ||
           (p > 48u);
}

static vk_hw_cfg_err_t check_pin_and_claim(uint8_t p, bool allow_gpio0, uint64_t *used_mask)
{
    if (p == VK_HW_CFG_PIN_NONE) {
        return VK_HW_CFG_ERR_PIN_ROLE;
    }
    if (is_forbidden_esp32s3_pin(p)) {
        return VK_HW_CFG_ERR_FORBIDDEN_PIN;
    }
    if (!allow_gpio0 && p == 0u) {
        return VK_HW_CFG_ERR_PIN_ROLE;
    }
    const uint64_t bit = 1ULL << p;
    if ((*used_mask & bit) != 0ULL) {
        return VK_HW_CFG_ERR_PIN_CONFLICT;
    }
    *used_mask |= bit;
    return VK_HW_CFG_OK;
}

vk_hw_cfg_err_t vk_hw_cfg_validate_esp32s3(const vk_hw_cfg_v1_t *cfg)
{
    if (cfg == NULL) {
        return VK_HW_CFG_ERR_NULL;
    }

    if (cfg->magic[0] != VK_HW_CFG_MAGIC_0 ||
        cfg->magic[1] != VK_HW_CFG_MAGIC_1 ||
        cfg->magic[2] != VK_HW_CFG_MAGIC_2 ||
        cfg->magic[3] != VK_HW_CFG_MAGIC_3) {
        return VK_HW_CFG_ERR_MAGIC;
    }

    if (cfg->version != VK_HW_CFG_VERSION_V1) {
        return VK_HW_CFG_ERR_VERSION;
    }

    if (cfg->struct_size != VK_HW_CFG_STRUCT_SIZE_V1) {
        return VK_HW_CFG_ERR_SIZE;
    }

    const uint32_t expected_crc = vk_hw_cfg_crc32((const uint8_t *)cfg,
                                                  offsetof(vk_hw_cfg_v1_t, crc32_le));
    if (cfg->crc32_le != expected_crc) {
        return VK_HW_CFG_ERR_CRC;
    }

    if ((cfg->flags & ~VK_HW_FLAG_KNOWN_MASK) != 0u) {
        return VK_HW_CFG_ERR_UNKNOWN_FLAGS;
    }

    const bool oled_en = (cfg->flags & VK_HW_FLAG_OLED_EN) != 0u;
    const bool nav_en  = (cfg->flags & VK_HW_FLAG_NAV_EN) != 0u;
    const bool bat_en  = (cfg->flags & VK_HW_FLAG_BATTERY_EN) != 0u;
    const bool led_en  = (cfg->flags & VK_HW_FLAG_LED_EN) != 0u;

    if (nav_en && !oled_en) {
        return VK_HW_CFG_ERR_NAV_WITHOUT_OLED;
    }

    if (oled_en) {
        if ((cfg->oled_height != 32u && cfg->oled_height != 64u) ||
            (cfg->oled_x_offset > 4u) ||
            (cfg->oled_i2c_addr != 0x3Cu && cfg->oled_i2c_addr != 0x3Du)) {
            return VK_HW_CFG_ERR_OLED_PARAMS;
        }
    }

    uint64_t used_mask = 0ULL;
    vk_hw_cfg_err_t err;

    /* Mandatory BTN_OK: GPIO0 allowed ONLY when !battery_enabled;
     * when battery_enabled, must be RTC GPIO 1..21 for ext0 wake. */
    err = check_pin_and_claim(cfg->pin_btn_ok, !bat_en, &used_mask);
    if (err != VK_HW_CFG_OK) {
        return err;
    }
    if (bat_en && (cfg->pin_btn_ok < 1u || cfg->pin_btn_ok > 21u)) {
        return VK_HW_CFG_ERR_PIN_ROLE;
    }

    if (oled_en) {
        err = check_pin_and_claim(cfg->pin_oled_sda, false, &used_mask);
        if (err != VK_HW_CFG_OK) {
            return err;
        }
        err = check_pin_and_claim(cfg->pin_oled_scl, false, &used_mask);
        if (err != VK_HW_CFG_OK) {
            return err;
        }
    }

    if (nav_en) {
        err = check_pin_and_claim(cfg->pin_btn_up, false, &used_mask);
        if (err != VK_HW_CFG_OK) {
            return err;
        }
        err = check_pin_and_claim(cfg->pin_btn_down, false, &used_mask);
        if (err != VK_HW_CFG_OK) {
            return err;
        }
        err = check_pin_and_claim(cfg->pin_btn_back, false, &used_mask);
        if (err != VK_HW_CFG_OK) {
            return err;
        }
    }

    if (bat_en) {
        /* VBAT must be ESP32-S3 ADC1 (GPIO1..10, excluding forbidden GPIO3) */
        err = check_pin_and_claim(cfg->pin_vbat_adc, false, &used_mask);
        if (err != VK_HW_CFG_OK) {
            return err;
        }
        if (cfg->pin_vbat_adc < 1u || cfg->pin_vbat_adc > 10u) {
            return VK_HW_CFG_ERR_PIN_ROLE;
        }

        /* VBUS_SENSE must be ESP32-S3 RTC GPIO (GPIO1..21, excluding forbidden 3/19/20) */
        err = check_pin_and_claim(cfg->pin_vbus_sense, false, &used_mask);
        if (err != VK_HW_CFG_OK) {
            return err;
        }
        if (cfg->pin_vbus_sense < 1u || cfg->pin_vbus_sense > 21u) {
            return VK_HW_CFG_ERR_PIN_ROLE;
        }
    }

    if (led_en) {
        err = check_pin_and_claim(cfg->pin_status_led, false, &used_mask);
        if (err != VK_HW_CFG_OK) {
            return err;
        }
    }

    return VK_HW_CFG_OK;
}

const char *vk_hw_cfg_err_to_name(vk_hw_cfg_err_t err)
{
    switch (err) {
    case VK_HW_CFG_OK:                   return "OK";
    case VK_HW_CFG_ERR_NULL:             return "ERR_NULL";
    case VK_HW_CFG_ERR_MAGIC:            return "ERR_MAGIC";
    case VK_HW_CFG_ERR_VERSION:          return "ERR_VERSION";
    case VK_HW_CFG_ERR_SIZE:             return "ERR_SIZE";
    case VK_HW_CFG_ERR_CRC:              return "ERR_CRC";
    case VK_HW_CFG_ERR_UNKNOWN_FLAGS:    return "ERR_UNKNOWN_FLAGS";
    case VK_HW_CFG_ERR_NAV_WITHOUT_OLED: return "ERR_NAV_WITHOUT_OLED";
    case VK_HW_CFG_ERR_OLED_PARAMS:      return "ERR_OLED_PARAMS";
    case VK_HW_CFG_ERR_FORBIDDEN_PIN:    return "ERR_FORBIDDEN_PIN";
    case VK_HW_CFG_ERR_PIN_ROLE:         return "ERR_PIN_ROLE";
    case VK_HW_CFG_ERR_PIN_CONFLICT:     return "ERR_PIN_CONFLICT";
    default:                             return "ERR_UNKNOWN";
    }
}

/* ---------- Global Active Runtime Hardware Configuration ---------- */

static void ensure_active_initialized(void)
{
    if (!s_active_initialized) {
        vk_hw_cfg_from_compile_defaults(&s_active_cfg);
        s_loaded_from_partition = false;
        s_active_initialized = true;
    }
}

void vk_hw_cfg_set_active(const vk_hw_cfg_v1_t *cfg, bool from_partition)
{
    if (cfg == NULL) {
        vk_hw_cfg_default_headless(&s_active_cfg);
        s_loaded_from_partition = false;
    } else {
        memcpy(&s_active_cfg, cfg, sizeof(s_active_cfg));
        s_loaded_from_partition = from_partition;
    }
    s_active_initialized = true;
}

const vk_hw_cfg_v1_t *vk_hw_cfg_get_active(void)
{
    ensure_active_initialized();
    return &s_active_cfg;
}

bool vk_hw_cfg_is_loaded_from_partition(void)
{
    ensure_active_initialized();
    return s_loaded_from_partition;
}

/* ---------- Convenience Runtime Queries ---------- */

bool vk_hw_cfg_oled_enabled(void)
{
    return (vk_hw_cfg_get_active()->flags & VK_HW_FLAG_OLED_EN) != 0u;
}

bool vk_hw_cfg_nav_enabled(void)
{
    const uint32_t f = vk_hw_cfg_get_active()->flags;
    return ((f & VK_HW_FLAG_OLED_EN) != 0u) && ((f & VK_HW_FLAG_NAV_EN) != 0u);
}

bool vk_hw_cfg_battery_enabled(void)
{
    return (vk_hw_cfg_get_active()->flags & VK_HW_FLAG_BATTERY_EN) != 0u;
}

bool vk_hw_cfg_led_enabled(void)
{
    return (vk_hw_cfg_get_active()->flags & VK_HW_FLAG_LED_EN) != 0u;
}

bool vk_hw_cfg_led_active_low(void)
{
    return (vk_hw_cfg_get_active()->flags & VK_HW_FLAG_LED_ACTIVE_LOW) != 0u;
}

uint8_t vk_hw_cfg_oled_height(void)
{
    return (vk_hw_cfg_get_active()->oled_height == 64u) ? 64u : 32u;
}

uint8_t vk_hw_cfg_oled_x_offset(void)
{
    const uint8_t off = vk_hw_cfg_get_active()->oled_x_offset;
    return (off <= 4u) ? off : 0u;
}

uint8_t vk_hw_cfg_oled_i2c_addr(void)
{
    const uint8_t addr = vk_hw_cfg_get_active()->oled_i2c_addr;
    return (addr == 0x3Du) ? 0x3Du : 0x3Cu;
}
