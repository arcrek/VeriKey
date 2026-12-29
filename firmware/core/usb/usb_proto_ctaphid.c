/*
 * VeriKey CTAPHID Protocol Core (Pure C, SDK-agnostic)
 *
 * - Routes 64-byte HID OUT frames to vk_ota_handle_ctaphid_frame() (0xC0) or
 *   canokey-core's CTAPHID_OutEvent().
 * - Uses symmetric transport lease (vk_transport_can_preempt / vk_transport_acquire).
 * - Lock-free unmount notification (vk_ctaphid_proto_on_unmount_isr) deferred to
 *   the core task thread (vk_ctaphid_proto_service) — zero mutexes in USB callbacks.
 */

#include "vk_usb_core.h"
#include "vk_core.h"
#include "vk_hal_platform.h"

#include <stdio.h>
#include <string.h>

#include <cbor.h>
#include <ctaphid.h>
#include <device.h>
#include <usb_device.h>
#include <usbd_ctaphid.h>

static const char *TAG = "vk_ctaphid";

#define VK_CTAPHID_RX_RING_SIZE     8u
#define VK_CTAPHID_CMD_MSG          0x83u
#define VK_CTAPHID_CMD_CBOR         0x90u
#define VK_CTAPHID_CMD_CANCEL       0x91u
#define VK_CTAP_CMD_MAKE_CRED       0x01u
#define VK_CTAP_CMD_GET_ASSERTION   0x02u
#define VK_CTAP_CMD_CLIENT_PIN      0x06u
#define VK_CTAP_CMD_RESET           0x07u
#define VK_CTAP_CMD_CRED_MGMT       0x0Au
#define VK_CTAP_CMD_SELECTION       0x0Bu
#define VK_CTAP_CMD_CONFIG          0x0Du
#define VK_CBOR_PEEK_BUF_LEN        512u
#define VK_CBOR_PEEK_MAX_MAP_ITEMS  64u
#define VK_CBOR_PEEK_RP_MAX         64u
#define VK_CBOR_PEEK_RAW_MAX        256u
#define VK_CTAPHID_TRANS_TIMEOUT_MS 3000u

static vk_ctaphid_tx_submit_fn_t    s_tx_submit    = NULL;
static vk_ctaphid_tx_is_idle_fn_t   s_tx_is_idle   = NULL;
static vk_ctaphid_tx_wait_idle_fn_t s_tx_wait_idle = NULL;

/* Lock-free SPSC RX ring: CPU0/USB callback is sole writer of s_rx_head,
 * CPU1/core task is sole writer of s_rx_tail and sole caller of CTAPHID_OutEvent(). */
static uint8_t s_rx_ring[VK_CTAPHID_RX_RING_SIZE][64];
static volatile uint32_t s_rx_head = 0;
static volatile uint32_t s_rx_tail = 0;
static volatile uint32_t s_unmount_rx_mark = 0;
static volatile uint32_t s_mount_rx_mark = 0;
static volatile bool s_unmount_pending = false;
static volatile bool s_mount_pending = false;

/* Read-only prefix reassembly buffer for CTAPHID_CBOR UI context peeking (CPU1-only) */
static uint8_t  s_peek_buf[VK_CBOR_PEEK_BUF_LEN];
static uint32_t s_peek_cid = 0u;
static uint32_t s_peek_start_ms = 0u;
static uint16_t s_peek_expected = 0u;
static size_t   s_peek_have = 0u;
static uint8_t  s_peek_next_seq = 0u;
static bool     s_peek_active = false;
static bool     s_peek_parsed = false;

static void ctaphid_peek_reset(void)
{
    s_peek_cid = 0u;
    s_peek_start_ms = 0u;
    s_peek_expected = 0u;
    s_peek_have = 0u;
    s_peek_next_seq = 0u;
    s_peek_active = false;
    s_peek_parsed = false;
}

