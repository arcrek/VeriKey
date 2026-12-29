/*
 * VeriKey WebUSB EP0 Protocol Core (Interface 2, Class 0xFF — Pure C, SDK-agnostic)
 *
 * - Handles opcodes 0x00..0x35 over EP0 vendor control transfers (0 dedicated EPs).
 * - Sizes s_ota_info_buf to VK_OTA_INFO_V2_LEN (76 bytes) with _Static_assert.
 * - Registers a transport reset callback clearing s_oath_selected and 0x61xx chains
 *   whenever another transport acquires canokey-core or session RAM is zeroized.
 * - Enforces 5-second timeout on 0x61xx GET RESPONSE chains so a stalled client
 *   cannot starve CCID/CTAPHID/NFC indefinitely.
 * - Lock-free ISR/USB-task safe unmount notification (vk_webusb_proto_on_unmount_isr)
 *   drained strictly on the core task thread (vk_webusb_proto_service).
 */

#include "vk_usb_core.h"
#include "vk_config.h"
#include "vk_core.h"
#include "vk_hal_platform.h"

#include <string.h>

#include <apdu.h>
#include <ctap.h>
#include <ctaphid.h>
#include <device.h>
#include <oath.h>

static const char *TAG = "vk_webusb";

/* CTAP2 command bytes & error codes */
#define VK_CTAP_GET_INFO              0x04u
#define VK_CTAP_CLIENT_PIN            0x06u
#define VK_CTAP_RESET                 0x07u
#define VK_CTAP_CREDENTIAL_MANAGEMENT 0x0Au
#define VK_CTAP_CRED_MANAGE_LEGACY    0x41u
#define VK_CTAP2_ERR_OPERATION_DENIED 0x27u
#define VK_CTAP1_ERR_OTHER            0x7Fu

/* 5-second max lease hold for 0x61xx APDU response chains */
#define VK_WEBUSB_CHAIN_TIMEOUT_US    (5ULL * 1000000ULL)

/* OATH Applet AID (Yubico / CanoKey OATH: A0 00 00 05 27 21 01) */
static const uint8_t s_oath_aid[] = { 0xA0, 0x00, 0x00, 0x05, 0x27, 0x21, 0x01 };

enum {
    RESP_KIND_NONE = 0,
    RESP_KIND_APDU = 1,
    RESP_KIND_CTAP = 2,
};

/* Static protocol staging buffers */
static uint8_t s_rx_buf[VK_OTA_MAX_CHUNK_SIZE];
static uint8_t s_tx_buf[VK_OTA_MAX_CHUNK_SIZE];
static uint8_t s_stat_byte;
static uint8_t s_ota_stat_buf[4];
static uint8_t s_ota_info_buf[VK_OTA_INFO_V2_LEN];

_Static_assert(sizeof(s_ota_info_buf) >= VK_OTA_INFO_V2_LEN,
               "s_ota_info_buf must fit full 76-byte OTA_INFO v2 payload");

/* Cross-thread handoff state (USB callback <-> core task) */
static volatile bool s_webusb_busy = false;
static volatile bool s_unmount_pending = false;
static volatile bool s_ota_abort_pending = false;
static volatile uint8_t s_pending_req = 0;
static volatile uint16_t s_pending_wvalue = 0;
static volatile uint16_t s_pending_rx_len = 0;

static volatile uint16_t s_resp_len = 0;
static volatile uint8_t s_resp_kind = RESP_KIND_NONE;
static volatile uint8_t s_last_stat = VK_WEBUSB_STAT_SESSION_LOCKED;
static volatile bool s_last_cmd_was_ota = false;

/* Physical session unlock gate */
static volatile bool s_session_unlocked = false;
static volatile uint32_t s_session_last_activity_ms = 0;
static bool s_oath_selected = false;
static bool s_oath_chain_active = false;
static bool s_in_ctap_dispatch = false;
static uint64_t s_oath_chain_start_us = 0;

static void webusb_on_transport_reset(void)
{
    s_oath_selected = false;
    if (s_oath_chain_active) {
        s_oath_chain_active = false;
        vk_transport_set_busy(VK_TRANSPORT_USB_WEBUSB, false);
    }
}

