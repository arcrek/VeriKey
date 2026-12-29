#ifndef VK_HOST_SIM_MOCK_HAL_H
#define VK_HOST_SIM_MOCK_HAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "vk_hal_bus.h"
#include "vk_hal_ota.h"

/* Deterministic mock clock & scripted BTN_OK event control */
void mock_hal_reset_all(void);
void mock_time_set_us(uint64_t us);
void mock_time_advance_us(uint64_t delta_us);

/* USB mount state */
void mock_usb_set_mounted(bool mounted);

/* OLED I2C probe/write injection */
void mock_i2c_set_oled_present(bool present);
uint32_t mock_i2c_get_write_count(void);

/* Scripted GPIO button levels (active-low: pressed == low == false) */
typedef void (*mock_delay_hook_t)(uint64_t now_us, void *ctx);
void mock_gpio_set_btn_pressed(vk_gpio_pin_t pin, bool pressed);
void mock_set_delay_hook(mock_delay_hook_t hook, void *ctx);

/* OTA backend control & inspection */
void mock_ota_set_preset(const char *preset);
void mock_ota_set_mcu_and_format(uint8_t mcu_id, uint8_t ota_format);
void mock_ota_set_begin_result(vk_err_t res);
void mock_ota_set_header_result(vk_err_t res);
uint32_t mock_ota_get_begin_count(void);
uint32_t mock_ota_get_commit_count(void);
uint32_t mock_ota_get_bytes_written(void);
uint32_t mock_get_reboot_count(void);

#endif /* VK_HOST_SIM_MOCK_HAL_H */