static void peek_sanitize_ascii(char *dst, size_t dst_len, const char *src)
{
    if (dst == NULL || dst_len == 0u) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    size_t j = 0u;
    for (size_t i = 0u; src[i] != '\0' && (j + 1u) < dst_len; ++i) {
        unsigned char c = (unsigned char)src[i];
        dst[j++] = (c >= 0x20u && c <= 0x7Eu) ? (char)c : '?';
    }
    dst[j] = '\0';
}

/* Format sanitized RP ID while preserving the rightmost domain/TLD suffix when > 60 chars. */
static bool extract_cbor_text_bounded(CborValue *val, char *out, size_t out_len)
{
    if (val == NULL || out == NULL || out_len < 8u || !cbor_value_is_text_string(val)) {
        return false;
    }
    size_t str_len = 0u;
    if (cbor_value_calculate_string_length(val, &str_len) != CborNoError || str_len == 0u) {
        return false;
    }

    char raw[VK_CBOR_PEEK_RAW_MAX];
    if (str_len >= sizeof(raw)) {
        return false;
    }
    size_t cap = sizeof(raw);
    if (cbor_value_copy_text_string(val, raw, &cap, NULL) != CborNoError) {
        return false;
    }
    raw[cap < sizeof(raw) ? cap : (sizeof(raw) - 1u)] = '\0';

    char clean[VK_CBOR_PEEK_RAW_MAX];
    peek_sanitize_ascii(clean, sizeof(clean), raw);
    size_t clean_len = strlen(clean);
    if (clean_len == 0u) {
        return false;
    }

    const size_t max_chars = (out_len - 1u < 60u) ? (out_len - 1u) : 60u;
    if (clean_len <= max_chars) {
        memcpy(out, clean, clean_len + 1u);
        return true;
    }

    /* Middle ellipsis preserving rightmost TLD/domain suffix (e.g. first 25 + "..." + last 32) */
    const size_t ellipsis_len = 3u;
    const size_t tail_len = (max_chars > ellipsis_len + 8u) ? ((max_chars - ellipsis_len) * 56u / 100u) : 1u;
    const size_t head_len = max_chars - ellipsis_len - tail_len;
    memcpy(out, clean, head_len);
    memcpy(out + head_len, "...", ellipsis_len);
    memcpy(out + head_len + ellipsis_len, clean + (clean_len - tail_len), tail_len);
    out[head_len + ellipsis_len + tail_len] = '\0';
    return true;
}

/* Full traversal to end of rp map; rejects duplicate "id" keys or truncated maps. */
static bool extract_rp_id_from_rp_map(CborValue *rp_map, char *out_rp, size_t out_len)
{
    if (!cbor_value_is_map(rp_map)) {
        return false;
    }
    CborValue it;
    if (cbor_value_enter_container(rp_map, &it) != CborNoError) {
        return false;
    }

    uint32_t id_hits = 0u;
    bool extracted_ok = false;
    for (uint32_t i = 0u; i < 32u && !cbor_value_at_end(&it); ++i) {
        bool is_id_key = false;
        if (cbor_value_is_text_string(&it)) {
            if (cbor_value_text_string_equals(&it, "id", &is_id_key) != CborNoError) {
                return false;
            }
        }
        if (cbor_value_advance(&it) != CborNoError || cbor_value_at_end(&it)) {
            return false;
        }
        if (is_id_key) {
            id_hits++;
            if (id_hits > 1u) {
                return false;
            }
            extracted_ok = extract_cbor_text_bounded(&it, out_rp, out_len);
        }
        if (cbor_value_advance(&it) != CborNoError) {
            return false;
        }
    }
    if (!cbor_value_at_end(&it) || id_hits != 1u || !extracted_ok) {
        return false;
    }
    return true;
}

