#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "verikey_crypto_hal.h"
#include "verikey_ui.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exclusive full-session transport lease (shared by USB in Phase 1-2 and NFC in Phase 3) */
typedef enum {
    VERIKEY_TRANSPORT_NONE        = 0,
    VERIKEY_TRANSPORT_USB_CTAPHID = 1,
    VERIKEY_TRANSPORT_USB_CCID    = 2,
    VERIKEY_TRANSPORT_NFC         = 3,
    VERIKEY_TRANSPORT_USB_WEBUSB  = 4,
} verikey_transport_t;

/* Per-slot User Verification policy (extended by HLK-ZW111 biometric gate in Phase 2) */
typedef enum {
    VERIKEY_UV_POLICY_NONE       = 0, /* Headless allowed (e.g. PIV 9A/9D after host PIN) */
    VERIKEY_UV_POLICY_TOUCH      = 1, /* Physical UP confirmation (FIDO2, OpenPGP PSO:CDS, PIV 9C) */
    VERIKEY_UV_POLICY_BIOMETRIC  = 2, /* Phase 2 ZW111 1:N match (falls back to touch in Phase 1) */
} verikey_uv_policy_t;

/* LittleFS (16B aligned + AES-256-GCM record wrapper keyed from NVS) */
esp_err_t verikey_lfs_init(void);
esp_err_t verikey_lfs_format_and_reset(void);
esp_err_t verikey_lfs_encrypt_record(const char *record_id,
                                     const uint8_t *plaintext, size_t pt_len,
                                     uint8_t *out_buf, size_t *out_len);
esp_err_t verikey_lfs_decrypt_record(const char *record_id,
                                     const uint8_t *ciphertext, size_t ct_len,
                                     uint8_t *out_buf, size_t *out_len);

/* CanoKey Core Lifecycle & Transport Lease */
esp_err_t verikey_canokey_init(void);
void verikey_canokey_task_step(void);
esp_err_t verikey_transport_acquire(verikey_transport_t transport);
void verikey_transport_release(verikey_transport_t transport);
verikey_transport_t verikey_transport_current(void);

/* WebUSB busy-lease & user-presence/cancel coordination (no dependency on verikey_usb) */
void verikey_transport_set_webusb_busy(bool busy);
bool verikey_transport_is_webusb_busy(void);
void verikey_webusb_up_set_active(bool active);
bool verikey_webusb_up_is_active(void);
void verikey_webusb_cancel_request(void);
void verikey_webusb_cancel_clear(void);
bool verikey_webusb_cancel_is_set(void);

/* UV Gate (Phase 1 button/OLED -> Phase 2 HLK-ZW111) */
verikey_up_result_t verikey_uv_request(verikey_uv_policy_t policy,
                                       const char *action_label,
                                       uint32_t timeout_ms,
                                       verikey_up_poll_cb_t poll_cb,
                                       void *poll_ctx);

/* Applet Lifecycle Hooks (import / delete / wrap / orphan reconcile) */
esp_err_t verikey_applet_hooks_import_key(verikey_applet_id_t applet_id,
                                          uint8_t slot_id,
                                          key_type_t key_type,
                                          const void *raw_key, size_t raw_len,
                                          uint8_t *out_buf, size_t out_len);
esp_err_t verikey_applet_hooks_delete_key(verikey_applet_id_t applet_id,
                                          uint8_t slot_id,
                                          const uint8_t *stored_buf, size_t stored_len);
esp_err_t verikey_applet_hooks_wrap_ephemeral(const uint8_t *pt, size_t pt_len,
                                              const uint8_t *aad, size_t aad_len,
                                              uint8_t *out_buf, size_t *out_len);
esp_err_t verikey_applet_hooks_reconcile_orphans(void);

/* Shutdown / panic RAM zeroization hook */
void verikey_zeroize_session_ram(void);

/* Local factory reset (replaces excluded applets/admin) */
esp_err_t verikey_factory_reset(void);

#ifdef __cplusplus
}
#endif
