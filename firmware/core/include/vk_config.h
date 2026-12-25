#ifndef VK_CONFIG_H
#define VK_CONFIG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * VeriKey Unified Multi-MCU Configuration & Compile-Time Capability Guards
 *
 * Ports populate VK_TARGET_MCU and VK_CFG_* from native SDK configuration
 * (ESP-IDF Kconfig / sdkconfig.* or Zephyr Kconfig / conf/preset_*.conf).
 *
 * SECURITY RULE FOR 0/1 BOOLEAN MACROS:
 *   All VK_CFG_* switches are defined to 0 or 1. Core and module code MUST
 *   always test `#if defined(VK_CFG_...) && (VK_CFG_... == 1)` (especially
 *   for VK_CFG_ALLOW_UNSIGNED_OTA) — NEVER `#ifdef VK_CFG_...`.
 */

/* ---------- Target MCU Identifiers (matches OTA_INFO v2 mcu_id) ---------- */

#define VK_MCU_UNKNOWN      0x00u
#define VK_MCU_ESP32S3      0x01u
#define VK_MCU_STM32U585    0x02u
#define VK_MCU_HOST_SIM     0xFEu

#ifndef VK_TARGET_MCU
#define VK_TARGET_MCU       VK_MCU_HOST_SIM
#endif

/* ---------- Capability Feature Bitmask (OTA_INFO v2 compiled/detected) ---------- */

#define VK_FEAT_OLED            (1u << 0)
#define VK_FEAT_NAV_BUTTONS     (1u << 1)
#define VK_FEAT_NFC_PN7160      (1u << 2)
#define VK_FEAT_OPTIGA_TRUSTM   (1u << 3)
#define VK_FEAT_STM32_TFM_ROT   (1u << 4)

/* ---------- Mandatory Physical User Presence ---------- */

#ifndef VK_CFG_BTN_OK
#define VK_CFG_BTN_OK       1
#endif

#if (VK_CFG_BTN_OK != 1)
#error "VK_CFG_BTN_OK is unconditionally mandatory for Fresh-Edge User Presence"
#endif

/* ---------- Hybrid Optional Module Compile-Time Toggles (0 or 1) ---------- */

#ifndef VK_CFG_OLED
#define VK_CFG_OLED             0
#endif

#ifndef VK_CFG_NAV_BUTTONS
#define VK_CFG_NAV_BUTTONS      0
#endif

#ifndef VK_CFG_NFC_PN7160
#define VK_CFG_NFC_PN7160       0
#endif

#ifndef VK_CFG_NFC_BUS_I2C
#define VK_CFG_NFC_BUS_I2C      1
#endif

#ifndef VK_CFG_NFC_BUS_SPI
#define VK_CFG_NFC_BUS_SPI      0
#endif

#ifndef VK_CFG_SE_TRUSTM
#define VK_CFG_SE_TRUSTM        0
#endif

#ifndef VK_CFG_STM32_TFM_ROT
#define VK_CFG_STM32_TFM_ROT    0
#endif

#ifndef VK_CFG_HAS_BATTERY_SENSE
#define VK_CFG_HAS_BATTERY_SENSE 0
#endif

/* ---------- OTA Signature & Release Key Configuration ---------- */

#ifndef VK_OTA_RELEASE_PUBKEY_HEX
#define VK_OTA_RELEASE_PUBKEY_HEX   ""
#endif

/*
 * MUST remain 0 in all production builds.
 * Callers MUST check `#if defined(VK_CFG_ALLOW_UNSIGNED_OTA) && (VK_CFG_ALLOW_UNSIGNED_OTA == 1)`
 * and NEVER `#ifdef VK_CFG_ALLOW_UNSIGNED_OTA`.
 */
#ifndef VK_CFG_ALLOW_UNSIGNED_OTA
#define VK_CFG_ALLOW_UNSIGNED_OTA   0
#endif

#ifndef VK_CFG_BOARD_PRESET
#define VK_CFG_BOARD_PRESET         "unknown"
#endif

/*
 * Development-only FIDO2 attestation key/cert provisioning (canokey-core test cert).
 * Set to 0 in production/hardware-RoT builds; callers MUST test
 * `#if defined(VK_CFG_DEV_ATTESTATION) && (VK_CFG_DEV_ATTESTATION == 1)`.
 */
#ifndef VK_CFG_DEV_ATTESTATION
#define VK_CFG_DEV_ATTESTATION      1
#endif

