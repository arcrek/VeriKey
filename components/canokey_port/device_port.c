/*
 * VeriKey CanoKey Device Port
 *
 * - Implements canokey-core/include/device.h platform hooks on ESP-IDF v6.1.1.
 * - Exclusive full-session transport lease (USB CTAPHID / USB CCID / Phase-3 NFC)
 *   calling applets_poweroff() on transport handoff.
 * - Per-slot UV gate (verikey_uv_request) via -Wl,--wrap=wait_for_user_presence:
 *     * FIDO2, OpenPGP PSO:CDS, PIV 9C require physical confirmation (BTN_OK /
 *       GPIO0 BOOT fresh press edge in Phase 1 -> HLK-ZW111 1:N match in Phase 2).
 *     * PIV 9A/9D respect cached/PIN-gated policies (canokey-core does not invoke
 *       wait_for_user_presence when TOUCH_POLICY_NEVER/DEFAULT is set).
 *     * Keeps CTAPHID_KEEPALIVE(KEEPALIVE_STATUS_UPNEEDED) flowing every 100 ms
 *       and honors host CTAPHID_CANCEL immediately.
 * - Shutdown/panic handler zeroizes DRAM applet PIN caches via applets_poweroff().
 */

#include "verikey_canokey_port.h"
#include "verikey_ui.h"

#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "mbedtls/platform_util.h"

#include <apdu.h>
#include <applets.h>
#include <ccid.h>
#include <ctaphid.h>
#include <device.h>

static const char *TAG = "vk_dev";

static portMUX_TYPE s_atomic_mux = portMUX_INITIALIZER_UNLOCKED;
static SemaphoreHandle_t s_transport_mutex = NULL;
static volatile verikey_transport_t s_active_transport = VERIKEY_TRANSPORT_NONE;
static volatile bool s_webusb_busy_lease = false;
static volatile bool s_webusb_up_active = false;
static volatile uint32_t s_webusb_cancel = 0;
static esp_timer_handle_t s_timeout_timer = NULL;
static void (*s_timeout_cb)(void) = NULL;

/* ---------- canokey-core/include/device.h Platform Hooks ---------- */

void device_delay(int ms)
{
    if (ms <= 0) {
        return;
    }
    TickType_t ticks = pdMS_TO_TICKS((uint32_t)ms);
    vTaskDelay(ticks > 0 ? ticks : 1);
}

