/*
 * VeriKey Custom TinyUSB WebUSB Management Class Driver (Interface 2, Class 0xFF, 0 EPs)
 *
 * - Registered alongside CCID via usbd_app_driver_get_cb(*driver_count = 2).
 * - Uses EP0 vendor control transfers (TUSB_REQ_RCPT_INTERFACE, wIndex = 2) so
 *   zero IN/OUT endpoints and zero DWC2 FIFO words are consumed.
 * - Cross-core EP0 safety (CPU0 usb_task <-> CPU1 canokey_task):
 *     * CONTROL_STAGE_SETUP checks s_webusb_busy atomically (STALLs non-STAT/CANCEL/ABORT
 *       if busy) and passes static DRAM s_rx_buf to tud_control_xfer().
 *     * CONTROL_STAGE_DATA publishes s_webusb_busy = true with __ATOMIC_RELEASE once
 *       host payload bytes have landed in s_rx_buf.
 *     * CPU1 executes all applet/CTAP2/OTA work inside verikey_webusb_service().
 * - Security gates:
 *     * Physical button confirmation (SESSION_UNLOCK 0x03) required before any OATH
 *       APDU or CTAP2 management command; auto-locks on detach or 5-minute idle.
 *     * OATH AID allowlist (A0000005272101) ONLY on APDU_CMD (Admin/PIV/OpenPGP -> 0x6A82).
 *     * CTAP2 management allowlist ONLY: 0x04 GetInfo, 0x06 ClientPIN, 0x07 Reset,
 *       0x0A/0x41 CredentialManagement (0x01 MakeCredential / 0x02 GetAssertion -> 0x27).
 */

#include "verikey_usb.h"
#include "verikey_canokey_port.h"
#include "verikey_ui.h"

#include <string.h>
#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "tusb.h"
#include "device/usbd_pvt.h"

#include <apdu.h>
#include <ctap.h>
#include <ctaphid.h>
#include <device.h>
#include <oath.h>

static const char *TAG = "vk_webusb";

/* CTAP2 command bytes & error codes (verified against external/canokey-core/applets/ctap/) */
#define VK_CTAP_GET_INFO              0x04
#define VK_CTAP_CLIENT_PIN            0x06
#define VK_CTAP_RESET                 0x07
#define VK_CTAP_CREDENTIAL_MANAGEMENT 0x0A
#define VK_CTAP_CRED_MANAGE_LEGACY    0x41
#define VK_CTAP2_ERR_OPERATION_DENIED 0x27
#define VK_CTAP1_ERR_OTHER            0x7F

/* OATH Applet AID (Yubico / CanoKey OATH: A0 00 00 05 27 21 01) */
static const uint8_t s_oath_aid[] = { 0xA0, 0x00, 0x00, 0x05, 0x27, 0x21, 0x01 };

enum {
    RESP_KIND_NONE = 0,
    RESP_KIND_APDU = 1,
    RESP_KIND_CTAP = 2,
};

typedef struct {
    uint8_t rhport;
    uint8_t itf_num;
    bool opened;
} webusb_tusb_itf_t;

static webusb_tusb_itf_t s_webusb;

/* Static aligned DRAM buffers for EP0 DMA/FIFO safety (never stack, never PSRAM) */
static CFG_TUSB_MEM_SECTION CFG_TUSB_MEM_ALIGN uint8_t s_rx_buf[VERIKEY_OTA_MAX_CHUNK_SIZE];
static CFG_TUSB_MEM_SECTION CFG_TUSB_MEM_ALIGN uint8_t s_tx_buf[VERIKEY_OTA_MAX_CHUNK_SIZE];
static CFG_TUSB_MEM_SECTION CFG_TUSB_MEM_ALIGN uint8_t s_stat_byte;
static CFG_TUSB_MEM_SECTION CFG_TUSB_MEM_ALIGN uint8_t s_ota_stat_buf[4];
static CFG_TUSB_MEM_SECTION CFG_TUSB_MEM_ALIGN uint8_t s_ota_info_buf[64];