bool vk_ctaphid_peek_cbor_context(const uint8_t *payload, size_t len,
                                  char *out_title, size_t title_len,
                                  char *out_detail, size_t detail_len)
{
    if (payload == NULL || len == 0u || out_title == NULL || title_len == 0u ||
        out_detail == NULL || detail_len == 0u) {
        return false;
    }

    const uint8_t cmd = payload[0];
    if (cmd == VK_CTAP_CMD_RESET) {
        snprintf(out_title, title_len, "FIDO2 Reset");
        snprintf(out_detail, detail_len, "Erase all FIDO2\ncredentials & PIN?");
        return true;
    }
    if (cmd == VK_CTAP_CMD_CLIENT_PIN) {
        snprintf(out_title, title_len, "FIDO2 PIN");
        snprintf(out_detail, detail_len, "PIN operation\nConfirm touch");
        return true;
    }
    if (cmd == VK_CTAP_CMD_CRED_MGMT) {
        snprintf(out_title, title_len, "FIDO2 Creds");
        snprintf(out_detail, detail_len, "Credential mgmt\nConfirm touch");
        return true;
    }
    if (cmd == VK_CTAP_CMD_SELECTION) {
        snprintf(out_title, title_len, "FIDO2 Select");
        snprintf(out_detail, detail_len, "Select this key\nConfirm touch");
        return true;
    }
    if (cmd == VK_CTAP_CMD_CONFIG) {
        snprintf(out_title, title_len, "FIDO2 Config");
        snprintf(out_detail, detail_len, "Authenticator cfg\nConfirm touch");
        return true;
    }
    if (cmd != VK_CTAP_CMD_MAKE_CRED && cmd != VK_CTAP_CMD_GET_ASSERTION) {
        return false;
    }

    const char *default_title = (cmd == VK_CTAP_CMD_MAKE_CRED) ? "FIDO2 Register" : "FIDO2 Login";
    snprintf(out_title, title_len, "%s", default_title);
    snprintf(out_detail, detail_len, "%s",
             (cmd == VK_CTAP_CMD_MAKE_CRED) ? "Create passkey\nConfirm touch"
                                            : "Sign in passkey\nConfirm touch");

    if (len < 2u) {
        return true;
    }

    CborParser parser;
    CborValue root;
    if (cbor_parser_init(payload + 1u, len - 1u, 0, &parser, &root) != CborNoError ||
        !cbor_value_is_map(&root)) {
        return true;
    }

    CborValue it;
    if (cbor_value_enter_container(&root, &it) != CborNoError) {
        return true;
    }

    const uint64_t target_key = (cmd == VK_CTAP_CMD_MAKE_CRED) ? 2ULL : 1ULL;
    char rp_id[VK_CBOR_PEEK_RP_MAX + 1u] = {0};
    uint32_t key_hits = 0u;
    bool extracted_ok = false;

    /* Traverse the ENTIRE top-level CBOR map to reject duplicate keys or truncated maps. */
    for (uint32_t i = 0u; i < VK_CBOR_PEEK_MAX_MAP_ITEMS && !cbor_value_at_end(&it); ++i) {
        bool key_match = false;
        if (cbor_value_is_unsigned_integer(&it)) {
            uint64_t k = 0ULL;
            if (cbor_value_get_uint64(&it, &k) == CborNoError && k == target_key) {
                key_match = true;
            }
        }
        if (cbor_value_advance(&it) != CborNoError || cbor_value_at_end(&it)) {
            return true;
        }
        if (key_match) {
            key_hits++;
            if (key_hits > 1u) {
                snprintf(out_detail, detail_len, "Verify RP on host\nConfirm touch");
                return true;
            }
            extracted_ok = (cmd == VK_CTAP_CMD_MAKE_CRED)
                               ? extract_rp_id_from_rp_map(&it, rp_id, sizeof(rp_id))
                               : extract_cbor_text_bounded(&it, rp_id, sizeof(rp_id));
        }
        if (cbor_value_advance(&it) != CborNoError) {
            return true;
        }
    }

    if (cbor_value_at_end(&it) && key_hits == 1u && extracted_ok && rp_id[0] != '\0') {
        snprintf(out_detail, detail_len, "Service (RP):\n%s", rp_id);
    }

    return true;
}

