/*
 * VeriKey CTAPHID TinyUSB Bridge (usb_task-owned endpoint transfers)
 *
 * - Routes 64-byte HID OUT reports from TinyUSB (tud_hid_set_report_cb) to
 *   verikey_ota_handle_ctaphid_frame() (for vendor OTA cmd 0xC0) or to
 *   canokey-core's CTAPHID_OutEvent().
 * - Marshals all 64-byte HID IN transfers (tud_hid_n_report(0, 0, ...)) onto
 *   TinyUSB's usb_task via usbd_defer_func() so canokey_task never touches
 *   TinyUSB endpoints concurrently.
 */

#include "verikey_usb.h"
#include "verikey_canokey_port.h"
#include "verikey_ui.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "tusb.h"
#include "device/usbd_pvt.h"
#include "class/hid/hid_device.h"

#include <ctaphid.h>
#include <device.h>
#include <usb_device.h>
#include <usbd_ctaphid.h>

static const char *TAG = "vk_ctaphid";

static volatile bool s_tx_busy = false;
static uint8_t s_tx_buf[64];
static SemaphoreHandle_t s_tx_done_sem = NULL;
static volatile bool s_pending_rx_valid = false;
static uint8_t s_pending_rx_frame[64];

static void ctaphid_deferred_tx(void *param)
{
    (void)param;
    if (!verikey_usb_is_mounted() || !tud_hid_n_ready(0)) {
        s_tx_busy = false;
        if (s_tx_done_sem != NULL) xSemaphoreGive(s_tx_done_sem);
        return;
    }
    if (!tud_hid_n_report(0, 0, s_tx_buf, sizeof(s_tx_buf))) {
        s_tx_busy = false;
        if (s_tx_done_sem != NULL) xSemaphoreGive(s_tx_done_sem);
    }
}

void verikey_ctaphid_on_mount(void)
{
    if (s_tx_done_sem == NULL) {
        s_tx_done_sem = xSemaphoreCreateBinary();
    }
    s_tx_busy = false;
    CTAPHID_TxReset();
    CTAPHID_Init(USBD_CTAPHID_SendReport);
}

void verikey_ctaphid_on_unmount(void)
{
    s_tx_busy = false;
    __atomic_store_n(&s_pending_rx_valid, false, __ATOMIC_RELEASE);
    CTAPHID_TxReset();
    verikey_transport_release(VERIKEY_TRANSPORT_USB_CTAPHID);
    if (s_tx_done_sem != NULL) {
        xSemaphoreGive(s_tx_done_sem);
    }
}

/* TinyUSB HID Callbacks (executed in usb_task context) */

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id,
                               hid_report_type_t report_type, uint8_t *buffer, uint16_t reqlen)
{
    (void)instance;
    (void)report_id;
    (void)report_type;
    (void)buffer;
    (void)reqlen;
    return 0;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id,
                           hid_report_type_t report_type, uint8_t const *buffer, uint16_t bufsize)
{
    (void)instance;
    (void)report_id;
    (void)report_type;
    if (buffer == NULL || bufsize != 64) {
        return;
    }

    verikey_power_record_activity();

    /* Check for VeriKey signed vendor OTA frame (cmd byte at offset 4 == 0xC0) */
    if (buffer[4] == VERIKEY_CTAPHID_VENDOR_OTA) {
        uint8_t resp[64] = {0};
        if (verikey_ota_handle_ctaphid_frame(buffer, resp)) {
            if (!s_tx_busy && tud_hid_n_ready(0)) {
                s_tx_busy = true;
                if (!tud_hid_n_report(0, 0, resp, sizeof(resp))) {
                    s_tx_busy = false;
                }
            } else {
                ESP_LOGW(TAG, "CTAPHID IN busy; OTA vendor reply dropped");
            }
            return;
        }
    }

    /* Defer cross-transport switch or WebUSB busy-rejection to CPU1's
     * USBD_CTAPHID_ServiceReceive() so device_applet_context_reset() runs on CPU1. */
    if (verikey_transport_is_webusb_busy() ||
        verikey_transport_current() != VERIKEY_TRANSPORT_USB_CTAPHID) {
        if (!__atomic_load_n(&s_pending_rx_valid, __ATOMIC_ACQUIRE)) {
            memcpy(s_pending_rx_frame, buffer, sizeof(s_pending_rx_frame));
            __atomic_store_n(&s_pending_rx_valid, true, __ATOMIC_RELEASE);
        } else {
            ESP_LOGW(TAG, "CTAPHID pending transport-switch frame busy; packet dropped");
        }
        return;
    }

    uint8_t frame_copy[64];
    memcpy(frame_copy, buffer, sizeof(frame_copy));
    if (!CTAPHID_OutEvent(frame_copy)) {
        ESP_LOGW(TAG, "CTAPHID RX queue full; packet dropped");
    }
}