/* Cross-core handoff state (CPU0 usb_task <-> CPU1 canokey_task) */
static volatile bool s_webusb_busy = false;
static volatile bool s_ota_abort_pending = false;
static volatile uint8_t s_pending_req = 0;
static volatile uint16_t s_pending_wvalue = 0;
static volatile uint16_t s_pending_rx_len = 0;

static volatile uint16_t s_resp_len = 0;
static volatile uint8_t s_resp_kind = RESP_KIND_NONE;
static volatile uint8_t s_last_stat = VERIKEY_WEBUSB_STAT_SESSION_LOCKED;
static volatile bool s_last_cmd_was_ota = false;

/* Physical session unlock gate (expires on detach or CONFIG_VERIKEY_IDLE_PIN_CLEAR_SEC idle) */
static volatile bool s_session_unlocked = false;
static volatile int64_t s_session_last_activity_us = 0;
static bool s_oath_selected = false;

static bool webusb_session_is_unlocked(void)
{
    if (!__atomic_load_n(&s_session_unlocked, __ATOMIC_ACQUIRE)) {
        return false;
    }
    int64_t idle_limit_us = (int64_t)CONFIG_VERIKEY_IDLE_PIN_CLEAR_SEC * 1000000LL;
    int64_t elapsed_us = esp_timer_get_time() - s_session_last_activity_us;
    if (elapsed_us >= idle_limit_us) {
        __atomic_store_n(&s_session_unlocked, false, __ATOMIC_RELEASE);
        return false;
    }
    return true;
}

static void webusb_touch_session(void)
{
    s_session_last_activity_us = esp_timer_get_time();
    verikey_power_record_activity();
}

static bool webusb_up_poll_cb(void *ctx)
{
    (void)ctx;
    if (!device_usb_ready() || verikey_webusb_cancel_is_set()) {
        return true;
    }
    return false;
}

static bool webusb_is_ctap_mgmt_allowed(uint8_t cmd)
{
    switch (cmd) {
    case VK_CTAP_GET_INFO:
    case VK_CTAP_CLIENT_PIN:
    case VK_CTAP_RESET:
    case VK_CTAP_CREDENTIAL_MANAGEMENT:
    case VK_CTAP_CRED_MANAGE_LEGACY:
        return true;
    default:
        return false;
    }
}

/* ---------- TinyUSB usbd_class_driver_t Implementation (CPU0) ---------- */

static void webusb_drv_init(void)
{
    memset(&s_webusb, 0, sizeof(s_webusb));
    __atomic_store_n(&s_webusb_busy, false, __ATOMIC_RELEASE);
    __atomic_store_n(&s_ota_abort_pending, false, __ATOMIC_RELEASE);
    __atomic_store_n(&s_session_unlocked, false, __ATOMIC_RELEASE);
    s_resp_len = 0;
    s_resp_kind = RESP_KIND_NONE;
    s_last_stat = VERIKEY_WEBUSB_STAT_SESSION_LOCKED;
    s_oath_selected = false;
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
    verikey_webusb_on_unmount();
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

    ESP_LOGI(TAG, "WebUSB vendor interface %u opened (0 endpoints, EP0 control)",
             s_webusb.itf_num);
    return sizeof(tusb_desc_interface_t);
}

