/*
 * VeriKey STM32U585 Zephyr usbd (USB_DEVICE_STACK_NEXT) Composite Adapter
 *
 * - Consumes shared descriptors from firmware/core/usb/usb_desc_shared.h and
 *   delegates protocol state machines to usb_proto_{ctaphid,ccid,webusb,ota}.c.
 * - Registers 3 interfaces in exact deterministic order matching ESP32-S3:
 *     ITF 0: CTAPHID (zephyr,hid-device "hid_0", 64B IN/OUT, 5 ms poll)
 *     ITF 1: Custom USBD_DEFINE_CLASS CCID 0x0B (Bulk OUT/IN 64B + Int IN 8B)
 *     ITF 2: Custom USBD_DEFINE_CLASS WebUSB 0xFF (0 EPs, EP0 control only)
 * - Registers BOS WebUSB (0x21) + MS OS 2.0 WinUSB (0x22, scoped to ITF 2)
 *   via USBD_DESC_BOS_VREQ_DEFINE + usbd_add_descriptor().
 * - Lock-free ISR/USB-thread safe reset & unmount handoff (zero k_mutex_lock
 *   in USB callbacks); all UDC buffers allocated via usbd_ep_buf_alloc() in
 *   DMA-accessible STM32U5 SRAM0.
 * - Sizes s_ota_info_buf to VK_OTA_INFO_V2_LEN (76 bytes) with _Static_assert.
 */

#include "usbd_verikey.h"
#include "usb_desc_shared.h"
#include "vk_core.h"
#include "vk_hal_ota.h"
#include "vk_hal_platform.h"
#include "vk_usb_core.h"

#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/usb/udc.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net_buf.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>
#include <zephyr/usb/bos.h>
#include <zephyr/usb/msos_desc.h>
#include <zephyr/usb/usbd.h>
#include <zephyr/usb/class/usbd_hid.h>

#include <ccid.h>
#include <ctaphid.h>
#include <usb_device.h>
#include <usbd_ccid.h>
#include <usbd_ctaphid.h>

LOG_MODULE_REGISTER(vk_usbd, LOG_LEVEL_INF);

/* Satisfy canokey-core's extern USBD_HandleTypeDef usb_device */
USBD_HandleTypeDef usb_device;

static volatile bool s_usb_mounted = false;
static volatile bool s_usb_suspended = false;

/* ========================================================================
 * USB Device Context, Standard Strings & BOS (WebUSB + MS OS 2.0)
 * ======================================================================== */

USBD_DEVICE_DEFINE(verikey_usbd,
                   DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)),
                   CONFIG_VERIKEY_USB_VID,
                   CONFIG_VERIKEY_USB_PID);

USBD_DESC_LANG_DEFINE(verikey_lang);
USBD_DESC_MANUFACTURER_DEFINE(verikey_mfr, CONFIG_VERIKEY_USB_MANUFACTURER);
USBD_DESC_PRODUCT_DEFINE(verikey_prod, CONFIG_VERIKEY_USB_PRODUCT);
USBD_DESC_SERIAL_NUMBER_DEFINE(verikey_sn);
USBD_DESC_CONFIG_DEFINE(verikey_cfg_str, "VeriKey Composite");

/* Interface strings for custom CCID & WebUSB classes (HID uses DTS label) */
USBD_DESC_STRING_DEFINE(verikey_ccid_str, "VeriKey CCID", USBD_DUT_STRING_INTERFACE);
USBD_DESC_STRING_DEFINE(verikey_webusb_str, "VeriKey WebUSB", USBD_DUT_STRING_INTERFACE);

/* Bus-powered (0x80 via USB_SCD_RESERVED), 100 mA (50 * 2 mA) */
USBD_CONFIGURATION_DEFINE(verikey_fs_cfg, 0, 50, &verikey_cfg_str);

/* Dynamic WebUSB Landing Page URL descriptor built from Kconfig */
static uint8_t s_desc_webusb_url[3u + VK_WEBUSB_URL_MAX_LEN];
static uint16_t s_desc_webusb_url_len = 0u;

/* BOS Capability 1: WebUSB Platform Capability Descriptor (24 bytes) */
struct vk_bos_webusb_desc {
    struct usb_bos_platform_descriptor platform;
    struct usb_bos_capability_webusb cap;
} __packed;

static const struct vk_bos_webusb_desc s_bos_cap_webusb = {
    .platform = {
        .bLength = sizeof(struct vk_bos_webusb_desc),
        .bDescriptorType = USB_DESC_DEVICE_CAPABILITY,
        .bDevCapabilityType = USB_BOS_CAPABILITY_PLATFORM,
        .bReserved = 0u,
        /* UUID {3408b638-09a9-47a0-8bfd-a0768815b665} */
        .PlatformCapabilityUUID = {
            0x38, 0xB6, 0x08, 0x34,
            0xA9, 0x09,
            0xA0, 0x47,
            0x8B, 0xFD,
            0xA0, 0x76, 0x88, 0x15, 0xB6, 0x65,
        },
    },
    .cap = {
        .bcdVersion = sys_cpu_to_le16(0x0100u),
        .bVendorCode = VK_VENDOR_CODE_WEBUSB,
        .iLandingPage = 1u,
    },
};

