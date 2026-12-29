#ifndef VK_CORE_H
#define VK_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "vk_config.h"
#include "vk_err.h"
#include "vk_hal_crypto.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * VeriKey Core Services (Pure C, SDK-agnostic)
 *
 * Covers:
 *   - Symmetric full-session transport lease (USB CTAPHID / CCID / WebUSB / NFC)
 *   - Applet context reset callbacks (e.g. clearing stale WebUSB s_oath_selected)
 *   - LittleFS mount & managed AES-256-GCM record wrapper
 *   - Per-slot User Verification (UV) & Fresh-Edge User Presence (UP) coordinator
 *   - Atomic compiled/detected hardware capability registry
 *   - Applet lifecycle hooks & excluded admin applet stubs
 */

typedef enum {
    VK_TRANSPORT_NONE        = 0,
    VK_TRANSPORT_USB_CTAPHID = 1,
    VK_TRANSPORT_USB_CCID    = 2,
    VK_TRANSPORT_NFC         = 3,
    VK_TRANSPORT_USB_WEBUSB  = 4,
} vk_transport_t;

typedef enum {
    VK_UV_POLICY_NONE      = 0, /* Headless allowed (e.g. PIV 9A/9D after host PIN) */
    VK_UV_POLICY_TOUCH     = 1, /* Mandatory Fresh-Edge BTN_OK confirmation */
    VK_UV_POLICY_BIOMETRIC = 2, /* Reserved; routes to physical touch confirmation */
} vk_uv_policy_t;

typedef enum {
    VK_UP_RESULT_CONFIRMED = 0,
    VK_UP_RESULT_REJECTED  = 1,
    VK_UP_RESULT_TIMEOUT   = 2,
} vk_up_result_t;

typedef enum {
    VK_BTN_NONE = 0,
    VK_BTN_OK   = 1,
    VK_BTN_UP   = 2,
    VK_BTN_DOWN = 3,
    VK_BTN_BACK = 4,
} vk_btn_t;

typedef enum {
    VK_UI_SCREEN_HOME           = 0,
    VK_UI_SCREEN_MENU           = 1,
    VK_UI_SCREEN_DEVICE_INFO    = 2,
    VK_UI_SCREEN_NOTICE         = 3,
    VK_UI_SCREEN_SLEEP_OFF      = 4,
    VK_UI_SCREEN_PASSKEYS       = 5,
    VK_UI_SCREEN_PASSKEY_DETAIL = 6,
} vk_ui_screen_t;

typedef struct {
    char    rp_id[65];
    char    user_name[65];
    char    display_name[65];
    int32_t alg_type;
} vk_passkey_info_t;

/* Callback polled during UP confirmation; returning true aborts as REJECTED. */
typedef bool (*vk_up_poll_cb_t)(void *ctx);

/* Callback invoked on UP/DOWN press or 1 Hz countdown ticks during UP wait. */
typedef void (*vk_up_nav_cb_t)(vk_btn_t btn, uint32_t remaining_ms, void *ctx);

/* Callback invoked when the idle applet PIN-clear timer expires. */
typedef void (*vk_idle_poweroff_cb_t)(void);

/* Callback invoked whenever transport handoff resets applet state. */
typedef void (*vk_transport_reset_cb_t)(void);

/* ---------- Atomic Hardware Capability Registry ---------- */

void vk_features_init(void);
uint32_t vk_features_get_compiled(void);
uint32_t vk_features_get_detected(void);
void vk_features_set_detected(uint32_t feat_bit, bool present);

/* ---------- LittleFS Core & Managed Record Encryption ---------- */

vk_err_t vk_lfs_init(void);
vk_err_t vk_lfs_format_and_reset(void);
vk_err_t vk_lfs_encrypt_record(const char *record_id,
                               const uint8_t *plaintext, size_t pt_len,
                               uint8_t *out_buf, size_t *inout_len);
vk_err_t vk_lfs_decrypt_record(const char *record_id,
                               const uint8_t *ciphertext, size_t ct_len,
                               uint8_t *out_buf, size_t *inout_len);

/* Read-only FIDO2 discoverable credentials (passkeys) enumeration */
size_t vk_passkeys_count(void);
bool   vk_passkeys_get(size_t index, vk_passkey_info_t *out_info);