bool verikey_webusb_control_xfer_cb(uint8_t rhport, uint8_t stage,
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
        const uint8_t req = request->bRequest;
        const bool is_in = (request->bmRequestType_bit.direction == TUSB_DIR_IN);

        /* Non-blocking control requests permitted even while CPU1 is busy */
        switch (req) {
        case VERIKEY_WEBUSB_REQ_STAT: {
            if (!is_in || request->wLength < 1) {
                return false;
            }
            /* Does NOT reset idle timer */
            uint8_t st;
            if (verikey_webusb_up_is_active() || verikey_ota_is_waiting_up()) {
                st = VERIKEY_WEBUSB_STAT_UP_NEEDED;
            } else if (__atomic_load_n(&s_webusb_busy, __ATOMIC_ACQUIRE)) {
                st = VERIKEY_WEBUSB_STAT_BUSY;
            } else if (__atomic_load_n(&s_last_cmd_was_ota, __ATOMIC_ACQUIRE) || verikey_ota_is_active()) {
                st = s_last_stat;
            } else if (!webusb_session_is_unlocked()) {
                st = (s_last_stat == VERIKEY_WEBUSB_STAT_ERROR)
                         ? VERIKEY_WEBUSB_STAT_ERROR
                         : VERIKEY_WEBUSB_STAT_SESSION_LOCKED;
            } else {
                st = s_last_stat;
            }
            s_stat_byte = st;
            return tud_control_xfer(rhport, request, &s_stat_byte, 1);
        }

        case VERIKEY_WEBUSB_REQ_CANCEL:
            if (is_in || request->wLength != 0) {
                return false;
            }
            verikey_webusb_cancel_request();
            return tud_control_status(rhport, request);

        case VERIKEY_WEBUSB_REQ_OTA_STAT: {
            if (!is_in) {
                return false;
            }
            /* Does NOT reset idle timer */
            size_t n = verikey_ota_webusb_get_stat(s_ota_stat_buf, sizeof(s_ota_stat_buf));
            uint16_t send_len = (request->wLength < n) ? request->wLength : (uint16_t)n;
            return tud_control_xfer(rhport, request, s_ota_stat_buf, send_len);
        }

        case VERIKEY_WEBUSB_REQ_OTA_INFO: {
            if (!is_in) {
                return false;
            }
            size_t n = verikey_ota_webusb_get_info(s_ota_info_buf, sizeof(s_ota_info_buf));
            uint16_t send_len = (request->wLength < n) ? request->wLength : (uint16_t)n;
            return tud_control_xfer(rhport, request, s_ota_info_buf, send_len);
        }

        case VERIKEY_WEBUSB_REQ_OTA_ABORT:
            if (is_in || request->wLength != 0) {
                return false;
            }
            __atomic_store_n(&s_ota_abort_pending, true, __ATOMIC_RELEASE);
            verikey_webusb_cancel_request();
            return tud_control_status(rhport, request);

        default:
            break;
        }

        /* Atomic busy check in SETUP stage: STALL if CPU1 is still executing a command */
        if (__atomic_load_n(&s_webusb_busy, __ATOMIC_ACQUIRE)) {
            return false;
        }

        /* Response fetches (IN) */
        if (req == VERIKEY_WEBUSB_REQ_APDU_RESP) {
            if (!is_in || s_resp_kind != RESP_KIND_APDU || s_resp_len == 0) {
                return false;
            }
            uint16_t send_len = (request->wLength < s_resp_len) ? request->wLength : s_resp_len;
            return tud_control_xfer(rhport, request, s_tx_buf, send_len);
        }
        if (req == VERIKEY_WEBUSB_REQ_CTAP_MGMT_RESP) {
            if (!is_in || s_resp_kind != RESP_KIND_CTAP || s_resp_len == 0) {
                return false;
            }
            uint16_t send_len = (request->wLength < s_resp_len) ? request->wLength : s_resp_len;
            return tud_control_xfer(rhport, request, s_tx_buf, send_len);
        }

        /* Command submissions (OUT) */
        if (is_in) {
            return false;
        }

        switch (req) {
        case VERIKEY_WEBUSB_REQ_SESSION_UNLOCK:
        case VERIKEY_WEBUSB_REQ_OTA_COMMIT:
            if (request->wLength != 0) {
                return false;
            }
            s_pending_req = req;
            s_pending_wvalue = request->wValue;
            s_pending_rx_len = 0;
            __atomic_store_n(&s_webusb_busy, true, __ATOMIC_RELEASE);
            return tud_control_status(rhport, request);

        case VERIKEY_WEBUSB_REQ_APDU_CMD:
        case VERIKEY_WEBUSB_REQ_CTAP_MGMT_CMD:
        case VERIKEY_WEBUSB_REQ_OTA_BEGIN:
        case VERIKEY_WEBUSB_REQ_OTA_DATA:
            if (request->wLength == 0 || request->wLength > sizeof(s_rx_buf)) {
                return false;
            }
            s_pending_req = req;
            s_pending_wvalue = request->wValue;
            s_pending_rx_len = request->wLength;
            /* Receive payload into static DRAM s_rx_buf; publish busy in CONTROL_STAGE_DATA */
            return tud_control_xfer(rhport, request, s_rx_buf, request->wLength);

        default:
            return false;
        }
    }

    if (stage == CONTROL_STAGE_DATA) {
        if (request->bmRequestType_bit.direction == TUSB_DIR_OUT) {
            switch (request->bRequest) {
            case VERIKEY_WEBUSB_REQ_APDU_CMD:
            case VERIKEY_WEBUSB_REQ_CTAP_MGMT_CMD:
            case VERIKEY_WEBUSB_REQ_OTA_BEGIN:
            case VERIKEY_WEBUSB_REQ_OTA_DATA:
                /* Release-barrier handoff to CPU1 after host data has landed in s_rx_buf */
                __atomic_store_n(&s_webusb_busy, true, __ATOMIC_RELEASE);
                break;
            default:
                break;
            }
        }
        return true;
    }

    /* CONTROL_STAGE_ACK */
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
    .control_xfer_cb = verikey_webusb_control_xfer_cb,
    .xfer_cb         = webusb_drv_xfer_cb,
    .xfer_isr        = NULL,
    .sof             = NULL,
};

