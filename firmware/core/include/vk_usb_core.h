#ifndef VK_USB_CORE_H
#define VK_USB_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "vk_err.h"
#include "vk_hal_ota.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * VeriKey SDK-Agnostic USB Protocol Core (CTAPHID / CCID / EP0 WebUSB / Dual-OTA)
 *
 * Shared identically by:
 *   - firmware/ports/esp32s3/usb/tusb_adapter.c  (ESP-IDF TinyUSB)
 *   - firmware/ports/stm32u585/usb/usbd_adapter.c (Zephyr usbd)
 *   - firmware/host_sim/                          (Linux unit tests)
 */

/* Vendor-specific CTAPHID command for signed firmware OTA (0x80 | 0x40 = 0xC0) */
#define VK_CTAPHID_VENDOR_OTA           0xC0u

/* Endpoint allocation: 4 IN (0x80, 0x81, 0x82, 0x83) / 3 OUT (0x00, 0x01, 0x02)
 * Interface 2 (WebUSB 0xFF) uses 0 endpoints (EP0 control transfers only). */
#define VK_EP_CTAPHID_OUT               0x01u
#define VK_EP_CTAPHID_IN                0x81u
#define VK_EP_CCID_OUT                  0x02u
#define VK_EP_CCID_IN                   0x82u
#define VK_EP_CCID_INT_IN               0x83u

/* USB Interface indices */
#define VK_ITF_CTAPHID                  0u
#define VK_ITF_CCID                     1u
#define VK_ITF_WEBUSB                   2u

/* Device-level BOS vendor request codes */
#define VK_VENDOR_CODE_WEBUSB           0x21u
#define VK_VENDOR_CODE_MSOS20           0x22u

/* Canonical WebUSB Wire Protocol (recipient=INTERFACE, wIndex = 2) */
#define VK_WEBUSB_REQ_APDU_CMD          0x00u
#define VK_WEBUSB_REQ_APDU_RESP         0x01u
#define VK_WEBUSB_REQ_STAT              0x02u
#define VK_WEBUSB_REQ_SESSION_UNLOCK    0x03u
#define VK_WEBUSB_REQ_CTAP_MGMT_CMD     0x10u
#define VK_WEBUSB_REQ_CTAP_MGMT_RESP    0x11u
#define VK_WEBUSB_REQ_CANCEL            0x20u
#define VK_WEBUSB_REQ_OTA_INFO          0x30u
#define VK_WEBUSB_REQ_OTA_BEGIN         0x31u
#define VK_WEBUSB_REQ_OTA_DATA          0x32u
#define VK_WEBUSB_REQ_OTA_STAT          0x33u
#define VK_WEBUSB_REQ_OTA_COMMIT        0x34u
#define VK_WEBUSB_REQ_OTA_ABORT         0x35u

/* WebUSB STAT (0x02) 1-byte status values */
#define VK_WEBUSB_STAT_IDLE             0x00u
#define VK_WEBUSB_STAT_BUSY             0x01u
#define VK_WEBUSB_STAT_UP_NEEDED        0x02u
#define VK_WEBUSB_STAT_SESSION_LOCKED   0x03u
#define VK_WEBUSB_STAT_ERROR            0x04u

/* WebUSB Dual-OTA state machine values */
#define VK_OTA_STATE_IDLE               0x00u
#define VK_OTA_STATE_WAIT_UP            0x01u
#define VK_OTA_STATE_RECEIVING          0x02u
#define VK_OTA_STATE_VERIFYING          0x03u
#define VK_OTA_STATE_COMMITTED          0x04u
#define VK_OTA_STATE_ERROR              0x05u

/* WebUSB Dual-OTA error codes */
#define VK_OTA_ERR_OK                   0x00u
#define VK_OTA_ERR_INVALID_PARAM        0x01u
#define VK_OTA_ERR_SIZE_TOO_LARGE       0x02u
#define VK_OTA_ERR_BAD_STATE            0x03u
#define VK_OTA_ERR_USER_DENIED          0x04u
#define VK_OTA_ERR_AUTH_REQUIRED        0x69u
#define VK_OTA_ERR_BAD_SIGNATURE        0x6Au
#define VK_OTA_ERR_BAD_HASH             0x6Bu
#define VK_OTA_ERR_BAD_MAGIC            0x6Cu
#define VK_OTA_ERR_DOWNGRADE            0x6Du
#define VK_OTA_ERR_FLASH_ERR            0x6Eu
#define VK_OTA_ERR_TIMEOUT              0x6Fu
#define VK_OTA_ERR_SEQ_MISMATCH         0x70u

/* ---------- Platform USB Adapter Hooks (implemented by ports/<mcu>/usb/) ---------- */

bool vk_usb_is_mounted(void);
bool vk_usb_is_suspended(void);