static bool webusb_session_is_unlocked(void)
{
    if (!vk_atomic_load_bool(&s_session_unlocked)) {
        return false;
    }
    const int32_t idle_limit_ms = (int32_t)((uint32_t)VK_CFG_IDLE_PIN_CLEAR_SEC * 1000u);
    const uint32_t last = vk_atomic_load_u32(&s_session_last_activity_ms);
    const uint32_t now = vk_time_ms();
    if ((int32_t)(now - last) >= idle_limit_ms) {
        vk_atomic_store_bool(&s_session_unlocked, false);
        return false;
    }
    return true;
}

static void webusb_touch_session(void)
{
    vk_atomic_store_u32(&s_session_last_activity_ms, vk_time_ms());
    vk_ui_record_activity();
}

static bool webusb_up_poll_cb(void *ctx)
{
    (void)ctx;
    if (!device_usb_ready() || vk_webusb_cancel_is_set()) {
        return true;
    }
    return false;
}

static bool webusb_is_ctap_mgmt_allowed(uint8_t cmd)
{
    switch (cmd) {
    case VK_CTAP_GET_INFO:
    case VK_CTAP_CLIENT_PIN:
    case VK_CTAP_RESET:
    case VK_CTAP_CREDENTIAL_MANAGEMENT:
    case VK_CTAP_CRED_MANAGE_LEGACY:
        return true;
    default:
        return false;
    }
}

void vk_webusb_proto_init(void)
{
    vk_atomic_store_bool(&s_webusb_busy, false);
    vk_atomic_store_bool(&s_unmount_pending, false);
    vk_atomic_store_bool(&s_ota_abort_pending, false);
    vk_atomic_store_bool(&s_session_unlocked, false);
    vk_atomic_store_bool(&s_last_cmd_was_ota, false);
    s_resp_len = 0;
    s_resp_kind = RESP_KIND_NONE;
    s_last_stat = VK_WEBUSB_STAT_SESSION_LOCKED;
    s_oath_selected = false;
    s_oath_chain_active = false;
    s_in_ctap_dispatch = false;
    s_oath_chain_start_us = 0;
    (void)vk_transport_register_reset_cb(webusb_on_transport_reset);
}

void vk_webusb_proto_on_unmount_isr(void)
{
    /* Lock-free ISR/USB-task safe handoff: signal cancel + unmount flag only.
     * Core thread drains s_unmount_pending and clears state without racing. */
    vk_webusb_cancel_request();
    vk_atomic_store_bool(&s_session_unlocked, false);
    vk_atomic_store_bool(&s_unmount_pending, true);
}

bool vk_webusb_proto_is_oath_selected(void)
{
    return s_oath_selected;
}

bool vk_webusb_is_in_ctap_dispatch(void)
{
    return s_in_ctap_dispatch;
}

bool vk_webusb_ota_abort_is_pending(void)
{
    return vk_atomic_load_bool(&s_ota_abort_pending);
}

/* ---------- EP0 Control Staging (USB Task / ISR Context) ---------- */