static int bos_webusb_to_host_cb(const struct usbd_context *const ctx,
                                 const struct usb_setup_packet *const setup,
                                 struct net_buf *const buf)
{
    ARG_UNUSED(ctx);
    if (buf != NULL &&
        setup->wIndex == 0x0002u &&
        USB_GET_DESCRIPTOR_INDEX(setup->wValue) == 1u &&
        s_desc_webusb_url_len >= 3u &&
        s_desc_webusb_url_len <= sizeof(s_desc_webusb_url)) {
        size_t n = MIN(net_buf_tailroom(buf), (size_t)s_desc_webusb_url_len);
        net_buf_add_mem(buf, s_desc_webusb_url, n);
        return 0;
    }
    return -ENOTSUP;
}

USBD_DESC_BOS_VREQ_DEFINE(verikey_bos_webusb,
                          sizeof(s_bos_cap_webusb),
                          &s_bos_cap_webusb,
                          VK_VENDOR_CODE_WEBUSB,
                          bos_webusb_to_host_cb,
                          NULL);

/* BOS Capability 2: Microsoft OS 2.0 Platform Capability Descriptor (28 bytes) */
struct vk_bos_msos20_desc {
    struct usb_bos_platform_descriptor platform;
    struct usb_bos_capability_msos cap;
} __packed;

static const struct vk_bos_msos20_desc s_bos_cap_msos20 = {
    .platform = {
        .bLength = sizeof(struct vk_bos_msos20_desc),
        .bDescriptorType = USB_DESC_DEVICE_CAPABILITY,
        .bDevCapabilityType = USB_BOS_CAPABILITY_PLATFORM,
        .bReserved = 0u,
        /* UUID {D8DD60DF-4589-4CC7-9CD2-659D9E648A9F} */
        .PlatformCapabilityUUID = {
            0xDF, 0x60, 0xDD, 0xD8,
            0x89, 0x45,
            0xC7, 0x4C,
            0x9C, 0xD2,
            0x65, 0x9D, 0x9E, 0x64, 0x8A, 0x9F,
        },
    },
    .cap = {
        .dwWindowsVersion = sys_cpu_to_le32(0x06030000UL),
        .wMSOSDescriptorSetTotalLength = sys_cpu_to_le16(VK_MS_OS_20_DESC_TOTAL_LEN),
        .bMS_VendorCode = VK_VENDOR_CODE_MSOS20,
        .bAltEnumCode = 0x00u,
    },
};

static int bos_msos20_to_host_cb(const struct usbd_context *const ctx,
                                 const struct usb_setup_packet *const setup,
                                 struct net_buf *const buf)
{
    ARG_UNUSED(ctx);
    if (buf != NULL &&
        setup->bRequest == VK_VENDOR_CODE_MSOS20 &&
        setup->wIndex == MS_OS_20_DESCRIPTOR_INDEX) {
        size_t n = MIN(net_buf_tailroom(buf), sizeof(VK_DESC_MS_OS_20));
        net_buf_add_mem(buf, VK_DESC_MS_OS_20, n);
        return 0;
    }
    return -ENOTSUP;
}

USBD_DESC_BOS_VREQ_DEFINE(verikey_bos_msos20,
                          sizeof(s_bos_cap_msos20),
                          &s_bos_cap_msos20,
                          VK_VENDOR_CODE_MSOS20,
                          bos_msos20_to_host_cb,
                          NULL);

/* ========================================================================
 * Interface 0: FIDO2 CTAPHID (Zephyr HID Device Class)
 * ======================================================================== */

static const struct device *s_hid_dev = NULL;
static volatile bool s_hid_ready = false;
static volatile bool s_hid_tx_busy = false;
static uint8_t s_hid_tx_buf[64] __aligned(4);
static uint8_t s_hid_vendor_reply_buf[64] __aligned(4);
static K_SEM_DEFINE(s_hid_tx_done_sem, 0, 1);

static bool usbd_ctaphid_tx_submit(const uint8_t frame[64])
{
    if (s_hid_dev == NULL || !vk_atomic_load_bool(&s_hid_ready) || !vk_usb_is_mounted()) {
        return false;
    }
    if (__atomic_exchange_n(&s_hid_tx_busy, true, __ATOMIC_ACQ_REL)) {
        return false;
    }
    k_sem_reset(&s_hid_tx_done_sem);
    memcpy(s_hid_tx_buf, frame, 64u);

    int rc = hid_device_submit_report(s_hid_dev, sizeof(s_hid_tx_buf), s_hid_tx_buf);
    if (rc != 0) {
        vk_atomic_store_bool(&s_hid_tx_busy, false);
        k_sem_give(&s_hid_tx_done_sem);
        return false;
    }
    return true;
}

static bool usbd_ctaphid_tx_is_idle(void)
{
    return !vk_atomic_load_bool(&s_hid_tx_busy);
}

static bool usbd_ctaphid_tx_wait_idle(uint32_t timeout_ms)
{
    const uint64_t deadline_us = vk_time_us() + ((uint64_t)timeout_ms * 1000ULL);
    while (vk_atomic_load_bool(&s_hid_tx_busy)) {
        uint64_t now = vk_time_us();
        if (now >= deadline_us) {
            return false;
        }
        uint32_t rem_ms = (uint32_t)(((deadline_us - now) + 999ULL) / 1000ULL);
        (void)k_sem_take(&s_hid_tx_done_sem, K_MSEC(rem_ms > 0u ? rem_ms : 1u));
    }
    return true;
}

