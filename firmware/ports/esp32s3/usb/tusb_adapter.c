/*
 * VeriKey ESP32-S3 TinyUSB Composite Adapter (esp_tinyusb ^3.0.0)
 *
 * - Consumes shared descriptors from firmware/core/usb/usb_desc_shared.h and
 *   delegates protocol logic to usb_proto_{ctaphid,ccid,webusb,ota}.c.
 * - DMA-aligned EP0 buffers sized for full 76-byte OTA_INFO v2 (_Static_assert).
 * - Lock-free ISR/USB-task unmount handoff via vk_*_proto_on_unmount_isr().
 * - Marshals all endpoint transfers onto CPU0 usb_task via usbd_defer_func().
 */

#include "tusb_adapter.h"
#include "usb_desc_shared.h"
#include "vk_core.h"
#include "vk_hal_ota.h"
#include "vk_hal_platform.h"
#include "vk_usb_core.h"

#include <stdio.h>
#include <string.h>

#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "tusb.h"
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "device/usbd_pvt.h"
#include "class/hid/hid_device.h"

#include <ccid.h>
#include <ctaphid.h>
#include <device.h>
#include <usb_device.h>
#include <usbd_ccid.h>
#include <usbd_ctaphid.h>

static const char *TAG = "vk_tusb";

/* Satisfy canokey-core's extern USBD_HandleTypeDef usb_device */
USBD_HandleTypeDef usb_device;

static volatile bool s_usb_mounted = false;
static volatile bool s_usb_suspended = false;
static char s_serial_str[20] = "VK000000000000";

/* ---------- Shared Descriptors Wrapped for TinyUSB ---------- */

const uint8_t *tud_hid_descriptor_report_cb(uint8_t instance)
{
    (void)instance;
    return VK_DESC_CTAPHID_REPORT;
}

static const tusb_desc_device_t s_desc_device = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = VK_USB_BCD_USB,
    .bDeviceClass       = 0x00,
    .bDeviceSubClass    = 0x00,
    .bDeviceProtocol    = 0x00,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor           = CONFIG_VERIKEY_USB_VID,
    .idProduct          = CONFIG_VERIKEY_USB_PID,
    .bcdDevice          = VK_USB_BCD_DEVICE,
    .iManufacturer      = 1,
    .iProduct           = 2,
    .iSerialNumber      = 3,
    .bNumConfigurations = 1,
};

#define CCID_ITF_TOTAL_LEN  (9u + VK_CCID_CLASS_DESC_LEN + 7u + 7u + 7u)
#define WEBUSB_ITF_LEN      9u
#define CONFIG_TOTAL_LEN    (TUD_CONFIG_DESC_LEN + TUD_HID_INOUT_DESC_LEN + CCID_ITF_TOTAL_LEN + WEBUSB_ITF_LEN)

static const uint8_t s_desc_fs_config[] = {
    /* Configuration Descriptor: 3 interfaces, bus-powered, 100 mA */
    TUD_CONFIG_DESCRIPTOR(1, 3, 0, CONFIG_TOTAL_LEN, 0x80, 100),

    /* Interface 0: FIDO2 CTAPHID (EP 0x01 OUT, EP 0x81 IN, 64B, 5 ms poll) */
    TUD_HID_INOUT_DESCRIPTOR(VK_ITF_CTAPHID, 4, HID_ITF_PROTOCOL_NONE,
                             VK_CTAPHID_REPORT_DESC_LEN,
                             VK_EP_CTAPHID_OUT, VK_EP_CTAPHID_IN, 64, 5),

    /* Interface 1: Smart Card CCID (Class 0x0B, 3 EPs) */
    9, TUSB_DESC_INTERFACE, VK_ITF_CCID, 0, 3, TUSB_CLASS_SMART_CARD, 0x00, 0x00, 5,

    /* 54-byte CCID Smart Card Class Descriptor (synced with VK_DESC_CCID_CLASS) */
    VK_CCID_CLASS_DESC_LEN, 0x21,
    0x10, 0x01, 0x00, 0x07,
    0x02, 0x00, 0x00, 0x00,
    0xA0, 0x0F, 0x00, 0x00,
    0xA0, 0x0F, 0x00, 0x00,
    0x00,
    0x00, 0xB0, 0x04, 0x00,
    0x00, 0xB0, 0x04, 0x00,
    0x00,
    0xFE, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00,
    0xFE, 0x00, 0x02, 0x00,
    0x0F, 0x01, 0x00, 0x00,
    0xFF, 0xFF, 0x00, 0x00,
    0x00, 0x01,

    7, TUSB_DESC_ENDPOINT, VK_EP_CCID_OUT,    TUSB_XFER_BULK,      U16_TO_U8S_LE(64), 0,
    7, TUSB_DESC_ENDPOINT, VK_EP_CCID_IN,     TUSB_XFER_BULK,      U16_TO_U8S_LE(64), 0,
    7, TUSB_DESC_ENDPOINT, VK_EP_CCID_INT_IN, TUSB_XFER_INTERRUPT, U16_TO_U8S_LE(8),  32,

    /* Interface 2: WebUSB Vendor Management (Class 0xFF, 0 endpoints — EP0 only) */
    9, TUSB_DESC_INTERFACE, VK_ITF_WEBUSB, 0, 0, TUSB_CLASS_VENDOR_SPECIFIC, 0x00, 0x00, 6,
};