vk_webusb_setup_action_t vk_webusb_proto_setup(uint8_t bRequest,
                                               bool is_in,
                                               uint16_t wValue,
                                               uint16_t wLength,
                                               uint8_t **out_buf,
                                               uint16_t *out_len)
{
    if (out_buf != NULL) *out_buf = NULL;
    if (out_len != NULL) *out_len = 0;

    /* Non-blocking requests permitted even while core thread is busy */
    switch (bRequest) {
    case VK_WEBUSB_REQ_STAT: {
        if (!is_in || wLength < 1u) {
            return VK_WEBUSB_SETUP_STALL;
        }
        uint8_t st;
        if (vk_webusb_up_is_active() || vk_ota_is_waiting_up()) {
            st = VK_WEBUSB_STAT_UP_NEEDED;
        } else if (vk_atomic_load_bool(&s_webusb_busy)) {
            st = VK_WEBUSB_STAT_BUSY;
        } else if (vk_atomic_load_bool(&s_last_cmd_was_ota) || vk_ota_is_active()) {
            st = s_last_stat;
        } else if (!webusb_session_is_unlocked()) {
            st = (s_last_stat == VK_WEBUSB_STAT_ERROR)
                     ? VK_WEBUSB_STAT_ERROR
                     : VK_WEBUSB_STAT_SESSION_LOCKED;
        } else {
            st = s_last_stat;
        }
        s_stat_byte = st;
        if (out_buf != NULL) *out_buf = &s_stat_byte;
        if (out_len != NULL) *out_len = 1u;
        return VK_WEBUSB_SETUP_XFER;
    }

    case VK_WEBUSB_REQ_CANCEL:
        if (is_in || wLength != 0u) {
            return VK_WEBUSB_SETUP_STALL;
        }
        vk_webusb_cancel_request();
        return VK_WEBUSB_SETUP_STATUS;

    case VK_WEBUSB_REQ_OTA_STAT: {
        if (!is_in) {
            return VK_WEBUSB_SETUP_STALL;
        }
        size_t n = vk_ota_webusb_get_stat(s_ota_stat_buf, sizeof(s_ota_stat_buf));
        uint16_t send_len = (wLength < n) ? wLength : (uint16_t)n;
        if (out_buf != NULL) *out_buf = s_ota_stat_buf;
        if (out_len != NULL) *out_len = send_len;
        return VK_WEBUSB_SETUP_XFER;
    }

    case VK_WEBUSB_REQ_OTA_INFO: {
        if (!is_in) {
            return VK_WEBUSB_SETUP_STALL;
        }
        size_t n = vk_ota_webusb_get_info(s_ota_info_buf, sizeof(s_ota_info_buf));
        uint16_t send_len = (wLength < n) ? wLength : (uint16_t)n;
        if (out_buf != NULL) *out_buf = s_ota_info_buf;
        if (out_len != NULL) *out_len = send_len;
        return VK_WEBUSB_SETUP_XFER;
    }

    case VK_WEBUSB_REQ_OTA_ABORT:
        if (is_in || wLength != 0u) {
            return VK_WEBUSB_SETUP_STALL;
        }
        vk_atomic_store_bool(&s_ota_abort_pending, true);
        vk_webusb_cancel_request();
        return VK_WEBUSB_SETUP_STATUS;

    default:
        break;
    }

    /* Atomic busy check: STALL if core thread is executing or draining unmount */
    if (vk_atomic_load_bool(&s_webusb_busy) || vk_atomic_load_bool(&s_unmount_pending)) {
        return VK_WEBUSB_SETUP_STALL;
    }

    /* Response fetches (IN) */
    if (bRequest == VK_WEBUSB_REQ_APDU_RESP) {
        if (!is_in || s_resp_kind != RESP_KIND_APDU || s_resp_len == 0u) {
            return VK_WEBUSB_SETUP_STALL;
        }
        uint16_t send_len = (wLength < s_resp_len) ? wLength : s_resp_len;
        if (out_buf != NULL) *out_buf = s_tx_buf;
        if (out_len != NULL) *out_len = send_len;
        return VK_WEBUSB_SETUP_XFER;
    }

    if (bRequest == VK_WEBUSB_REQ_CTAP_MGMT_RESP) {
        if (!is_in || s_resp_kind != RESP_KIND_CTAP || s_resp_len == 0u) {
            return VK_WEBUSB_SETUP_STALL;
        }
        uint16_t send_len = (wLength < s_resp_len) ? wLength : s_resp_len;
        if (out_buf != NULL) *out_buf = s_tx_buf;
        if (out_len != NULL) *out_len = send_len;
        return VK_WEBUSB_SETUP_XFER;
    }

    if (is_in) {
        return VK_WEBUSB_SETUP_STALL;
    }

    /* Command submissions (OUT) */
    switch (bRequest) {
    case VK_WEBUSB_REQ_SESSION_UNLOCK:
    case VK_WEBUSB_REQ_OTA_COMMIT:
        if (wLength != 0u) {
            return VK_WEBUSB_SETUP_STALL;
        }
        s_pending_req = bRequest;
        s_pending_wvalue = wValue;
        s_pending_rx_len = 0u;
        vk_atomic_store_bool(&s_webusb_busy, true);
        return VK_WEBUSB_SETUP_STATUS;

    case VK_WEBUSB_REQ_APDU_CMD:
    case VK_WEBUSB_REQ_CTAP_MGMT_CMD:
    case VK_WEBUSB_REQ_OTA_BEGIN:
    case VK_WEBUSB_REQ_OTA_DATA:
        if (wLength == 0u || wLength > sizeof(s_rx_buf)) {
            return VK_WEBUSB_SETUP_STALL;
        }
        s_pending_req = bRequest;
        s_pending_wvalue = wValue;
        s_pending_rx_len = wLength;
        if (out_buf != NULL) *out_buf = s_rx_buf;
        if (out_len != NULL) *out_len = wLength;
        return VK_WEBUSB_SETUP_XFER;

    default:
        return VK_WEBUSB_SETUP_STALL;
    }
}

