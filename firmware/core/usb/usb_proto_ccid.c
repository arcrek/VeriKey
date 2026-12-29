/*
 * VeriKey CCID Protocol Core (Pure C, SDK-agnostic)
 *
 * - Bridges Bulk OUT / Bulk IN / Time Extension transfers between the platform
 *   USB adapter (TinyUSB or Zephyr usbd) and canokey-core's ccid.c.
 * - Uses symmetric transport lease and lock-free ISR unmount handoff.
 */

#include "vk_usb_core.h"
#include "vk_core.h"
#include "vk_hal_platform.h"

#include <string.h>

#include <ccid.h>
#include <device.h>
#include <usb_device.h>
#include <usbd_ccid.h>

#define VK_CCID_EP_MAX_PACKET_SIZE 64u
#define VK_CCID_TX_IDLE_TIMEOUT_MS 2000u

static vk_ccid_tx_submit_fn_t s_tx_submit = NULL;
static vk_ccid_tx_is_idle_fn_t s_tx_is_idle = NULL;
static vk_ccid_rearm_rx_fn_t s_rearm_rx = NULL;

static uint8_t s_rx_replay_buf[VK_CCID_EP_MAX_PACKET_SIZE];
static volatile uint32_t s_rx_replay_len = 0;
static volatile bool s_rx_paused = false;
static volatile bool s_unmount_pending = false;
static volatile bool s_open_pending = false;

typedef enum {
    CCID_APPLET_UNKNOWN = 0,
    CCID_APPLET_OPENPGP = 1,
    CCID_APPLET_PIV     = 2,
    CCID_APPLET_OATH    = 3,
    CCID_APPLET_FIDO    = 4,
} ccid_applet_hint_t;

static ccid_applet_hint_t s_ccid_applet = CCID_APPLET_UNKNOWN;

static void ccid_reset_applet_hint(void)
{
    s_ccid_applet = CCID_APPLET_UNKNOWN;
}

static void ccid_peek_apdu_context(const uint8_t *pkt, size_t len)
{
    /* PC_to_RDR_XfrBlock (0x6F) has a 10-byte CCID header before the APDU */
    if (pkt == NULL || len < 14u || pkt[0] != 0x6Fu) {
        return;
    }
    const uint8_t *apdu = pkt + 10u;
    const size_t apdu_len = len - 10u;

    /* ISO SELECT by AID: CLA=00 INS=A4 P1=04 P2=00 Lc <AID> */
    if (apdu[0] == 0x00u && apdu[1] == 0xA4u && apdu[2] == 0x04u && apdu_len >= 5u) {
        const size_t lc = apdu[4];
        if (apdu_len >= 5u + lc) {
            const uint8_t *aid = apdu + 5u;
            static const uint8_t aid_openpgp[] = { 0xD2, 0x76, 0x00, 0x01, 0x24, 0x01 };
            static const uint8_t aid_piv[]     = { 0xA0, 0x00, 0x00, 0x03, 0x08 };
            static const uint8_t aid_oath[]    = { 0xA0, 0x00, 0x00, 0x05, 0x27, 0x21, 0x01 };
            static const uint8_t aid_fido[]    = { 0xA0, 0x00, 0x00, 0x06, 0x47, 0x2F, 0x00, 0x01 };
            if (lc >= sizeof(aid_openpgp) && memcmp(aid, aid_openpgp, sizeof(aid_openpgp)) == 0) {
                s_ccid_applet = CCID_APPLET_OPENPGP;
            } else if (lc >= sizeof(aid_piv) && memcmp(aid, aid_piv, sizeof(aid_piv)) == 0) {
                s_ccid_applet = CCID_APPLET_PIV;
            } else if (lc >= sizeof(aid_oath) && memcmp(aid, aid_oath, sizeof(aid_oath)) == 0) {
                s_ccid_applet = CCID_APPLET_OATH;
            } else if (lc >= sizeof(aid_fido) && memcmp(aid, aid_fido, sizeof(aid_fido)) == 0) {
                s_ccid_applet = CCID_APPLET_FIDO;
            } else {
                s_ccid_applet = CCID_APPLET_UNKNOWN;
            }
        }
        return;
    }

    const uint8_t ins = apdu[1];
    switch (s_ccid_applet) {
    case CCID_APPLET_OPENPGP:
        if (ins == 0x2Au && apdu[2] == 0x9Eu) {
            vk_ui_set_pending_context(VK_TRANSPORT_USB_CCID, "OpenPGP Sign", "Digital signature\nConfirm touch");
        } else if (ins == 0x2Au && apdu[2] == 0x80u) {
            vk_ui_set_pending_context(VK_TRANSPORT_USB_CCID, "OpenPGP Dec", "Decrypt operation\nConfirm touch");
        } else if (ins == 0x88u) {
            vk_ui_set_pending_context(VK_TRANSPORT_USB_CCID, "OpenPGP Auth", "Internal auth\nConfirm touch");
        } else {
            vk_ui_set_pending_context(VK_TRANSPORT_USB_CCID, "OpenPGP Card", "Card operation\nConfirm touch");
        }
        break;
    case CCID_APPLET_PIV:
        vk_ui_set_pending_context(VK_TRANSPORT_USB_CCID, "PIV Confirm",
                                  (ins == 0x87u) ? "General Auth / Sign\nConfirm touch"
                                                 : "PIV card operation\nConfirm touch");
        break;
    case CCID_APPLET_OATH:
        vk_ui_set_pending_context(VK_TRANSPORT_USB_CCID, "OATH Touch", "Reveal 2FA code\nConfirm touch");
        break;
    case CCID_APPLET_FIDO:
        vk_ui_set_pending_context(VK_TRANSPORT_USB_CCID, "FIDO2 CCID", "Card FIDO2 op\nConfirm touch");
        break;
    default:
        break;
    }
}

