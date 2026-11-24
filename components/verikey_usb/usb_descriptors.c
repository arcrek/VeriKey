/*
 * VeriKey USB Composite Descriptors & esp_tinyusb ^3.0.0 Driver Install
 *
 * - Default VID:PID 0x20A0:0x42D4 (Kconfig-configurable) for zero-setup Linux
 *   pcscd/libccid, udev, Windows, and macOS plug-and-play.
 * - bcdUSB = 0x0210 (USB 2.1 BOS required for WebUSB + MS OS 2.0 WinUSB),
 *   bcdDevice = 0x0101 (synced with CANOKEY_USB_BCD_DEVICE in canokey_port).
 * - bDeviceClass = 0x00 (per-interface class discovery).
 * - Interface 0: CTAPHID (0x03), 64B raw IN/OUT (EP 0x01 / 0x81), no Report ID.
 * - Interface 1: CCID (0x0B), 54B Smart Card Descriptor, Bulk OUT 0x02 / IN 0x82 / INT 0x83.
 * - Interface 2: WebUSB Vendor Management (0xFF), 0 endpoints (EP0 control only).
 * - Total endpoints: 4 IN / 3 OUT (fits ESP32-S3 DWC2 5 IN EP / 1 KB FIFO limit).
 */

#include "verikey_usb.h"
#include "verikey_canokey_port.h"
#include "verikey_ui.h"

#include <stdio.h>
#include <string.h>
#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "tusb.h"
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "class/hid/hid_device.h"

#include <ccid.h>
#include <ctaphid.h>
#include <device.h>
#include <usb_device.h>
#include <usbd_ccid.h>
#include <usbd_ctaphid.h>

static const char *TAG = "vk_usb";

/* Satisfy canokey-core's extern USBD_HandleTypeDef usb_device */
USBD_HandleTypeDef usb_device;

static volatile bool s_usb_mounted = false;
static volatile bool s_usb_suspended = false;
static char s_serial_str[20] = "VK000000000000";

/* 64-byte raw FIDO2/U2F CTAPHID Report Descriptor (NO Report ID) */
static const uint8_t s_ctaphid_report_desc[] = {
    TUD_HID_REPORT_DESC_FIDO_U2F(64)
};

const uint8_t *tud_hid_descriptor_report_cb(uint8_t instance)
{
    (void)instance;
    return s_ctaphid_report_desc;
}

static const tusb_desc_device_t s_desc_device = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0210, /* USB 2.10 required for BOS (WebUSB + MS OS 2.0) */
    .bDeviceClass       = 0x00,
    .bDeviceSubClass    = 0x00,
    .bDeviceProtocol    = 0x00,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor           = CONFIG_VERIKEY_USB_VID,
    .idProduct          = CONFIG_VERIKEY_USB_PID,
    .bcdDevice          = 0x0101, /* Synced with CANOKEY_USB_BCD_DEVICE 0x0101 */
    .iManufacturer      = 1,
    .iProduct           = 2,
    .iSerialNumber      = 3,
    .bNumConfigurations = 1,
};

enum {
    ITF_NUM_CTAPHID = VERIKEY_ITF_CTAPHID,
    ITF_NUM_CCID    = VERIKEY_ITF_CCID,
    ITF_NUM_WEBUSB  = VERIKEY_ITF_WEBUSB,
    ITF_NUM_TOTAL   = 3,
};

#define CCID_DESC_LEN       54
#define CCID_ITF_TOTAL_LEN  (9 + CCID_DESC_LEN + 7 + 7 + 7)
#define WEBUSB_ITF_LEN      9 /* 0 endpoints: EP0 control transfers only */
#define CONFIG_TOTAL_LEN    (TUD_CONFIG_DESC_LEN + TUD_HID_INOUT_DESC_LEN + CCID_ITF_TOTAL_LEN + WEBUSB_ITF_LEN)

