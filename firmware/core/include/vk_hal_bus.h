#ifndef VK_HAL_BUS_H
#define VK_HAL_BUS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "vk_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * VeriKey Peripheral Bus & GPIO HAL Contract (Pure C, SDK-agnostic)
 *
 * Used by firmware/modules/ (oled_ssd1306, input_buttons, nfc_pn7160, se_trustm)
 * so module drivers compile identically across ESP-IDF, Zephyr, and host-sim.
 */

/* ---------- Logical Bus & Pin Identifiers ---------- */

typedef enum {
    VK_I2C_BUS_OLED = 0, /* Dedicated exterior OLED bus (I2C_NUM_0 / i2c1) */
    VK_I2C_BUS_NFC  = 1, /* Dedicated PN7160A1HN NFC bus (i2c2) */
    VK_I2C_BUS_SE   = 2, /* Dedicated internal SE bus (ESP32-S3 I2C_NUM_1) */
} vk_i2c_bus_t;

typedef enum {
    VK_SPI_BUS_NFC  = 0, /* Optional PN7160B1HN SPI bus */
} vk_spi_bus_t;

typedef enum {
    VK_PIN_BTN_OK     = 0,
    VK_PIN_BTN_UP     = 1,
    VK_PIN_BTN_DOWN   = 2,
    VK_PIN_BTN_BACK   = 3,
    VK_PIN_NFC_IRQ    = 4,
    VK_PIN_NFC_VEN    = 5,
    VK_PIN_SE_RST     = 6,
    VK_PIN_STATUS_LED = 7,
    VK_PIN_VBUS_SENSE = 8,
    VK_PIN_INVALID    = 0xFFFFu,
} vk_gpio_pin_t;

/* ---------- I2C Operations ---------- */

vk_err_t vk_i2c_probe(vk_i2c_bus_t bus_id, uint8_t addr_7bit, uint32_t timeout_ms);

vk_err_t vk_i2c_write(vk_i2c_bus_t bus_id, uint8_t addr_7bit,
                      const uint8_t *tx_buf, size_t tx_len,
                      uint32_t timeout_ms);

vk_err_t vk_i2c_read(vk_i2c_bus_t bus_id, uint8_t addr_7bit,
                     uint8_t *rx_buf, size_t rx_len,
                     uint32_t timeout_ms);

vk_err_t vk_i2c_write_read(vk_i2c_bus_t bus_id, uint8_t addr_7bit,
                           const uint8_t *tx_buf, size_t tx_len,
                           uint8_t *rx_buf, size_t rx_len,
                           uint32_t timeout_ms);

/* ---------- SPI Operations ---------- */

vk_err_t vk_spi_xfer(vk_spi_bus_t bus_id,
                     const uint8_t *tx_buf, uint8_t *rx_buf,
                     size_t len, uint32_t timeout_ms);

/* ---------- GPIO & Interrupt Operations ---------- */

typedef enum {
    VK_GPIO_DIR_INPUT  = 0,
    VK_GPIO_DIR_OUTPUT = 1,
} vk_gpio_dir_t;

typedef enum {
    VK_GPIO_PULL_NONE = 0,
    VK_GPIO_PULL_UP   = 1,
    VK_GPIO_PULL_DOWN = 2,
} vk_gpio_pull_t;

typedef enum {
    VK_GPIO_IRQ_NONE    = 0,
    VK_GPIO_IRQ_RISING  = 1,
    VK_GPIO_IRQ_FALLING = 2,
    VK_GPIO_IRQ_BOTH    = 3,
} vk_gpio_irq_edge_t;

typedef struct {
    vk_gpio_dir_t  dir;
    vk_gpio_pull_t pull;
    bool           initial_high;
} vk_gpio_cfg_t;

typedef void (*vk_gpio_irq_cb_t)(vk_gpio_pin_t pin_id, void *ctx);

vk_err_t vk_gpio_config(vk_gpio_pin_t pin_id, const vk_gpio_cfg_t *cfg);
vk_err_t vk_gpio_read(vk_gpio_pin_t pin_id, bool *out_high);
vk_err_t vk_gpio_write(vk_gpio_pin_t pin_id, bool high);
vk_err_t vk_gpio_irq_register(vk_gpio_pin_t pin_id,
                              vk_gpio_irq_edge_t edge,
                              vk_gpio_irq_cb_t cb,
                              void *ctx);
vk_err_t vk_gpio_irq_enable(vk_gpio_pin_t pin_id, bool enable);

#ifdef __cplusplus
}
#endif

#endif /* VK_HAL_BUS_H */
