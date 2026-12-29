/*
 * VeriKey STM32U585 Peripheral Bus & GPIO HAL (Zephyr I2C / SPI / GPIO)
 *
 * - Dedicated exterior OLED bus: i2c1 (PB6 SCL, PB7 SDA, 400 kHz)
 * - Dedicated Phase 4 NFC bus:   i2c2 (PB10 SCL, PB14 SDA, 400 kHz)
 * - Raw physical-level GPIO read/write matching vk_hal_bus.h semantics
 *   (so pure-C input_buttons.c active-low logic stays 100% portable).
 * - Full GPIO edge-interrupt callback support for Phase 4 PN7160 IRQ.
 */

#include "vk_hal_bus.h"
#include "board_pins.h"

#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(vk_stm32_bus, LOG_LEVEL_INF);

/* ---------- I2C Bus Mapping ---------- */

static const struct device *get_i2c_dev(vk_i2c_bus_t bus_id)
{
    switch (bus_id) {
#if DT_NODE_HAS_STATUS(DT_ALIAS(vk_i2c_oled), okay)
    case VK_I2C_BUS_OLED:
        return DEVICE_DT_GET(DT_ALIAS(vk_i2c_oled));
#endif
#if DT_NODE_HAS_STATUS(DT_ALIAS(vk_i2c_nfc), okay)
    case VK_I2C_BUS_NFC:
        return DEVICE_DT_GET(DT_ALIAS(vk_i2c_nfc));
#endif
    default:
        return NULL;
    }
}

static vk_err_t map_i2c_err(int rc)
{
    if (rc == 0) {
        return VK_OK;
    }
    if (rc == -ETIMEDOUT || rc == -EAGAIN) {
        return VK_ERR_TIMEOUT;
    }
    if (rc == -EINVAL) {
        return VK_ERR_INVALID_ARG;
    }
    return VK_ERR_IO;
}

vk_err_t vk_i2c_probe(vk_i2c_bus_t bus_id, uint8_t addr_7bit, uint32_t timeout_ms)
{
    ARG_UNUSED(timeout_ms);
    const struct device *dev = get_i2c_dev(bus_id);
    if (dev == NULL) {
        return VK_ERR_NOT_SUPPORTED;
    }
    if (!device_is_ready(dev)) {
        return VK_ERR_IO;
    }

    struct i2c_msg msg = {
        .buf = NULL,
        .len = 0u,
        .flags = I2C_MSG_WRITE | I2C_MSG_STOP,
    };
    int rc = i2c_transfer(dev, &msg, 1u, addr_7bit);
    return map_i2c_err(rc);
}

vk_err_t vk_i2c_write(vk_i2c_bus_t bus_id, uint8_t addr_7bit,
                      const uint8_t *tx_buf, size_t tx_len,
                      uint32_t timeout_ms)
{
    ARG_UNUSED(timeout_ms);
    if (tx_buf == NULL || tx_len == 0u) {
        return VK_ERR_INVALID_ARG;
    }
    const struct device *dev = get_i2c_dev(bus_id);
    if (dev == NULL) {
        return VK_ERR_NOT_SUPPORTED;
    }
    if (!device_is_ready(dev)) {
        return VK_ERR_IO;
    }
    return map_i2c_err(i2c_write(dev, tx_buf, (uint32_t)tx_len, addr_7bit));
}

vk_err_t vk_i2c_read(vk_i2c_bus_t bus_id, uint8_t addr_7bit,
                     uint8_t *rx_buf, size_t rx_len,
                     uint32_t timeout_ms)
{
    ARG_UNUSED(timeout_ms);
    if (rx_buf == NULL || rx_len == 0u) {
        return VK_ERR_INVALID_ARG;
    }
    const struct device *dev = get_i2c_dev(bus_id);
    if (dev == NULL) {
        return VK_ERR_NOT_SUPPORTED;
    }
    if (!device_is_ready(dev)) {
        return VK_ERR_IO;
    }
    return map_i2c_err(i2c_read(dev, rx_buf, (uint32_t)rx_len, addr_7bit));
}

vk_err_t vk_i2c_write_read(vk_i2c_bus_t bus_id, uint8_t addr_7bit,
                           const uint8_t *tx_buf, size_t tx_len,
                           uint8_t *rx_buf, size_t rx_len,
                           uint32_t timeout_ms)
{
    ARG_UNUSED(timeout_ms);
    if (tx_buf == NULL || tx_len == 0u || rx_buf == NULL || rx_len == 0u) {
        return VK_ERR_INVALID_ARG;
    }
    const struct device *dev = get_i2c_dev(bus_id);
    if (dev == NULL) {
        return VK_ERR_NOT_SUPPORTED;
    }
    if (!device_is_ready(dev)) {
        return VK_ERR_IO;
    }
    return map_i2c_err(i2c_write_read(dev, addr_7bit, tx_buf, tx_len, rx_buf, rx_len));
}

