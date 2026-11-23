/*
 * VeriKey USB Composite Descriptors & esp_tinyusb ^3.0.0 Driver Install
 *
 * - Default VID:PID 0x20A0:0x42D4 (Kconfig-configurable) for zero-setup Linux
 *   pcscd/libccid, udev, Windows, and macOS plug-and-play.
 * - bDeviceClass = 0x00 (per-interface class discovery).
 * - Interface 0: CTAPHID (0x03), 64B raw IN/OUT (EP 0x01 / 0x81), no Report ID.
 * - Interface 1: CCID (0x0B), 54B Smart Card Descriptor advertising Short +
 *   Extended APDU (dwFeatures = 0x00040040), Bulk OUT 0x02 / IN 0x82 / INT 0x83.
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
    .bcdUSB             = 0x0200,
    .bDeviceClass       = 0x00,
    .bDeviceSubClass    = 0x00,
    .bDeviceProtocol    = 0x00,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor           = CONFIG_VERIKEY_USB_VID,
    .idProduct          = CONFIG_VERIKEY_USB_PID,
    .bcdDevice          = 0x0100,
    .iManufacturer      = 1,
    .iProduct           = 2,
    .iSerialNumber      = 3,
    .bNumConfigurations = 1,
};

enum {
    ITF_NUM_CTAPHID = 0,
    ITF_NUM_CCID    = 1,
    ITF_NUM_TOTAL   = 2,
};

#define CCID_DESC_LEN       54
#define CCID_ITF_TOTAL_LEN  (9 + CCID_DESC_LEN + 7 + 7 + 7)
#define CONFIG_TOTAL_LEN    (TUD_CONFIG_DESC_LEN + TUD_HID_INOUT_DESC_LEN + CCID_ITF_TOTAL_LEN)

static const uint8_t s_desc_fs_config[] = {
    /* Configuration Descriptor: 2 interfaces, bus-powered, 100 mA */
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
};

static const char *s_string_desc[] = {
    (const char[]){ 0x09, 0x04 },       /* 0: English (0x0409) */
    CONFIG_VERIKEY_USB_MANUFACTURER,    /* 1: Manufacturer */
    CONFIG_VERIKEY_USB_PRODUCT,         /* 2: Product */
    s_serial_str,                       /* 3: Serial */
    "VeriKey FIDO2",                    /* 4: CTAPHID interface */
    "VeriKey CCID",                     /* 5: CCID interface */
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
        ESP_LOGI(TAG, "USB mounted (VID:PID=%04X:%04X)",
                 CONFIG_VERIKEY_USB_VID, CONFIG_VERIKEY_USB_PID);
        break;
    case TINYUSB_EVENT_DETACHED:
        __atomic_store_n(&s_usb_mounted, false, __ATOMIC_RELEASE);
        s_usb_suspended = false;
        usb_device.dev_state = USBD_STATE_DEFAULT;
        verikey_ctaphid_on_unmount();
        verikey_ccid_on_unmount();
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
    if (!s_usb_mounted) {
        return;
    }
    USBD_CTAPHID_ServiceReceive();
    USBD_CCID_ServiceReceive();
}

esp_err_t verikey_usb_init(void)
{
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

    ESP_LOGI(TAG, "USB Composite ready (VID:PID=%04X:%04X, serial=%s, 4 IN / 3 OUT EPs)",
             CONFIG_VERIKEY_USB_VID, CONFIG_VERIKEY_USB_PID, s_serial_str);
    return ESP_OK;
}

bool verikey_usb_is_mounted(void)
{
    return s_usb_mounted;
}

bool verikey_usb_is_suspended(void)
{
    return s_usb_suspended;
}