void vk_webusb_proto_data_complete(uint8_t bRequest)
{
    switch (bRequest) {
    case VK_WEBUSB_REQ_APDU_CMD:
    case VK_WEBUSB_REQ_CTAP_MGMT_CMD:
    case VK_WEBUSB_REQ_OTA_BEGIN:
    case VK_WEBUSB_REQ_OTA_DATA:
        vk_atomic_store_bool(&s_webusb_busy, true);
        break;
    default:
        break;
    }
}

/* ---------- Core Thread Command Execution ---------- */

static void webusb_set_apdu_sw(uint16_t sw)
{
    s_tx_buf[0] = (uint8_t)(sw >> 8);
    s_tx_buf[1] = (uint8_t)(sw & 0xFFu);
    s_resp_len = 2u;
    s_resp_kind = RESP_KIND_APDU;
}

static void webusb_handle_session_unlock(void)
{
    vk_webusb_up_set_active(true);
    vk_up_result_t res = vk_ui_prompt_confirm("WebUSB Unlock",
                                              "Unlock Web Manager\nfor OATH/FIDO2\nmanagement?",
                                              VK_CFG_UP_TIMEOUT_MS,
                                              webusb_up_poll_cb,
                                              NULL);
    vk_webusb_up_set_active(false);

    vk_ui_show_status("Ready",
                      vk_power_get_vbat_mv(),
                      vk_power_is_vbus_present());

    if (res == VK_UP_RESULT_CONFIRMED) {
        vk_atomic_store_u32(&s_session_last_activity_ms, vk_time_ms());
        vk_atomic_store_bool(&s_session_unlocked, true);
        vk_ui_record_activity();
        s_last_stat = VK_WEBUSB_STAT_IDLE;
        vk_log_i(TAG, "WebUSB management session unlocked by physical button");
    } else {
        vk_atomic_store_bool(&s_session_unlocked, false);
        s_last_stat = VK_WEBUSB_STAT_SESSION_LOCKED;
        vk_log_w(TAG, "WebUSB session unlock rejected/timed out (res=%d)", (int)res);
    }
}

