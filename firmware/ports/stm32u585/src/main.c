/*
 * VeriKey STM32U585 Main Entry Point (Zephyr RTOS Non-TF-M TZEN=0 Bring-Up)
 *
 * Boot sequence:
 *   1. Register shutdown zeroization callback (zeroizes DRAM applet PIN caches).
 *   2. Initialize Crypto HAL (pre-mount ZMS kv_partition keys + PSA + Ed25519 + HW TRNG).
 *   3. Mount 128-bit ECC aligned internal flash LittleFS (`canokey_lfs_partition`)
 *      and install CanoKey applets (admin permanently excluded -> 0x6A82).
 *   4. Initialize hybrid UI (OLED on i2c1 with 50 ms boot-probe fallback + mandatory BTN_OK).
 *   5. Initialize CanoKey core and start Zephyr usbd 3-interface composite device.
 *   6. Spawn dedicated `canokey_thread` with 16 KB stack for RSA/ECC/CBOR/APDU processing.
 */

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "board_pins.h"
#include "usbd_verikey.h"
#include "vk_config.h"
#include "vk_core.h"
#include "vk_hal_crypto.h"
#include "vk_hal_ota.h"
#include "vk_hal_platform.h"
#include "vk_mod_buttons.h"
#include "vk_usb_core.h"

#include <applets.h>

LOG_MODULE_REGISTER(verikey_main, LOG_LEVEL_INF);

#define VK_CANOKEY_THREAD_STACK_SIZE 16384
#define VK_CANOKEY_THREAD_PRIORITY   5

K_THREAD_STACK_DEFINE(s_canokey_stack, VK_CANOKEY_THREAD_STACK_SIZE);
static struct k_thread s_canokey_thread;

static void verikey_shutdown_handler(void)
{
    vk_zeroize_session_ram();
}

static void verikey_idle_poweroff_cb(void)
{
    applets_poweroff();
}

static void canokey_thread_entry(void *p1, void *p2, void *p3)
{
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    LOG_INF("canokey_thread started (stack=%uB, preset=%s)",
            (unsigned)VK_CANOKEY_THREAD_STACK_SIZE, VK_CFG_BOARD_PRESET);

    bool ota_rollback_cancelled = false;
    uint32_t healthy_passes = 0u;

    for (;;) {
        vk_canokey_task_step();

        vk_btn_t btn = vk_mod_buttons_poll();
        if (btn != VK_BTN_NONE) {
            vk_ui_show_status(vk_usb_is_mounted() ? "USB Connected" : "Ready",
                              vk_power_get_vbat_mv(),
                              vk_power_is_vbus_present());
        }

        /* Defer OTA boot-health confirmation until canokey_thread runs cleanly AND
         * either USB mounts OR physical BTN_OK is pressed on battery boot. */
        if (!ota_rollback_cancelled) {
            if (healthy_passes < 10u) {
                healthy_passes++;
            }
            const bool vbus_present = vk_power_is_vbus_present();
            const bool usb_ok = vk_usb_is_mounted();
            const bool battery_user_confirmed = (!vbus_present && btn == VK_BTN_OK);

            if (healthy_passes >= 10u && (usb_ok || battery_user_confirmed)) {
                if (vk_ota_confirm_boot_health() == VK_OK) {
                    LOG_INF("Boot health confirmed (vbus=%d, usb=%d, btn_ok=%d)",
                            (int)vbus_present, (int)usb_ok, (int)battery_user_confirmed);
                }
                ota_rollback_cancelled = true;
            }
        }

        k_msleep(5);
    }
}

int main(void)
{
    /* 1. Register shutdown/panic handler to zeroize DRAM applet PIN caches */
    if (vk_register_shutdown_cb(verikey_shutdown_handler) != VK_OK) {
        LOG_ERR("Failed to register shutdown zeroization callback");
        vk_reboot();
    }

    LOG_INF("VeriKey STM32U585 booting (WeAct STM32U585CIU6, TZEN=0, preset=%s)",
            VK_CFG_BOARD_PRESET);

    /* 2. Crypto HAL (pre-mount ZMS kv_partition keys + PSA + Ed25519 + HW TRNG) */
    if (vk_crypto_hal_init() != VK_OK) {
        LOG_ERR("Crypto HAL initialization failed — halting");
        return -1;
    }

    /* 3. 128-bit ECC internal flash LittleFS (`canokey_lfs_partition`) + applets */
    if (vk_lfs_init() != VK_OK) {
        LOG_ERR("LittleFS initialization failed — halting");
        return -1;
    }

    /* 4. Hybrid UI (OLED on i2c1 with boot-probe fallback + mandatory BTN_OK) */
    if (vk_ui_init(verikey_idle_poweroff_cb) != VK_OK) {
        LOG_ERR("UI initialization failed — halting");
        return -1;
    }

    /* 5. CanoKey Core & Zephyr usbd 3-interface Composite */
    if (vk_canokey_init() != VK_OK || vk_stm32_usb_init() != VK_OK) {
        LOG_ERR("Core/USB initialization failed — halting");
        return -1;
    }

    vk_ui_show_status("Ready",
                      vk_power_get_vbat_mv(),
                      vk_power_is_vbus_present());

    /* 6. Spawn dedicated canokey_thread (>= 16 KB stack) */
    k_tid_t tid = k_thread_create(&s_canokey_thread,
                                  s_canokey_stack,
                                  K_THREAD_STACK_SIZEOF(s_canokey_stack),
                                  canokey_thread_entry,
                                  NULL, NULL, NULL,
                                  VK_CANOKEY_THREAD_PRIORITY,
                                  0,
                                  K_NO_WAIT);
    k_thread_name_set(tid, "canokey_thread");

    return 0;
}