static const uint8_t s_desc_fs_config[] = {
    /* Configuration Descriptor: 3 interfaces, bus-powered, 100 mA */
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x80, 100),

    /* Interface 0: FIDO2 CTAPHID (EP 0x01 OUT, EP 0x81 IN, 64B, 5 ms poll) */
    TUD_HID_INOUT_DESCRIPTOR(ITF_NUM_CTAPHID, 4, HID_ITF_PROTOCOL_NONE,
                             sizeof(s_ctaphid_report_desc),
                             VERIKEY_EP_CTAPHID_OUT, VERIKEY_EP_CTAPHID_IN, 64, 5),

    /* Interface 1: Smart Card CCID (Class 0x0B, SubClass 0x00, Protocol 0x00, 3 EPs) */
    9, TUSB_DESC_INTERFACE, ITF_NUM_CCID, 0, 3, TUSB_CLASS_SMART_CARD, 0x00, 0x00, 5,

    /* 54-byte CCID Smart Card Class Descriptor (0x21)
     * Matches canokey-core usbd_desc.c: dwFeatures = 0x000200FE (Auto ICC voltage
     * selection -> bPowerSelect=0x00, Auto ATR/activation/PPS, Short APDU exchange). */
    CCID_DESC_LEN, 0x21,
    0x10, 0x01,                         /* bcdCCID = 1.10 */
    0x00,                               /* bMaxSlotIndex = 0 (1 slot) */
    0x07,                               /* bVoltageSupport = 5V | 3V | 1.8V */
    0x02, 0x00, 0x00, 0x00,             /* dwProtocols = T=1 */
    0xA0, 0x0F, 0x00, 0x00,             /* dwDefaultClock = 4000 kHz */
    0xA0, 0x0F, 0x00, 0x00,             /* dwMaximumClock = 4000 kHz */
    0x00,                               /* bNumClockSupported = 0 */
    0x00, 0xB0, 0x04, 0x00,             /* dwDataRate = 307200 bps */
    0x00, 0xB0, 0x04, 0x00,             /* dwMaxDataRate = 307200 bps */
    0x00,                               /* bNumDataRatesSupported = 0 */
    0xFE, 0x00, 0x00, 0x00,             /* dwMaxIFSD = 254 */
    0x00, 0x00, 0x00, 0x00,             /* dwSynchProtocols = 0 */
    0x00, 0x00, 0x00, 0x00,             /* dwMechanical = 0 */
    0xFE, 0x00, 0x02, 0x00,             /* dwFeatures = 0x000200FE (Auto voltage + Short APDU) */
    0x0F, 0x01, 0x00, 0x00,             /* dwMaxCCIDMessageLength = 271 */
    0xFF,                               /* bClassGetResponse = echo */
    0xFF,                               /* bClassEnvelope = echo */
    0x00, 0x00,                         /* wLcdLayout = none */
    0x00,                               /* bPINSupport = none */
    0x01,                               /* bMaxCCIDBusySlots = 1 */

    /* Bulk OUT Endpoint (0x02, 64B) */
    7, TUSB_DESC_ENDPOINT, VERIKEY_EP_CCID_OUT, TUSB_XFER_BULK, U16_TO_U8S_LE(64), 0,
    /* Bulk IN Endpoint (0x82, 64B) */
    7, TUSB_DESC_ENDPOINT, VERIKEY_EP_CCID_IN, TUSB_XFER_BULK, U16_TO_U8S_LE(64), 0,
    /* Interrupt IN Endpoint (0x83, 8B, 32 ms) */
    7, TUSB_DESC_ENDPOINT, VERIKEY_EP_CCID_INT_IN, TUSB_XFER_INTERRUPT, U16_TO_U8S_LE(8), 32,

    /* Interface 2: WebUSB Vendor Management (Class 0xFF, 0 endpoints — EP0 control only) */
    9, TUSB_DESC_INTERFACE, ITF_NUM_WEBUSB, 0, 0, TUSB_CLASS_VENDOR_SPECIFIC, 0x00, 0x00, 6,
};

_Static_assert(sizeof(s_desc_fs_config) == CONFIG_TOTAL_LEN,
               "USB full-speed configuration descriptor length mismatch");

/* ---------- BOS (57 bytes) + MS OS 2.0 WinUSB (178 bytes) Descriptors ---------- */

#define BOS_TOTAL_LEN       57
#define MS_OS_20_DESC_LEN   178