static bool ctaphid_peek_cid_busy(uint32_t incoming_cid)
{
    if (!s_peek_active || s_peek_cid == 0u || s_peek_cid == incoming_cid) {
        return false;
    }
    /* Match canokey-core's channel-busy lock while a transaction on another CID
     * is still reassembling or awaiting response within CTAPHID_TRANS_TIMEOUT. */
    const uint32_t now = vk_time_ms();
    const int32_t elapsed = (int32_t)(now - s_peek_start_ms);
    if (elapsed >= (int32_t)VK_CTAPHID_TRANS_TIMEOUT_MS &&
        !CTAPHID_TxBusy() &&
        device_applet_session_owner() != DEVICE_APPLET_SESSION_CTAPHID) {
        return false;
    }
    return true;
}

static void ctaphid_peek_frame(const uint8_t frame[64])
{
    const uint32_t cid = ((uint32_t)frame[0] << 24) |
                         ((uint32_t)frame[1] << 16) |
                         ((uint32_t)frame[2] << 8)  |
                         (uint32_t)frame[3];
    const uint8_t cmd_or_seq = frame[4];

    /* Ignore invalid / broadcast CIDs that cannot execute CTAP2 commands */
    if (cid == 0u || cid == 0xFFFFFFFFu) {
        return;
    }

    if ((cmd_or_seq & 0x80u) != 0u) {
        /* Competing CID during active transaction is rejected by canokey-core
         * with ERR_CHANNEL_BUSY — never let it overwrite or cancel the active RP context. */
        if (ctaphid_peek_cid_busy(cid)) {
            return;
        }

        if (cmd_or_seq == VK_CTAPHID_CMD_CANCEL) {
            ctaphid_peek_reset();
            vk_ui_clear_pending_context();
            return;
        }

        /* Starting a new accepted transaction on this CID: always clear stale context */
        ctaphid_peek_reset();
        vk_ui_clear_pending_context();

        if (cmd_or_seq == VK_CTAPHID_CMD_MSG) {
            s_peek_cid = cid;
            s_peek_start_ms = vk_time_ms();
            s_peek_active = true;
            s_peek_parsed = true;
            vk_ui_set_pending_context(VK_TRANSPORT_USB_CTAPHID,
                                      "FIDO U2F",
                                      "Legacy U2F\nConfirm touch");
            return;
        }
        if (cmd_or_seq != VK_CTAPHID_CMD_CBOR) {
            return;
        }

        const uint16_t bcnt = (uint16_t)(((uint16_t)frame[5] << 8) | frame[6]);
        if (bcnt == 0u) {
            return;
        }
        size_t take = (bcnt < 57u) ? (size_t)bcnt : 57u;
        if (take > sizeof(s_peek_buf)) {
            take = sizeof(s_peek_buf);
        }
        memcpy(s_peek_buf, &frame[7], take);
        s_peek_cid = cid;
        s_peek_start_ms = vk_time_ms();
        s_peek_expected = bcnt;
        s_peek_have = take;
        s_peek_next_seq = 0u;
        s_peek_active = true;
        s_peek_parsed = false;
    } else if (s_peek_active && cid == s_peek_cid && cmd_or_seq == s_peek_next_seq) {
        /* Continuation packet */
        if (s_peek_next_seq < 0x7Fu) {
            s_peek_next_seq++;
        }
        if (s_peek_have < sizeof(s_peek_buf) && s_peek_have < s_peek_expected) {
            size_t rem_msg = (size_t)s_peek_expected - s_peek_have;
            size_t rem_buf = sizeof(s_peek_buf) - s_peek_have;
            size_t take = 59u;
            if (take > rem_msg) take = rem_msg;
            if (take > rem_buf) take = rem_buf;
            memcpy(s_peek_buf + s_peek_have, &frame[5], take);
            s_peek_have += take;
        }
    } else {
        return;
    }

    if (s_peek_active && !s_peek_parsed &&
        (s_peek_have >= s_peek_expected || s_peek_have >= sizeof(s_peek_buf))) {
        char title[24] = {0};
        char detail[96] = {0};
        if (s_peek_expected > sizeof(s_peek_buf)) {
            /* Payload exceeds bounded peek buffer: trailing duplicate keys cannot be
             * verified, so fall back to generic host-verification prompt safely. */
            const uint8_t cmd = s_peek_buf[0];
            if (cmd == VK_CTAP_CMD_MAKE_CRED || cmd == VK_CTAP_CMD_GET_ASSERTION) {
                vk_ui_set_pending_context(VK_TRANSPORT_USB_CTAPHID,
                                          (cmd == VK_CTAP_CMD_MAKE_CRED) ? "FIDO2 Register" : "FIDO2 Login",
                                          "Verify RP on host\nConfirm touch");
            }
        } else if (vk_ctaphid_peek_cbor_context(s_peek_buf, s_peek_have,
                                                title, sizeof(title),
                                                detail, sizeof(detail))) {
            vk_ui_set_pending_context(VK_TRANSPORT_USB_CTAPHID, title, detail);
        }
        s_peek_parsed = true;
    }
}

