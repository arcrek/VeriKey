#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Vendor-specific CTAPHID command for signed firmware OTA (0x80 | 0x40 = 0xC0) */
#define VERIKEY_CTAPHID_VENDOR_OTA  0xC0

/* Endpoint allocation: 4 IN (0x80, 0x81, 0x82, 0x83) / 3 OUT (0x00, 0x01, 0x02) */
#define VERIKEY_EP_CTAPHID_OUT      0x01
#define VERIKEY_EP_CTAPHID_IN       0x81
#define VERIKEY_EP_CCID_OUT         0x02
#define VERIKEY_EP_CCID_IN          0x82
#define VERIKEY_EP_CCID_INT_IN      0x83

esp_err_t verikey_usb_init(void);
bool verikey_usb_is_mounted(void);
bool verikey_usb_is_suspended(void);

/* Internal bridges */
void verikey_ctaphid_on_mount(void);
void verikey_ctaphid_on_unmount(void);
void verikey_ccid_on_unmount(void);

/* Signed vendor CTAPHID OTA stub */
bool verikey_ota_handle_ctaphid_frame(const uint8_t req[64], uint8_t resp[64]);

#ifdef __cplusplus
}
#endif