_Static_assert(sizeof(s_desc_fs_config) == CONFIG_TOTAL_LEN,
               "USB full-speed configuration descriptor length mismatch");

static CFG_TUSB_MEM_SECTION CFG_TUSB_MEM_ALIGN uint8_t s_desc_webusb_url[3u + VK_WEBUSB_URL_MAX_LEN];
static uint16_t s_desc_webusb_url_len = 0u;

uint8_t const *tud_descriptor_bos_cb(void)
{
    return VK_DESC_BOS;
}

/* ---------- CTAPHID TinyUSB Adapter ---------- */

static volatile bool s_hid_tx_busy = false;
static uint8_t s_hid_tx_buf[64];
static SemaphoreHandle_t s_hid_tx_done_sem = NULL;

static void ctaphid_deferred_tx(void *param)
{
    (void)param;
    if (!vk_usb_is_mounted() || !tud_hid_n_ready(0)) {
        vk_atomic_store_bool(&s_hid_tx_busy, false);
        if (s_hid_tx_done_sem != NULL) xSemaphoreGive(s_hid_tx_done_sem);
        return;
    }
    if (!tud_hid_n_report(0, 0, s_hid_tx_buf, sizeof(s_hid_tx_buf))) {
        vk_atomic_store_bool(&s_hid_tx_busy, false);
        if (s_hid_tx_done_sem != NULL) xSemaphoreGive(s_hid_tx_done_sem);
    }
}

static bool tusb_ctaphid_tx_submit(const uint8_t frame[64])
{
    if (s_hid_tx_done_sem != NULL) {
        (void)xSemaphoreTake(s_hid_tx_done_sem, 0);
    }
    memcpy(s_hid_tx_buf, frame, 64u);
    vk_atomic_store_bool(&s_hid_tx_busy, true);
    usbd_defer_func(ctaphid_deferred_tx, NULL, false);
    return true;
}

static bool tusb_ctaphid_tx_is_idle(void)
{
    return !vk_atomic_load_bool(&s_hid_tx_busy);
}

static bool tusb_ctaphid_tx_wait_idle(uint32_t timeout_ms)
{
    const int64_t deadline_us = esp_timer_get_time() + ((int64_t)timeout_ms * 1000LL);
    while (vk_atomic_load_bool(&s_hid_tx_busy)) {
        int64_t rem_us = deadline_us - esp_timer_get_time();
        if (rem_us <= 0) {
            return false;
        }
        if (s_hid_tx_done_sem != NULL) {
            uint32_t wait_ms = (uint32_t)((rem_us + 999LL) / 1000LL);
            TickType_t wait_ticks = pdMS_TO_TICKS(wait_ms);
            (void)xSemaphoreTake(s_hid_tx_done_sem, wait_ticks > 0 ? wait_ticks : 1);
        } else {
            vk_delay_ms(1u);
        }
    }
    return true;
}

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
    if (buffer == NULL || bufsize != 64u) {
        return;
    }

    uint8_t reply[64] = {0};
    if (vk_ctaphid_proto_on_rx_frame(buffer, reply)) {
        if (!vk_atomic_load_bool(&s_hid_tx_busy) && tud_hid_n_ready(0)) {
            vk_atomic_store_bool(&s_hid_tx_busy, true);
            if (!tud_hid_n_report(0, 0, reply, sizeof(reply))) {
                vk_atomic_store_bool(&s_hid_tx_busy, false);
            }
        }
    }
}

