#ifndef STM32_VK_CONFIG_BRIDGE_H
#define STM32_VK_CONFIG_BRIDGE_H

/*
 * Zephyr Kconfig -> VeriKey Pure-C VK_CFG_* Configuration Bridge
 *
 * Force-included via target_compile_options(-include ...) for the STM32U585 port
 * so firmware/core/ and firmware/modules/ stay 100% SDK-agnostic.
 */

#include <zephyr/autoconf.h>

#define VK_TARGET_MCU               0x02u /* VK_MCU_STM32U585 */

#if defined(CONFIG_VERIKEY_MOD_OLED) && (CONFIG_VERIKEY_MOD_OLED == 1)
#define VK_CFG_OLED                 1
#else
#define VK_CFG_OLED                 0
#endif

#if defined(CONFIG_VERIKEY_MOD_NAV_BUTTONS) && (CONFIG_VERIKEY_MOD_NAV_BUTTONS == 1)
#define VK_CFG_NAV_BUTTONS          1
#else
#define VK_CFG_NAV_BUTTONS          0
#endif

#if defined(CONFIG_VERIKEY_MOD_NFC_PN7160) && (CONFIG_VERIKEY_MOD_NFC_PN7160 == 1)
#define VK_CFG_NFC_PN7160           1
#else
#define VK_CFG_NFC_PN7160           0
#endif

#define VK_CFG_NFC_BUS_I2C          1
#define VK_CFG_NFC_BUS_SPI          0
#define VK_CFG_SE_TRUSTM            0

#if defined(CONFIG_BUILD_WITH_TFM) && (CONFIG_BUILD_WITH_TFM == 1)
#define VK_CFG_STM32_TFM_ROT        1
#else
#define VK_CFG_STM32_TFM_ROT        0
#endif

#if defined(CONFIG_VERIKEY_HAS_BATTERY_SENSE) && (CONFIG_VERIKEY_HAS_BATTERY_SENSE == 1)
#define VK_CFG_HAS_BATTERY_SENSE    1
#else
#define VK_CFG_HAS_BATTERY_SENSE    0
#endif

#if defined(CONFIG_VERIKEY_ALLOW_UNSIGNED_OTA) && (CONFIG_VERIKEY_ALLOW_UNSIGNED_OTA == 1)
#define VK_CFG_ALLOW_UNSIGNED_OTA   1
#else
#define VK_CFG_ALLOW_UNSIGNED_OTA   0
#endif

#if defined(CONFIG_VERIKEY_DEV_ATTESTATION) && (CONFIG_VERIKEY_DEV_ATTESTATION == 1)
#define VK_CFG_DEV_ATTESTATION      1
#else
#define VK_CFG_DEV_ATTESTATION      0
#endif

#ifdef CONFIG_VERIKEY_OTA_RELEASE_PUBKEY_HEX
#define VK_OTA_RELEASE_PUBKEY_HEX   CONFIG_VERIKEY_OTA_RELEASE_PUBKEY_HEX
#endif

#ifdef CONFIG_VERIKEY_BOARD_PRESET
#define VK_CFG_BOARD_PRESET         CONFIG_VERIKEY_BOARD_PRESET
#endif

#ifdef CONFIG_VERIKEY_UP_TIMEOUT_MS
#define VK_CFG_UP_TIMEOUT_MS        CONFIG_VERIKEY_UP_TIMEOUT_MS
#endif

#ifdef CONFIG_VERIKEY_IDLE_PIN_CLEAR_SEC
#define VK_CFG_IDLE_PIN_CLEAR_SEC   CONFIG_VERIKEY_IDLE_PIN_CLEAR_SEC
#endif

#ifdef CONFIG_VERIKEY_IDLE_SLEEP_SEC
#define VK_CFG_IDLE_SLEEP_SEC       CONFIG_VERIKEY_IDLE_SLEEP_SEC
#endif

#ifdef CONFIG_VERIKEY_OLED_HEIGHT
#define VK_CFG_OLED_HEIGHT          CONFIG_VERIKEY_OLED_HEIGHT
#endif

#ifdef CONFIG_VERIKEY_OLED_X_OFFSET
#define VK_CFG_OLED_X_OFFSET        CONFIG_VERIKEY_OLED_X_OFFSET
#endif

#ifdef CONFIG_VERIKEY_OLED_I2C_ADDR
#define VK_CFG_OLED_I2C_ADDR        CONFIG_VERIKEY_OLED_I2C_ADDR
#endif

#endif /* STM32_VK_CONFIG_BRIDGE_H */