void verikey_webusb_get_driver(usbd_class_driver_t *out)
{
    if (out != NULL) {
        *out = s_webusb_class_driver;
    }
}

/* ---------- CPU1 Command Execution Helpers ---------- */

static void webusb_set_apdu_sw(uint16_t sw)
{
    s_tx_buf[0] = (uint8_t)(sw >> 8);
    s_tx_buf[1] = (uint8_t)(sw & 0xFF);
    s_resp_len = 2;
    s_resp_kind = RESP_KIND_APDU;
}

static void webusb_handle_session_unlock(void)
{
    verikey_webusb_up_set_active(true);
    verikey_up_result_t res = verikey_ui_prompt_confirm("WebUSB Manager",
                                                        "Press OK to unlock",
                                                        CONFIG_VERIKEY_UP_TIMEOUT_MS,
                                                        webusb_up_poll_cb,
                                                        NULL);
    verikey_webusb_up_set_active(false);

    verikey_oled_show_status("Ready",
                             verikey_power_get_vbat_mv(),
                             verikey_power_is_vbus_present());

    if (res == VERIKEY_UP_RESULT_CONFIRMED) {
        s_session_last_activity_us = esp_timer_get_time();
        __atomic_store_n(&s_session_unlocked, true, __ATOMIC_RELEASE);
        verikey_power_record_activity();
        s_last_stat = VERIKEY_WEBUSB_STAT_IDLE;
        ESP_LOGI(TAG, "WebUSB management session unlocked by physical button");
    } else {
        __atomic_store_n(&s_session_unlocked, false, __ATOMIC_RELEASE);
        s_last_stat = VERIKEY_WEBUSB_STAT_SESSION_LOCKED;
        ESP_LOGW(TAG, "WebUSB session unlock rejected/timed out (res=%d)", (int)res);
    }
}