/* ---------- Timing & Display Defaults ---------- */

#ifndef VK_CFG_UP_TIMEOUT_MS
#define VK_CFG_UP_TIMEOUT_MS        25000u
#endif

#ifndef VK_CFG_IDLE_PIN_CLEAR_SEC
#define VK_CFG_IDLE_PIN_CLEAR_SEC   300u
#endif

#ifndef VK_CFG_IDLE_SLEEP_SEC
#define VK_CFG_IDLE_SLEEP_SEC       60u
#endif

#ifndef VK_CFG_OLED_HEIGHT
#define VK_CFG_OLED_HEIGHT          32u
#endif

#ifndef VK_CFG_OLED_X_OFFSET
#define VK_CFG_OLED_X_OFFSET        0u
#endif

#ifndef VK_CFG_OLED_I2C_ADDR
#define VK_CFG_OLED_I2C_ADDR        0x3Cu
#endif

#ifndef VK_CFG_PN7160_I2C_ADDR
#define VK_CFG_PN7160_I2C_ADDR      0x28u
#endif

/* ---------- Compile-Time Capability & Safety Guards ---------- */

#if (VK_CFG_OLED != 0) && (VK_CFG_OLED != 1)
#error "VK_CFG_OLED must be 0 or 1"
#endif

#if (VK_CFG_NAV_BUTTONS != 0) && (VK_CFG_NAV_BUTTONS != 1)
#error "VK_CFG_NAV_BUTTONS must be 0 or 1"
#endif

#if (VK_CFG_NFC_PN7160 != 0) && (VK_CFG_NFC_PN7160 != 1)
#error "VK_CFG_NFC_PN7160 must be 0 or 1"
#endif

#if (VK_CFG_SE_TRUSTM != 0) && (VK_CFG_SE_TRUSTM != 1)
#error "VK_CFG_SE_TRUSTM must be 0 or 1"
#endif

#if (VK_CFG_STM32_TFM_ROT != 0) && (VK_CFG_STM32_TFM_ROT != 1)
#error "VK_CFG_STM32_TFM_ROT must be 0 or 1"
#endif

#if (VK_CFG_ALLOW_UNSIGNED_OTA != 0) && (VK_CFG_ALLOW_UNSIGNED_OTA != 1)
#error "VK_CFG_ALLOW_UNSIGNED_OTA must be 0 or 1"
#endif

#if (VK_CFG_NAV_BUTTONS == 1) && (VK_CFG_OLED != 1)
#error "VK_CFG_NAV_BUTTONS=1 requires VK_CFG_OLED=1 (navigation buttons require an OLED display)"
#endif

#if (VK_CFG_SE_TRUSTM == 1) && (VK_TARGET_MCU != VK_MCU_ESP32S3)
#error "VK_CFG_SE_TRUSTM=1 is valid only when VK_TARGET_MCU == VK_MCU_ESP32S3"
#endif

#if (VK_CFG_STM32_TFM_ROT == 1) && (VK_TARGET_MCU != VK_MCU_STM32U585)
#error "VK_CFG_STM32_TFM_ROT=1 is valid only when VK_TARGET_MCU == VK_MCU_STM32U585"
#endif

#if (VK_CFG_NFC_PN7160 == 1) && ((VK_CFG_NFC_BUS_I2C == 1) == (VK_CFG_NFC_BUS_SPI == 1))
#error "VK_CFG_NFC_PN7160=1 requires exactly one of VK_CFG_NFC_BUS_I2C=1 or VK_CFG_NFC_BUS_SPI=1"
#endif

/* ---------- Compile-Time Feature Bitmask Helper ---------- */

#define VK_COMPILED_FEATURES_MASK \
    (((uint32_t)(VK_CFG_OLED)          ? VK_FEAT_OLED          : 0u) | \
     ((uint32_t)(VK_CFG_NAV_BUTTONS)   ? VK_FEAT_NAV_BUTTONS   : 0u) | \
     ((uint32_t)(VK_CFG_NFC_PN7160)    ? VK_FEAT_NFC_PN7160    : 0u) | \
     ((uint32_t)(VK_CFG_SE_TRUSTM)     ? VK_FEAT_OPTIGA_TRUSTM : 0u) | \
     ((uint32_t)(VK_CFG_STM32_TFM_ROT) ? VK_FEAT_STM32_TFM_ROT : 0u))

#ifdef __cplusplus
}
#endif

#endif /* VK_CONFIG_H */
