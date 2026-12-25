#ifndef VK_USB_DESC_SHARED_H
#define VK_USB_DESC_SHARED_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "vk_usb_core.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * VeriKey Shared USB Composite Descriptor Tables (Pure C, Zero SDK Includes)
 *
 * Single source of truth for VID/PID defaults, bcdUSB/bcdDevice, FIDO2 CTAPHID
 * 64-byte Report Descriptor, 54-byte CCID Smart Card Class Descriptor, 57-byte
 * USB 2.1 BOS Descriptor (WebUSB + MS OS 2.0), and 178-byte MS OS 2.0 WinUSB
 * Descriptor Set scoped strictly to Interface 2.
 */

#define VK_USB_DEFAULT_VID          0x20A0u
#define VK_USB_DEFAULT_PID          0x42D4u
#define VK_USB_BCD_USB              0x0210u /* USB 2.10 required for BOS */
#define VK_USB_BCD_DEVICE           0x0101u /* Synced with CANOKEY_USB_BCD_DEVICE */

#define VK_USB_U16_LE(x)            (uint8_t)((x) & 0xFFu), (uint8_t)(((x) >> 8) & 0xFFu)

#define VK_CTAPHID_REPORT_DESC_LEN  34u
#define VK_CCID_CLASS_DESC_LEN      54u
#define VK_BOS_DESC_TOTAL_LEN       57u
#define VK_MS_OS_20_DESC_TOTAL_LEN  178u
#define VK_WEBUSB_URL_MAX_LEN       128u

/* 64-byte raw FIDO2/U2F CTAPHID HID Report Descriptor (no Report ID) */
static const uint8_t VK_DESC_CTAPHID_REPORT[VK_CTAPHID_REPORT_DESC_LEN] = {
    0x06, 0xD0, 0xF1, /* Usage Page (FIDO Alliance 0xF1D0) */
    0x09, 0x01,       /* Usage (U2F HID Authenticator Device) */
    0xA1, 0x01,       /* Collection (Application) */
    0x09, 0x20,       /*   Usage (Input Report Data) */
    0x15, 0x00,       /*   Logical Minimum (0) */
    0x26, 0xFF, 0x00, /*   Logical Maximum (255) */
    0x75, 0x08,       /*   Report Size (8) */
    0x95, 0x40,       /*   Report Count (64) */
    0x81, 0x02,       /*   Input (Data, Var, Abs) */
    0x09, 0x21,       /*   Usage (Output Report Data) */
    0x15, 0x00,       /*   Logical Minimum (0) */
    0x26, 0xFF, 0x00, /*   Logical Maximum (255) */
    0x75, 0x08,       /*   Report Size (8) */
    0x95, 0x40,       /*   Report Count (64) */
    0x91, 0x02,       /*   Output (Data, Var, Abs) */
    0xC0              /* End Collection */
};

/* 54-byte CCID Smart Card Class Descriptor (0x21)
 * dwFeatures = 0x000200FE (Auto voltage/ATR/PPS + Short APDU exchange) */
static const uint8_t VK_DESC_CCID_CLASS[VK_CCID_CLASS_DESC_LEN] = {
    VK_CCID_CLASS_DESC_LEN, 0x21,
    0x10, 0x01,             /* bcdCCID = 1.10 */
    0x00,                   /* bMaxSlotIndex = 0 (1 slot) */
    0x07,                   /* bVoltageSupport = 5V | 3V | 1.8V */
    0x02, 0x00, 0x00, 0x00, /* dwProtocols = T=1 */
    0xA0, 0x0F, 0x00, 0x00, /* dwDefaultClock = 4000 kHz */
    0xA0, 0x0F, 0x00, 0x00, /* dwMaximumClock = 4000 kHz */
    0x00,                   /* bNumClockSupported = 0 */
    0x00, 0xB0, 0x04, 0x00, /* dwDataRate = 307200 bps */
    0x00, 0xB0, 0x04, 0x00, /* dwMaxDataRate = 307200 bps */
    0x00,                   /* bNumDataRatesSupported = 0 */
    0xFE, 0x00, 0x00, 0x00, /* dwMaxIFSD = 254 */
    0x00, 0x00, 0x00, 0x00, /* dwSynchProtocols = 0 */
    0x00, 0x00, 0x00, 0x00, /* dwMechanical = 0 */
    0xFE, 0x00, 0x02, 0x00, /* dwFeatures = 0x000200FE */
    0x0F, 0x01, 0x00, 0x00, /* dwMaxCCIDMessageLength = 271 */
    0xFF,                   /* bClassGetResponse = echo */
    0xFF,                   /* bClassEnvelope = echo */
    0x00, 0x00,             /* wLcdLayout = none */
    0x00,                   /* bPINSupport = none */
    0x01,                   /* bMaxCCIDBusySlots = 1 */
};