static void webusb_handle_apdu_cmd(uint16_t rx_len)
{
    s_resp_len = 0u;
    s_resp_kind = RESP_KIND_NONE;

    if (!webusb_session_is_unlocked()) {
        webusb_set_apdu_sw(SW_SECURITY_STATUS_NOT_SATISFIED);
        s_last_stat = VK_WEBUSB_STAT_SESSION_LOCKED;
        return;
    }

    if (vk_ota_is_active()) {
        webusb_set_apdu_sw(SW_CONDITIONS_NOT_SATISFIED);
        s_last_stat = VK_WEBUSB_STAT_ERROR;
        return;
    }

    if (vk_transport_acquire(VK_TRANSPORT_USB_WEBUSB) != VK_OK) {
        webusb_set_apdu_sw(SW_CONDITIONS_NOT_SATISFIED);
        s_last_stat = VK_WEBUSB_STAT_ERROR;
        return;
    }
    vk_transport_set_busy(VK_TRANSPORT_USB_WEBUSB, true);

    CAPDU capdu;
    memset(&capdu, 0, sizeof(capdu));
    capdu.data = s_rx_buf;

    if (build_capdu(&capdu, s_rx_buf, rx_len) < 0 || capdu.extended) {
        s_oath_chain_active = false;
        vk_transport_set_busy(VK_TRANSPORT_USB_WEBUSB, false);
        webusb_set_apdu_sw(SW_WRONG_LENGTH);
        s_last_stat = VK_WEBUSB_STAT_IDLE;
        return;
    }
    if (capdu.le > sizeof(s_tx_buf) - 2u) {
        capdu.le = sizeof(s_tx_buf) - 2u;
    }

    /* Strict OATH AID allowlist on ISO SELECT (CLA=00 INS=A4 P1=04).
     * Admin (F000000000/F000000001), PIV, OpenPGP, etc. are rejected with 0x6A82. */
    const bool is_select = (capdu.cla == 0x00u && capdu.ins == 0xA4u && capdu.p1 == 0x04u);
    if (is_select) {
        if (capdu.lc != sizeof(s_oath_aid) ||
            memcmp(capdu.data, s_oath_aid, sizeof(s_oath_aid)) != 0) {
            s_oath_selected = false;
            s_oath_chain_active = false;
            vk_transport_set_busy(VK_TRANSPORT_USB_WEBUSB, false);
            webusb_set_apdu_sw(SW_FILE_NOT_FOUND);
            s_last_stat = VK_WEBUSB_STAT_IDLE;
            return;
        }
    } else if (!s_oath_selected) {
        s_oath_chain_active = false;
        vk_transport_set_busy(VK_TRANSPORT_USB_WEBUSB, false);
        webusb_set_apdu_sw(SW_CONDITIONS_NOT_SATISFIED);
        s_last_stat = VK_WEBUSB_STAT_IDLE;
        return;
    }

    RAPDU rapdu;
    rapdu.data = s_tx_buf;
    rapdu.len = 0u;
    rapdu.sw = SW_NO_ERROR;

    oath_process_apdu(&capdu, &rapdu);

    if (is_select) {
        s_oath_selected = (rapdu.sw == SW_NO_ERROR);
    }

    if (rapdu.len > sizeof(s_tx_buf) - 2u) {
        s_oath_chain_active = false;
        vk_transport_set_busy(VK_TRANSPORT_USB_WEBUSB, false);
        webusb_set_apdu_sw(SW_CHECKING_ERROR);
        s_last_stat = VK_WEBUSB_STAT_ERROR;
        return;
    }

    s_tx_buf[rapdu.len] = (uint8_t)(rapdu.sw >> 8);
    s_tx_buf[rapdu.len + 1u] = (uint8_t)(rapdu.sw & 0xFFu);
    s_resp_len = (uint16_t)(rapdu.len + 2u);
    s_resp_kind = RESP_KIND_APDU;

    /* Hold WebUSB busy lease across 0x61xx chains with a 5-second max timeout */
    if ((rapdu.sw & 0xFF00u) == 0x6100u) {
        s_oath_chain_active = true;
        s_oath_chain_start_us = vk_time_us();
    } else {
        s_oath_chain_active = false;
        vk_transport_set_busy(VK_TRANSPORT_USB_WEBUSB, false);
    }

    webusb_touch_session();
    s_last_stat = VK_WEBUSB_STAT_IDLE;
}

