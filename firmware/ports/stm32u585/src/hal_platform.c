/*
 * VeriKey STM32U585 Platform & Power HAL (Zephyr RTOS)
 *
 * - Monotonic microsecond/millisecond time via k_uptime_ticks()
 * - One-shot timeout timer dispatched safely on system workqueue
 * - Compiler-barrier-safe zeroization via mbedtls_platform_zeroize()
 * - k_mutex wrappers, Zephyr LOG routing, hwinfo STM32 96-bit UID
 * - Shutdown callback invocation before cold reboot or fatal error
 */

#include "vk_hal_platform.h"
#include "board_pins.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/sys/reboot.h>

#include <mbedtls/platform_util.h>

LOG_MODULE_REGISTER(verikey, LOG_LEVEL_INF);

/* ---------- Time, Delay & One-Shot Timeout ---------- */

static struct k_spinlock s_timeout_lock;
static vk_timeout_cb_t s_timeout_cb = NULL;
static bool s_timeout_running = false;
static bool s_timeout_cancelled_in_flight = false;
static k_tid_t s_timeout_running_tid = NULL;
static vk_timeout_cb_t s_timeout_rearmed_cb = NULL;
static uint16_t s_timeout_rearmed_ms = 0u;

static void timeout_work_handler(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(s_timeout_work, timeout_work_handler);

static void timeout_work_handler(struct k_work *work)
{
    ARG_UNUSED(work);

    k_spinlock_key_t key = k_spin_lock(&s_timeout_lock);
    /* Ignore stale work item if cancelled or rescheduled for a later deadline.
     * Note: K_WORK_RUNNING is always set while inside this handler, so mask to
     * DELAYED/QUEUED/CANCELING instead of k_work_delayable_is_pending(). */
    const int work_busy = k_work_delayable_busy_get(&s_timeout_work);
    if (s_timeout_cb == NULL ||
        (work_busy & (K_WORK_DELAYED | K_WORK_QUEUED | K_WORK_CANCELING)) != 0) {
        k_spin_unlock(&s_timeout_lock, key);
        return;
    }
    vk_timeout_cb_t cb = s_timeout_cb;
    s_timeout_cb = NULL;
    s_timeout_running = true;
    s_timeout_cancelled_in_flight = false;
    s_timeout_running_tid = k_current_get();
    s_timeout_rearmed_cb = NULL;
    s_timeout_rearmed_ms = 0u;
    k_spin_unlock(&s_timeout_lock, key);

    cb();

    key = k_spin_lock(&s_timeout_lock);
    const bool should_rearm = (!s_timeout_cancelled_in_flight &&
                               s_timeout_rearmed_cb != NULL &&
                               s_timeout_rearmed_ms > 0u);
    vk_timeout_cb_t next_cb = s_timeout_rearmed_cb;
    uint16_t next_ms = s_timeout_rearmed_ms;
    s_timeout_running = false;
    s_timeout_cancelled_in_flight = false;
    s_timeout_running_tid = NULL;
    s_timeout_rearmed_cb = NULL;
    s_timeout_rearmed_ms = 0u;
    if (should_rearm) {
        s_timeout_cb = next_cb;
        (void)k_work_reschedule(&s_timeout_work, K_MSEC(next_ms));
    }
    k_spin_unlock(&s_timeout_lock, key);
}

uint64_t vk_time_us(void)
{
    int64_t ticks = k_uptime_ticks();
    return (ticks > 0) ? k_ticks_to_us_floor64((uint64_t)ticks) : 0ULL;
}

uint32_t vk_time_ms(void)
{
    int64_t ms = k_uptime_get();
    return (ms > 0) ? (uint32_t)ms : 0u;
}

void vk_delay_ms(uint32_t ms)
{
    if (ms > 0u) {
        k_msleep((int32_t)ms);
    }
}

vk_err_t vk_timeout_set(vk_timeout_cb_t cb, uint16_t timeout_ms)
{
    k_spinlock_key_t key = k_spin_lock(&s_timeout_lock);

    /* Self-rearm from inside the executing timeout callback (e.g. CCID_TimeExtensionLoop):
     * honor only if no external thread cancelled/replaced the timer while in flight. */
    if (s_timeout_running && !k_is_in_isr() && k_current_get() == s_timeout_running_tid) {
        if (!s_timeout_cancelled_in_flight) {
            s_timeout_rearmed_cb = cb;
            s_timeout_rearmed_ms = (cb != NULL) ? timeout_ms : 0u;
        }
        k_spin_unlock(&s_timeout_lock, key);
        return VK_OK;
    }

    if (s_timeout_running) {
        s_timeout_cancelled_in_flight = true;
    }
    s_timeout_cb = cb;
    if (cb != NULL && timeout_ms > 0u) {
        (void)k_work_reschedule(&s_timeout_work, K_MSEC(timeout_ms));
    } else {
        (void)k_work_cancel_delayable(&s_timeout_work);
    }
    k_spin_unlock(&s_timeout_lock, key);
    return VK_OK;
}

/* ---------- Secure Memory Zeroization ---------- */

void vk_zeroize(void *buf, size_t len)
{
    if (buf != NULL && len > 0u) {
        mbedtls_platform_zeroize(buf, len);
    }
}

/* ---------- Mutex ---------- */

struct vk_mutex {
    struct k_mutex handle;
};

vk_err_t vk_mutex_create(vk_mutex_t *out_mutex)
{
    if (out_mutex == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    struct vk_mutex *m = (struct vk_mutex *)k_calloc(1u, sizeof(struct vk_mutex));
    if (m == NULL) {
        return VK_ERR_NO_MEM;
    }
    if (k_mutex_init(&m->handle) != 0) {
        k_free(m);
        return VK_ERR_STATE;
    }
    *out_mutex = m;
    return VK_OK;
}

void vk_mutex_destroy(vk_mutex_t mutex)
{
    if (mutex != NULL) {
        k_free(mutex);
    }
}

vk_err_t vk_mutex_lock(vk_mutex_t mutex, uint32_t timeout_ms)
{
    if (mutex == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    k_timeout_t to = (timeout_ms == UINT32_MAX) ? K_FOREVER : K_MSEC(timeout_ms);
    int rc = k_mutex_lock(&mutex->handle, to);
    return (rc == 0) ? VK_OK : VK_ERR_TIMEOUT;
}

void vk_mutex_unlock(vk_mutex_t mutex)
{
    if (mutex != NULL) {
        (void)k_mutex_unlock(&mutex->handle);
    }
}

/* ---------- Logging ---------- */

void vk_log_write(vk_log_level_t level, const char *tag, const char *fmt, ...)
{
    if (fmt == NULL) {
        return;
    }
    char msg[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);

    const char *tag_str = tag ? tag : "vk";
    switch (level) {
    case VK_LOG_ERROR:
        LOG_ERR("[%s] %s", tag_str, msg);
        break;
    case VK_LOG_WARN:
        LOG_WRN("[%s] %s", tag_str, msg);
        break;
    case VK_LOG_DEBUG:
        LOG_DBG("[%s] %s", tag_str, msg);
        break;
    case VK_LOG_INFO:
    default:
        LOG_INF("[%s] %s", tag_str, msg);
        break;
    }
}

/* ---------- Lifecycle, STM32 96-bit UID & Shutdown Callbacks ---------- */

#define VK_MAX_SHUTDOWN_CBS 4u

static vk_shutdown_cb_t s_shutdown_cbs[VK_MAX_SHUTDOWN_CBS];
static size_t s_shutdown_cb_count = 0u;

static void run_shutdown_cbs(void)
{
    for (size_t i = 0u; i < s_shutdown_cb_count; ++i) {
        if (s_shutdown_cbs[i] != NULL) {
            s_shutdown_cbs[i]();
        }
    }
}

void vk_reboot(void)
{
    run_shutdown_cbs();
    LOG_PANIC();
    sys_reboot(SYS_REBOOT_COLD);
    CODE_UNREACHABLE;
}

vk_err_t vk_get_device_uid(uint8_t *out_uid, size_t max_len, size_t *out_len)
{
    if (out_uid == NULL || max_len < 6u) {
        return VK_ERR_INVALID_ARG;
    }
    ssize_t n = hwinfo_get_device_id(out_uid, max_len);
    if (n < 4) {
        return VK_ERR_IO;
    }
    if (out_len != NULL) {
        *out_len = (size_t)n;
    }
    return VK_OK;
}

vk_err_t vk_register_shutdown_cb(vk_shutdown_cb_t cb)
{
    if (cb == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    for (size_t i = 0u; i < s_shutdown_cb_count; ++i) {
        if (s_shutdown_cbs[i] == cb) {
            return VK_OK;
        }
    }
    if (s_shutdown_cb_count >= VK_MAX_SHUTDOWN_CBS) {
        return VK_ERR_NO_MEM;
    }
    s_shutdown_cbs[s_shutdown_cb_count++] = cb;
    return VK_OK;
}

/* Zeroize DRAM applet PIN caches on Zephyr fatal fault/panic before halt */
void k_sys_fatal_error_handler(unsigned int reason, const struct arch_esf *esf)
{
    ARG_UNUSED(esf);
    run_shutdown_cbs();
    LOG_ERR("Fatal system error (reason=%u) — session RAM zeroized, halting", reason);
    LOG_PANIC();
    for (;;) {
        k_cpu_idle();
    }
}

/* ---------- Power Management & Onboard Status LED ---------- */

#if DT_NODE_HAS_STATUS(DT_ALIAS(led0), okay)
static const struct gpio_dt_spec s_status_led = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);
static bool s_led_ready = false;
#endif

vk_err_t vk_power_hal_init(void)
{
#if DT_NODE_HAS_STATUS(DT_ALIAS(led0), okay)
    if (gpio_is_ready_dt(&s_status_led)) {
        if (gpio_pin_configure_dt(&s_status_led, GPIO_OUTPUT_INACTIVE) == 0) {
            s_led_ready = true;
        }
    }
#endif
    return VK_OK;
}

bool vk_power_is_vbus_present(void)
{
#if defined(CONFIG_VERIKEY_HAS_BATTERY_SENSE) && (CONFIG_VERIKEY_HAS_BATTERY_SENSE == 1)
    /* External VBUS sense divider wiring is board-specific; default true until wired */
    return true;
#else
    return true;
#endif
}

uint16_t vk_power_get_vbat_mv(void)
{
    return 5000u;
}

vk_err_t vk_power_enter_sleep(uint32_t wake_sources_mask)
{
    ARG_UNUSED(wake_sources_mask);
    return VK_ERR_NOT_SUPPORTED;
}

void vk_power_set_activity_led(bool on)
{
#if DT_NODE_HAS_STATUS(DT_ALIAS(led0), okay)
    if (s_led_ready) {
        (void)gpio_pin_set_dt(&s_status_led, on ? 1 : 0);
    }
#else
    ARG_UNUSED(on);
#endif
}