/* ---------- CanoKey Core Lifecycle & Symmetric Transport Lease ---------- */

vk_err_t vk_canokey_init(void);
void vk_canokey_task_step(void);

vk_err_t vk_transport_acquire(vk_transport_t transport);
void vk_transport_release(vk_transport_t transport);
vk_transport_t vk_transport_current(void);

/* Symmetric busy-lease across ALL 4 transports (CTAPHID / CCID / NFC / WebUSB) */
void vk_transport_set_busy(vk_transport_t transport, bool busy);
vk_transport_t vk_transport_get_busy(void);
bool vk_transport_can_preempt(vk_transport_t requester);

/* Scoped dispatch transport alignment (no applet context reset, preserves PKE staging) */
typedef struct {
    vk_transport_t transport;
    vk_transport_t prev_active;
    bool           took_busy;
    bool           restore_active;
} vk_transport_dispatch_guard_t;

void vk_transport_enter_dispatch(vk_transport_t transport, vk_transport_dispatch_guard_t *guard);
void vk_transport_leave_dispatch(const vk_transport_dispatch_guard_t *guard);

/* Register a callback fired on device_applet_context_reset() / transport switch */
vk_err_t vk_transport_register_reset_cb(vk_transport_reset_cb_t cb);

/* WebUSB UP & Cancel atomic coordination */
void vk_webusb_up_set_active(bool active);
bool vk_webusb_up_is_active(void);
void vk_webusb_cancel_request(void);
void vk_webusb_cancel_clear(void);
bool vk_webusb_cancel_is_set(void);

/* Per-slot UV Gate */
vk_up_result_t vk_uv_request(vk_uv_policy_t policy,
                             const char *action_label,
                             uint32_t timeout_ms,
                             vk_up_poll_cb_t poll_cb,
                             void *poll_ctx);

/* Applet key lifecycle hooks */
vk_err_t vk_applet_hooks_import_key(vk_applet_id_t applet_id,
                                    uint8_t slot_id,
                                    vk_key_type_t key_type,
                                    const void *raw_key, size_t raw_len,
                                    uint8_t *out_buf, size_t out_len);
vk_err_t vk_applet_hooks_delete_key(vk_applet_id_t applet_id,
                                    uint8_t slot_id,
                                    const uint8_t *stored_buf, size_t stored_len);
vk_err_t vk_applet_hooks_wrap_ephemeral(const uint8_t *pt, size_t pt_len,
                                        const uint8_t *aad, size_t aad_len,
                                        uint8_t *out_buf, size_t *inout_len);
vk_err_t vk_applet_hooks_reconcile_orphans(void);

/* Shutdown / panic RAM zeroization & local factory reset */
void vk_zeroize_session_ram(void);
vk_err_t vk_factory_reset(void);

/* ---------- Core UI & Power Session Manager (vk_ui_manager.c) ---------- */

vk_err_t vk_ui_init(vk_idle_poweroff_cb_t idle_poweroff_cb);
void vk_ui_clear(void);
void vk_ui_show_3lines(const char *line0, const char *line1, const char *line2);
void vk_ui_show_status(const char *status_line, uint16_t vbat_mv, bool vbus_present);
void vk_ui_set_activity_led(bool on);
void vk_ui_power_off(void);

vk_up_result_t vk_ui_prompt_confirm(const char *action_title,
                                    const char *detail_line,
                                    uint32_t timeout_ms,
                                    vk_up_poll_cb_t poll_cb,
                                    void *poll_ctx);

void vk_ui_record_activity(void);
void vk_ui_service(void);
void vk_ui_handle_button(vk_btn_t btn);
vk_ui_screen_t vk_ui_get_screen(void);
bool vk_ui_is_screen_off(void);

/* Pending per-transport operation context shown on the next UP prompt */
void vk_ui_set_pending_context(vk_transport_t transport,
                               const char *action_title,
                               const char *detail_text);
void vk_ui_clear_pending_context(void);
bool vk_ui_get_pending_context(vk_transport_t transport,
                               char *out_title, size_t title_len,
                               char *out_detail, size_t detail_len);

#ifdef __cplusplus
}
#endif

#endif /* VK_CORE_H */