static void webusb_handle_apdu_cmd(uint16_t rx_len)
{
    s_resp_len = 0;
    s_resp_kind = RESP_KIND_NONE;

    if (!webusb_session_is_unlocked()) {
        webusb_set_apdu_sw(SW_SECURITY_STATUS_NOT_SATISFIED);
        s_last_stat = VERIKEY_WEBUSB_STAT_SESSION_LOCKED;
        return;
    }

    verikey_transport_set_webusb_busy(true);
    if (verikey_transport_acquire(VERIKEY_TRANSPORT_USB_WEBUSB) != ESP_OK) {
        verikey_transport_set_webusb_busy(false);
        webusb_set_apdu_sw(SW_CONDITIONS_NOT_SATISFIED);
        s_last_stat = VERIKEY_WEBUSB_STAT_ERROR;
        return;
    }

    CAPDU capdu;
    memset(&capdu, 0, sizeof(capdu));
    capdu.data = s_rx_buf;

    if (build_capdu(&capdu, s_rx_buf, rx_len) < 0) {
        verikey_transport_set_webusb_busy(false);
        webusb_set_apdu_sw(SW_WRONG_LENGTH);
        s_last_stat = VERIKEY_WEBUSB_STAT_IDLE;
        return;
    }

    /* Enforce strict OATH AID allowlist on ISO SELECT (CLA=00 INS=A4 P1=04).
     * Admin (F000000001), PIV, OpenPGP, etc. are rejected with 0x6A82. */
    if (capdu.cla == 0x00 && capdu.ins == 0xA4 && capdu.p1 == 0x04) {
        if (capdu.lc != sizeof(s_oath_aid) ||
            memcmp(capdu.data, s_oath_aid, sizeof(s_oath_aid)) != 0) {
            s_oath_selected = false;
            verikey_transport_set_webusb_busy(false);
            webusb_set_apdu_sw(SW_FILE_NOT_FOUND);
            s_last_stat = VERIKEY_WEBUSB_STAT_IDLE;
            return;
        }
        s_oath_selected = true;
    } else if (!s_oath_selected) {
        verikey_transport_set_webusb_busy(false);
        webusb_set_apdu_sw(SW_CONDITIONS_NOT_SATISFIED);
        s_last_stat = VERIKEY_WEBUSB_STAT_IDLE;
        return;
    }

    RAPDU rapdu;
    rapdu.data = s_tx_buf;
    rapdu.len = 0;
    rapdu.sw = SW_NO_ERROR;

    oath_process_apdu(&capdu, &rapdu);

    if (rapdu.len > sizeof(s_tx_buf) - 2) {
        verikey_transport_set_webusb_busy(false);
        webusb_set_apdu_sw(SW_CHECKING_ERROR);
        s_last_stat = VERIKEY_WEBUSB_STAT_ERROR;
        return;
    }

    s_tx_buf[rapdu.len] = (uint8_t)(rapdu.sw >> 8);
    s_tx_buf[rapdu.len + 1] = (uint8_t)(rapdu.sw & 0xFF);
    s_resp_len = (uint16_t)(rapdu.len + 2);
    s_resp_kind = RESP_KIND_APDU;

    /* Hold WebUSB busy lease across 0x61xx GET RESPONSE / SEND REMAINING chains
     * so background pcscd CCID polls cannot preempt mid-chain. */
    if ((rapdu.sw & 0xFF00U) != 0x6100U) {
        verikey_transport_set_webusb_busy(false);
    }

    webusb_touch_session();
    s_last_stat = VERIKEY_WEBUSB_STAT_IDLE;
}

