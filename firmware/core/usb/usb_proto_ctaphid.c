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

#define VK_CTAPHID_RX_RING_SIZE 8u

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
        CTAPHID_TxReset();
        vk_zeroize_session_ram();
        vk_transport_release(VK_TRANSPORT_USB_CTAPHID);
    }

    if (__atomic_exchange_n(&s_mount_pending, false, __ATOMIC_ACQ_REL)) {
        ctaphid_drop_ring_to_mark(vk_atomic_load_u32(&s_mount_rx_mark));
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
        if (!CTAPHID_OutEvent(frame_copy)) {
            vk_log_w(TAG, "CTAPHID RX queue full; packet dropped");
            break;
        }
        head = vk_atomic_load_u32(&s_rx_head);
    }
}
