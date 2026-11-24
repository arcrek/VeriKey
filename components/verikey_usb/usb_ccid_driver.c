/*
 * VeriKey Custom TinyUSB CCID Class Driver (TUSB_CLASS_SMART_CARD = 0x0B)
 *
 * - Registered via usbd_app_driver_get_cb() (upstream TinyUSB has no CFG_TUD_CCID).
 * - Owns all DWC2 endpoint transfers strictly inside usb_task (tud_task context)
 *   using usbd_defer_func() for cross-task TX from canokey_task.
 * - Periodic 1.5 s esp_timer posts CCID_TimeExtensionLoop() via usbd_defer_func()
 *   so 10-byte RDR_to_PC_DataBlock Time Extensions (bStatus = 0x80) are sent
 *   thread-safely on usb_task while canokey_task executes slow RSA/SE050 ops.
 */

#include "verikey_usb.h"
#include "verikey_canokey_port.h"
#include "verikey_ui.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "tusb.h"
#include "device/usbd_pvt.h"

#include <ccid.h>
#include <device.h>
#include <usb_device.h>
#include <usbd_ccid.h>

static const char *TAG = "vk_ccid";

#define CCID_EP_MAX_PACKET_SIZE 64
#define CCID_TX_IDLE_TIMEOUT_MS 2000

typedef struct {
    uint8_t rhport;
    uint8_t itf_num;
    uint8_t ep_out;
    uint8_t ep_in;
    uint8_t ep_int_in;
    bool opened;
} ccid_tusb_itf_t;

static ccid_tusb_itf_t s_ccid;
static CFG_TUSB_MEM_SECTION CFG_TUSB_MEM_ALIGN uint8_t s_rx_buf[CCID_EP_MAX_PACKET_SIZE];
static CFG_TUSB_MEM_SECTION CFG_TUSB_MEM_ALIGN uint8_t s_tx_buf[CCID_CMD_HEADER_SIZE + ABDATA_SIZE];
static CFG_TUSB_MEM_SECTION CFG_TUSB_MEM_ALIGN uint8_t s_int_notify_buf[2] = { 0x50, 0x03 }; /* RDR_to_PC_NotifySlotChange: slot 0 present & changed */

static volatile uint32_t s_bulk_in_state = CCID_STATE_IDLE;
static volatile uint16_t s_tx_pending_len = 0;
static volatile bool s_rx_paused = false;
static volatile uint8_t s_rx_replay_len = 0;
static esp_timer_handle_t s_wtx_timer = NULL;

static void ccid_wtx_deferred(void *param)
{
    (void)param;
    if (s_ccid.opened && verikey_usb_is_mounted()) {
        CCID_TimeExtensionLoop();
    }
}

static void ccid_wtx_timer_cb(void *arg)
{
    (void)arg;
    if (s_ccid.opened && verikey_usb_is_mounted()) {
        usbd_defer_func(ccid_wtx_deferred, NULL, false);
    }
}

static void ccid_deferred_tx(void *param)
{
    (void)param;
    if (!s_ccid.opened || !verikey_usb_is_mounted()) {
        s_bulk_in_state = CCID_STATE_IDLE;
        return;
    }
    if (!usbd_edpt_xfer(s_ccid.rhport, s_ccid.ep_in, s_tx_buf, s_tx_pending_len, false)) {
        ESP_LOGW(TAG, "CCID Bulk-IN xfer submit failed");
        s_bulk_in_state = CCID_STATE_IDLE;
    }
}

static void ccid_deferred_rx_rearm(void *param)
{
    (void)param;
    if (!s_ccid.opened || !verikey_usb_is_mounted()) {
        return;
    }
    if (s_rx_replay_len > 0) {
        uint8_t len = s_rx_replay_len;
        if (CCID_OutEvent(s_rx_buf, len) == USBD_BUSY) {
            return;
        }
        s_rx_replay_len = 0;
    }
    if (CCID_CanReceive() && !usbd_edpt_busy(s_ccid.rhport, s_ccid.ep_out)) {
        s_rx_paused = false;
        usbd_edpt_xfer(s_ccid.rhport, s_ccid.ep_out, s_rx_buf, sizeof(s_rx_buf), false);
    }
}

/* ---------- TinyUSB usbd_class_driver_t Implementation ---------- */

static void ccid_drv_init(void)
{
    memset(&s_ccid, 0, sizeof(s_ccid));
    s_bulk_in_state = CCID_STATE_IDLE;
    s_rx_paused = false;
    s_rx_replay_len = 0;

    if (s_wtx_timer == NULL) {
        const esp_timer_create_args_t args = {
            .callback = ccid_wtx_timer_cb,
            .name = "ccid_wtx",
        };
        if (esp_timer_create(&args, &s_wtx_timer) == ESP_OK) {
            esp_timer_start_periodic(s_wtx_timer, (uint64_t)TIME_EXTENSION_PERIOD * 1000ULL);
        }
    }
}