static void webusb_handle_ctap_mgmt_cmd(uint16_t rx_len)
{
    s_resp_len = 0;
    s_resp_kind = RESP_KIND_NONE;

    if (!webusb_session_is_unlocked()) {
        s_tx_buf[0] = VK_CTAP2_ERR_OPERATION_DENIED;
        s_resp_len = 1;
        s_resp_kind = RESP_KIND_CTAP;
        s_last_stat = VERIKEY_WEBUSB_STAT_SESSION_LOCKED;
        return;
    }

    if (rx_len == 0) {
        s_tx_buf[0] = VK_CTAP1_ERR_OTHER;
        s_resp_len = 1;
        s_resp_kind = RESP_KIND_CTAP;
        s_last_stat = VERIKEY_WEBUSB_STAT_ERROR;
        return;
    }

    const uint8_t cmd = s_rx_buf[0];
    if (!webusb_is_ctap_mgmt_allowed(cmd)) {
        ESP_LOGW(TAG, "Rejected disallowed CTAP2 command 0x%02X on WebUSB", cmd);
        s_tx_buf[0] = VK_CTAP2_ERR_OPERATION_DENIED;
        s_resp_len = 1;
        s_resp_kind = RESP_KIND_CTAP;
        s_last_stat = VERIKEY_WEBUSB_STAT_IDLE;
        return;
    }

    verikey_transport_set_webusb_busy(true);
    if (verikey_transport_acquire(VERIKEY_TRANSPORT_USB_WEBUSB) != ESP_OK) {
        verikey_transport_set_webusb_busy(false);
        s_tx_buf[0] = VK_CTAP1_ERR_OTHER;
        s_resp_len = 1;
        s_resp_kind = RESP_KIND_CTAP;
        s_last_stat = VERIKEY_WEBUSB_STAT_ERROR;
        return;
    }

    /* Stream CTAP2 response (supports CTAP_GET_INFO + large CredentialManagement CBOR) */
    static uint8_t s_ctap_scratch[64];
    CTAPHID_TxSource tx_src;
    memset(&tx_src, 0, sizeof(tx_src));

    int rc = ctap_process_cbor_stream_with_src(s_rx_buf, rx_len,
                                               s_ctap_scratch, sizeof(s_ctap_scratch),
                                               &tx_src, CTAP_SRC_HID);
    if (rc == 1 && tx_src.read != NULL) {
        size_t total = 0;
        bool read_ok = true;
        while (total < tx_src.total_len && total < sizeof(s_tx_buf)) {
            size_t written = 0;
            int r = tx_src.read(tx_src.ctx, s_tx_buf + total, sizeof(s_tx_buf) - total, &written);
            if (r < 0) {
                read_ok = false;
                break;
            }
            if (written == 0) {
                break;
            }
            total += written;
        }
        if (tx_src.close != NULL) {
            tx_src.close(tx_src.ctx);
        }
        if (read_ok && total > 0) {
            s_resp_len = (uint16_t)total;
        } else {
            s_tx_buf[0] = VK_CTAP1_ERR_OTHER;
            s_resp_len = 1;
        }
    } else {
        if (tx_src.close != NULL) {
            tx_src.close(tx_src.ctx);
        }
        s_tx_buf[0] = VK_CTAP1_ERR_OTHER;
        s_resp_len = 1;
    }

    s_resp_kind = RESP_KIND_CTAP;
    verikey_transport_set_webusb_busy(false);
    webusb_touch_session();
    s_last_stat = VERIKEY_WEBUSB_STAT_IDLE;
}

/* ---------- Public Lifecycle Hooks (CPU1 / Detach) ---------- */

