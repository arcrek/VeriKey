#ifndef VK_HAL_PLATFORM_H
#define VK_HAL_PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "vk_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * VeriKey Platform HAL Contract (Pure C, SDK-agnostic)
 *
 * Implemented per target port:
 *   - firmware/ports/esp32s3/hal/esp_platform.c   (ESP-IDF / FreeRTOS)
 *   - firmware/ports/stm32u585/hal/stm32_platform.c (Zephyr RTOS)
 *   - firmware/host_sim/mock_hal.c                (Linux POSIX host-sim)
 */

/* ---------- Time & Delay ---------- */

uint64_t vk_time_us(void);
uint32_t vk_time_ms(void);
void vk_delay_ms(uint32_t ms);

/* One-shot timer callback hook used by canokey-core device_set_timeout() */
typedef void (*vk_timeout_cb_t)(void);
vk_err_t vk_timeout_set(vk_timeout_cb_t cb, uint16_t timeout_ms);

/* ---------- Secure Memory Zeroization ---------- */

/**
 * Compiler-barrier-safe zeroization that cannot be optimized away by dead-store
 * elimination or LTO. Used for transient keys, PIN caches, and digest buffers.
 */
void vk_zeroize(void *buf, size_t len);

/* ---------- Mutex ---------- */

typedef struct vk_mutex *vk_mutex_t;

vk_err_t vk_mutex_create(vk_mutex_t *out_mutex);
void vk_mutex_destroy(vk_mutex_t mutex);
vk_err_t vk_mutex_lock(vk_mutex_t mutex, uint32_t timeout_ms);
void vk_mutex_unlock(vk_mutex_t mutex);

/* ---------- Atomic Helpers (Lock-Free / ISR-Safe) ---------- */

static inline uint32_t vk_atomic_load_u32(const volatile uint32_t *ptr)
{
    return __atomic_load_n(ptr, __ATOMIC_ACQUIRE);
}

static inline void vk_atomic_store_u32(volatile uint32_t *ptr, uint32_t val)
{
    __atomic_store_n(ptr, val, __ATOMIC_RELEASE);
}

static inline bool vk_atomic_cas_u32(volatile uint32_t *ptr, uint32_t expect, uint32_t desired)
{
    uint32_t expected = expect;
    return __atomic_compare_exchange_n(ptr, &expected, desired, false,
                                       __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

static inline bool vk_atomic_load_bool(const volatile bool *ptr)
{
    return __atomic_load_n(ptr, __ATOMIC_ACQUIRE);
}

static inline void vk_atomic_store_bool(volatile bool *ptr, bool val)
{
    __atomic_store_n(ptr, val, __ATOMIC_RELEASE);
}

/* ---------- Logging ---------- */

typedef enum {
    VK_LOG_ERROR = 0,
    VK_LOG_WARN  = 1,
    VK_LOG_INFO  = 2,
    VK_LOG_DEBUG = 3,
} vk_log_level_t;

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 3, 4)))
#endif
void vk_log_write(vk_log_level_t level, const char *tag, const char *fmt, ...);

#define vk_log_e(tag, fmt, ...) vk_log_write(VK_LOG_ERROR, (tag), (fmt), ##__VA_ARGS__)
#define vk_log_w(tag, fmt, ...) vk_log_write(VK_LOG_WARN,  (tag), (fmt), ##__VA_ARGS__)
#define vk_log_i(tag, fmt, ...) vk_log_write(VK_LOG_INFO,  (tag), (fmt), ##__VA_ARGS__)
#define vk_log_d(tag, fmt, ...) vk_log_write(VK_LOG_DEBUG, (tag), (fmt), ##__VA_ARGS__)

/* ---------- Device Lifecycle, Identity & Shutdown ---------- */

typedef void (*vk_shutdown_cb_t)(void);

void vk_reboot(void);
vk_err_t vk_get_device_uid(uint8_t *out_uid, size_t max_len, size_t *out_len);
vk_err_t vk_register_shutdown_cb(vk_shutdown_cb_t cb);

/* ---------- Power Management & Status LED Hooks ---------- */

#define VK_WAKE_SRC_BTN_OK  (1u << 0)
#define VK_WAKE_SRC_VBUS    (1u << 1)
#define VK_WAKE_SRC_NFC_IRQ (1u << 2)

vk_err_t vk_power_hal_init(void);
bool vk_power_is_vbus_present(void);
uint16_t vk_power_get_vbat_mv(void);
vk_err_t vk_power_enter_sleep(uint32_t wake_sources_mask);
void vk_power_set_activity_led(bool on);

#ifdef __cplusplus
}
#endif

#endif /* VK_HAL_PLATFORM_H */