static const uint8_t s_desc_bos[] = {
    /* BOS Header (5 bytes): 2 device capabilities */
    5, TUSB_DESC_BOS, U16_TO_U8S_LE(BOS_TOTAL_LEN), 2,

    /* Capability 1: WebUSB Platform Descriptor (24 bytes)
     * UUID: {3408b638-09a9-47a0-8bfd-a0768815b665} */
    24, TUSB_DESC_DEVICE_CAPABILITY, DEVICE_CAPABILITY_PLATFORM, 0,
    0x38, 0xB6, 0x08, 0x34, 0xA9, 0x09, 0xA0, 0x47,
    0x8B, 0xFD, 0xA0, 0x76, 0x88, 0x15, 0xB6, 0x65,
    0x00, 0x01,                         /* bcdVersion = 1.00 */
    VERIKEY_VENDOR_CODE_WEBUSB,         /* bVendorCode = 0x21 */
    1,                                  /* iLandingPage = 1 */

    /* Capability 2: Microsoft OS 2.0 Platform Descriptor (28 bytes)
     * UUID: {D8DD60DF-4589-4CC7-9CD2-659D9E648A9F} */
    28, TUSB_DESC_DEVICE_CAPABILITY, DEVICE_CAPABILITY_PLATFORM, 0,
    0xDF, 0x60, 0xDD, 0xD8, 0x89, 0x45, 0xC7, 0x4C,
    0x9C, 0xD2, 0x65, 0x9D, 0x9E, 0x64, 0x8A, 0x9F,
    0x00, 0x00, 0x03, 0x06,             /* dwWindowsVersion = 0x06030000 (Windows 8.1+) */
    U16_TO_U8S_LE(MS_OS_20_DESC_LEN),   /* wMSOSDescriptorSetTotalLength = 178 */
    VERIKEY_VENDOR_CODE_MSOS20,         /* bMS_VendorCode = 0x22 */
    0x00,                               /* bAltEnumCode = 0 */
};

_Static_assert(sizeof(s_desc_bos) == BOS_TOTAL_LEN,
               "BOS descriptor must be exactly 57 bytes");

/* Microsoft OS 2.0 Descriptor Set (178 bytes) — strictly scoped to Interface 2
 * so Windows binds WinUSB ONLY to Interface 2 without disturbing HID (0) or CCID (1).
 * DeviceInterfaceGUID: {7D4F9A21-3C8E-4B15-9E62-8A1C5F40D3E7} (VeriKey UUIDv4). */
static const uint8_t s_desc_ms_os_20[] = {
    /* Set Header Descriptor (10 bytes) */
    U16_TO_U8S_LE(10), U16_TO_U8S_LE(0x0000),
    0x00, 0x00, 0x03, 0x06,             /* dwWindowsVersion = 0x06030000 */
    U16_TO_U8S_LE(MS_OS_20_DESC_LEN),   /* wTotalLength = 178 */

    /* Configuration Subset Header (8 bytes) */
    U16_TO_U8S_LE(8), U16_TO_U8S_LE(0x0001),
    0,                                  /* bConfigurationValue = 0 (index 0) */
    0,                                  /* bReserved */
    U16_TO_U8S_LE(MS_OS_20_DESC_LEN - 10), /* wTotalLength = 168 */

    /* Function Subset Header (8 bytes) — scoped to Interface 2 (WebUSB) */
    U16_TO_U8S_LE(8), U16_TO_U8S_LE(0x0002),
    ITF_NUM_WEBUSB,                     /* bFirstInterface = 2 */
    0,                                  /* bReserved */
    U16_TO_U8S_LE(MS_OS_20_DESC_LEN - 18), /* wSubsetLength = 160 */

    /* Compatible ID Descriptor (20 bytes): WINUSB */
    U16_TO_U8S_LE(20), U16_TO_U8S_LE(0x0003),
    'W', 'I', 'N', 'U', 'S', 'B', 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,

    /* Registry Property Descriptor (132 bytes): DeviceInterfaceGUIDs (REG_MULTI_SZ) */
    U16_TO_U8S_LE(132), U16_TO_U8S_LE(0x0004),
    U16_TO_U8S_LE(7),                   /* wPropertyDataType = REG_MULTI_SZ (7) */
    U16_TO_U8S_LE(42),                  /* wPropertyNameLength = 42 bytes */
    'D', 0, 'e', 0, 'v', 0, 'i', 0, 'c', 0, 'e', 0, 'I', 0, 'n', 0,
    't', 0, 'e', 0, 'r', 0, 'f', 0, 'a', 0, 'c', 0, 'e', 0, 'G', 0,
    'U', 0, 'I', 0, 'D', 0, 's', 0, 0, 0,
    U16_TO_U8S_LE(80),                  /* wPropertyDataLength = 80 bytes */
    '{', 0, '7', 0, 'D', 0, '4', 0, 'F', 0, '9', 0, 'A', 0, '2', 0,
    '1', 0, '-', 0, '3', 0, 'C', 0, '8', 0, 'E', 0, '-', 0, '4', 0,
    'B', 0, '1', 0, '5', 0, '-', 0, '9', 0, 'E', 0, '6', 0, '2', 0,
    '-', 0, '8', 0, 'A', 0, '1', 0, 'C', 0, '5', 0, 'F', 0, '4', 0,
    '0', 0, 'D', 0, '3', 0, 'E', 0, '7', 0, '}', 0, 0, 0, 0, 0,
};

