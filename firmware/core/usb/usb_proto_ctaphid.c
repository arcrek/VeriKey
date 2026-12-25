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

#include <string.h>

#include <ctaphid.h>
#include <device.h>
#include <usb_device.h>
#include <usbd_ctaphid.h>

static const char *TAG = "vk_ctaphid";

static vk_ctaphid_tx_submit_fn_t    s_tx_submit    = NULL;
static vk_ctaphid_tx_is_idle_fn_t   s_tx_is_idle   = NULL;
static vk_ctaphid_tx_wait_idle_fn_t s_tx_wait_idle = NULL;

static volatile bool s_pending_rx_valid = false;
static uint8_t s_pending_rx_frame[64];
static volatile bool s_unmount_pending = false;

void vk_ctaphid_proto_init(vk_ctaphid_tx_submit_fn_t tx_submit,
                           vk_ctaphid_tx_is_idle_fn_t tx_is_idle,
                           vk_ctaphid_tx_wait_idle_fn_t tx_wait_idle)
{
    s_tx_submit = tx_submit;
    s_tx_is_idle = tx_is_idle;
    s_tx_wait_idle = tx_wait_idle;
    vk_atomic_store_bool(&s_pending_rx_valid, false);
    vk_atomic_store_bool(&s_unmount_pending, false);
}

void vk_ctaphid_proto_on_mount(void)
{
    vk_atomic_store_bool(&s_unmount_pending, false);
    vk_atomic_store_bool(&s_pending_rx_valid, false);
    CTAPHID_TxReset();
    CTAPHID_Init(USBD_CTAPHID_SendReport);
}

void vk_ctaphid_proto_on_unmount_isr(void)
{
    /* Lock-free ISR/USB-task safe handoff: never take mutexes here */
    vk_atomic_store_bool(&s_pending_rx_valid, false);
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

    /* Defer cross-transport switch or busy-lease contention to the core task thread
     * so device_applet_context_reset() never runs in USB callback/CPU0 context. */
    if (!vk_transport_can_preempt(VK_TRANSPORT_USB_CTAPHID) ||
        vk_transport_current() != VK_TRANSPORT_USB_CTAPHID) {
        if (!vk_atomic_load_bool(&s_pending_rx_valid)) {
            memcpy(s_pending_rx_frame, frame, sizeof(s_pending_rx_frame));
            vk_atomic_store_bool(&s_pending_rx_valid, true);
        } else {
            vk_log_w(TAG, "CTAPHID pending transport-switch frame busy; packet dropped");
        }
        return false;
    }

    uint8_t frame_copy[64];
    memcpy(frame_copy, frame, sizeof(frame_copy));
    if (!CTAPHID_OutEvent(frame_copy)) {
        vk_log_w(TAG, "CTAPHID RX queue full; packet dropped");
    }
    return false;
}

void vk_ctaphid_proto_service(void)
{
    if (__atomic_exchange_n(&s_unmount_pending, false, __ATOMIC_ACQ_REL)) {
        vk_atomic_store_bool(&s_pending_rx_valid, false);
        CTAPHID_TxReset();
        vk_transport_release(VK_TRANSPORT_USB_CTAPHID);
        return;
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
    if (!vk_atomic_load_bool(&s_pending_rx_valid)) {
        return;
    }
    if (vk_transport_acquire(VK_TRANSPORT_USB_CTAPHID) != VK_OK) {
        /* Competing transport holds active busy lease; retry next tick */
        return;
    }
    uint8_t frame_copy[64];
    memcpy(frame_copy, s_pending_rx_frame, sizeof(frame_copy));
    vk_atomic_store_bool(&s_pending_rx_valid, false);
    if (!CTAPHID_OutEvent(frame_copy)) {
        vk_log_w(TAG, "CTAPHID RX queue full after transport switch; packet dropped");
    }
}