uint32_t device_get_tick(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

int device_spinlock_lock(volatile uint32_t *lock, uint32_t blocking)
{
    do {
        if (device_atomic_compare_and_swap(lock, 0, 1) == 0) {
            return 0;
        }
        if (blocking) {
            taskYIELD();
        }
    } while (blocking);
    return -1;
}

void device_spinlock_unlock(volatile uint32_t *lock)
{
    __atomic_store_n(lock, 0, __ATOMIC_RELEASE);
}

int device_atomic_compare_and_swap(volatile uint32_t *var, uint32_t expect, uint32_t update)
{
    int ret = -1;
    portENTER_CRITICAL(&s_atomic_mux);
    if (*var == expect) {
        *var = update;
        ret = 0;
    }
    portEXIT_CRITICAL(&s_atomic_mux);
    return ret;
}

void led_on(void)
{
    verikey_oled_set_activity_led(true);
}

void led_off(void)
{
    verikey_oled_set_activity_led(false);
}

static portMUX_TYPE s_timeout_mux = portMUX_INITIALIZER_UNLOCKED;

static void timeout_timer_cb(void *arg)
{
    (void)arg;
    portENTER_CRITICAL(&s_timeout_mux);
    void (*cb)(void) = s_timeout_cb;
    s_timeout_cb = NULL;
    portEXIT_CRITICAL(&s_timeout_mux);
    if (cb != NULL) {
        cb();
    }
}

void device_set_timeout(void (*callback)(void), uint16_t timeout)
{
    if (s_timeout_timer == NULL) {
        const esp_timer_create_args_t args = {
            .callback = timeout_timer_cb,
            .name = "ck_timeout",
        };
        if (esp_timer_create(&args, &s_timeout_timer) != ESP_OK) {
            return;
        }
    }
    esp_timer_stop(s_timeout_timer);
    portENTER_CRITICAL(&s_timeout_mux);
    s_timeout_cb = callback;
    portEXIT_CRITICAL(&s_timeout_mux);
    if (callback != NULL && timeout > 0) {
        esp_timer_start_once(s_timeout_timer, (uint64_t)timeout * 1000ULL);
    }
}

/* ---------- Exclusive Full-Session Transport Lease ---------- */

esp_err_t verikey_transport_acquire(verikey_transport_t transport)
{
    if (transport == VERIKEY_TRANSPORT_NONE) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_transport_mutex == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    /* Reject background CCID/CTAPHID/NFC polls while WebUSB holds an active transaction or 0x61 chain */
    if (transport != VERIKEY_TRANSPORT_USB_WEBUSB &&
        __atomic_load_n(&s_webusb_busy_lease, __ATOMIC_ACQUIRE)) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(s_transport_mutex, pdMS_TO_TICKS(100)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    if (transport != VERIKEY_TRANSPORT_USB_WEBUSB &&
        __atomic_load_n(&s_webusb_busy_lease, __ATOMIC_ACQUIRE)) {
        xSemaphoreGive(s_transport_mutex);
        return ESP_ERR_INVALID_STATE;
    }
    if (s_active_transport != VERIKEY_TRANSPORT_NONE && s_active_transport != transport) {
        /* Clear previous transport's applet security state before handoff */
        device_applet_context_reset();
    }
    s_active_transport = transport;
    verikey_power_record_activity();
    xSemaphoreGive(s_transport_mutex);
    return ESP_OK;
}

void verikey_transport_release(verikey_transport_t transport)
{
    if (s_transport_mutex == NULL) {
        return;
    }
    if (xSemaphoreTake(s_transport_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        if (s_active_transport == transport) {
            s_active_transport = VERIKEY_TRANSPORT_NONE;
        }
        if (transport == VERIKEY_TRANSPORT_USB_WEBUSB) {
            __atomic_store_n(&s_webusb_busy_lease, false, __ATOMIC_RELEASE);
        }
        xSemaphoreGive(s_transport_mutex);
    }
}

verikey_transport_t verikey_transport_current(void)
{
    return s_active_transport;
}

void verikey_transport_set_webusb_busy(bool busy)
{
    __atomic_store_n(&s_webusb_busy_lease, busy, __ATOMIC_RELEASE);
}

bool verikey_transport_is_webusb_busy(void)
{
    return __atomic_load_n(&s_webusb_busy_lease, __ATOMIC_ACQUIRE);
}

void verikey_webusb_up_set_active(bool active)
{
    __atomic_store_n(&s_webusb_up_active, active, __ATOMIC_RELEASE);
}

bool verikey_webusb_up_is_active(void)
{
    return __atomic_load_n(&s_webusb_up_active, __ATOMIC_ACQUIRE);
}

void verikey_webusb_cancel_request(void)
{
    __atomic_store_n(&s_webusb_cancel, 1U, __ATOMIC_RELEASE);
}

void verikey_webusb_cancel_clear(void)
{
    __atomic_store_n(&s_webusb_cancel, 0U, __ATOMIC_RELEASE);
}

bool verikey_webusb_cancel_is_set(void)
{
    return __atomic_load_n(&s_webusb_cancel, __ATOMIC_ACQUIRE) != 0U;
}

/* ---------- Per-Slot UV Gate & Wrapped wait_for_user_presence ---------- */

verikey_up_result_t verikey_uv_request(verikey_uv_policy_t policy,
                                       const char *action_label,
                                       uint32_t timeout_ms,
                                       verikey_up_poll_cb_t poll_cb,
                                       void *poll_ctx)
{
    if (policy == VERIKEY_UV_POLICY_NONE) {
        return VERIKEY_UP_RESULT_CONFIRMED;
    }
    /* Phase 1: both TOUCH and BIOMETRIC route to physical button/OLED confirm.
     * Phase 2 upgrades BIOMETRIC (and TOUCH when finger enrolled) to HLK-ZW111 1:N. */
    return verikey_ui_prompt_confirm("Confirm?",
                                     action_label ? action_label : "Verify presence",
                                     timeout_ms,
                                     poll_cb,
                                     poll_ctx);
}

typedef struct {
    uint8_t entry;
    uint32_t last_keepalive_ms;
} up_poll_ctx_t;

static bool up_keepalive_poll_cb(void *ctx_ptr)
{
    up_poll_ctx_t *ctx = (up_poll_ctx_t *)ctx_ptr;
    if (!device_usb_ready()) {
        return true;
    }

    /* WebUSB management prompts never emit HID keepalives on EP 0x81 or poll CCID;
     * host polls STAT (0x02) -> UP_NEEDED (0x02) and aborts via CANCEL (0x20) or detach. */
    if (verikey_transport_current() == VERIKEY_TRANSPORT_USB_WEBUSB) {
        return verikey_webusb_cancel_is_set();
    }

    if (ctx->entry == WAIT_ENTRY_CTAPHID) {
        if (CTAPHID_Loop(1) == LOOP_CANCEL) {
            return true;
        }
        uint32_t now = device_get_tick();
        if ((now - ctx->last_keepalive_ms) >= 100U) {
            ctx->last_keepalive_ms = now;
            CTAPHID_SendKeepAlive(KEEPALIVE_STATUS_UPNEEDED);
        }
    } else {
        CCID_ServicePresencePoll();
    }
    return false;
}

/* Strong linker wrap of canokey-core/src/device.c wait_for_user_presence() */
uint8_t __wrap_wait_for_user_presence(uint8_t entry)
{
    up_poll_ctx_t poll_ctx = {
        .entry = entry,
        .last_keepalive_ms = device_get_tick(),
    };

    const bool is_webusb = (verikey_transport_current() == VERIKEY_TRANSPORT_USB_WEBUSB);
    if (is_webusb) {
        verikey_webusb_up_set_active(true);
    }

    const char *label = is_webusb ? "WebUSB Confirm"
                                  : ((entry == WAIT_ENTRY_CTAPHID) ? "FIDO2 Confirm" : "Card Sign Confirm");
    verikey_up_result_t res = verikey_uv_request(VERIKEY_UV_POLICY_TOUCH,
                                                 label,
                                                 CONFIG_VERIKEY_UP_TIMEOUT_MS,
                                                 up_keepalive_poll_cb,
                                                 &poll_ctx);

    if (is_webusb) {
        verikey_webusb_up_set_active(false);
    }

    verikey_oled_show_status("Ready",
                             verikey_power_get_vbat_mv(),
                             verikey_power_is_vbus_present());

    switch (res) {
    case VERIKEY_UP_RESULT_CONFIRMED:
        verikey_power_record_activity();
        return USER_PRESENCE_OK;
    case VERIKEY_UP_RESULT_REJECTED:
        return USER_PRESENCE_CANCEL;
    case VERIKEY_UP_RESULT_TIMEOUT:
    default:
        return USER_PRESENCE_TIMEOUT;
    }
}

/* Override weak strong_user_presence_test() with single-press confirmation */
int strong_user_presence_test(void)
{
    up_poll_ctx_t poll_ctx = {
        .entry = WAIT_ENTRY_CTAPHID,
        .last_keepalive_ms = device_get_tick(),
    };
    const bool is_webusb = (verikey_transport_current() == VERIKEY_TRANSPORT_USB_WEBUSB);
    if (is_webusb) {
        verikey_webusb_up_set_active(true);
    }
    verikey_up_result_t res = verikey_uv_request(VERIKEY_UV_POLICY_TOUCH,
                                                 "Reset Confirm",
                                                 CONFIG_VERIKEY_UP_TIMEOUT_MS,
                                                 up_keepalive_poll_cb,
                                                 &poll_ctx);
    if (is_webusb) {
        verikey_webusb_up_set_active(false);
    }
    verikey_oled_show_status("Ready",
                             verikey_power_get_vbat_mv(),
                             verikey_power_is_vbus_present());
    return (res == VERIKEY_UP_RESULT_CONFIRMED) ? 0 : -1;
}

/* ---------- Lifecycle & Shutdown Zeroization ---------- */

esp_err_t verikey_canokey_init(void)
{
    if (s_transport_mutex == NULL) {
        s_transport_mutex = xSemaphoreCreateMutex();
        if (s_transport_mutex == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    device_init();
    init_apdu_buffer();
    verikey_applet_hooks_reconcile_orphans();
    ESP_LOGI(TAG, "CanoKey core initialized (FIDO2 CTAP2 + OpenPGP v3.4 + PIV + OATH; admin disabled)");
    return ESP_OK;
}

void verikey_canokey_task_step(void)
{
    device_loop();
    device_update_led();
    verikey_power_service();
}

void verikey_zeroize_session_ram(void)
{
    /* Clear cached OpenPGP PW1, PIV PIN, CTAP ClientPIN tokens & APDU scratch in DRAM */
    device_applet_context_reset();
}

esp_err_t verikey_factory_reset(void)
{
    ESP_LOGW(TAG, "Executing local VeriKey factory reset");
    device_applet_context_reset();
    return verikey_lfs_format_and_reset();
}