/* ---------- CTAPHID Protocol Core (usb_proto_ctaphid.c) ---------- */

typedef bool (*vk_ctaphid_tx_submit_fn_t)(const uint8_t frame[64]);
typedef bool (*vk_ctaphid_tx_is_idle_fn_t)(void);
typedef bool (*vk_ctaphid_tx_wait_idle_fn_t)(uint32_t timeout_ms);

void vk_ctaphid_proto_init(vk_ctaphid_tx_submit_fn_t tx_submit,
                           vk_ctaphid_tx_is_idle_fn_t tx_is_idle,
                           vk_ctaphid_tx_wait_idle_fn_t tx_wait_idle);
void vk_ctaphid_proto_on_mount(void);
/* Lock-free ISR/USB-task safe unmount notification (never takes mutexes) */
void vk_ctaphid_proto_on_unmount_isr(void);
/* Returns true if opt_reply[64] contains an immediate vendor reply to transmit */
bool vk_ctaphid_proto_on_rx_frame(const uint8_t frame[64], uint8_t opt_reply[64]);
void vk_ctaphid_proto_service(void);
/* Read-only bounds-checked CTAP2 CBOR context extractor (for UI & host-sim tests) */
bool vk_ctaphid_peek_cbor_context(const uint8_t *payload, size_t len,
                                  char *out_title, size_t title_len,
                                  char *out_detail, size_t detail_len);

/* ---------- CCID Protocol Core (usb_proto_ccid.c) ---------- */

typedef bool (*vk_ccid_tx_submit_fn_t)(const uint8_t *buf, uint16_t len, uint8_t kind);
typedef bool (*vk_ccid_tx_is_idle_fn_t)(void);
typedef void (*vk_ccid_rearm_rx_fn_t)(void);

void vk_ccid_proto_init(vk_ccid_tx_submit_fn_t tx_submit,
                        vk_ccid_tx_is_idle_fn_t tx_is_idle,
                        vk_ccid_rearm_rx_fn_t rearm_rx);
void vk_ccid_proto_on_open(void);
/* Lock-free ISR/USB-task safe unmount notification (never takes mutexes) */
void vk_ccid_proto_on_unmount_isr(void);
/* Returns true if the USB adapter should immediately re-arm Bulk-OUT RX */
bool vk_ccid_proto_on_rx_packet(const uint8_t *buf, uint8_t len);
void vk_ccid_proto_service(void);
void vk_ccid_proto_replay_pending(void);

/* ---------- WebUSB Protocol Core (usb_proto_webusb.c) ---------- */

typedef enum {
    VK_WEBUSB_SETUP_STALL  = 0,
    VK_WEBUSB_SETUP_STATUS = 1, /* 0-byte ZLP status ACK */
    VK_WEBUSB_SETUP_XFER   = 2, /* Data stage with *out_buf / *out_len */
} vk_webusb_setup_action_t;

void vk_webusb_proto_init(void);
/* Lock-free ISR/USB-task safe unmount notification (never takes mutexes) */
void vk_webusb_proto_on_unmount_isr(void);

vk_webusb_setup_action_t vk_webusb_proto_setup(uint8_t bRequest,
                                               bool is_in,
                                               uint16_t wValue,
                                               uint16_t wLength,
                                               uint8_t **out_buf,
                                               uint16_t *out_len);

void vk_webusb_proto_data_complete(uint8_t bRequest);
void vk_webusb_proto_service(void);
bool vk_webusb_proto_is_oath_selected(void);
bool vk_webusb_is_in_ctap_dispatch(void);
bool vk_webusb_ota_abort_is_pending(void);

/* ---------- Dual-OTA Protocol Core (usb_proto_ota.c) ---------- */

bool vk_ota_handle_ctaphid_frame(const uint8_t req[64], uint8_t resp[64]);

vk_err_t vk_ota_compute_v2_digest(uint8_t mcu_id,
                                  uint8_t ota_format,
                                  const char board_preset[VK_OTA_BOARD_PRESET_LEN],
                                  const uint8_t image_sha256[32],
                                  uint8_t out_digest[32]);

size_t vk_ota_webusb_get_info(uint8_t *out_buf, size_t max_len);
size_t vk_ota_webusb_get_stat(uint8_t *out_buf, size_t max_len);
uint8_t vk_ota_webusb_begin(const uint8_t *payload, size_t len);
uint8_t vk_ota_webusb_data(uint16_t chunk_idx, const uint8_t *payload, size_t len);
uint8_t vk_ota_webusb_commit(void);
void vk_ota_webusb_abort(void);
void vk_ota_service_watchdog(void);
bool vk_ota_is_active(void);
bool vk_ota_is_committed(void);
bool vk_ota_is_waiting_up(void);

#ifdef __cplusplus
}
#endif

#endif /* VK_USB_CORE_H */