void tud_hid_report_complete_cb(uint8_t instance, uint8_t const *report, uint16_t len)
{
    (void)instance;
    (void)report;
    (void)len;
    vk_atomic_store_bool(&s_hid_tx_busy, false);
    if (s_hid_tx_done_sem != NULL) {
        xSemaphoreGive(s_hid_tx_done_sem);
    }
}

/* ---------- CCID TinyUSB Class Driver Adapter ---------- */

#define CCID_EP_MAX_PACKET_SIZE 64u

typedef struct {
    uint8_t rhport;
    uint8_t itf_num;
    uint8_t ep_out;
    uint8_t ep_in;
    uint8_t ep_int_in;
    bool    opened;
} ccid_tusb_itf_t;

static ccid_tusb_itf_t s_ccid;
static CFG_TUSB_MEM_SECTION CFG_TUSB_MEM_ALIGN uint8_t s_ccid_rx_buf[CCID_EP_MAX_PACKET_SIZE];
static CFG_TUSB_MEM_SECTION CFG_TUSB_MEM_ALIGN uint8_t s_ccid_tx_buf[CCID_CMD_HEADER_SIZE + ABDATA_SIZE];
static CFG_TUSB_MEM_SECTION CFG_TUSB_MEM_ALIGN uint8_t s_ccid_int_buf[2] = { 0x50, 0x03 };

static volatile uint32_t s_ccid_in_state = CCID_STATE_IDLE;
static volatile uint16_t s_ccid_tx_len = 0;
static esp_timer_handle_t s_ccid_wtx_timer = NULL;

static void ccid_wtx_deferred(void *param)
{
    (void)param;
    if (s_ccid.opened && vk_usb_is_mounted()) {
        CCID_TimeExtensionLoop();
    }
}

static void ccid_wtx_timer_cb(void *arg)
{
    (void)arg;
    if (s_ccid.opened && vk_usb_is_mounted()) {
        usbd_defer_func(ccid_wtx_deferred, NULL, false);
    }
}

static void ccid_deferred_tx(void *param)
{
    (void)param;
    if (!s_ccid.opened || !vk_usb_is_mounted()) {
        vk_atomic_store_u32(&s_ccid_in_state, CCID_STATE_IDLE);
        return;
    }
    if (!usbd_edpt_xfer(s_ccid.rhport, s_ccid.ep_in, s_ccid_tx_buf, s_ccid_tx_len, false)) {
        ESP_LOGW(TAG, "CCID Bulk-IN xfer submit failed");
        vk_atomic_store_u32(&s_ccid_in_state, CCID_STATE_IDLE);
    }
}

static void ccid_deferred_rx_rearm(void *param)
{
    (void)param;
    if (!s_ccid.opened || !vk_usb_is_mounted()) {
        return;
    }
    vk_ccid_proto_replay_pending();
    if (CCID_CanReceive() && !usbd_edpt_busy(s_ccid.rhport, s_ccid.ep_out)) {
        usbd_edpt_xfer(s_ccid.rhport, s_ccid.ep_out, s_ccid_rx_buf, sizeof(s_ccid_rx_buf), false);
    }
}

static bool tusb_ccid_tx_submit(const uint8_t *buf, uint16_t len, uint8_t kind)
{
    if (!s_ccid.opened || len > sizeof(s_ccid_tx_buf)) {
        return false;
    }
    uint32_t next = kind ? (uint32_t)(CCID_STATE_DATA_IN_TIME_EXTENSION + kind - 1u)
                         : ((len % CCID_EP_MAX_PACKET_SIZE == 0u) ? (uint32_t)CCID_STATE_DATA_IN_WITH_ZLP
                                                                  : (uint32_t)CCID_STATE_DATA_IN);
    if (!vk_atomic_cas_u32(&s_ccid_in_state, CCID_STATE_IDLE, next)) {
        return false;
    }
    memcpy(s_ccid_tx_buf, buf, len);
    s_ccid_tx_len = len;
    usbd_defer_func(ccid_deferred_tx, NULL, false);
    return true;
}

