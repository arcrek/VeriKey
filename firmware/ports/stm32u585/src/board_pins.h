#ifndef VERIKEY_STM32U585_BOARD_PINS_H
#define VERIKEY_STM32U585_BOARD_PINS_H

#include <stdint.h>

/**
 * VeriKey WeAct Studio STM32U585CIU6 (UFQFPN48) Pin Allocation & Compile-Time Guards
 *
 * Encodes STM32 port+pin as a unique integer: (port_idx << 4) | pin_num
 *   Port A = 0, Port B = 1, Port C = 2, Port H = 7.
 *
 * Forbidden / Reserved MCU Pins (enforced via _Static_assert below):
 *   - PA11, PA12 : USB OTG FS DM / DP
 *   - PA13, PA14 : SWD SWDIO / SWCLK
 *   - PH0, PH1   : 25 MHz HSE Crystal
 *   - PH3        : BOOT0 (ST ROM USB DFU entry)
 *   - PC14, PC15 : 32.768 kHz LSE Crystal
 *
 * Bus Isolation Invariant:
 *   - Exterior OLED I2C1 (PB6/PB7) is strictly disjoint from Phase 4 PN7160A1HN
 *     NFC I2C2 (PB10/PB14).
 *
 * NOTE: Bench pin assignments are synchronized with weact_stm32u585.dts.
 * If bench wiring changes, update only weact_stm32u585.dts and this header.
 */

#define VK_STM32_PIN(port_idx, pin_num) ((((uint32_t)(port_idx)) << 4) | ((uint32_t)(pin_num) & 0x0Fu))

#define VK_PORT_A   0u
#define VK_PORT_B   1u
#define VK_PORT_C   2u
#define VK_PORT_H   7u

/* Reserved hardware pins */
#define VK_PIN_ID_USB_DM        VK_STM32_PIN(VK_PORT_A, 11u)
#define VK_PIN_ID_USB_DP        VK_STM32_PIN(VK_PORT_A, 12u)
#define VK_PIN_ID_SWDIO         VK_STM32_PIN(VK_PORT_A, 13u)
#define VK_PIN_ID_SWCLK         VK_STM32_PIN(VK_PORT_A, 14u)
#define VK_PIN_ID_HSE_IN        VK_STM32_PIN(VK_PORT_H, 0u)
#define VK_PIN_ID_HSE_OUT       VK_STM32_PIN(VK_PORT_H, 1u)
#define VK_PIN_ID_BOOT0         VK_STM32_PIN(VK_PORT_H, 3u)
#define VK_PIN_ID_LSE_IN        VK_STM32_PIN(VK_PORT_C, 14u)
#define VK_PIN_ID_LSE_OUT       VK_STM32_PIN(VK_PORT_C, 15u)

/* Console UART1 */
#define VK_PIN_ID_UART1_TX      VK_STM32_PIN(VK_PORT_A, 9u)
#define VK_PIN_ID_UART1_RX      VK_STM32_PIN(VK_PORT_A, 10u)

/* User Interface Buttons (Active-Low with Internal Pull-Up) */
#define VK_PIN_ID_BTN_OK        VK_STM32_PIN(VK_PORT_A, 0u)  /* WeAct onboard KEY */
#define VK_PIN_ID_BTN_UP        VK_STM32_PIN(VK_PORT_A, 1u)
#define VK_PIN_ID_BTN_DOWN      VK_STM32_PIN(VK_PORT_A, 2u)
#define VK_PIN_ID_BTN_BACK      VK_STM32_PIN(VK_PORT_A, 3u)

/* Onboard Activity Status LED */
#define VK_PIN_ID_STATUS_LED    VK_STM32_PIN(VK_PORT_C, 13u)

/* Dedicated Exterior OLED I2C1 Bus */
#define VK_PIN_ID_OLED_SCL      VK_STM32_PIN(VK_PORT_B, 6u)
#define VK_PIN_ID_OLED_SDA      VK_STM32_PIN(VK_PORT_B, 7u)

