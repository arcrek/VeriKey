#ifndef VERIKEY_STM32_USBD_VERIKEY_H
#define VERIKEY_STM32_USBD_VERIKEY_H

#include "vk_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Initialize and enable the VeriKey 3-interface Zephyr usbd composite device:
 *   - VID:PID 0x20A0:0x42D4, bcdUSB 0x0210, bcdDevice 0x0101
 *   - BOS WebUSB Landing Page (0x21) + Microsoft OS 2.0 WinUSB (0x22, ITF 2)
 *   - Interface 0: FIDO2 CTAPHID (Interrupt OUT/IN 64B, 5 ms poll)
 *   - Interface 1: Smart Card CCID 0x0B (Bulk OUT/IN 64B + Interrupt IN 8B)
 *   - Interface 2: WebUSB Management 0xFF (0 EPs, EP0 vendor control transfers)
 */
vk_err_t vk_stm32_usb_init(void);

#ifdef __cplusplus
}
#endif

#endif /* VERIKEY_STM32_USBD_VERIKEY_H */