/* ---------- SPI (Reserved for optional PN7160B1HN SPI transport) ---------- */

vk_err_t vk_spi_xfer(vk_spi_bus_t bus_id,
                     const uint8_t *tx_buf, uint8_t *rx_buf,
                     size_t len, uint32_t timeout_ms)
{
    ARG_UNUSED(bus_id);
    ARG_UNUSED(tx_buf);
    ARG_UNUSED(rx_buf);
    ARG_UNUSED(len);
    ARG_UNUSED(timeout_ms);
    return VK_ERR_NOT_SUPPORTED;
}

/* ---------- GPIO Mapping & Raw Pin-Level Operations ---------- */

static const struct gpio_dt_spec s_pin_btn_ok   = GPIO_DT_SPEC_GET(DT_ALIAS(vk_btn_ok), gpios);
static const struct gpio_dt_spec s_pin_btn_up   = GPIO_DT_SPEC_GET(DT_ALIAS(vk_btn_up), gpios);
static const struct gpio_dt_spec s_pin_btn_down = GPIO_DT_SPEC_GET(DT_ALIAS(vk_btn_down), gpios);
static const struct gpio_dt_spec s_pin_btn_back = GPIO_DT_SPEC_GET(DT_ALIAS(vk_btn_back), gpios);
static const struct gpio_dt_spec s_pin_nfc_irq  = GPIO_DT_SPEC_GET(DT_ALIAS(vk_nfc_irq), gpios);
static const struct gpio_dt_spec s_pin_nfc_ven  = GPIO_DT_SPEC_GET(DT_ALIAS(vk_nfc_ven), gpios);
static const struct gpio_dt_spec s_pin_led      = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);

static const struct gpio_dt_spec *resolve_pin(vk_gpio_pin_t pin_id)
{
    switch (pin_id) {
    case VK_PIN_BTN_OK:     return &s_pin_btn_ok;
    case VK_PIN_BTN_UP:     return &s_pin_btn_up;
    case VK_PIN_BTN_DOWN:   return &s_pin_btn_down;
    case VK_PIN_BTN_BACK:   return &s_pin_btn_back;
    case VK_PIN_NFC_IRQ:    return &s_pin_nfc_irq;
    case VK_PIN_NFC_VEN:    return &s_pin_nfc_ven;
    case VK_PIN_STATUS_LED: return &s_pin_led;
    default:                return NULL;
    }
}