static void ctaphid_iface_ready_cb(const struct device *dev, const bool ready)
{
    ARG_UNUSED(dev);
    vk_atomic_store_bool(&s_hid_ready, ready);
    if (!ready) {
        vk_atomic_store_bool(&s_hid_tx_busy, false);
        k_sem_give(&s_hid_tx_done_sem);
    }
}

static void ctaphid_handle_rx_frame(const struct device *dev, uint16_t len, const uint8_t *buf)
{
    if (buf == NULL || len != 64u) {
        return;
    }
    uint8_t reply[64] = {0};
    if (vk_ctaphid_proto_on_rx_frame(buf, reply)) {
        if (vk_atomic_load_bool(&s_hid_ready) &&
            !__atomic_exchange_n(&s_hid_tx_busy, true, __ATOMIC_ACQ_REL)) {
            memcpy(s_hid_vendor_reply_buf, reply, sizeof(s_hid_vendor_reply_buf));
            if (hid_device_submit_report(dev, sizeof(s_hid_vendor_reply_buf),
                                         s_hid_vendor_reply_buf) != 0) {
                vk_atomic_store_bool(&s_hid_tx_busy, false);
                k_sem_give(&s_hid_tx_done_sem);
                LOG_WRN("CTAPHID vendor 0xC0 reply submit failed");
            }
        } else {
            LOG_WRN("CTAPHID vendor 0xC0 reply dropped (HID TX busy/not ready)");
        }
    }
}

static void ctaphid_output_report_cb(const struct device *dev,
                                     const uint16_t len,
                                     const uint8_t *const buf)
{
    ctaphid_handle_rx_frame(dev, len, buf);
}

static int ctaphid_set_report_cb(const struct device *dev,
                                 const uint8_t type,
                                 const uint8_t id,
                                 const uint16_t len,
                                 const uint8_t *const buf)
{
    ARG_UNUSED(id);
    if (type != HID_REPORT_TYPE_OUTPUT || len != 64u) {
        return -ENOTSUP;
    }
    ctaphid_handle_rx_frame(dev, len, buf);
    return 0;
}

static int ctaphid_get_report_cb(const struct device *dev,
                                 const uint8_t type,
                                 const uint8_t id,
                                 const uint16_t len,
                                 uint8_t *const buf)
{
    ARG_UNUSED(dev);
    ARG_UNUSED(type);
    ARG_UNUSED(id);
    ARG_UNUSED(len);
    ARG_UNUSED(buf);
    return -ENOTSUP;
}

static void ctaphid_input_report_done_cb(const struct device *dev,
                                         const uint8_t *const report)
{
    ARG_UNUSED(dev);
    ARG_UNUSED(report);
    vk_atomic_store_bool(&s_hid_tx_busy, false);
    k_sem_give(&s_hid_tx_done_sem);
}

static const struct hid_device_ops s_ctaphid_ops = {
    .iface_ready       = ctaphid_iface_ready_cb,
    .get_report        = ctaphid_get_report_cb,
    .set_report        = ctaphid_set_report_cb,
    .output_report     = ctaphid_output_report_cb,
    .input_report_done = ctaphid_input_report_done_cb,
};

/* ========================================================================
 * Interface 1: Custom CCID Smart Card Class (0x0B, Bulk OUT/IN + Int IN)
 * ======================================================================== */

#define VK_CCID_EP_MPS  64u

struct vk_ccid_func_desc {
    struct usb_if_descriptor if0;
    uint8_t                  ccid_class[VK_CCID_CLASS_DESC_LEN];
    struct usb_ep_descriptor ep_out;
    struct usb_ep_descriptor ep_in;
    struct usb_ep_descriptor ep_int_in;
    struct usb_desc_header   nil_desc;
} __packed;

static struct vk_ccid_func_desc s_ccid_desc = {
    .if0 = {
        .bLength            = sizeof(struct usb_if_descriptor),
        .bDescriptorType    = USB_DESC_INTERFACE,
        .bInterfaceNumber   = VK_ITF_CCID,
        .bAlternateSetting  = 0u,
        .bNumEndpoints      = 3u,
        .bInterfaceClass    = 0x0Bu, /* Smart Card CCID */
        .bInterfaceSubClass = 0x00u,
        .bInterfaceProtocol = 0x00u,
        .iInterface         = 0u,    /* Populated in ccid_class_init() */
    },
    .ccid_class = {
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
    },
    .ep_out = {
        .bLength          = sizeof(struct usb_ep_descriptor),
        .bDescriptorType  = USB_DESC_ENDPOINT,
        .bEndpointAddress = VK_EP_CCID_OUT,
        .bmAttributes     = USB_EP_TYPE_BULK,
        .wMaxPacketSize   = sys_cpu_to_le16(VK_CCID_EP_MPS),
        .bInterval        = 0u,
    },
    .ep_in = {
        .bLength          = sizeof(struct usb_ep_descriptor),
        .bDescriptorType  = USB_DESC_ENDPOINT,
        .bEndpointAddress = VK_EP_CCID_IN,
        .bmAttributes     = USB_EP_TYPE_BULK,
        .wMaxPacketSize   = sys_cpu_to_le16(VK_CCID_EP_MPS),
        .bInterval        = 0u,
    },
    .ep_int_in = {
        .bLength          = sizeof(struct usb_ep_descriptor),
        .bDescriptorType  = USB_DESC_ENDPOINT,
        .bEndpointAddress = VK_EP_CCID_INT_IN,
        .bmAttributes     = USB_EP_TYPE_INTERRUPT,
        .wMaxPacketSize   = sys_cpu_to_le16(8u),
        .bInterval        = 32u,
    },
    .nil_desc = {
        .bLength         = 0u,
        .bDescriptorType = 0u,
    },
};

