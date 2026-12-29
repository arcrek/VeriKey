/*
 * VeriKey CanoKey Core Device Port (Pure C, SDK-agnostic)
 *
 * - Implements canokey-core/include/device.h platform hooks via vk_hal_platform.h.
 * - Symmetric full-session transport lease across ALL 4 transports
 *   (USB_CTAPHID / USB_CCID / USB_WEBUSB / NFC) with reset callbacks clearing
 *   per-transport session state (e.g. WebUSB s_oath_selected) on handoff.
 * - Per-slot UV gate via -Wl,--wrap=wait_for_user_presence enforcing mandatory
 *   Fresh-Edge BTN_OK confirmation.
 * - Routes device_usb_service() to lock-free CTAPHID / CCID / WebUSB protocol cores.
 */

#include "vk_core.h"
#include "vk_hal_platform.h"
#include "vk_usb_core.h"

#include <apdu.h>
#include <applets.h>
#include <ccid.h>
#include <ctaphid.h>
#include <device.h>

static const char *TAG = "vk_dev";

#define VK_MAX_RESET_CBS 4u

static vk_mutex_t s_transport_mutex = NULL;
static volatile uint32_t s_active_transport = (uint32_t)VK_TRANSPORT_NONE;
static volatile uint32_t s_busy_transport = (uint32_t)VK_TRANSPORT_NONE;
static volatile bool s_webusb_up_active = false;
static volatile uint32_t s_webusb_cancel = 0;

static vk_transport_reset_cb_t s_reset_cbs[VK_MAX_RESET_CBS];
static size_t s_reset_cb_count = 0;

static void notify_transport_reset_cbs(void)
{
    vk_ui_clear_pending_context();
    for (size_t i = 0; i < s_reset_cb_count; ++i) {
        if (s_reset_cbs[i] != NULL) {
            s_reset_cbs[i]();
        }
    }
}

/* ---------- canokey-core/include/device.h Platform Hooks ---------- */

void device_delay(int ms)
{
    if (ms <= 0) {
        return;
    }
    vk_delay_ms((uint32_t)ms);
}

uint32_t device_get_tick(void)
{
    return vk_time_ms();
}

int device_spinlock_lock(volatile uint32_t *lock, uint32_t blocking)
{
    do {
        if (device_atomic_compare_and_swap(lock, 0, 1) == 0) {
            return 0;
        }
        if (blocking) {
            vk_delay_ms(1);
        }
    } while (blocking);
    return -1;
}

void device_spinlock_unlock(volatile uint32_t *lock)
{
    vk_atomic_store_u32(lock, 0u);
}

int device_atomic_compare_and_swap(volatile uint32_t *var, uint32_t expect, uint32_t update)
{
    return vk_atomic_cas_u32(var, expect, update) ? 0 : -1;
}

void led_on(void)
{
    vk_ui_set_activity_led(true);
}

void led_off(void)
{
    vk_ui_set_activity_led(false);
}

void device_set_timeout(void (*callback)(void), uint16_t timeout)
{
    (void)vk_timeout_set(callback, timeout);
}

/* Override canokey-core/src/device.c weak USB lifecycle hooks */
uint8_t device_usb_ready(void)
{
    return (vk_usb_is_mounted() && !vk_usb_is_suspended()) ? 1u : 0u;
}

void device_usb_service(void)
{
    /* Drain lock-free unmount handoffs and protocol queues on the core thread.
     * Run WebUSB and CCID before CTAPHID so a same-tick WebUSB busy lease (0x61xx
     * OATH chain / OTA) or pending CCID command blocks USBD_CTAPHID_ServiceReceive()
     * BEFORE frames are pushed into canokey-core's rx_queue, preventing same-tick
     * preemption between USBD_CTAPHID_ServiceReceive() and CTAPHID_Loop(0). */
    vk_webusb_proto_service();
    vk_ccid_proto_service();
    vk_ctaphid_proto_service();
}

/* ---------- Symmetric Exclusive Full-Session Transport Lease ---------- */