static void webusb_handle_ctap_mgmt_cmd(uint16_t rx_len)
{
    s_resp_len = 0u;
    s_resp_kind = RESP_KIND_NONE;

    if (!webusb_session_is_unlocked()) {
        s_tx_buf[0] = VK_CTAP2_ERR_OPERATION_DENIED;
        s_resp_len = 1u;
        s_resp_kind = RESP_KIND_CTAP;
        s_last_stat = VK_WEBUSB_STAT_SESSION_LOCKED;
        return;
    }

    if (vk_ota_is_active()) {
        s_tx_buf[0] = VK_CTAP1_ERR_OTHER;
        s_resp_len = 1u;
        s_resp_kind = RESP_KIND_CTAP;
        s_last_stat = VK_WEBUSB_STAT_ERROR;
        return;
    }

    if (rx_len == 0u) {
        s_tx_buf[0] = VK_CTAP1_ERR_OTHER;
        s_resp_len = 1u;
        s_resp_kind = RESP_KIND_CTAP;
        s_last_stat = VK_WEBUSB_STAT_ERROR;
        return;
    }

    const uint8_t cmd = s_rx_buf[0];
    if (!webusb_is_ctap_mgmt_allowed(cmd)) {
        vk_log_w(TAG, "Rejected disallowed CTAP2 command 0x%02X on WebUSB", (unsigned)cmd);
        s_tx_buf[0] = VK_CTAP2_ERR_OPERATION_DENIED;
        s_resp_len = 1u;
        s_resp_kind = RESP_KIND_CTAP;
        s_last_stat = VK_WEBUSB_STAT_IDLE;
        return;
    }

    if (vk_transport_acquire(VK_TRANSPORT_USB_WEBUSB) != VK_OK) {
        s_tx_buf[0] = VK_CTAP1_ERR_OTHER;
        s_resp_len = 1u;
        s_resp_kind = RESP_KIND_CTAP;
        s_last_stat = VK_WEBUSB_STAT_ERROR;
        return;
    }
    s_oath_chain_active = false;
    vk_transport_set_busy(VK_TRANSPORT_USB_WEBUSB, true);

    static uint8_t s_ctap_scratch[64];
    CTAPHID_TxSource tx_src;
    memset(&tx_src, 0, sizeof(tx_src));

    s_in_ctap_dispatch = true;
    int rc = ctap_process_cbor_stream_with_src(s_rx_buf, rx_len,
                                               s_ctap_scratch, sizeof(s_ctap_scratch),
                                               &tx_src, CTAP_SRC_HID);
    s_in_ctap_dispatch = false;
    if (rc == 1 && tx_src.read != NULL) {
        size_t total = 0u;
        bool read_ok = (tx_src.total_len <= sizeof(s_tx_buf));
        while (read_ok && total < tx_src.total_len && total < sizeof(s_tx_buf)) {
            size_t written = 0u;
            int r = tx_src.read(tx_src.ctx, s_tx_buf + total, sizeof(s_tx_buf) - total, &written);
            if (r < 0) {
                read_ok = false;
                break;
            }
            if (written == 0u) {
                break;
            }
            total += written;
        }
        if (tx_src.close != NULL) {
            tx_src.close(tx_src.ctx);
        }
        if (read_ok && total == tx_src.total_len && total > 0u) {
            s_resp_len = (uint16_t)total;
        } else {
            s_tx_buf[0] = VK_CTAP1_ERR_OTHER;
            s_resp_len = 1u;
        }
    } else {
        if (tx_src.close != NULL) {
            tx_src.close(tx_src.ctx);
        }
        s_tx_buf[0] = VK_CTAP1_ERR_OTHER;
        s_resp_len = 1u;
    }

    s_resp_kind = RESP_KIND_CTAP;
    vk_transport_set_busy(VK_TRANSPORT_USB_WEBUSB, false);
    webusb_touch_session();
    s_last_stat = VK_WEBUSB_STAT_IDLE;
}

/* ---------- Core Thread Service Loop ---------- */