/* Dedicated Phase 4 PN7160A1HN NFC I2C2 Bus & Control Pins */
#define VK_PIN_ID_NFC_SCL       VK_STM32_PIN(VK_PORT_B, 10u)
#define VK_PIN_ID_NFC_SDA       VK_STM32_PIN(VK_PORT_B, 14u)
#define VK_PIN_ID_NFC_IRQ       VK_STM32_PIN(VK_PORT_B, 0u)
#define VK_PIN_ID_NFC_VEN       VK_STM32_PIN(VK_PORT_B, 1u)

#define VK_STM32_IS_FORBIDDEN_PIN(p) ( \
    ((p) == VK_PIN_ID_USB_DM)  || \
    ((p) == VK_PIN_ID_USB_DP)  || \
    ((p) == VK_PIN_ID_SWDIO)   || \
    ((p) == VK_PIN_ID_SWCLK)   || \
    ((p) == VK_PIN_ID_HSE_IN)  || \
    ((p) == VK_PIN_ID_HSE_OUT) || \
    ((p) == VK_PIN_ID_BOOT0)   || \
    ((p) == VK_PIN_ID_LSE_IN)  || \
    ((p) == VK_PIN_ID_LSE_OUT) \
)

#define VK_STM32_ASSERT_PIN_SAFE(name, p) \
    _Static_assert(!VK_STM32_IS_FORBIDDEN_PIN(p), \
                   "STM32U585 pin guard: " #name " conflicts with USB/SWD/BOOT0/HSE/LSE")

VK_STM32_ASSERT_PIN_SAFE(BTN_OK,     VK_PIN_ID_BTN_OK);
VK_STM32_ASSERT_PIN_SAFE(BTN_UP,     VK_PIN_ID_BTN_UP);
VK_STM32_ASSERT_PIN_SAFE(BTN_DOWN,   VK_PIN_ID_BTN_DOWN);
VK_STM32_ASSERT_PIN_SAFE(BTN_BACK,   VK_PIN_ID_BTN_BACK);
VK_STM32_ASSERT_PIN_SAFE(STATUS_LED, VK_PIN_ID_STATUS_LED);
VK_STM32_ASSERT_PIN_SAFE(OLED_SCL,   VK_PIN_ID_OLED_SCL);
VK_STM32_ASSERT_PIN_SAFE(OLED_SDA,   VK_PIN_ID_OLED_SDA);
VK_STM32_ASSERT_PIN_SAFE(NFC_SCL,    VK_PIN_ID_NFC_SCL);
VK_STM32_ASSERT_PIN_SAFE(NFC_SDA,    VK_PIN_ID_NFC_SDA);
VK_STM32_ASSERT_PIN_SAFE(NFC_IRQ,    VK_PIN_ID_NFC_IRQ);
VK_STM32_ASSERT_PIN_SAFE(NFC_VEN,    VK_PIN_ID_NFC_VEN);

/* Enforce strict physical isolation between exterior OLED I2C1 and NFC I2C2 */
_Static_assert(VK_PIN_ID_OLED_SCL != VK_PIN_ID_NFC_SCL &&
               VK_PIN_ID_OLED_SCL != VK_PIN_ID_NFC_SDA &&
               VK_PIN_ID_OLED_SDA != VK_PIN_ID_NFC_SCL &&
               VK_PIN_ID_OLED_SDA != VK_PIN_ID_NFC_SDA,
               "STM32U585 pin guard: OLED I2C1 and NFC I2C2 MUST stay physically isolated");

/* Enforce button & NFC control pin uniqueness */
_Static_assert(VK_PIN_ID_BTN_OK != VK_PIN_ID_BTN_UP &&
               VK_PIN_ID_BTN_OK != VK_PIN_ID_BTN_DOWN &&
               VK_PIN_ID_BTN_OK != VK_PIN_ID_BTN_BACK &&
               VK_PIN_ID_BTN_UP != VK_PIN_ID_BTN_DOWN &&
               VK_PIN_ID_BTN_UP != VK_PIN_ID_BTN_BACK &&
               VK_PIN_ID_BTN_DOWN != VK_PIN_ID_BTN_BACK &&
               VK_PIN_ID_NFC_IRQ != VK_PIN_ID_NFC_VEN &&
               VK_PIN_ID_BTN_OK != VK_PIN_ID_STATUS_LED,
               "STM32U585 pin guard: duplicate GPIO pin assignment detected");

#endif /* VERIKEY_STM32U585_BOARD_PINS_H */