_Static_assert(sizeof(s_desc_ms_os_20) == MS_OS_20_DESC_LEN,
               "MS OS 2.0 descriptor set must be exactly 178 bytes");

extern bool verikey_webusb_control_xfer_cb(uint8_t rhport, uint8_t stage,
                                           tusb_control_request_t const *request);

/* WebUSB URL Descriptor (Landing Page built in verikey_usb_init() from Kconfig) */
#define WEBUSB_URL_MAX_LEN 128
static CFG_TUSB_MEM_SECTION CFG_TUSB_MEM_ALIGN uint8_t s_desc_webusb_url[3 + WEBUSB_URL_MAX_LEN];
static uint16_t s_desc_webusb_url_len = 0;

static void init_webusb_url_descriptor(void)
{
    const char *raw = CONFIG_VERIKEY_WEBUSB_LANDING_URL;
    uint8_t scheme = 0x01; /* https:// */

    if (raw != NULL) {
        if (strncmp(raw, "https://", 8) == 0) {
            scheme = 0x01;
            raw += 8;
        } else if (strncmp(raw, "http://", 7) == 0) {
            scheme = 0x00;
            raw += 7;
        }
    }

    if (raw == NULL || raw[0] == '\0') {
        scheme = 0x01;
        raw = "verikey.datnd.io.vn";
    }

    size_t url_len = strlen(raw);
    if (url_len > WEBUSB_URL_MAX_LEN) {
        url_len = WEBUSB_URL_MAX_LEN;
    }

    s_desc_webusb_url_len = (uint16_t)(3 + url_len);
    s_desc_webusb_url[0] = (uint8_t)s_desc_webusb_url_len; /* bLength */
    s_desc_webusb_url[1] = 0x03;                           /* bDescriptorType = WEBUSB_URL */
    s_desc_webusb_url[2] = scheme;                         /* bScheme */
    memcpy(&s_desc_webusb_url[3], raw, url_len);
}

uint8_t const *tud_descriptor_bos_cb(void)
{
    return s_desc_bos;
}

/* TinyUSB routes ALL TUSB_REQ_TYPE_VENDOR control transfers to tud_vendor_control_xfer_cb()
 * before recipient dispatch (see usbd.c process_setup_received).
 * - TUSB_REQ_RCPT_INTERFACE (wIndex = VERIKEY_ITF_WEBUSB): forward ALL stages (SETUP/DATA/ACK)
 *   to verikey_webusb_control_xfer_cb() in usb_webusb_driver.c.
 * - TUSB_REQ_RCPT_DEVICE (TUSB_DIR_IN only): serve WebUSB GET_URL (0x21) and MS OS 2.0 (0x22). */
bool tud_vendor_control_xfer_cb(uint8_t rhport, uint8_t stage,
                                tusb_control_request_t const *request)
{
    if (request == NULL) {
        return false;
    }

    if (request->bmRequestType_bit.type == TUSB_REQ_TYPE_VENDOR &&
        request->bmRequestType_bit.recipient == TUSB_REQ_RCPT_INTERFACE &&
        tu_u16_low(request->wIndex) == VERIKEY_ITF_WEBUSB) {
        return verikey_webusb_control_xfer_cb(rhport, stage, request);
    }

    if (stage != CONTROL_STAGE_SETUP) {
        return true;
    }

    if (request->bmRequestType_bit.type == TUSB_REQ_TYPE_VENDOR &&
        request->bmRequestType_bit.recipient == TUSB_REQ_RCPT_DEVICE &&
        request->bmRequestType_bit.direction == TUSB_DIR_IN) {
        if (request->bRequest == VERIKEY_VENDOR_CODE_WEBUSB &&
            request->wIndex == 2 &&
            request->wValue == 1 &&
            s_desc_webusb_url_len >= 3 &&
            s_desc_webusb_url_len <= sizeof(s_desc_webusb_url)) {
            /* WebUSB GET_URL (iLandingPage = 1) */
            return tud_control_xfer(rhport, request,
                                    (void *)(uintptr_t)s_desc_webusb_url,
                                    s_desc_webusb_url_len);
        }
        if (request->bRequest == VERIKEY_VENDOR_CODE_MSOS20 && request->wIndex == 7) {
            /* MS OS 2.0 GET_DESCRIPTOR_SET */
            return tud_control_xfer(rhport, request,
                                    (void *)(uintptr_t)s_desc_ms_os_20,
                                    sizeof(s_desc_ms_os_20));
        }
    }

    return false;
}