/* 57-byte USB 2.1 BOS Descriptor: WebUSB (0x21) + Microsoft OS 2.0 (0x22) */
static const uint8_t VK_DESC_BOS[VK_BOS_DESC_TOTAL_LEN] = {
    /* BOS Header (5 bytes): bDescriptorType = 0x0F, bNumDeviceCaps = 2 */
    5, 0x0F, VK_USB_U16_LE(VK_BOS_DESC_TOTAL_LEN), 2,

    /* Capability 1: WebUSB Platform Descriptor (24 bytes)
     * UUID: {3408b638-09a9-47a0-8bfd-a0768815b665} */
    24, 0x10, 0x05, 0,
    0x38, 0xB6, 0x08, 0x34, 0xA9, 0x09, 0xA0, 0x47,
    0x8B, 0xFD, 0xA0, 0x76, 0x88, 0x15, 0xB6, 0x65,
    0x00, 0x01,               /* bcdVersion = 1.00 */
    VK_VENDOR_CODE_WEBUSB,    /* bVendorCode = 0x21 */
    1,                        /* iLandingPage = 1 */

    /* Capability 2: Microsoft OS 2.0 Platform Descriptor (28 bytes)
     * UUID: {D8DD60DF-4589-4CC7-9CD2-659D9E648A9F} */
    28, 0x10, 0x05, 0,
    0xDF, 0x60, 0xDD, 0xD8, 0x89, 0x45, 0xC7, 0x4C,
    0x9C, 0xD2, 0x65, 0x9D, 0x9E, 0x64, 0x8A, 0x9F,
    0x00, 0x00, 0x03, 0x06,   /* dwWindowsVersion = 0x06030000 (Win 8.1+) */
    VK_USB_U16_LE(VK_MS_OS_20_DESC_TOTAL_LEN),
    VK_VENDOR_CODE_MSOS20,    /* bMS_VendorCode = 0x22 */
    0x00,                     /* bAltEnumCode = 0 */
};

/* 178-byte Microsoft OS 2.0 Descriptor Set — strictly scoped to Interface 2
 * DeviceInterfaceGUID: {7D4F9A21-3C8E-4B15-9E62-8A1C5F40D3E7} */