static bool tusb_ccid_tx_is_idle(void)
{
    return vk_atomic_load_u32(&s_ccid_in_state) == CCID_STATE_IDLE;
}

static void tusb_ccid_rearm_rx(void)
{
    usbd_defer_func(ccid_deferred_rx_rearm, NULL, false);
}

static void ccid_drv_init(void)
{
    memset(&s_ccid, 0, sizeof(s_ccid));
    vk_atomic_store_u32(&s_ccid_in_state, CCID_STATE_IDLE);

    if (s_ccid_wtx_timer == NULL) {
        const esp_timer_create_args_t args = {
            .callback = ccid_wtx_timer_cb,
            .name = "ccid_wtx",
        };
        if (esp_timer_create(&args, &s_ccid_wtx_timer) == ESP_OK) {
            esp_timer_start_periodic(s_ccid_wtx_timer, (uint64_t)TIME_EXTENSION_PERIOD * 1000ULL);
        }
    }
}

static bool ccid_drv_deinit(void)
{
    if (s_ccid_wtx_timer != NULL) {
        esp_timer_stop(s_ccid_wtx_timer);
    }
    s_ccid.opened = false;
    return true;
}

static void ccid_drv_reset(uint8_t rhport)
{
    (void)rhport;
    s_ccid.opened = false;
    vk_atomic_store_u32(&s_ccid_in_state, CCID_STATE_IDLE);
    vk_ccid_proto_on_unmount_isr();
}