static const char *s_string_desc[] = {
    (const char[]){ 0x09, 0x04 },       /* 0: English (0x0409) */
    CONFIG_VERIKEY_USB_MANUFACTURER,    /* 1: Manufacturer */
    CONFIG_VERIKEY_USB_PRODUCT,         /* 2: Product */
    s_serial_str,                       /* 3: Serial */
    "VeriKey FIDO2",                    /* 4: CTAPHID interface */
    "VeriKey CCID",                     /* 5: CCID interface */
    "VeriKey WebUSB",                   /* 6: WebUSB management interface */
};

static void tinyusb_event_handler(tinyusb_event_t *event, void *arg)
{
    (void)arg;
    if (event == NULL) return;

    switch (event->id) {
    case TINYUSB_EVENT_ATTACHED:
        s_usb_suspended = false;
        usb_device.dev_state = USBD_STATE_CONFIGURED;
        verikey_ctaphid_on_mount();
        __atomic_store_n(&s_usb_mounted, true, __ATOMIC_RELEASE);
        verikey_power_record_activity();
        ESP_LOGI(TAG, "USB mounted (VID:PID=%04X:%04X, bcdUSB=0210, bcdDev=0101)",
                 CONFIG_VERIKEY_USB_VID, CONFIG_VERIKEY_USB_PID);
        break;
    case TINYUSB_EVENT_DETACHED:
        __atomic_store_n(&s_usb_mounted, false, __ATOMIC_RELEASE);
        s_usb_suspended = false;
        usb_device.dev_state = USBD_STATE_DEFAULT;
        verikey_ctaphid_on_unmount();
        verikey_ccid_on_unmount();
        verikey_webusb_on_unmount();
        ESP_LOGI(TAG, "USB detached");
        break;
    case TINYUSB_EVENT_SUSPENDED:
        s_usb_suspended = true;
        ESP_LOGI(TAG, "USB suspended (remote_wakeup=%d)", event->suspended.remote_wakeup);
        break;
    case TINYUSB_EVENT_RESUMED:
        s_usb_suspended = false;
        verikey_power_record_activity();
        ESP_LOGI(TAG, "USB resumed");
        break;
    default:
        break;
    }
}

/* Override canokey-core/src/device.c weak USB lifecycle hooks */
uint8_t device_usb_ready(void)
{
    return (__atomic_load_n(&s_usb_mounted, __ATOMIC_ACQUIRE) && !s_usb_suspended) ? 1 : 0;
}

void device_usb_service(void)
{
    if (__atomic_load_n(&s_usb_mounted, __ATOMIC_ACQUIRE)) {
        USBD_CTAPHID_ServiceReceive();
        USBD_CCID_ServiceReceive();
    }
    /* Always drain deferred WebUSB OTA abort & watchdog even when detached */
    verikey_webusb_service();
}

esp_err_t verikey_usb_init(void)
{
    init_webusb_url_descriptor();

    uint8_t mac[6] = {0};
    if (esp_read_mac(mac, ESP_MAC_BASE) == ESP_OK) {
        snprintf(s_serial_str, sizeof(s_serial_str),
                 "VK%02X%02X%02X%02X%02X%02X",
                 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    }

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
        return err;
    }

    ESP_LOGI(TAG, "USB Composite ready (VID:PID=%04X:%04X, serial=%s, 3 itfs, 4 IN / 3 OUT EPs)",
             CONFIG_VERIKEY_USB_VID, CONFIG_VERIKEY_USB_PID, s_serial_str);
    return ESP_OK;
}

bool verikey_usb_is_mounted(void)
{
    return __atomic_load_n(&s_usb_mounted, __ATOMIC_ACQUIRE);
}

bool verikey_usb_is_suspended(void)
{
    return s_usb_suspended;
}