void verikey_webusb_service(void)
{
    /* Auto-lock expired idle WebUSB session */
    if (__atomic_load_n(&s_session_unlocked, __ATOMIC_ACQUIRE) && !webusb_session_is_unlocked()) {
        s_oath_selected = false;
        s_last_stat = VERIKEY_WEBUSB_STAT_SESSION_LOCKED;
        verikey_transport_set_webusb_busy(false);
        verikey_transport_release(VERIKEY_TRANSPORT_USB_WEBUSB);
        ESP_LOGI(TAG, "WebUSB management session locked after idle timeout");
    }

    /* Handle deferred OTA abort from CPU0 (OTA_ABORT 0x35 or USB detach) */
    if (__atomic_exchange_n(&s_ota_abort_pending, false, __ATOMIC_ACQ_REL)) {
        verikey_ota_webusb_abort();
        __atomic_store_n(&s_last_cmd_was_ota, false, __ATOMIC_RELEASE);
    }

    /* Enforce 30-second OTA idle watchdog */
    verikey_ota_service_watchdog();

    if (!verikey_usb_is_mounted()) {
        return;
    }

    if (!__atomic_load_n(&s_webusb_busy, __ATOMIC_ACQUIRE)) {
        return;
    }

    const uint8_t req = s_pending_req;
    const uint16_t wvalue = s_pending_wvalue;
    const uint16_t rx_len = s_pending_rx_len;

    verikey_webusb_cancel_clear();

    switch (req) {
    case VERIKEY_WEBUSB_REQ_SESSION_UNLOCK:
        __atomic_store_n(&s_last_cmd_was_ota, false, __ATOMIC_RELEASE);
        webusb_handle_session_unlock();
        break;
    case VERIKEY_WEBUSB_REQ_APDU_CMD:
        __atomic_store_n(&s_last_cmd_was_ota, false, __ATOMIC_RELEASE);
        webusb_handle_apdu_cmd(rx_len);
        break;
    case VERIKEY_WEBUSB_REQ_CTAP_MGMT_CMD:
        __atomic_store_n(&s_last_cmd_was_ota, false, __ATOMIC_RELEASE);
        webusb_handle_ctap_mgmt_cmd(rx_len);
        break;
    case VERIKEY_WEBUSB_REQ_OTA_BEGIN: {
        __atomic_store_n(&s_last_cmd_was_ota, true, __ATOMIC_RELEASE);
        uint8_t ota_rc = verikey_ota_webusb_begin(s_rx_buf, rx_len);
        s_last_stat = (ota_rc == VERIKEY_OTA_ERR_OK) ? VERIKEY_WEBUSB_STAT_IDLE : VERIKEY_WEBUSB_STAT_ERROR;
        if (webusb_session_is_unlocked()) {
            webusb_touch_session();
        }
        break;
    }
    case VERIKEY_WEBUSB_REQ_OTA_DATA: {
        __atomic_store_n(&s_last_cmd_was_ota, true, __ATOMIC_RELEASE);
        uint8_t ota_rc = verikey_ota_webusb_data(wvalue, s_rx_buf, rx_len);
        s_last_stat = (ota_rc == VERIKEY_OTA_ERR_OK) ? VERIKEY_WEBUSB_STAT_IDLE : VERIKEY_WEBUSB_STAT_ERROR;
        if (webusb_session_is_unlocked()) {
            webusb_touch_session();
        }
        break;
    }
    case VERIKEY_WEBUSB_REQ_OTA_COMMIT: {
        __atomic_store_n(&s_last_cmd_was_ota, true, __ATOMIC_RELEASE);
        uint8_t ota_rc = verikey_ota_webusb_commit();
        s_last_stat = (ota_rc == VERIKEY_OTA_ERR_OK) ? VERIKEY_WEBUSB_STAT_IDLE : VERIKEY_WEBUSB_STAT_ERROR;
        if (webusb_session_is_unlocked()) {
            webusb_touch_session();
        }
        break;
    }
    default:
        __atomic_store_n(&s_last_cmd_was_ota, false, __ATOMIC_RELEASE);
        s_last_stat = VERIKEY_WEBUSB_STAT_ERROR;
        break;
    }

    __atomic_store_n(&s_webusb_busy, false, __ATOMIC_RELEASE);
}

void verikey_webusb_on_unmount(void)
{
    verikey_webusb_cancel_request();
    __atomic_store_n(&s_session_unlocked, false, __ATOMIC_RELEASE);
    __atomic_store_n(&s_last_cmd_was_ota, false, __ATOMIC_RELEASE);
    s_oath_selected = false;
    s_resp_len = 0;
    s_resp_kind = RESP_KIND_NONE;
    s_last_stat = VERIKEY_WEBUSB_STAT_SESSION_LOCKED;
    if (verikey_ota_is_active()) {
        __atomic_store_n(&s_ota_abort_pending, true, __ATOMIC_RELEASE);
    }
    verikey_transport_set_webusb_busy(false);
    verikey_transport_release(VERIKEY_TRANSPORT_USB_WEBUSB);
    __atomic_store_n(&s_webusb_busy, false, __ATOMIC_RELEASE);
}