void vk_ccid_proto_init(vk_ccid_tx_submit_fn_t tx_submit,
                        vk_ccid_tx_is_idle_fn_t tx_is_idle,
                        vk_ccid_rearm_rx_fn_t rearm_rx)
{
    s_tx_submit = tx_submit;
    s_tx_is_idle = tx_is_idle;
    s_rearm_rx = rearm_rx;
    vk_atomic_store_u32(&s_rx_replay_len, 0u);
    vk_atomic_store_bool(&s_rx_paused, false);
    vk_atomic_store_bool(&s_unmount_pending, false);
    vk_atomic_store_bool(&s_open_pending, false);
    ccid_reset_applet_hint();
    (void)vk_transport_register_reset_cb(ccid_reset_applet_hint);
    CCID_Init();
}

void vk_ccid_proto_on_open(void)
{
    /* Defer CCID_Init() to core task thread so CPU0 never races CPU1 and
     * never swallows an in-flight s_unmount_pending across rapid bus resets. */
    vk_atomic_store_bool(&s_open_pending, true);
}

void vk_ccid_proto_on_unmount_isr(void)
{
    /* Lock-free ISR/USB-task safe handoff: never take mutexes here.
     * Core thread owns resetting s_rx_replay_len / s_rx_paused cleanly. */
    vk_atomic_store_bool(&s_unmount_pending, true);
}

bool vk_ccid_proto_on_rx_packet(const uint8_t *buf, uint8_t len)
{
    if (buf == NULL || len == 0u || len > sizeof(s_rx_replay_buf)) {
        return true;
    }

    vk_ui_record_activity();

    /* Always stage Bulk-OUT packet for core thread so CCID_OutEvent() runs
     * exclusively on CPU1 (zero cross-core race with transport switches/resets).
     * Returning false applies USB NAK flow control until CPU1 consumes & re-arms. */
    memcpy(s_rx_replay_buf, buf, len);
    vk_atomic_store_u32(&s_rx_replay_len, (uint32_t)len);
    vk_atomic_store_bool(&s_rx_paused, true);
    return false;
}

void vk_ccid_proto_replay_pending(void)
{
    uint32_t len = vk_atomic_load_u32(&s_rx_replay_len);
    if (len > 0u) {
        ccid_peek_apdu_context(s_rx_replay_buf, len);
        if (CCID_OutEvent(s_rx_replay_buf, (uint8_t)len) == USBD_BUSY) {
            return;
        }
        vk_atomic_store_u32(&s_rx_replay_len, 0u);
    }
    if (CCID_CanReceive()) {
        vk_atomic_store_bool(&s_rx_paused, false);
    }
}

void vk_ccid_proto_service(void)
{
    if (__atomic_exchange_n(&s_unmount_pending, false, __ATOMIC_ACQ_REL)) {
        vk_atomic_store_u32(&s_rx_replay_len, 0u);
        vk_atomic_store_bool(&s_rx_paused, false);
        ccid_reset_applet_hint();
        vk_zeroize_session_ram();
        CCID_Init();
        vk_transport_release(VK_TRANSPORT_USB_CCID);
    }

    if (__atomic_exchange_n(&s_open_pending, false, __ATOMIC_ACQ_REL)) {
        vk_atomic_store_u32(&s_rx_replay_len, 0u);
        vk_atomic_store_bool(&s_rx_paused, false);
        ccid_reset_applet_hint();
        CCID_Init();
        /* Arm Bulk-OUT only after CPU1 finishes CCID_Init() so the first host
         * command can never arrive before init and wedge ep_out unarmed. */
        if (s_rearm_rx != NULL) {
            s_rearm_rx();
        }
    }

    if (!vk_usb_is_mounted()) {
        return;
    }

    USBD_CCID_ServiceReceive();
}

/* ---------- Symbols required by canokey-core/interfaces/USB/class/ccid/ ---------- */

uint8_t CCID_Response_SendData(USBD_HandleTypeDef *pdev, const uint8_t *buf, uint16_t len, uint8_t kind)
{
    (void)pdev;
    if (!device_usb_ready() || buf == NULL || s_tx_submit == NULL) {
        return USBD_BUSY;
    }

    const uint32_t start_ms = vk_time_ms();
    while (!s_tx_submit(buf, len, kind)) {
        if (kind != CCID_TX_RESPONSE || (vk_time_ms() - start_ms) >= VK_CCID_TX_IDLE_TIMEOUT_MS) {
            return USBD_BUSY;
        }
        vk_delay_ms(1u);
    }
    return USBD_OK;
}

uint8_t CCID_Response_IsIdle(void)
{
    if (s_tx_is_idle == NULL) {
        return 1u;
    }
    return s_tx_is_idle() ? 1u : 0u;
}

void USBD_CCID_ServiceReceive(void)
{
    if (!vk_atomic_load_bool(&s_rx_paused) || !CCID_CanReceive()) {
        return;
    }
    if (vk_transport_acquire(VK_TRANSPORT_USB_CCID) != VK_OK) {
        return;
    }
    vk_ccid_proto_replay_pending();
    if (!vk_atomic_load_bool(&s_rx_paused) && s_rearm_rx != NULL) {
        s_rearm_rx();
    }
}