void tud_hid_report_complete_cb(uint8_t instance, uint8_t const *report, uint16_t len)
{
    (void)instance;
    (void)report;
    (void)len;
    s_tx_busy = false;
    if (s_tx_done_sem != NULL) {
        xSemaphoreGive(s_tx_done_sem);
    }
}

/* Symbols required by canokey-core/interfaces/USB/class/ctaphid/ctaphid.c */

uint8_t USBD_CTAPHID_SendReport(USBD_HandleTypeDef *pdev, uint8_t *report, uint16_t len)
{
    (void)pdev;
    if (!device_usb_ready() || report == NULL || len == 0 || len > sizeof(s_tx_buf)) {
        return USBD_BUSY;
    }
    if (USBD_CTAPHID_WaitIdle() != USBD_OK) {
        return USBD_BUSY;
    }
    if (s_tx_done_sem != NULL) {
        /* Drain any stale completion token before arming the next report */
        (void)xSemaphoreTake(s_tx_done_sem, 0);
    }
    memset(s_tx_buf, 0, sizeof(s_tx_buf));
    memcpy(s_tx_buf, report, len);
    s_tx_busy = true;
    usbd_defer_func(ctaphid_deferred_tx, NULL, false);
    return USBD_OK;
}

uint8_t USBD_CTAPHID_IsIdle(void)
{
    return s_tx_busy ? USBD_BUSY : USBD_OK;
}

uint8_t USBD_CTAPHID_WaitIdle(void)
{
    const int64_t deadline_us = esp_timer_get_time() + 200000LL;
    while (s_tx_busy) {
        int64_t rem_us = deadline_us - esp_timer_get_time();
        if (rem_us <= 0) {
            return USBD_BUSY;
        }
        if (s_tx_done_sem != NULL) {
            uint32_t wait_ms = (uint32_t)((rem_us + 999LL) / 1000LL);
            TickType_t wait_ticks = pdMS_TO_TICKS(wait_ms);
            (void)xSemaphoreTake(s_tx_done_sem, wait_ticks > 0 ? wait_ticks : 1);
        } else {
            device_delay(1);
        }
    }
    return USBD_OK;
}

void USBD_CTAPHID_ServiceReceive(void)
{
    if (!__atomic_load_n(&s_pending_rx_valid, __ATOMIC_ACQUIRE)) {
        return;
    }
    if (verikey_transport_acquire(VERIKEY_TRANSPORT_USB_CTAPHID) != ESP_OK) {
        /* WebUSB currently holds an active transaction; retry next tick */
        return;
    }
    uint8_t frame_copy[64];
    memcpy(frame_copy, s_pending_rx_frame, sizeof(frame_copy));
    __atomic_store_n(&s_pending_rx_valid, false, __ATOMIC_RELEASE);
    if (!CTAPHID_OutEvent(frame_copy)) {
        ESP_LOGW(TAG, "CTAPHID RX queue full after transport switch; packet dropped");
    }
}