void vk_webusb_proto_service(void)
{
    /* 1. Drain lock-free USB unmount safely on the core thread */
    if (__atomic_exchange_n(&s_unmount_pending, false, __ATOMIC_ACQ_REL)) {
        vk_atomic_store_bool(&s_session_unlocked, false);
        vk_atomic_store_bool(&s_last_cmd_was_ota, false);
        s_oath_selected = false;
        s_oath_chain_active = false;
        s_resp_len = 0u;
        s_resp_kind = RESP_KIND_NONE;
        s_last_stat = VK_WEBUSB_STAT_SESSION_LOCKED;
        if (vk_ota_is_active()) {
            vk_ota_webusb_abort();
        }
        vk_zeroize_session_ram();
        vk_transport_release(VK_TRANSPORT_USB_WEBUSB);
        vk_atomic_store_bool(&s_webusb_busy, false);
        return;
    }

    /* 2. Expire stalled 0x61xx OATH response chains after 5 seconds (never mid-OTA) */
    if (s_oath_chain_active && !vk_ota_is_active()) {
        uint64_t now = vk_time_us();
        if (now >= s_oath_chain_start_us &&
            (now - s_oath_chain_start_us) >= VK_WEBUSB_CHAIN_TIMEOUT_US) {
            s_oath_chain_active = false;
            s_oath_selected = false;
            vk_transport_set_busy(VK_TRANSPORT_USB_WEBUSB, false);
            vk_log_w(TAG, "WebUSB 0x61xx APDU chain timed out after 5s; releasing lease");
        }
    }

    /* 3. Auto-lock expired idle WebUSB session */
    if (vk_atomic_load_bool(&s_session_unlocked) && !webusb_session_is_unlocked()) {
        s_oath_selected = false;
        s_oath_chain_active = false;
        s_last_stat = VK_WEBUSB_STAT_SESSION_LOCKED;
        if (!vk_ota_is_active()) {
            vk_transport_release(VK_TRANSPORT_USB_WEBUSB);
        }
        vk_log_i(TAG, "WebUSB management session locked after idle timeout");
    }

    /* 4. Handle deferred OTA_ABORT (0x35) — never cancel an already committed reboot */
    if (__atomic_exchange_n(&s_ota_abort_pending, false, __ATOMIC_ACQ_REL)) {
        if (!vk_ota_is_committed()) {
            vk_ota_webusb_abort();
            vk_atomic_store_bool(&s_last_cmd_was_ota, false);
        }
    }

    /* 5. Enforce 30-second OTA idle watchdog */
    vk_ota_service_watchdog();

    if (!vk_usb_is_mounted()) {
        return;
    }

    if (!vk_atomic_load_bool(&s_webusb_busy)) {
        return;
    }

    const uint8_t req = s_pending_req;
    const uint16_t wvalue = s_pending_wvalue;
    const uint16_t rx_len = s_pending_rx_len;

    vk_webusb_cancel_clear();

    switch (req) {
    case VK_WEBUSB_REQ_SESSION_UNLOCK:
        vk_atomic_store_bool(&s_last_cmd_was_ota, false);
        webusb_handle_session_unlock();
        break;
    case VK_WEBUSB_REQ_APDU_CMD:
        vk_atomic_store_bool(&s_last_cmd_was_ota, false);
        webusb_handle_apdu_cmd(rx_len);
        break;
    case VK_WEBUSB_REQ_CTAP_MGMT_CMD:
        vk_atomic_store_bool(&s_last_cmd_was_ota, false);
        webusb_handle_ctap_mgmt_cmd(rx_len);
        break;
    case VK_WEBUSB_REQ_OTA_BEGIN: {
        vk_atomic_store_bool(&s_last_cmd_was_ota, true);
        s_oath_chain_active = false;
        uint8_t ota_rc = vk_ota_webusb_begin(s_rx_buf, rx_len);
        s_last_stat = (ota_rc == VK_OTA_ERR_OK) ? VK_WEBUSB_STAT_IDLE : VK_WEBUSB_STAT_ERROR;
        if (webusb_session_is_unlocked()) {
            webusb_touch_session();
        }
        break;
    }
    case VK_WEBUSB_REQ_OTA_DATA: {
        vk_atomic_store_bool(&s_last_cmd_was_ota, true);
        uint8_t ota_rc = vk_ota_webusb_data(wvalue, s_rx_buf, rx_len);
        s_last_stat = (ota_rc == VK_OTA_ERR_OK) ? VK_WEBUSB_STAT_IDLE : VK_WEBUSB_STAT_ERROR;
        if (webusb_session_is_unlocked()) {
            webusb_touch_session();
        }
        break;
    }
    case VK_WEBUSB_REQ_OTA_COMMIT: {
        vk_atomic_store_bool(&s_last_cmd_was_ota, true);
        uint8_t ota_rc = vk_ota_webusb_commit();
        s_last_stat = (ota_rc == VK_OTA_ERR_OK) ? VK_WEBUSB_STAT_IDLE : VK_WEBUSB_STAT_ERROR;
        if (webusb_session_is_unlocked()) {
            webusb_touch_session();
        }
        break;
    }
    default:
        vk_atomic_store_bool(&s_last_cmd_was_ota, false);
        s_last_stat = VK_WEBUSB_STAT_ERROR;
        break;
    }

    vk_atomic_store_bool(&s_webusb_busy, false);
}
