#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Vendor-specific CTAPHID command for signed firmware OTA (0x80 | 0x40 = 0xC0) */
#define VERIKEY_CTAPHID_VENDOR_OTA  0xC0

/* Endpoint allocation: 4 IN (0x80, 0x81, 0x82, 0x83) / 3 OUT (0x00, 0x01, 0x02)
 * Interface 2 (WebUSB 0xFF) uses 0 endpoints (EP0 control transfers only). */
#define VERIKEY_EP_CTAPHID_OUT      0x01
#define VERIKEY_EP_CTAPHID_IN       0x81
#define VERIKEY_EP_CCID_OUT         0x02
#define VERIKEY_EP_CCID_IN          0x82
#define VERIKEY_EP_CCID_INT_IN      0x83

/* USB Interface indices */
#define VERIKEY_ITF_CTAPHID         0
#define VERIKEY_ITF_CCID            1
#define VERIKEY_ITF_WEBUSB          2

/* Device-level BOS vendor request codes (TUSB_REQ_RCPT_DEVICE) */
#define VERIKEY_VENDOR_CODE_WEBUSB  0x21
#define VERIKEY_VENDOR_CODE_MSOS20  0x22

/* Canonical WebUSB Wire Protocol (TUSB_REQ_RCPT_INTERFACE, wIndex = 2) */
#define VERIKEY_WEBUSB_REQ_APDU_CMD        0x00
#define VERIKEY_WEBUSB_REQ_APDU_RESP       0x01
#define VERIKEY_WEBUSB_REQ_STAT            0x02
#define VERIKEY_WEBUSB_REQ_SESSION_UNLOCK  0x03
#define VERIKEY_WEBUSB_REQ_CTAP_MGMT_CMD   0x10
#define VERIKEY_WEBUSB_REQ_CTAP_MGMT_RESP  0x11
#define VERIKEY_WEBUSB_REQ_CANCEL          0x20
#define VERIKEY_WEBUSB_REQ_OTA_INFO        0x30
#define VERIKEY_WEBUSB_REQ_OTA_BEGIN       0x31
#define VERIKEY_WEBUSB_REQ_OTA_DATA        0x32
#define VERIKEY_WEBUSB_REQ_OTA_STAT        0x33
#define VERIKEY_WEBUSB_REQ_OTA_COMMIT      0x34
#define VERIKEY_WEBUSB_REQ_OTA_ABORT       0x35

/* WebUSB STAT (0x02) 1-byte status values */
#define VERIKEY_WEBUSB_STAT_IDLE            0x00
#define VERIKEY_WEBUSB_STAT_BUSY            0x01
#define VERIKEY_WEBUSB_STAT_UP_NEEDED       0x02
#define VERIKEY_WEBUSB_STAT_SESSION_LOCKED  0x03
#define VERIKEY_WEBUSB_STAT_ERROR           0x04

/* WebUSB Dual-OTA constants, states, and error codes */
#define VERIKEY_OTA_MAX_CHUNK_SIZE      2048U
#define VERIKEY_OTA_BEGIN_PAYLOAD_LEN   100U /* u32 total_size + u8 sha256[32] + u8 ed25519_sig[64] */

#define VERIKEY_OTA_STATE_IDLE          0x00
#define VERIKEY_OTA_STATE_WAIT_UP       0x01
#define VERIKEY_OTA_STATE_RECEIVING     0x02
#define VERIKEY_OTA_STATE_VERIFYING     0x03
#define VERIKEY_OTA_STATE_COMMITTED     0x04
#define VERIKEY_OTA_STATE_ERROR         0x05

#define VERIKEY_OTA_ERR_OK              0x00
#define VERIKEY_OTA_ERR_INVALID_PARAM   0x01
#define VERIKEY_OTA_ERR_SIZE_TOO_LARGE  0x02
#define VERIKEY_OTA_ERR_BAD_STATE       0x03
#define VERIKEY_OTA_ERR_USER_DENIED     0x04
#define VERIKEY_OTA_ERR_AUTH_REQUIRED   0x69
#define VERIKEY_OTA_ERR_BAD_SIGNATURE   0x6A
#define VERIKEY_OTA_ERR_BAD_HASH        0x6B
#define VERIKEY_OTA_ERR_BAD_MAGIC       0x6C
#define VERIKEY_OTA_ERR_DOWNGRADE       0x6D
#define VERIKEY_OTA_ERR_FLASH_ERR       0x6E
#define VERIKEY_OTA_ERR_TIMEOUT         0x6F
#define VERIKEY_OTA_ERR_SEQ_MISMATCH    0x70

esp_err_t verikey_usb_init(void);
bool verikey_usb_is_mounted(void);
bool verikey_usb_is_suspended(void);

/* Internal USB lifecycle bridges */
void verikey_ctaphid_on_mount(void);
void verikey_ctaphid_on_unmount(void);
void verikey_ccid_on_unmount(void);
void verikey_webusb_service(void);
void verikey_webusb_on_unmount(void);

/* Signed vendor CTAPHID OTA stub (kept isolated at 0x69) */
bool verikey_ota_handle_ctaphid_frame(const uint8_t req[64], uint8_t resp[64]);

/* Signed WebUSB Dual-OTA API (executed on CPU1 via verikey_webusb_service) */
size_t verikey_ota_webusb_get_info(uint8_t *out_buf, size_t max_len);
uint8_t verikey_ota_webusb_begin(const uint8_t *payload, size_t len);
uint8_t verikey_ota_webusb_data(uint16_t chunk_idx, const uint8_t *payload, size_t len);
size_t verikey_ota_webusb_get_stat(uint8_t *out_buf, size_t max_len);
uint8_t verikey_ota_webusb_commit(void);
void verikey_ota_webusb_abort(void);
void verikey_ota_service_watchdog(void);
bool verikey_ota_is_active(void);
bool verikey_ota_is_waiting_up(void);

#ifdef __cplusplus
}
#endif