vk_err_t vk_transport_register_reset_cb(vk_transport_reset_cb_t cb)
{
    if (cb == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    for (size_t i = 0; i < s_reset_cb_count; ++i) {
        if (s_reset_cbs[i] == cb) {
            return VK_OK;
        }
    }
    if (s_reset_cb_count >= VK_MAX_RESET_CBS) {
        return VK_ERR_NO_MEM;
    }
    s_reset_cbs[s_reset_cb_count++] = cb;
    return VK_OK;
}

bool vk_transport_can_preempt(vk_transport_t requester)
{
    vk_transport_t busy = (vk_transport_t)vk_atomic_load_u32(&s_busy_transport);
    if (busy != VK_TRANSPORT_NONE && busy != requester) {
        return false;
    }

    device_applet_session_owner_t owner = device_applet_session_owner();
    if (requester != VK_TRANSPORT_USB_CTAPHID) {
        /* Never allow another transport (even if s_active_transport drifted to CCID
         * between USBD_CTAPHID_ServiceReceive and CTAPHID_Loop) to preempt an active
         * CTAPHID applet session or TX response. */
        if (owner == DEVICE_APPLET_SESSION_CTAPHID || CTAPHID_TxBusy() != 0u) {
            return false;
        }
    }

    /* Same active transport is continuing its own session (e.g. CTAPHID_CANCEL
     * or chunked CTAPHID_MSG while holding BUFFER_OWNER_CTAPHID), never preempting. */
    if ((vk_transport_t)vk_atomic_load_u32(&s_active_transport) == requester) {
        return true;
    }

    if (requester != VK_TRANSPORT_USB_CCID) {
        /* CCID intentionally keeps DEVICE_APPLET_SESSION_CCID sticky across idle gaps;
         * preemption is gated by CCID_CanReceive() and apdu_session_can_preempt()
         * (which covers BUFFER_OWNER_CCID, response sources, RAPDU/CAPDU chaining,
         * and unyieldable OpenPGP/PIV state). */
        if (CCID_CanReceive() == 0u ||
            apdu_session_can_preempt() == 0) {
            return false;
        }
    }
    return true;
}

vk_err_t vk_transport_acquire(vk_transport_t transport)
{
    if (transport == VK_TRANSPORT_NONE) {
        return VK_ERR_INVALID_ARG;
    }
    if (s_transport_mutex == NULL) {
        return VK_ERR_STATE;
    }
    if (!vk_transport_can_preempt(transport)) {
        return VK_ERR_BUSY;
    }
    if (vk_mutex_lock(s_transport_mutex, 100u) != VK_OK) {
        return VK_ERR_TIMEOUT;
    }
    if (!vk_transport_can_preempt(transport)) {
        vk_mutex_unlock(s_transport_mutex);
        return VK_ERR_BUSY;
    }

    vk_transport_t prev = (vk_transport_t)vk_atomic_load_u32(&s_active_transport);
    if (prev != VK_TRANSPORT_NONE && prev != transport) {
        /* Clear previous transport's applet security state & registered selectors,
         * EXCEPT when CTAPHID already owns the live session / PKE RX staging buffer
         * (e.g. a background CCID GetSlotStatus ran between CTAPHID frames). */
        const bool preserve_ctaphid_session =
            (transport == VK_TRANSPORT_USB_CTAPHID) &&
            (device_applet_session_owner() == DEVICE_APPLET_SESSION_CTAPHID || CTAPHID_TxBusy() != 0u);
        if (!preserve_ctaphid_session) {
            device_applet_context_reset();
        }
        if (prev == VK_TRANSPORT_USB_CCID) {
            device_applet_session_release(DEVICE_APPLET_SESSION_CCID);
        }
        notify_transport_reset_cbs();
    }
    vk_atomic_store_u32(&s_active_transport, (uint32_t)transport);
    vk_ui_record_activity();
    vk_mutex_unlock(s_transport_mutex);
    return VK_OK;
}

void vk_transport_release(vk_transport_t transport)
{
    if (s_transport_mutex == NULL || transport == VK_TRANSPORT_NONE) {
        return;
    }
    if (vk_mutex_lock(s_transport_mutex, 100u) == VK_OK) {
        if ((vk_transport_t)vk_atomic_load_u32(&s_active_transport) == transport) {
            vk_atomic_store_u32(&s_active_transport, (uint32_t)VK_TRANSPORT_NONE);
        }
        if ((vk_transport_t)vk_atomic_load_u32(&s_busy_transport) == transport) {
            vk_atomic_store_u32(&s_busy_transport, (uint32_t)VK_TRANSPORT_NONE);
        }
        vk_mutex_unlock(s_transport_mutex);
    }
}

vk_transport_t vk_transport_current(void)
{
    return (vk_transport_t)vk_atomic_load_u32(&s_active_transport);
}

void vk_transport_set_busy(vk_transport_t transport, bool busy)
{
    if (transport == VK_TRANSPORT_NONE) {
        return;
    }
    if (busy) {
        vk_atomic_store_u32(&s_busy_transport, (uint32_t)transport);
    } else {
        (void)vk_atomic_cas_u32(&s_busy_transport, (uint32_t)transport, (uint32_t)VK_TRANSPORT_NONE);
    }
}

vk_transport_t vk_transport_get_busy(void)
{
    return (vk_transport_t)vk_atomic_load_u32(&s_busy_transport);
}

void vk_transport_enter_dispatch(vk_transport_t transport, vk_transport_dispatch_guard_t *guard)
{
    if (guard == NULL) {
        return;
    }
    memset(guard, 0, sizeof(*guard));
    guard->transport = transport;
    if (transport == VK_TRANSPORT_NONE) {
        return;
    }

    const vk_transport_t prev_active = (vk_transport_t)vk_atomic_load_u32(&s_active_transport);
    guard->prev_active = prev_active;

    const bool took_busy = vk_atomic_cas_u32(&s_busy_transport,
                                             (uint32_t)VK_TRANSPORT_NONE,
                                             (uint32_t)transport);
    const vk_transport_t busy_now = (vk_transport_t)vk_atomic_load_u32(&s_busy_transport);
    guard->took_busy = took_busy;

    if (took_busy || busy_now == transport) {
        /* Align s_active_transport without invoking device_applet_context_reset()
         * (which would call ctap_poweroff() and zero live PKE RX staging). Clear
         * stale cross-transport callbacks (e.g. WebUSB s_oath_selected) before
         * installing the new pending UI context. */
        if (prev_active != VK_TRANSPORT_NONE && prev_active != transport) {
            notify_transport_reset_cbs();
        }
        vk_atomic_store_u32(&s_active_transport, (uint32_t)transport);
        guard->restore_active = false;
    } else {
        /* Another transport currently holds an active busy lease (e.g. WebUSB 0x61xx
         * chain started in the same tick): temporarily scope s_active_transport for
         * UP prompt/keepalive matching and restore prev_active on return. */
        vk_atomic_store_u32(&s_active_transport, (uint32_t)transport);
        guard->restore_active = true;
    }
}

void vk_transport_leave_dispatch(const vk_transport_dispatch_guard_t *guard)
{
    if (guard == NULL || guard->transport == VK_TRANSPORT_NONE) {
        return;
    }
    if (guard->restore_active) {
        (void)vk_atomic_cas_u32(&s_active_transport,
                                (uint32_t)guard->transport,
                                (uint32_t)guard->prev_active);
    }
    if (guard->took_busy) {
        (void)vk_atomic_cas_u32(&s_busy_transport,
                                (uint32_t)guard->transport,
                                (uint32_t)VK_TRANSPORT_NONE);
    }
}

void vk_webusb_up_set_active(bool active)
{
    vk_atomic_store_bool(&s_webusb_up_active, active);
}

bool vk_webusb_up_is_active(void)
{
    return vk_atomic_load_bool(&s_webusb_up_active);
}

void vk_webusb_cancel_request(void)
{
    vk_atomic_store_u32(&s_webusb_cancel, 1u);
}

void vk_webusb_cancel_clear(void)
{
    vk_atomic_store_u32(&s_webusb_cancel, 0u);
}

bool vk_webusb_cancel_is_set(void)
{
    return vk_atomic_load_u32(&s_webusb_cancel) != 0u;
}

/* ---------- Per-Slot UV Gate & Wrapped wait_for_user_presence ---------- */

vk_up_result_t vk_uv_request(vk_uv_policy_t policy,
                             const char *action_label,
                             uint32_t timeout_ms,
                             vk_up_poll_cb_t poll_cb,
                             void *poll_ctx)
{
    if (policy == VK_UV_POLICY_NONE) {
        return VK_UP_RESULT_CONFIRMED;
    }
    return vk_ui_prompt_confirm("Confirm?",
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
    vk_transport_t cur = vk_transport_current();

    /* Battery NFC prompts do not require USB readiness */
    if (cur != VK_TRANSPORT_NFC && !device_usb_ready()) {
        return true;
    }

    if (cur == VK_TRANSPORT_USB_WEBUSB) {
        return vk_webusb_cancel_is_set();
    }

    if (cur == VK_TRANSPORT_NFC) {
        return false;
    }

    if (ctx->entry == WAIT_ENTRY_CTAPHID) {
        if (CTAPHID_Loop(1) == LOOP_CANCEL) {
            return true;
        }
        uint32_t now = device_get_tick();
        if ((now - ctx->last_keepalive_ms) >= 100u) {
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

    const vk_transport_t cur = vk_transport_current();
    const vk_transport_t ctx_tr = (cur != VK_TRANSPORT_NONE)
                                      ? cur
                                      : ((entry == WAIT_ENTRY_CTAPHID) ? VK_TRANSPORT_USB_CTAPHID
                                                                       : VK_TRANSPORT_USB_CCID);
    const bool is_webusb = (cur == VK_TRANSPORT_USB_WEBUSB);
    if (is_webusb) {
        vk_webusb_up_set_active(true);
    }

    char ctx_title[24] = {0};
    char ctx_detail[96] = {0};
    vk_up_result_t res;
    if (vk_ui_get_pending_context(ctx_tr, ctx_title, sizeof(ctx_title), ctx_detail, sizeof(ctx_detail))) {
        res = vk_ui_prompt_confirm(ctx_title,
                                   ctx_detail,
                                   VK_CFG_UP_TIMEOUT_MS,
                                   up_keepalive_poll_cb,
                                   &poll_ctx);
    } else {
        const char *label = is_webusb
                                ? "WebUSB Confirm"
                                : ((cur == VK_TRANSPORT_NFC)
                                       ? "NFC Confirm"
                                       : ((entry == WAIT_ENTRY_CTAPHID) ? "FIDO2 Confirm"
                                                                        : "Card Sign Confirm"));
        res = vk_uv_request(VK_UV_POLICY_TOUCH,
                            label,
                            VK_CFG_UP_TIMEOUT_MS,
                            up_keepalive_poll_cb,
                            &poll_ctx);
    }
    vk_ui_clear_pending_context();

    if (is_webusb) {
        vk_webusb_up_set_active(false);
    }

    vk_ui_show_status("Ready",
                      vk_power_get_vbat_mv(),
                      vk_power_is_vbus_present());

    switch (res) {
    case VK_UP_RESULT_CONFIRMED:
        vk_ui_record_activity();
        return USER_PRESENCE_OK;
    case VK_UP_RESULT_REJECTED:
        return USER_PRESENCE_CANCEL;
    case VK_UP_RESULT_TIMEOUT:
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
    const bool is_webusb = (vk_transport_current() == VK_TRANSPORT_USB_WEBUSB);
    if (is_webusb) {
        vk_webusb_up_set_active(true);
    }
    vk_up_result_t res = vk_ui_prompt_confirm("Reset Confirm",
                                              "Erase FIDO2 keys?\nPress OK to confirm",
                                              VK_CFG_UP_TIMEOUT_MS,
                                              up_keepalive_poll_cb,
                                              &poll_ctx);
    vk_ui_clear_pending_context();
    if (is_webusb) {
        vk_webusb_up_set_active(false);
    }
    vk_ui_show_status("Ready",
                      vk_power_get_vbat_mv(),
                      vk_power_is_vbus_present());
    return (res == VK_UP_RESULT_CONFIRMED) ? 0 : -1;
}

/* ---------- Lifecycle & Shutdown Zeroization ---------- */

vk_err_t vk_canokey_init(void)
{
    if (s_transport_mutex == NULL) {
        vk_err_t err = vk_mutex_create(&s_transport_mutex);
        if (err != VK_OK) {
            return err;
        }
    }

    vk_atomic_store_u32(&s_active_transport, (uint32_t)VK_TRANSPORT_NONE);
    vk_atomic_store_u32(&s_busy_transport, (uint32_t)VK_TRANSPORT_NONE);

    device_init();
    init_apdu_buffer();
    (void)vk_applet_hooks_reconcile_orphans();
    vk_log_i(TAG, "CanoKey core initialized (FIDO2 CTAP2 + OpenPGP v3.4 + PIV + OATH; admin disabled)");
    return VK_OK;
}

void vk_canokey_task_step(void)
{
    device_loop();
    device_update_led();
    vk_ui_service();
}

void vk_zeroize_session_ram(void)
{
    /* Clear cached OpenPGP PW1, PIV PIN, CTAP ClientPIN tokens, applet session owners & APDU scratch */
    device_applet_session_clear();
    notify_transport_reset_cbs();
}

vk_err_t vk_factory_reset(void)
{
    vk_log_w(TAG, "Executing local VeriKey factory reset");
    vk_zeroize_session_ram();
    return vk_lfs_format_and_reset();
}