static const struct usb_desc_header *s_ccid_fs_desc[] = {
    (struct usb_desc_header *)&s_ccid_desc.if0,
    (struct usb_desc_header *)&s_ccid_desc.ccid_class[0],
    (struct usb_desc_header *)&s_ccid_desc.ep_out,
    (struct usb_desc_header *)&s_ccid_desc.ep_in,
    (struct usb_desc_header *)&s_ccid_desc.ep_int_in,
    (struct usb_desc_header *)&s_ccid_desc.nil_desc,
};

typedef struct {
    struct usbd_class_data *c_data;
    volatile bool           enabled;
    volatile bool           rx_armed;
    volatile uint32_t       in_state;
} vk_ccid_ctx_t;

static vk_ccid_ctx_t s_ccid_ctx = {
    .c_data   = NULL,
    .enabled  = false,
    .rx_armed = false,
    .in_state = CCID_STATE_IDLE,
};

static void ccid_complete_in_state(uint32_t state)
{
    if (state == CCID_STATE_DATA_IN_AUXILIARY) {
        CCID_AuxInFinished();
    } else if (state != CCID_STATE_IDLE) {
        CCID_InFinished(state == CCID_STATE_DATA_IN_TIME_EXTENSION);
    }
    vk_atomic_store_u32(&s_ccid_ctx.in_state, CCID_STATE_IDLE);
}

static void ccid_arm_bulk_out(void)
{
    if (!vk_atomic_load_bool(&s_ccid_ctx.enabled) || s_ccid_ctx.c_data == NULL) {
        return;
    }
    if (__atomic_exchange_n(&s_ccid_ctx.rx_armed, true, __ATOMIC_ACQ_REL)) {
        return;
    }

    struct net_buf *buf = usbd_ep_buf_alloc(s_ccid_ctx.c_data,
                                            s_ccid_desc.ep_out.bEndpointAddress,
                                            VK_CCID_EP_MPS);
    if (buf == NULL) {
        vk_atomic_store_bool(&s_ccid_ctx.rx_armed, false);
        LOG_WRN("CCID Bulk-OUT buffer alloc failed");
        return;
    }

    int rc = usbd_ep_enqueue(s_ccid_ctx.c_data, buf);
    if (rc != 0) {
        net_buf_unref(buf);
        vk_atomic_store_bool(&s_ccid_ctx.rx_armed, false);
        LOG_WRN("CCID Bulk-OUT enqueue failed: %d", rc);
    }
}

static bool usbd_ccid_tx_submit(const uint8_t *buf, uint16_t len, uint8_t kind)
{
    if (!vk_atomic_load_bool(&s_ccid_ctx.enabled) ||
        !vk_usb_is_mounted() ||
        s_ccid_ctx.c_data == NULL ||
        len > (CCID_CMD_HEADER_SIZE + ABDATA_SIZE)) {
        return false;
    }

    uint32_t next = kind ? (uint32_t)(CCID_STATE_DATA_IN_TIME_EXTENSION + kind - 1u)
                         : ((len > 0u && (len % VK_CCID_EP_MPS) == 0u)
                                ? (uint32_t)CCID_STATE_DATA_IN_WITH_ZLP
                                : (uint32_t)CCID_STATE_DATA_IN);

    if (!vk_atomic_cas_u32(&s_ccid_ctx.in_state, CCID_STATE_IDLE, next)) {
        return false;
    }

    struct net_buf *nbuf = usbd_ep_buf_alloc(s_ccid_ctx.c_data,
                                             s_ccid_desc.ep_in.bEndpointAddress,
                                             len);
    if (nbuf == NULL) {
        vk_atomic_store_u32(&s_ccid_ctx.in_state, CCID_STATE_IDLE);
        return false;
    }
    if (len > 0u) {
        net_buf_add_mem(nbuf, buf, len);
    }

    int rc = usbd_ep_enqueue(s_ccid_ctx.c_data, nbuf);
    if (rc != 0) {
        net_buf_unref(nbuf);
        vk_atomic_store_u32(&s_ccid_ctx.in_state, CCID_STATE_IDLE);
        return false;
    }
    return true;
}

static bool usbd_ccid_tx_is_idle(void)
{
    return vk_atomic_load_u32(&s_ccid_ctx.in_state) == CCID_STATE_IDLE;
}

static void usbd_ccid_rearm_rx(void)
{
    ccid_arm_bulk_out();
}