static bool ccid_drv_deinit(void)
{
    if (s_wtx_timer != NULL) {
        esp_timer_stop(s_wtx_timer);
    }
    s_ccid.opened = false;
    return true;
}

static void ccid_drv_reset(uint8_t rhport)
{
    (void)rhport;
    s_ccid.opened = false;
    s_bulk_in_state = CCID_STATE_IDLE;
    s_rx_paused = false;
    s_rx_replay_len = 0;
    CCID_AbortPendingCommand();
}

static uint16_t ccid_drv_open(uint8_t rhport, tusb_desc_interface_t const *desc_intf, uint16_t max_len)
{
    if (desc_intf->bInterfaceClass != TUSB_CLASS_SMART_CARD) {
        return 0;
    }

    uint16_t drv_len = sizeof(tusb_desc_interface_t);
    uint8_t const *p_desc = tu_desc_next(desc_intf);

    /* Skip 54-byte CCID class descriptor (0x21) */
    if (drv_len < max_len && tu_desc_type(p_desc) == 0x21) {
        drv_len += tu_desc_len(p_desc);
        p_desc = tu_desc_next(p_desc);
    }

    s_ccid.rhport = rhport;
    s_ccid.itf_num = desc_intf->bInterfaceNumber;
    s_ccid.ep_out = 0;
    s_ccid.ep_in = 0;
    s_ccid.ep_int_in = 0;

    for (uint8_t i = 0; i < desc_intf->bNumEndpoints && drv_len < max_len; ++i) {
        tusb_desc_endpoint_t const *desc_ep = (tusb_desc_endpoint_t const *)p_desc;
        if (desc_ep->bDescriptorType != TUSB_DESC_ENDPOINT) {
            break;
        }
        if (!usbd_edpt_open(rhport, desc_ep)) {
            return 0;
        }
        if (desc_ep->bmAttributes.xfer == TUSB_XFER_BULK) {
            if (tu_edpt_dir(desc_ep->bEndpointAddress) == TUSB_DIR_OUT) {
                s_ccid.ep_out = desc_ep->bEndpointAddress;
            } else {
                s_ccid.ep_in = desc_ep->bEndpointAddress;
            }
        } else if (desc_ep->bmAttributes.xfer == TUSB_XFER_INTERRUPT) {
            s_ccid.ep_int_in = desc_ep->bEndpointAddress;
        }
        drv_len += tu_desc_len(p_desc);
        p_desc = tu_desc_next(p_desc);
    }

    if (s_ccid.ep_out == 0 || s_ccid.ep_in == 0) {
        return 0;
    }

    s_ccid.opened = true;
    s_bulk_in_state = CCID_STATE_IDLE;
    s_rx_paused = false;
    s_rx_replay_len = 0;
    CCID_Init();

    /* Arm Bulk-OUT reception */
    usbd_edpt_xfer(rhport, s_ccid.ep_out, s_rx_buf, sizeof(s_rx_buf), false);

    /* Notify host (Windows usbccid.sys / Linux libccid) that ICC slot 0 is present */
    if (s_ccid.ep_int_in != 0) {
        s_int_notify_buf[0] = 0x50; /* RDR_to_PC_NotifySlotChange */
        s_int_notify_buf[1] = 0x03; /* Slot 0 ICC present (bit 0) + changed (bit 1) */
        usbd_edpt_xfer(rhport, s_ccid.ep_int_in, s_int_notify_buf, sizeof(s_int_notify_buf), false);
    }

    ESP_LOGI(TAG, "CCID interface opened (OUT=0x%02X IN=0x%02X INT=0x%02X)",
             s_ccid.ep_out, s_ccid.ep_in, s_ccid.ep_int_in);
    return drv_len;
}

static bool ccid_drv_control_xfer_cb(uint8_t rhport, uint8_t stage,
                                     tusb_control_request_t const *request)
{
    if (stage != CONTROL_STAGE_SETUP) {
        return true;
    }
    if (request->bmRequestType_bit.type == TUSB_REQ_TYPE_CLASS) {
        if (request->bRequest == 0x01) { /* CCID ABORT */
            return tud_control_status(rhport, request);
        }
        if (request->bRequest == 0x02 || request->bRequest == 0x03) {
            /* GET_CLOCK_FREQUENCIES / GET_DATA_RATES */
            static const uint32_t clock_khz = 4000;
            return tud_control_xfer(rhport, request, (void *)&clock_khz, sizeof(clock_khz));
        }
    }
    return false;
}