void vk_ctaphid_proto_post_loop(void)
{
    /* Clear finished CTAPHID context after device_loop() completes a non-UP command
     * (e.g. NO_CREDENTIALS or up=false) so stale RP names never leak to later prompts. */
    if (s_peek_active && s_peek_parsed &&
        !CTAPHID_TxBusy() &&
        device_applet_session_owner() != DEVICE_APPLET_SESSION_CTAPHID &&
        vk_atomic_load_u32(&s_rx_tail) == vk_atomic_load_u32(&s_rx_head)) {
        ctaphid_peek_reset();
        vk_ui_clear_pending_context();
    }
}

static void ctaphid_drop_ring_to_mark(uint32_t mark)
{
    uint32_t tail = vk_atomic_load_u32(&s_rx_tail);
    if ((int32_t)(mark - tail) > 0) {
        vk_atomic_store_u32(&s_rx_tail, mark);
    }
}

void vk_ctaphid_proto_init(vk_ctaphid_tx_submit_fn_t tx_submit,
                           vk_ctaphid_tx_is_idle_fn_t tx_is_idle,
                           vk_ctaphid_tx_wait_idle_fn_t tx_wait_idle)
{
    s_tx_submit = tx_submit;
    s_tx_is_idle = tx_is_idle;
    s_tx_wait_idle = tx_wait_idle;
    vk_atomic_store_u32(&s_rx_head, 0u);
    vk_atomic_store_u32(&s_rx_tail, 0u);
    vk_atomic_store_u32(&s_unmount_rx_mark, 0u);
    vk_atomic_store_u32(&s_mount_rx_mark, 0u);
    vk_atomic_store_bool(&s_unmount_pending, false);
    vk_atomic_store_bool(&s_mount_pending, false);
    ctaphid_peek_reset();
    CTAPHID_TxReset();
    CTAPHID_Init(USBD_CTAPHID_SendReport);
}

void vk_ctaphid_proto_on_mount(void)
{
    /* Snapshot s_rx_head on CPU0 (its sole writer) so CPU1 drops only stale
     * pre-mount frames and preserves any post-mount CTAPHID_INIT frames. */
    vk_atomic_store_u32(&s_mount_rx_mark, vk_atomic_load_u32(&s_rx_head));
    vk_atomic_store_bool(&s_mount_pending, true);
}

void vk_ctaphid_proto_on_unmount_isr(void)
{
    /* Lock-free ISR/USB-task safe handoff: never take mutexes here */
    vk_atomic_store_u32(&s_unmount_rx_mark, vk_atomic_load_u32(&s_rx_head));
    vk_atomic_store_bool(&s_unmount_pending, true);
}