static int ccid_class_init(struct usbd_class_data *const c_data)
{
    s_ccid_ctx.c_data = c_data;
    s_ccid_desc.if0.iInterface = usbd_str_desc_get_idx(&verikey_ccid_str);
    return 0;
}

static void *ccid_class_get_desc(struct usbd_class_data *const c_data,
                                 const enum usbd_speed speed)
{
    ARG_UNUSED(c_data);
    ARG_UNUSED(speed);
    return s_ccid_fs_desc;
}

static void ccid_class_enable(struct usbd_class_data *const c_data)
{
    s_ccid_ctx.c_data = c_data;
    vk_atomic_store_bool(&s_ccid_ctx.enabled, true);
    vk_atomic_store_bool(&s_ccid_ctx.rx_armed, false);
    vk_atomic_store_u32(&s_ccid_ctx.in_state, CCID_STATE_IDLE);

    /* Defer CCID_Init() and Bulk-OUT arming to canokey_thread via s_open_pending */
    vk_ccid_proto_on_open();

    /* Notify host that smart card slot 0 is present (RDR_to_PC_NotifySlotChange) */
    struct net_buf *int_buf = usbd_ep_buf_alloc(c_data,
                                                s_ccid_desc.ep_int_in.bEndpointAddress,
                                                2u);
    if (int_buf != NULL) {
        static const uint8_t slot_present[2] = { 0x50u, 0x03u };
        net_buf_add_mem(int_buf, slot_present, sizeof(slot_present));
        if (usbd_ep_enqueue(c_data, int_buf) != 0) {
            net_buf_unref(int_buf);
        }
    }

    LOG_INF("CCID interface %u enabled (OUT=0x%02X IN=0x%02X INT=0x%02X)",
            s_ccid_desc.if0.bInterfaceNumber,
            s_ccid_desc.ep_out.bEndpointAddress,
            s_ccid_desc.ep_in.bEndpointAddress,
            s_ccid_desc.ep_int_in.bEndpointAddress);
}

static void ccid_class_disable(struct usbd_class_data *const c_data)
{
    ARG_UNUSED(c_data);
    /* Lock-free ISR/USB-thread safe disable: never take mutexes here */
    vk_atomic_store_bool(&s_ccid_ctx.enabled, false);
    vk_atomic_store_bool(&s_ccid_ctx.rx_armed, false);
    vk_atomic_store_u32(&s_ccid_ctx.in_state, CCID_STATE_IDLE);
    vk_ccid_proto_on_unmount_isr();
}

static int ccid_class_control_to_dev(struct usbd_class_data *const c_data,
                                     const struct usb_setup_packet *const setup,
                                     const struct net_buf *const buf)
{
    ARG_UNUSED(c_data);
    ARG_UNUSED(buf);
    if (setup->RequestType.type == USB_REQTYPE_TYPE_CLASS && setup->bRequest == 0x01u) {
        return 0; /* CCID ABORT */
    }
    errno = -ENOTSUP;
    return 0;
}

static int ccid_class_control_to_host(struct usbd_class_data *const c_data,
                                      const struct usb_setup_packet *const setup,
                                      struct net_buf *const buf)
{
    ARG_UNUSED(c_data);
    if (buf != NULL &&
        setup->RequestType.type == USB_REQTYPE_TYPE_CLASS &&
        (setup->bRequest == 0x02u || setup->bRequest == 0x03u)) {
        const uint32_t clock_khz_le = sys_cpu_to_le32(4000u);
        size_t n = MIN(net_buf_tailroom(buf), sizeof(clock_khz_le));
        net_buf_add_mem(buf, &clock_khz_le, n);
        return 0;
    }
    errno = -ENOTSUP;
    return 0;
}

static int ccid_class_request(struct usbd_class_data *const c_data,
                              struct net_buf *buf, int err)
{
    struct udc_buf_info *bi = udc_get_buf_info(buf);
    const uint8_t ep = bi->ep;

    if (ep == s_ccid_desc.ep_out.bEndpointAddress) {
        vk_atomic_store_bool(&s_ccid_ctx.rx_armed, false);
        bool rearm = false;
        if (err == 0 && vk_atomic_load_bool(&s_ccid_ctx.enabled)) {
            rearm = vk_ccid_proto_on_rx_packet(buf->data, (uint8_t)MIN(buf->len, 255u));
        }
        net_buf_unref(buf);
        if (rearm && vk_atomic_load_bool(&s_ccid_ctx.enabled)) {
            ccid_arm_bulk_out();
        }
        return 0;
    }

    if (ep == s_ccid_desc.ep_in.bEndpointAddress) {
        net_buf_unref(buf);
        uint32_t state = vk_atomic_load_u32(&s_ccid_ctx.in_state);
        if (err == 0 &&
            state == CCID_STATE_DATA_IN_WITH_ZLP &&
            vk_atomic_load_bool(&s_ccid_ctx.enabled)) {
            vk_atomic_store_u32(&s_ccid_ctx.in_state, CCID_STATE_DATA_IN);
            struct net_buf *zlp = usbd_ep_buf_alloc(c_data, ep, 0u);
            if (zlp != NULL) {
                udc_ep_buf_set_zlp(zlp);
                if (usbd_ep_enqueue(c_data, zlp) == 0) {
                    return 0;
                }
                net_buf_unref(zlp);
            }
            ccid_complete_in_state(CCID_STATE_DATA_IN);
        } else {
            ccid_complete_in_state(state);
        }
        return 0;
    }