vk_err_t vk_gpio_config(vk_gpio_pin_t pin_id, const vk_gpio_cfg_t *cfg)
{
    const struct gpio_dt_spec *spec = resolve_pin(pin_id);
    if (spec == NULL || cfg == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    if (!gpio_is_ready_dt(spec)) {
        return VK_ERR_IO;
    }

    gpio_flags_t flags = 0;
    if (cfg->dir == VK_GPIO_DIR_OUTPUT) {
        flags = GPIO_OUTPUT | (cfg->initial_high ? GPIO_OUTPUT_INIT_HIGH : GPIO_OUTPUT_INIT_LOW);
    } else {
        flags = GPIO_INPUT;
    }
    if (cfg->pull == VK_GPIO_PULL_UP) {
        flags |= GPIO_PULL_UP;
    } else if (cfg->pull == VK_GPIO_PULL_DOWN) {
        flags |= GPIO_PULL_DOWN;
    }

    /* Use raw gpio_pin_configure() without DT active-low inversion so
     * vk_gpio_read/write always report physical pin levels identically across MCUs. */
    int rc = gpio_pin_configure(spec->port, spec->pin, flags);
    return (rc == 0) ? VK_OK : VK_ERR_IO;
}

vk_err_t vk_gpio_read(vk_gpio_pin_t pin_id, bool *out_high)
{
    const struct gpio_dt_spec *spec = resolve_pin(pin_id);
    if (spec == NULL || out_high == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    int val = gpio_pin_get_raw(spec->port, spec->pin);
    if (val < 0) {
        return VK_ERR_IO;
    }
    *out_high = (val != 0);
    return VK_OK;
}

vk_err_t vk_gpio_write(vk_gpio_pin_t pin_id, bool high)
{
    const struct gpio_dt_spec *spec = resolve_pin(pin_id);
    if (spec == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    int rc = gpio_pin_set_raw(spec->port, spec->pin, high ? 1 : 0);
    return (rc == 0) ? VK_OK : VK_ERR_IO;
}

/* ---------- GPIO Interrupt Registration (Phase 4 PN7160 IRQ Ready) ---------- */

#define VK_MAX_GPIO_IRQ_SLOTS 4u

typedef struct {
    bool               in_use;
    vk_gpio_pin_t      pin_id;
    const struct gpio_dt_spec *spec;
    vk_gpio_irq_edge_t edge;
    vk_gpio_irq_cb_t   cb;
    void              *ctx;
    struct gpio_callback z_cb;
} vk_gpio_irq_slot_t;

static vk_gpio_irq_slot_t s_irq_slots[VK_MAX_GPIO_IRQ_SLOTS];

static void zephyr_gpio_isr_bridge(const struct device *port,
                                   struct gpio_callback *cb_struct,
                                   gpio_port_pins_t pins)
{
    ARG_UNUSED(port);
    ARG_UNUSED(pins);
    vk_gpio_irq_slot_t *slot = CONTAINER_OF(cb_struct, vk_gpio_irq_slot_t, z_cb);
    if (slot->cb != NULL) {
        slot->cb(slot->pin_id, slot->ctx);
    }
}

static gpio_flags_t map_irq_edge(vk_gpio_irq_edge_t edge)
{
    switch (edge) {
    case VK_GPIO_IRQ_RISING:  return GPIO_INT_EDGE_RISING;
    case VK_GPIO_IRQ_FALLING: return GPIO_INT_EDGE_FALLING;
    case VK_GPIO_IRQ_BOTH:    return GPIO_INT_EDGE_BOTH;
    case VK_GPIO_IRQ_NONE:
    default:                  return GPIO_INT_DISABLE;
    }
}

static vk_gpio_irq_slot_t *find_irq_slot(vk_gpio_pin_t pin_id)
{
    for (size_t i = 0u; i < VK_MAX_GPIO_IRQ_SLOTS; ++i) {
        if (s_irq_slots[i].in_use && s_irq_slots[i].pin_id == pin_id) {
            return &s_irq_slots[i];
        }
    }
    return NULL;
}

vk_err_t vk_gpio_irq_register(vk_gpio_pin_t pin_id,
                              vk_gpio_irq_edge_t edge,
                              vk_gpio_irq_cb_t cb,
                              void *ctx)
{
    const struct gpio_dt_spec *spec = resolve_pin(pin_id);
    if (spec == NULL || cb == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    if (!gpio_is_ready_dt(spec)) {
        return VK_ERR_IO;
    }

    vk_gpio_irq_slot_t *slot = find_irq_slot(pin_id);
    if (slot != NULL) {
        (void)gpio_remove_callback(slot->spec->port, &slot->z_cb);
    } else {
        for (size_t i = 0u; i < VK_MAX_GPIO_IRQ_SLOTS; ++i) {
            if (!s_irq_slots[i].in_use) {
                slot = &s_irq_slots[i];
                break;
            }
        }
        if (slot == NULL) {
            return VK_ERR_NO_MEM;
        }
    }

    slot->in_use = true;
    slot->pin_id = pin_id;
    slot->spec = spec;
    slot->edge = edge;
    slot->cb = cb;
    slot->ctx = ctx;

    gpio_init_callback(&slot->z_cb, zephyr_gpio_isr_bridge, BIT(spec->pin));
    if (gpio_add_callback(spec->port, &slot->z_cb) != 0) {
        slot->in_use = false;
        return VK_ERR_IO;
    }

    int rc = gpio_pin_interrupt_configure(spec->port, spec->pin, map_irq_edge(edge));
    if (rc != 0) {
        (void)gpio_remove_callback(spec->port, &slot->z_cb);
        slot->in_use = false;
        return VK_ERR_IO;
    }
    return VK_OK;
}

vk_err_t vk_gpio_irq_enable(vk_gpio_pin_t pin_id, bool enable)
{
    vk_gpio_irq_slot_t *slot = find_irq_slot(pin_id);
    if (slot == NULL) {
        return VK_ERR_NOT_FOUND;
    }
    gpio_flags_t flags = enable ? map_irq_edge(slot->edge) : GPIO_INT_DISABLE;
    int rc = gpio_pin_interrupt_configure(slot->spec->port, slot->spec->pin, flags);
    return (rc == 0) ? VK_OK : VK_ERR_IO;
}