static uint16_t ccid_drv_open(uint8_t rhport, tusb_desc_interface_t const *desc_intf, uint16_t max_len)
{
    if (desc_intf->bInterfaceClass != TUSB_CLASS_SMART_CARD) {
        return 0;
    }

    uint16_t drv_len = sizeof(tusb_desc_interface_t);
    uint8_t const *p_desc = tu_desc_next(desc_intf);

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
    vk_atomic_store_u32(&s_ccid_in_state, CCID_STATE_IDLE);
    vk_ccid_proto_on_open();

    usbd_edpt_xfer(rhport, s_ccid.ep_out, s_ccid_rx_buf, sizeof(s_ccid_rx_buf), false);
    if (s_ccid.ep_int_in != 0) {
        s_ccid_int_buf[0] = 0x50;
        s_ccid_int_buf[1] = 0x03;
        usbd_edpt_xfer(rhport, s_ccid.ep_int_in, s_ccid_int_buf, sizeof(s_ccid_int_buf), false);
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
        if (request->bRequest == 0x01) {
            return tud_control_status(rhport, request);
        }
        if (request->bRequest == 0x02 || request->bRequest == 0x03) {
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
        if (vk_ccid_proto_on_rx_packet(s_ccid_rx_buf, (uint8_t)xferred_bytes)) {
            usbd_edpt_xfer(rhport, s_ccid.ep_out, s_ccid_rx_buf, sizeof(s_ccid_rx_buf), false);
        }
        return true;
    }

    if (ep_addr == s_ccid.ep_in) {
        uint32_t state = vk_atomic_load_u32(&s_ccid_in_state);
        if (state == CCID_STATE_DATA_IN_WITH_ZLP) {
            vk_atomic_store_u32(&s_ccid_in_state, CCID_STATE_DATA_IN);
            usbd_edpt_xfer(rhport, s_ccid.ep_in, NULL, 0, false);
        } else {
            if (state == CCID_STATE_DATA_IN_AUXILIARY) {
                CCID_AuxInFinished();
            } else if (state != CCID_STATE_IDLE) {
                CCID_InFinished(state == CCID_STATE_DATA_IN_TIME_EXTENSION);
            }
            vk_atomic_store_u32(&s_ccid_in_state, CCID_STATE_IDLE);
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

/* ---------- WebUSB TinyUSB Class Driver Adapter (DMA-Safe 76B OTA_INFO) ---------- */

typedef struct {
    uint8_t rhport;
    uint8_t itf_num;
    bool    opened;
} webusb_tusb_itf_t;

static webusb_tusb_itf_t s_webusb;

static CFG_TUSB_MEM_SECTION CFG_TUSB_MEM_ALIGN uint8_t s_ep0_rx_buf[VK_OTA_MAX_CHUNK_SIZE];
static CFG_TUSB_MEM_SECTION CFG_TUSB_MEM_ALIGN uint8_t s_ep0_tx_buf[VK_OTA_MAX_CHUNK_SIZE];
static CFG_TUSB_MEM_SECTION CFG_TUSB_MEM_ALIGN uint8_t s_ep0_ota_info_buf[VK_OTA_INFO_V2_LEN];

_Static_assert(sizeof(s_ep0_ota_info_buf) >= 76u,
               "DMA-aligned s_ep0_ota_info_buf must hold full 76-byte OTA_INFO v2");

static uint8_t *s_pending_proto_rx_dst = NULL;
static uint16_t s_pending_proto_rx_len = 0u;

static void webusb_drv_init(void)
{
    memset(&s_webusb, 0, sizeof(s_webusb));
    s_pending_proto_rx_dst = NULL;
    s_pending_proto_rx_len = 0u;
}

static bool webusb_drv_deinit(void)
{
    s_webusb.opened = false;
    return true;
}

static void webusb_drv_reset(uint8_t rhport)
{
    (void)rhport;
    s_webusb.opened = false;
    vk_webusb_proto_on_unmount_isr();
}

static uint16_t webusb_drv_open(uint8_t rhport, tusb_desc_interface_t const *desc_intf, uint16_t max_len)
{
    if (desc_intf == NULL || max_len < sizeof(tusb_desc_interface_t)) {
        return 0;
    }
    if (desc_intf->bInterfaceClass != TUSB_CLASS_VENDOR_SPECIFIC ||
        desc_intf->bNumEndpoints != 0) {
        return 0;
    }

    s_webusb.rhport = rhport;
    s_webusb.itf_num = desc_intf->bInterfaceNumber;
    s_webusb.opened = true;
    ESP_LOGI(TAG, "WebUSB vendor interface %u opened (0 EPs, EP0 control)", s_webusb.itf_num);
    return sizeof(tusb_desc_interface_t);
}

static bool webusb_control_xfer_cb(uint8_t rhport, uint8_t stage,
                                   tusb_control_request_t const *request)
{
    if (!s_webusb.opened || request == NULL) {
        return false;
    }
    if (request->bmRequestType_bit.type != TUSB_REQ_TYPE_VENDOR ||
        request->bmRequestType_bit.recipient != TUSB_REQ_RCPT_INTERFACE ||
        tu_u16_low(request->wIndex) != s_webusb.itf_num) {
        return false;
    }

    if (stage == CONTROL_STAGE_SETUP) {
        const bool is_in = (request->bmRequestType_bit.direction == TUSB_DIR_IN);
        uint8_t *proto_buf = NULL;
        uint16_t proto_len = 0u;

        vk_webusb_setup_action_t act = vk_webusb_proto_setup(request->bRequest,
                                                             is_in,
                                                             request->wValue,
                                                             request->wLength,
                                                             &proto_buf,
                                                             &proto_len);
        if (act == VK_WEBUSB_SETUP_STALL) {
            return false;
        }
        if (act == VK_WEBUSB_SETUP_STATUS) {
            return tud_control_status(rhport, request);
        }

        if (is_in) {
            if (request->bRequest == VK_WEBUSB_REQ_OTA_INFO) {
                if (proto_len > sizeof(s_ep0_ota_info_buf)) {
                    proto_len = sizeof(s_ep0_ota_info_buf);
                }
                memcpy(s_ep0_ota_info_buf, proto_buf, proto_len);
                return tud_control_xfer(rhport, request, s_ep0_ota_info_buf, proto_len);
            }
            if (proto_len > sizeof(s_ep0_tx_buf)) {
                return false;
            }
            memcpy(s_ep0_tx_buf, proto_buf, proto_len);
            return tud_control_xfer(rhport, request, s_ep0_tx_buf, proto_len);
        } else {
            if (proto_len > sizeof(s_ep0_rx_buf)) {
                return false;
            }
            s_pending_proto_rx_dst = proto_buf;
            s_pending_proto_rx_len = proto_len;
            return tud_control_xfer(rhport, request, s_ep0_rx_buf, proto_len);
        }
    }

    if (stage == CONTROL_STAGE_DATA) {
        if (request->bmRequestType_bit.direction == TUSB_DIR_OUT) {
            if (s_pending_proto_rx_dst != NULL && s_pending_proto_rx_len > 0u) {
                memcpy(s_pending_proto_rx_dst, s_ep0_rx_buf, s_pending_proto_rx_len);
                s_pending_proto_rx_dst = NULL;
                s_pending_proto_rx_len = 0u;
            }
            vk_webusb_proto_data_complete(request->bRequest);
        }
        return true;
    }

    return true;
}

static bool webusb_drv_xfer_cb(uint8_t rhport, uint8_t ep_addr,
                               xfer_result_t result, uint32_t xferred_bytes)
{
    (void)rhport;
    (void)ep_addr;
    (void)result;
    (void)xferred_bytes;
    return true;
}

static const usbd_class_driver_t s_webusb_class_driver = {
    .name            = "WebUSB",
    .init            = webusb_drv_init,
    .deinit          = webusb_drv_deinit,
    .reset           = webusb_drv_reset,
    .open            = webusb_drv_open,
    .control_xfer_cb = webusb_control_xfer_cb,
    .xfer_cb         = webusb_drv_xfer_cb,
    .xfer_isr        = NULL,
    .sof             = NULL,
};

static usbd_class_driver_t s_app_drivers[2];
static bool s_app_drivers_ready = false;

usbd_class_driver_t const *usbd_app_driver_get_cb(uint8_t *driver_count)
{
    if (!s_app_drivers_ready) {
        s_app_drivers[0] = s_ccid_class_driver;
        s_app_drivers[1] = s_webusb_class_driver;
        s_app_drivers_ready = true;
    }
    *driver_count = 2;
    return s_app_drivers;
}

bool tud_vendor_control_xfer_cb(uint8_t rhport, uint8_t stage,
                                tusb_control_request_t const *request)
{
    if (request == NULL) {
        return false;
    }

    if (request->bmRequestType_bit.type == TUSB_REQ_TYPE_VENDOR &&
        request->bmRequestType_bit.recipient == TUSB_REQ_RCPT_INTERFACE &&
        tu_u16_low(request->wIndex) == VK_ITF_WEBUSB) {
        return webusb_control_xfer_cb(rhport, stage, request);
    }

    if (stage != CONTROL_STAGE_SETUP) {
        return true;
    }

    if (request->bmRequestType_bit.type == TUSB_REQ_TYPE_VENDOR &&
        request->bmRequestType_bit.recipient == TUSB_REQ_RCPT_DEVICE &&
        request->bmRequestType_bit.direction == TUSB_DIR_IN) {
        if (request->bRequest == VK_VENDOR_CODE_WEBUSB &&
            request->wIndex == 2 &&
            request->wValue == 1 &&
            s_desc_webusb_url_len >= 3 &&
            s_desc_webusb_url_len <= sizeof(s_desc_webusb_url)) {
            return tud_control_xfer(rhport, request,
                                    (void *)(uintptr_t)s_desc_webusb_url,
                                    s_desc_webusb_url_len);
        }
        if (request->bRequest == VK_VENDOR_CODE_MSOS20 && request->wIndex == 7) {
            return tud_control_xfer(rhport, request,
                                    (void *)(uintptr_t)VK_DESC_MS_OS_20,
                                    sizeof(VK_DESC_MS_OS_20));
        }
    }

    return false;
}

/* ---------- TinyUSB Device Lifecycle & Strings ---------- */

static const char *s_string_desc[] = {
    (const char[]){ 0x09, 0x04 },
    CONFIG_VERIKEY_USB_MANUFACTURER,
    CONFIG_VERIKEY_USB_PRODUCT,
    s_serial_str,
    "VeriKey FIDO2",
    "VeriKey CCID",
    "VeriKey WebUSB",
};

static void tinyusb_event_handler(tinyusb_event_t *event, void *arg)
{
    (void)arg;
    if (event == NULL) return;

    switch (event->id) {
    case TINYUSB_EVENT_ATTACHED:
        vk_atomic_store_bool(&s_usb_suspended, false);
        usb_device.dev_state = USBD_STATE_CONFIGURED;
        vk_atomic_store_bool(&s_hid_tx_busy, false);
        vk_ctaphid_proto_on_mount();
        vk_atomic_store_bool(&s_usb_mounted, true);
        vk_ui_record_activity();
        ESP_LOGI(TAG, "USB mounted (VID:PID=%04X:%04X, bcdUSB=0210, bcdDev=0101)",
                 CONFIG_VERIKEY_USB_VID, CONFIG_VERIKEY_USB_PID);
        break;
    case TINYUSB_EVENT_DETACHED:
        /* Lock-free unmount handoff: NEVER take mutexes or block CPU0 here */
        vk_atomic_store_bool(&s_usb_mounted, false);
        vk_atomic_store_bool(&s_usb_suspended, false);
        vk_atomic_store_bool(&s_hid_tx_busy, false);
        vk_atomic_store_u32(&s_ccid_in_state, CCID_STATE_IDLE);
        usb_device.dev_state = USBD_STATE_DEFAULT;
        vk_ctaphid_proto_on_unmount_isr();
        vk_ccid_proto_on_unmount_isr();
        vk_webusb_proto_on_unmount_isr();
        if (s_hid_tx_done_sem != NULL) {
            xSemaphoreGive(s_hid_tx_done_sem);
        }
        ESP_LOGI(TAG, "USB detached (lock-free unmount queued for CPU1)");
        break;
    case TINYUSB_EVENT_SUSPENDED:
        vk_atomic_store_bool(&s_usb_suspended, true);
        ESP_LOGI(TAG, "USB suspended (remote_wakeup=%d)", event->suspended.remote_wakeup);
        break;
    case TINYUSB_EVENT_RESUMED:
        vk_atomic_store_bool(&s_usb_suspended, false);
        vk_ui_record_activity();
        ESP_LOGI(TAG, "USB resumed");
        break;
    default:
        break;
    }
}

bool vk_usb_is_mounted(void)
{
    return vk_atomic_load_bool(&s_usb_mounted);
}

bool vk_usb_is_suspended(void)
{
    return vk_atomic_load_bool(&s_usb_suspended);
}

vk_err_t vk_esp_usb_init(void)
{
    if (s_hid_tx_done_sem == NULL) {
        s_hid_tx_done_sem = xSemaphoreCreateBinary();
    }

    s_desc_webusb_url_len = vk_usb_build_landing_url_desc(CONFIG_VERIKEY_WEBUSB_LANDING_URL,
                                                          s_desc_webusb_url,
                                                          sizeof(s_desc_webusb_url));

    uint8_t uid[16] = {0};
    size_t uid_len = 0u;
    if (vk_get_device_uid(uid, sizeof(uid), &uid_len) == VK_OK && uid_len >= 6u) {
        snprintf(s_serial_str, sizeof(s_serial_str),
                 "VK%02X%02X%02X%02X%02X%02X",
                 uid[0], uid[1], uid[2], uid[3], uid[4], uid[5]);
    }

    vk_ctaphid_proto_init(tusb_ctaphid_tx_submit, tusb_ctaphid_tx_is_idle, tusb_ctaphid_tx_wait_idle);
    vk_ccid_proto_init(tusb_ccid_tx_submit, tusb_ccid_tx_is_idle, tusb_ccid_rearm_rx);
    vk_webusb_proto_init();

    memset(&usb_device, 0, sizeof(usb_device));
    usb_device.dev_state = USBD_STATE_DEFAULT;

    tinyusb_config_t cfg = TINYUSB_DEFAULT_CONFIG(tinyusb_event_handler);
    cfg.port = TINYUSB_PORT_FULL_SPEED_0;
    cfg.task = TINYUSB_TASK_CUSTOM(4096, 6, 0); /* Dedicated usb_task on CPU0 */
    cfg.descriptor.device = &s_desc_device;
    cfg.descriptor.string = s_string_desc;
    cfg.descriptor.string_count = (int)(sizeof(s_string_desc) / sizeof(s_string_desc[0]));
    cfg.descriptor.full_speed_config = s_desc_fs_config;

    esp_err_t err = tinyusb_driver_install(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "tinyusb_driver_install failed: %s", esp_err_to_name(err));
        return VK_ERR_IO;
    }

    ESP_LOGI(TAG, "USB Composite ready (VID:PID=%04X:%04X, serial=%s, 3 itfs, 4 IN / 3 OUT EPs)",
             CONFIG_VERIKEY_USB_VID, CONFIG_VERIKEY_USB_PID, s_serial_str);
    return VK_OK;
}