    /* Interrupt IN completion or unknown EP */
    net_buf_unref(buf);
    return 0;
}

static const struct usbd_class_api s_ccid_api = {
    .init            = ccid_class_init,
    .get_desc        = ccid_class_get_desc,
    .enable          = ccid_class_enable,
    .disable         = ccid_class_disable,
    .control_to_dev  = ccid_class_control_to_dev,
    .control_to_host = ccid_class_control_to_host,
    .request         = ccid_class_request,
};

USBD_DEFINE_CLASS(vk_ccid, &s_ccid_api, &s_ccid_ctx, NULL);

/* ========================================================================
 * Interface 2: Custom EP0-Only WebUSB Class (0xFF, 0 Endpoints, 76B OTA_INFO)
 * ======================================================================== */

struct vk_webusb_func_desc {
    struct usb_if_descriptor if0;
    struct usb_desc_header   nil_desc;
} __packed;

static struct vk_webusb_func_desc s_webusb_desc = {
    .if0 = {
        .bLength            = sizeof(struct usb_if_descriptor),
        .bDescriptorType    = USB_DESC_INTERFACE,
        .bInterfaceNumber   = VK_ITF_WEBUSB,
        .bAlternateSetting  = 0u,
        .bNumEndpoints      = 0u, /* 0 dedicated endpoints — EP0 control transfers only */
        .bInterfaceClass    = USB_BCC_VENDOR,
        .bInterfaceSubClass = 0x00u,
        .bInterfaceProtocol = 0x00u,
        .iInterface         = 0u, /* Populated in webusb_class_init() */
    },
    .nil_desc = {
        .bLength         = 0u,
        .bDescriptorType = 0u,
    },
};

static const struct usb_desc_header *s_webusb_fs_desc[] = {
    (struct usb_desc_header *)&s_webusb_desc.if0,
    (struct usb_desc_header *)&s_webusb_desc.nil_desc,
};

/* Dedicated 76-byte OTA_INFO v2 staging buffer (matches Phase 3 Red-Team Fix #6) */
static uint8_t s_ota_info_buf[VK_OTA_INFO_V2_LEN] __aligned(4);
_Static_assert(sizeof(s_ota_info_buf) >= 76u,
               "s_ota_info_buf must hold full 76-byte OTA_INFO v2 payload");

static volatile bool s_webusb_enabled = false;

static int webusb_class_init(struct usbd_class_data *const c_data)
{
    ARG_UNUSED(c_data);
    s_webusb_desc.if0.iInterface = usbd_str_desc_get_idx(&verikey_webusb_str);
    return 0;
}

static void *webusb_class_get_desc(struct usbd_class_data *const c_data,
                                   const enum usbd_speed speed)
{
    ARG_UNUSED(c_data);
    ARG_UNUSED(speed);
    return s_webusb_fs_desc;
}

static void webusb_class_enable(struct usbd_class_data *const c_data)
{
    ARG_UNUSED(c_data);
    vk_atomic_store_bool(&s_webusb_enabled, true);
    LOG_INF("WebUSB vendor interface %u enabled (0 EPs, EP0 control)",
            s_webusb_desc.if0.bInterfaceNumber);
}

static void webusb_class_disable(struct usbd_class_data *const c_data)
{
    ARG_UNUSED(c_data);
    /* Lock-free ISR/USB-thread safe disable: never take mutexes here */
    vk_atomic_store_bool(&s_webusb_enabled, false);
    vk_webusb_proto_on_unmount_isr();
}

static int webusb_class_control_to_host(struct usbd_class_data *const c_data,
                                        const struct usb_setup_packet *const setup,
                                        struct net_buf *const buf)
{
    ARG_UNUSED(c_data);
    if (buf == NULL ||
        !vk_atomic_load_bool(&s_webusb_enabled) ||
        setup->RequestType.type != USB_REQTYPE_TYPE_VENDOR ||
        setup->RequestType.recipient != USB_REQTYPE_RECIPIENT_INTERFACE) {
        errno = -ENOTSUP;
        return 0;
    }

    uint8_t *proto_buf = NULL;
    uint16_t proto_len = 0u;
    vk_webusb_setup_action_t act = vk_webusb_proto_setup(setup->bRequest,
                                                         true,
                                                         setup->wValue,
                                                         setup->wLength,
                                                         &proto_buf,
                                                         &proto_len);
    if (act != VK_WEBUSB_SETUP_XFER || proto_buf == NULL) {
        errno = -ENOTSUP;
        return 0;
    }

    if (setup->bRequest == VK_WEBUSB_REQ_OTA_INFO) {
        uint16_t copy_len = (proto_len <= sizeof(s_ota_info_buf))
                                ? proto_len
                                : (uint16_t)sizeof(s_ota_info_buf);
        memcpy(s_ota_info_buf, proto_buf, copy_len);
        size_t n = MIN(net_buf_tailroom(buf), (size_t)copy_len);
        net_buf_add_mem(buf, s_ota_info_buf, n);
        return 0;
    }