static const uint8_t VK_DESC_MS_OS_20[VK_MS_OS_20_DESC_TOTAL_LEN] = {
    /* Set Header Descriptor (10 bytes) */
    VK_USB_U16_LE(10), VK_USB_U16_LE(0x0000),
    0x00, 0x00, 0x03, 0x06,
    VK_USB_U16_LE(VK_MS_OS_20_DESC_TOTAL_LEN),

    /* Configuration Subset Header (8 bytes) */
    VK_USB_U16_LE(8), VK_USB_U16_LE(0x0001),
    0, 0,
    VK_USB_U16_LE(VK_MS_OS_20_DESC_TOTAL_LEN - 10),

    /* Function Subset Header (8 bytes) — Interface 2 (WebUSB) */
    VK_USB_U16_LE(8), VK_USB_U16_LE(0x0002),
    VK_ITF_WEBUSB, 0,
    VK_USB_U16_LE(VK_MS_OS_20_DESC_TOTAL_LEN - 18),

    /* Compatible ID Descriptor (20 bytes): WINUSB */
    VK_USB_U16_LE(20), VK_USB_U16_LE(0x0003),
    'W', 'I', 'N', 'U', 'S', 'B', 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,

    /* Registry Property Descriptor (132 bytes): DeviceInterfaceGUIDs (REG_MULTI_SZ) */
    VK_USB_U16_LE(132), VK_USB_U16_LE(0x0004),
    VK_USB_U16_LE(7),
    VK_USB_U16_LE(42),
    'D', 0, 'e', 0, 'v', 0, 'i', 0, 'c', 0, 'e', 0, 'I', 0, 'n', 0,
    't', 0, 'e', 0, 'r', 0, 'f', 0, 'a', 0, 'c', 0, 'e', 0, 'G', 0,
    'U', 0, 'I', 0, 'D', 0, 's', 0, 0, 0,
    VK_USB_U16_LE(80),
    '{', 0, '7', 0, 'D', 0, '4', 0, 'F', 0, '9', 0, 'A', 0, '2', 0,
    '1', 0, '-', 0, '3', 0, 'C', 0, '8', 0, 'E', 0, '-', 0, '4', 0,
    'B', 0, '1', 0, '5', 0, '-', 0, '9', 0, 'E', 0, '6', 0, '2', 0,
    '-', 0, '8', 0, 'A', 0, '1', 0, 'C', 0, '5', 0, 'F', 0, '4', 0,
    '0', 0, 'D', 0, '3', 0, 'E', 0, '7', 0, '}', 0, 0, 0, 0, 0,
};

_Static_assert(sizeof(VK_DESC_CTAPHID_REPORT) == VK_CTAPHID_REPORT_DESC_LEN,
               "CTAPHID report descriptor length mismatch");
_Static_assert(sizeof(VK_DESC_CCID_CLASS) == VK_CCID_CLASS_DESC_LEN,
               "CCID class descriptor length mismatch");
_Static_assert(sizeof(VK_DESC_BOS) == VK_BOS_DESC_TOTAL_LEN,
               "BOS descriptor must be exactly 57 bytes");
_Static_assert(sizeof(VK_DESC_MS_OS_20) == VK_MS_OS_20_DESC_TOTAL_LEN,
               "MS OS 2.0 descriptor set must be exactly 178 bytes");

/**
 * Build a WebUSB Landing Page URL descriptor (type 0x03) from a URL string.
 * Strips optional "https://" (scheme 1) or "http://" (scheme 0).
 */
static inline uint16_t vk_usb_build_landing_url_desc(const char *raw_url,
                                                     uint8_t *out_buf,
                                                     size_t out_cap)
{
    if (out_buf == NULL || out_cap < 4u) {
        return 0u;
    }
    const char *raw = raw_url;
    uint8_t scheme = 0x01u; /* https:// */

    if (raw != NULL) {
        if (strncmp(raw, "https://", 8) == 0) {
            scheme = 0x01u;
            raw += 8;
        } else if (strncmp(raw, "http://", 7) == 0) {
            scheme = 0x00u;
            raw += 7;
        }
    }
    if (raw == NULL || raw[0] == '\0') {
        scheme = 0x01u;
        raw = "verikey.datnd.io.vn";
    }

    size_t max_url = out_cap - 3u;
    if (max_url > VK_WEBUSB_URL_MAX_LEN) {
        max_url = VK_WEBUSB_URL_MAX_LEN;
    }
    size_t url_len = strlen(raw);
    if (url_len > max_url) {
        url_len = max_url;
    }

    uint16_t total = (uint16_t)(3u + url_len);
    out_buf[0] = (uint8_t)total;
    out_buf[1] = 0x03u; /* WEBUSB_URL descriptor type */
    out_buf[2] = scheme;
    memcpy(out_buf + 3u, raw, url_len);
    return total;
}

#ifdef __cplusplus
}
#endif

#endif /* VK_USB_DESC_SHARED_H */