static bool ccid_drv_xfer_cb(uint8_t rhport, uint8_t ep_addr,
                             xfer_result_t result, uint32_t xferred_bytes)
{
    (void)result;
    if (!s_ccid.opened) {
        return true;
    }

    if (ep_addr == s_ccid.ep_out) {
        verikey_power_record_activity();
        /* Defer cross-transport switch or WebUSB busy-rejection to CPU1's
         * USBD_CCID_ServiceReceive() so device_applet_context_reset() never runs on CPU0. */
        if (verikey_transport_is_webusb_busy() ||
            verikey_transport_current() != VERIKEY_TRANSPORT_USB_CCID) {
            s_rx_replay_len = (uint8_t)xferred_bytes;
            s_rx_paused = true;
            return true;
        }
        if (CCID_OutEvent(s_rx_buf, (uint8_t)xferred_bytes) == USBD_BUSY) {
            s_rx_replay_len = (uint8_t)xferred_bytes;
            s_rx_paused = true;
            return true;
        }
        if (!CCID_CanReceive()) {
            s_rx_paused = true;
            return true;
        }
        usbd_edpt_xfer(rhport, s_ccid.ep_out, s_rx_buf, sizeof(s_rx_buf), false);
        return true;
    }

    if (ep_addr == s_ccid.ep_in) {
        uint32_t state = s_bulk_in_state;
        if (state == CCID_STATE_DATA_IN_WITH_ZLP) {
            s_bulk_in_state = CCID_STATE_DATA_IN;
            usbd_edpt_xfer(rhport, s_ccid.ep_in, NULL, 0, false);
        } else {
            if (state == CCID_STATE_DATA_IN_AUXILIARY) {
                CCID_AuxInFinished();
            } else if (state != CCID_STATE_IDLE) {
                CCID_InFinished(state == CCID_STATE_DATA_IN_TIME_EXTENSION);
            }
            s_bulk_in_state = CCID_STATE_IDLE;
        }
        return true;
    }

    return true;
}

static const usbd_class_driver_t s_ccid_class_driver = {
    .name            = "CCID",
    .init            = ccid_drv_init,
    .deinit          = ccid_drv_deinit,
    .reset           = ccid_drv_reset,
    .open            = ccid_drv_open,
    .control_xfer_cb = ccid_drv_control_xfer_cb,
    .xfer_cb         = ccid_drv_xfer_cb,
    .xfer_isr        = NULL,
    .sof             = NULL,
};

extern void verikey_webusb_get_driver(usbd_class_driver_t *out);

static usbd_class_driver_t s_app_drivers[2];
static bool s_app_drivers_ready = false;

usbd_class_driver_t const *usbd_app_driver_get_cb(uint8_t *driver_count)
{
    if (!s_app_drivers_ready) {
        s_app_drivers[0] = s_ccid_class_driver;
        verikey_webusb_get_driver(&s_app_drivers[1]);
        s_app_drivers_ready = true;
    }
    *driver_count = 2;
    return s_app_drivers;
}

void verikey_ccid_on_unmount(void)
{
    s_bulk_in_state = CCID_STATE_IDLE;
    s_rx_paused = false;
    s_rx_replay_len = 0;
    CCID_AbortPendingCommand();
    verikey_transport_release(VERIKEY_TRANSPORT_USB_CCID);
}

/* ---------- Symbols required by canokey-core/interfaces/USB/class/ccid/ccid.c ---------- */

uint8_t CCID_Response_SendData(USBD_HandleTypeDef *pdev, const uint8_t *buf, uint16_t len, uint8_t kind)
{
    (void)pdev;
    if (!s_ccid.opened || !device_usb_ready() || buf == NULL || len > sizeof(s_tx_buf)) {
        return USBD_BUSY;
    }

    uint32_t next = kind ? (CCID_STATE_DATA_IN_TIME_EXTENSION + kind - 1)
                         : ((len % CCID_EP_MAX_PACKET_SIZE == 0) ? CCID_STATE_DATA_IN_WITH_ZLP
                                                                 : CCID_STATE_DATA_IN);

    const uint32_t start_ms = device_get_tick();
    while (device_atomic_compare_and_swap(&s_bulk_in_state, CCID_STATE_IDLE, next) != 0) {
        if (kind != CCID_TX_RESPONSE || (device_get_tick() - start_ms) >= CCID_TX_IDLE_TIMEOUT_MS) {
            return USBD_BUSY;
        }
        device_delay(1);
    }

    memcpy(s_tx_buf, buf, len);
    s_tx_pending_len = len;
    usbd_defer_func(ccid_deferred_tx, NULL, false);
    return USBD_OK;
}

uint8_t CCID_Response_IsIdle(void)
{
    return (s_bulk_in_state == CCID_STATE_IDLE) ? 1 : 0;
}

void USBD_CCID_ServiceReceive(void)
{
    if (!s_rx_paused || !CCID_CanReceive()) {
        return;
    }
    if (verikey_transport_acquire(VERIKEY_TRANSPORT_USB_CCID) != ESP_OK) {
        /* WebUSB currently holds an active transaction or 0x61 chain; keep RX paused */
        return;
    }
    usbd_defer_func(ccid_deferred_rx_rearm, NULL, false);
}