    size_t n = MIN(net_buf_tailroom(buf), (size_t)proto_len);
    net_buf_add_mem(buf, proto_buf, n);
    return 0;
}

static int webusb_class_control_to_dev(struct usbd_class_data *const c_data,
                                       const struct usb_setup_packet *const setup,
                                       const struct net_buf *const buf)
{
    ARG_UNUSED(c_data);
    if (!vk_atomic_load_bool(&s_webusb_enabled) ||
        setup->RequestType.type != USB_REQTYPE_TYPE_VENDOR ||
        setup->RequestType.recipient != USB_REQTYPE_RECIPIENT_INTERFACE) {
        errno = -ENOTSUP;
        return 0;
    }

    uint8_t *proto_buf = NULL;
    uint16_t proto_len = 0u;
    vk_webusb_setup_action_t act = vk_webusb_proto_setup(setup->bRequest,
                                                         false,
                                                         setup->wValue,
                                                         setup->wLength,
                                                         &proto_buf,
                                                         &proto_len);
    if (act == VK_WEBUSB_SETUP_STALL) {
        errno = -ENOTSUP;
        return 0;
    }
    if (act == VK_WEBUSB_SETUP_STATUS) {
        return 0;
    }

    if (buf == NULL || proto_buf == NULL || buf->len != proto_len) {
        errno = -ENOTSUP;
        return 0;
    }
    memcpy(proto_buf, buf->data, proto_len);
    vk_webusb_proto_data_complete(setup->bRequest);
    return 0;
}

static const struct usbd_class_api s_webusb_api = {
    .init            = webusb_class_init,
    .get_desc        = webusb_class_get_desc,
    .enable          = webusb_class_enable,
    .disable         = webusb_class_disable,
    .control_to_dev  = webusb_class_control_to_dev,
    .control_to_host = webusb_class_control_to_host,
};

USBD_DEFINE_CLASS(vk_webusb, &s_webusb_api, NULL, NULL);

/* ========================================================================
 * USB Device Stack Lifecycle Events & Initialization
 * ======================================================================== */

static void verikey_usb_on_unmount_isr(void)
{
    /* Lock-free ISR/USB-thread safe unmount handoff — zero mutexes here */
    vk_atomic_store_bool(&s_usb_mounted, false);
    vk_atomic_store_bool(&s_usb_suspended, false);
    vk_atomic_store_bool(&s_hid_tx_busy, false);
    vk_atomic_store_u32(&s_ccid_ctx.in_state, CCID_STATE_IDLE);
    usb_device.dev_state = USBD_STATE_DEFAULT;
    vk_ctaphid_proto_on_unmount_isr();
    vk_ccid_proto_on_unmount_isr();
    vk_webusb_proto_on_unmount_isr();
    k_sem_give(&s_hid_tx_done_sem);
}