bool vk_ctaphid_proto_on_rx_frame(const uint8_t frame[64], uint8_t opt_reply[64])
{
    if (frame == NULL) {
        return false;
    }

    vk_ui_record_activity();

    /* VeriKey vendor OTA stub (cmd byte at offset 4 == 0xC0) */
    if (frame[4] == VK_CTAPHID_VENDOR_OTA && opt_reply != NULL) {
        if (vk_ota_handle_ctaphid_frame(frame, opt_reply)) {
            return true;
        }
    }

    /* Enqueue into lock-free SPSC ring; core thread is sole caller of CTAPHID_OutEvent()
     * to guarantee FIFO ordering and prevent dual-core corruption of canokey-core rx_queue. */
    uint32_t head = vk_atomic_load_u32(&s_rx_head);
    uint32_t tail = vk_atomic_load_u32(&s_rx_tail);
    if ((uint32_t)(head - tail) >= VK_CTAPHID_RX_RING_SIZE) {
        vk_log_w(TAG, "CTAPHID SPSC RX ring full; packet dropped");
        return false;
    }

    memcpy(s_rx_ring[head % VK_CTAPHID_RX_RING_SIZE], frame, 64u);
    vk_atomic_store_u32(&s_rx_head, head + 1u);
    return false;
}

void vk_ctaphid_proto_service(void)
{
    if (__atomic_exchange_n(&s_unmount_pending, false, __ATOMIC_ACQ_REL)) {
        ctaphid_drop_ring_to_mark(vk_atomic_load_u32(&s_unmount_rx_mark));
        ctaphid_peek_reset();
        CTAPHID_TxReset();
        vk_zeroize_session_ram();
        vk_transport_release(VK_TRANSPORT_USB_CTAPHID);
    }

    if (__atomic_exchange_n(&s_mount_pending, false, __ATOMIC_ACQ_REL)) {
        ctaphid_drop_ring_to_mark(vk_atomic_load_u32(&s_mount_rx_mark));
        ctaphid_peek_reset();
        CTAPHID_TxReset();
        CTAPHID_Init(USBD_CTAPHID_SendReport);
    }

    if (!vk_usb_is_mounted()) {
        return;
    }

    USBD_CTAPHID_ServiceReceive();
}

/* ---------- Symbols required by canokey-core/interfaces/USB/class/ctaphid/ ---------- */

uint8_t USBD_CTAPHID_SendReport(USBD_HandleTypeDef *pdev, uint8_t *report, uint16_t len)
{
    (void)pdev;
    if (!device_usb_ready() || report == NULL || len == 0 || len > 64u || s_tx_submit == NULL) {
        return USBD_BUSY;
    }
    if (USBD_CTAPHID_WaitIdle() != USBD_OK) {
        return USBD_BUSY;
    }
    uint8_t padded[64] = {0};
    memcpy(padded, report, len);
    return s_tx_submit(padded) ? USBD_OK : USBD_BUSY;
}

uint8_t USBD_CTAPHID_IsIdle(void)
{
    if (s_tx_is_idle == NULL) {
        return USBD_OK;
    }
    return s_tx_is_idle() ? USBD_OK : USBD_BUSY;
}

uint8_t USBD_CTAPHID_WaitIdle(void)
{
    if (s_tx_wait_idle == NULL) {
        return USBD_OK;
    }
    return s_tx_wait_idle(200u) ? USBD_OK : USBD_BUSY;
}

void USBD_CTAPHID_ServiceReceive(void)
{
    uint32_t tail = vk_atomic_load_u32(&s_rx_tail);
    uint32_t head = vk_atomic_load_u32(&s_rx_head);
    if (tail == head) {
        return;
    }
    if (vk_transport_acquire(VK_TRANSPORT_USB_CTAPHID) != VK_OK) {
        /* Competing transport holds active busy lease; retry next tick */
        return;
    }

    while (tail != head && CTAPHID_RxCanAccept()) {
        uint8_t frame_copy[64];
        memcpy(frame_copy, s_rx_ring[tail % VK_CTAPHID_RX_RING_SIZE], 64u);
        tail++;
        vk_atomic_store_u32(&s_rx_tail, tail);
        ctaphid_peek_frame(frame_copy);
        if (!CTAPHID_OutEvent(frame_copy)) {
            vk_log_w(TAG, "CTAPHID RX queue full; packet dropped");
            break;
        }
        head = vk_atomic_load_u32(&s_rx_head);
    }
}
