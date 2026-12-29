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

#include <apdu.h>
#include <ccid.h>
#include <device.h>
#include <oath.h>
#include <openpgp.h>
#include <piv.h>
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

/* Nesting depth for -Wl,--wrap={openpgp,piv,oath}_process_apdu* so only the
 * outermost assembled applet dispatch sets and clears pending OLED context. */
static uint8_t s_ccid_wrap_depth = 0u;

static vk_transport_t resolve_apdu_transport(void)
{
    vk_transport_t cur = vk_transport_current();
    return (cur != VK_TRANSPORT_NONE) ? cur : VK_TRANSPORT_USB_CCID;
}

static bool apdu_should_set_ui_context(const CAPDU *capdu)
{
    if (capdu == NULL) {
        return false;
    }
    /* Accept CLA 0x00 and chained CLA 0x10 (e.g. streaming PIV GENERAL AUTHENTICATE
     * prompts on the first chained chunk), while skipping GET RESPONSE and SELECT. */
    if ((capdu->cla & 0xEFu) != 0x00u) {
        return false;
    }
    if (apdu_is_get_response(capdu) != 0u || capdu->ins == 0xA4u) {
        return false;
    }
    return true;
}

static void set_ui_context_for_openpgp(vk_transport_t tr, const CAPDU *capdu)
{
    if (!apdu_should_set_ui_context(capdu)) {
        return;
    }
    if (capdu->ins == 0x2Au && capdu->p1 == 0x9Eu && capdu->p2 == 0x9Au) {
        vk_ui_set_pending_context(tr, "OpenPGP Sign", "Digital signature\nConfirm touch");
    } else if (capdu->ins == 0x2Au && capdu->p1 == 0x80u && capdu->p2 == 0x86u) {
        vk_ui_set_pending_context(tr, "OpenPGP Dec", "Decrypt operation\nConfirm touch");
    } else if (capdu->ins == 0x88u) {
        vk_ui_set_pending_context(tr, "OpenPGP Auth", "Internal auth\nConfirm touch");
    } else {
        vk_ui_set_pending_context(tr, "OpenPGP Card", "Card operation\nConfirm touch");
    }
}

static void set_ui_context_for_piv(vk_transport_t tr, const CAPDU *capdu)
{
    if (!apdu_should_set_ui_context(capdu)) {
        return;
    }
    vk_ui_set_pending_context(tr, "PIV Confirm",
                              (capdu->ins == 0x87u) ? "General Auth / Sign\nConfirm touch"
                                                    : "PIV card operation\nConfirm touch");
}

static void set_ui_context_for_oath(vk_transport_t tr, const CAPDU *capdu)
{
    if (!apdu_should_set_ui_context(capdu)) {
        return;
    }
    if (capdu->ins == OATH_INS_CALCULATE) {
        vk_ui_set_pending_context(tr, "OATH Touch", "Reveal 2FA code\nConfirm touch");
    }
}

/* ---------- Linker Wrappers at Assembled OpenPGP / PIV / OATH Boundaries ---------- */

extern int __real_openpgp_process_apdu_message(RAPDU_CHAINING *rapdu_chaining, CAPDU *capdu, RAPDU *rapdu);
extern int __real_openpgp_process_apdu(const CAPDU *capdu, RAPDU *rapdu);
extern int __real_piv_process_apdu_message(RAPDU_CHAINING *rapdu_chaining, CAPDU *capdu, RAPDU *rapdu);
extern int __real_piv_process_apdu(const CAPDU *capdu, RAPDU *rapdu);
extern int __real_oath_process_apdu(const CAPDU *capdu, RAPDU *rapdu);

int __wrap_openpgp_process_apdu_message(RAPDU_CHAINING *rapdu_chaining, CAPDU *capdu, RAPDU *rapdu)
{
    const bool outer = (s_ccid_wrap_depth == 0u);
    s_ccid_wrap_depth++;
    if (outer) {
        vk_ui_clear_pending_context();
        set_ui_context_for_openpgp(resolve_apdu_transport(), capdu);
    }
    int ret = __real_openpgp_process_apdu_message(rapdu_chaining, capdu, rapdu);
    s_ccid_wrap_depth--;
    if (outer) {
        vk_ui_clear_pending_context();
    }
    return ret;
}

int __wrap_openpgp_process_apdu(const CAPDU *capdu, RAPDU *rapdu)
{
    const bool outer = (s_ccid_wrap_depth == 0u);
    s_ccid_wrap_depth++;
    if (outer) {
        vk_ui_clear_pending_context();
        set_ui_context_for_openpgp(resolve_apdu_transport(), capdu);
    }
    int ret = __real_openpgp_process_apdu(capdu, rapdu);
    s_ccid_wrap_depth--;
    if (outer) {
        vk_ui_clear_pending_context();
    }
    return ret;
}

int __wrap_piv_process_apdu_message(RAPDU_CHAINING *rapdu_chaining, CAPDU *capdu, RAPDU *rapdu)
{
    const bool outer = (s_ccid_wrap_depth == 0u);
    s_ccid_wrap_depth++;
    if (outer) {
        vk_ui_clear_pending_context();
        set_ui_context_for_piv(resolve_apdu_transport(), capdu);
    }
    int ret = __real_piv_process_apdu_message(rapdu_chaining, capdu, rapdu);
    s_ccid_wrap_depth--;
    if (outer) {
        vk_ui_clear_pending_context();
    }
    return ret;
}

int __wrap_piv_process_apdu(const CAPDU *capdu, RAPDU *rapdu)
{
    const bool outer = (s_ccid_wrap_depth == 0u);
    s_ccid_wrap_depth++;
    if (outer) {
        vk_ui_clear_pending_context();
        set_ui_context_for_piv(resolve_apdu_transport(), capdu);
    }
    int ret = __real_piv_process_apdu(capdu, rapdu);
    s_ccid_wrap_depth--;
    if (outer) {
        vk_ui_clear_pending_context();
    }
    return ret;
}

int __wrap_oath_process_apdu(const CAPDU *capdu, RAPDU *rapdu)
{
    const bool outer = (s_ccid_wrap_depth == 0u);
    s_ccid_wrap_depth++;
    if (outer) {
        vk_ui_clear_pending_context();
        set_ui_context_for_oath(resolve_apdu_transport(), capdu);
    }
    int ret = __real_oath_process_apdu(capdu, rapdu);
    s_ccid_wrap_depth--;
    if (outer) {
        vk_ui_clear_pending_context();
    }
    return ret;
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
    s_ccid_wrap_depth = 0u;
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
        vk_zeroize_session_ram();
        CCID_Init();
        vk_transport_release(VK_TRANSPORT_USB_CCID);
    }

    if (__atomic_exchange_n(&s_open_pending, false, __ATOMIC_ACQ_REL)) {
        vk_atomic_store_u32(&s_rx_replay_len, 0u);
        vk_atomic_store_bool(&s_rx_paused, false);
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