static void verikey_usbd_msg_cb(struct usbd_context *const ctx,
                                const struct usbd_msg *const msg)
{
    ARG_UNUSED(ctx);
    if (msg == NULL) {
        return;
    }

    switch (msg->type) {
    case USBD_MSG_CONFIGURATION:
        if (msg->status != 0) {
            vk_atomic_store_bool(&s_usb_suspended, false);
            usb_device.dev_state = USBD_STATE_CONFIGURED;
            vk_atomic_store_bool(&s_hid_tx_busy, false);
            vk_ctaphid_proto_on_mount();
            vk_atomic_store_bool(&s_usb_mounted, true);
            vk_ui_record_activity();
            LOG_INF("USB mounted (VID:PID=%04X:%04X, bcdUSB=0210, bcdDev=0101, cfg=%d)",
                    CONFIG_VERIKEY_USB_VID, CONFIG_VERIKEY_USB_PID, msg->status);
        } else {
            verikey_usb_on_unmount_isr();
            LOG_INF("USB unconfigured (SET_CONFIGURATION(0))");
        }
        break;

    case USBD_MSG_RESET:
    case USBD_MSG_VBUS_REMOVED:
        verikey_usb_on_unmount_isr();
        break;

    case USBD_MSG_SUSPEND:
        vk_atomic_store_bool(&s_usb_suspended, true);
        LOG_INF("USB suspended");
        break;

    case USBD_MSG_RESUME:
        vk_atomic_store_bool(&s_usb_suspended, false);
        vk_ui_record_activity();
        LOG_INF("USB resumed");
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

vk_err_t vk_stm32_usb_init(void)
{
    int rc;

    s_desc_webusb_url_len = vk_usb_build_landing_url_desc(CONFIG_VERIKEY_WEBUSB_LANDING_URL,
                                                          s_desc_webusb_url,
                                                          sizeof(s_desc_webusb_url));

    /* Initialize SDK-agnostic USB protocol cores */
    vk_ctaphid_proto_init(usbd_ctaphid_tx_submit,
                          usbd_ctaphid_tx_is_idle,
                          usbd_ctaphid_tx_wait_idle);
    vk_ccid_proto_init(usbd_ccid_tx_submit,
                       usbd_ccid_tx_is_idle,
                       usbd_ccid_rearm_rx);
    vk_webusb_proto_init();

    memset(&usb_device, 0, sizeof(usb_device));
    usb_device.dev_state = USBD_STATE_DEFAULT;

    /* Register FIDO2 CTAPHID HID device report descriptor and ops */
    s_hid_dev = DEVICE_DT_GET(DT_NODELABEL(hid_dev_0));
    if (!device_is_ready(s_hid_dev)) {
        LOG_ERR("HID device hid_dev_0 not ready");
        return VK_ERR_IO;
    }
    rc = hid_device_register(s_hid_dev,
                             VK_DESC_CTAPHID_REPORT,
                             sizeof(VK_DESC_CTAPHID_REPORT),
                             &s_ctaphid_ops);
    if (rc != 0) {
        LOG_ERR("hid_device_register failed: %d", rc);
        return VK_ERR_IO;
    }

    /* Configure device descriptor parity with ESP32-S3:
     * bcdUSB=0x0210, bcdDevice=0x0101, bDeviceClass/SubClass/Protocol=0x00 */
    rc = usbd_device_set_bcd_usb(&verikey_usbd, USBD_SPEED_FS, VK_USB_BCD_USB);
    if (rc == 0) {
        rc = usbd_device_set_bcd_device(&verikey_usbd, VK_USB_BCD_DEVICE);
    }
    if (rc == 0) {
        rc = usbd_device_set_code_triple(&verikey_usbd, USBD_SPEED_FS, 0x00u, 0x00u, 0x00u);
    }
    if (rc != 0) {
        LOG_ERR("Failed to configure USB device descriptor fields: %d", rc);
        return VK_ERR_IO;
    }

    /* Register standard string descriptors */
    rc = usbd_add_descriptor(&verikey_usbd, &verikey_lang);
    if (rc == 0) rc = usbd_add_descriptor(&verikey_usbd, &verikey_mfr);
    if (rc == 0) rc = usbd_add_descriptor(&verikey_usbd, &verikey_prod);
    if (rc == 0) rc = usbd_add_descriptor(&verikey_usbd, &verikey_sn);
    if (rc == 0) rc = usbd_add_descriptor(&verikey_usbd, &verikey_ccid_str);
    if (rc == 0) rc = usbd_add_descriptor(&verikey_usbd, &verikey_webusb_str);
    if (rc != 0) {
        LOG_ERR("Failed to add USB string descriptors: %d", rc);
        return VK_ERR_IO;
    }

    /* Register BOS WebUSB (0x21) + Microsoft OS 2.0 (0x22) platform descriptors */
    rc = usbd_add_descriptor(&verikey_usbd, &verikey_bos_webusb);
    if (rc == 0) {
        rc = usbd_add_descriptor(&verikey_usbd, &verikey_bos_msos20);
    }
    if (rc != 0) {
        LOG_ERR("Failed to add BOS WebUSB/MSOS20 descriptors: %d", rc);
        return VK_ERR_IO;
    }

    /* Add Full-Speed configuration 1 and register 3 interfaces in exact order:
     *   ITF 0 = hid_0 (CTAPHID)
     *   ITF 1 = vk_ccid (CCID 0x0B)
     *   ITF 2 = vk_webusb (WebUSB 0xFF, 0 EPs) */
    rc = usbd_add_configuration(&verikey_usbd, USBD_SPEED_FS, &verikey_fs_cfg);
    if (rc == 0) rc = usbd_register_class(&verikey_usbd, "hid_0", USBD_SPEED_FS, 1u);
    if (rc == 0) rc = usbd_register_class(&verikey_usbd, "vk_ccid", USBD_SPEED_FS, 1u);
    if (rc == 0) rc = usbd_register_class(&verikey_usbd, "vk_webusb", USBD_SPEED_FS, 1u);
    if (rc != 0) {
        LOG_ERR("Failed to register composite USB classes: %d", rc);
        return VK_ERR_IO;
    }

    rc = usbd_msg_register_cb(&verikey_usbd, verikey_usbd_msg_cb);
    if (rc != 0) {
        LOG_ERR("usbd_msg_register_cb failed: %d", rc);
        return VK_ERR_IO;
    }

    rc = usbd_init(&verikey_usbd);
    if (rc != 0) {
        LOG_ERR("usbd_init failed: %d", rc);
        return VK_ERR_IO;
    }

    /* Enforce interface numbering invariant matching VK_DESC_MS_OS_20 (ITF 2) */
    if (s_ccid_desc.if0.bInterfaceNumber != VK_ITF_CCID ||
        s_webusb_desc.if0.bInterfaceNumber != VK_ITF_WEBUSB) {
        LOG_ERR("Unexpected USB interface assignment (CCID=%u WebUSB=%u)",
                s_ccid_desc.if0.bInterfaceNumber,
                s_webusb_desc.if0.bInterfaceNumber);
        return VK_ERR_STATE;
    }

    rc = usbd_enable(&verikey_usbd);
    if (rc != 0) {
        LOG_ERR("usbd_enable failed: %d", rc);
        return VK_ERR_IO;
    }

    LOG_INF("Zephyr usbd composite ready (VID:PID=%04X:%04X, ITF0=HID ITF1=CCID ITF2=WebUSB)",
            CONFIG_VERIKEY_USB_VID, CONFIG_VERIKEY_USB_PID);
    return VK_OK;
}
