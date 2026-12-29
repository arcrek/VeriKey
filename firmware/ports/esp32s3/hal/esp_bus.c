/*
 * VeriKey ESP32-S3 Peripheral Bus & GPIO HAL (esp_driver_i2c + esp_driver_gpio)
 *
 * - Isolated exterior OLED I2C_NUM_0 with runtime SDA/SCL from vk_hw_cfg.
 * - Maps logical vk_gpio_pin_t IDs dynamically from vk_hw_cfg_get_active().
 */

#include "vk_hal_bus.h"
#include "vk_hw_cfg.h"
#include "board_pins.h"

#include "sdkconfig.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_log.h"

static const char *TAG = "vk_esp_bus";

/* ---------- I2C Master (I2C_NUM_0 for Exterior OLED) ---------- */

static i2c_master_bus_handle_t s_i2c0_bus = NULL;
static i2c_master_dev_handle_t s_i2c0_dev = NULL;
static uint8_t s_i2c0_dev_addr = 0u;
static uint8_t s_i2c0_sda = VK_HW_CFG_PIN_NONE;
static uint8_t s_i2c0_scl = VK_HW_CFG_PIN_NONE;

static vk_err_t ensure_i2c_bus(vk_i2c_bus_t bus_id)
{
    if (bus_id != VK_I2C_BUS_OLED) {
        return VK_ERR_NOT_SUPPORTED;
    }

    const vk_hw_cfg_v1_t *hc = vk_hw_cfg_get_active();
    if (!vk_hw_cfg_oled_enabled() ||
        hc->pin_oled_sda == VK_HW_CFG_PIN_NONE ||
        hc->pin_oled_scl == VK_HW_CFG_PIN_NONE ||
        hc->pin_oled_sda > 48u ||
        hc->pin_oled_scl > 48u) {
        return VK_ERR_NOT_SUPPORTED;
    }

    if (s_i2c0_bus != NULL) {
        if (s_i2c0_sda == hc->pin_oled_sda && s_i2c0_scl == hc->pin_oled_scl) {
            return VK_OK;
        }
        /* Runtime pins changed: tear down existing bus cleanly before re-init */
        if (s_i2c0_dev != NULL) {
            (void)i2c_master_bus_rm_device(s_i2c0_dev);
            s_i2c0_dev = NULL;
            s_i2c0_dev_addr = 0u;
        }
        (void)i2c_del_master_bus(s_i2c0_bus);
        s_i2c0_bus = NULL;
        s_i2c0_sda = VK_HW_CFG_PIN_NONE;
        s_i2c0_scl = VK_HW_CFG_PIN_NONE;
    }

    i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = (gpio_num_t)hc->pin_oled_scl,
        .sda_io_num = (gpio_num_t)hc->pin_oled_sda,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&bus_cfg, &s_i2c0_bus);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "I2C0 init failed (SDA=GPIO%u SCL=GPIO%u: %s)",
                 (unsigned)hc->pin_oled_sda, (unsigned)hc->pin_oled_scl, esp_err_to_name(err));
        return VK_ERR_IO;
    }
    s_i2c0_sda = hc->pin_oled_sda;
    s_i2c0_scl = hc->pin_oled_scl;
    return VK_OK;
}

static vk_err_t ensure_i2c_dev(vk_i2c_bus_t bus_id, uint8_t addr_7bit, i2c_master_dev_handle_t *out_dev)
{
    vk_err_t err = ensure_i2c_bus(bus_id);
    if (err != VK_OK) {
        return err;
    }
    if (s_i2c0_dev != NULL && s_i2c0_dev_addr == addr_7bit) {
        *out_dev = s_i2c0_dev;
        return VK_OK;
    }
    if (s_i2c0_dev != NULL) {
        (void)i2c_master_bus_rm_device(s_i2c0_dev);
        s_i2c0_dev = NULL;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr_7bit,
        .scl_speed_hz = CONFIG_VERIKEY_OLED_I2C_FREQ_HZ,
    };
    if (i2c_master_bus_add_device(s_i2c0_bus, &dev_cfg, &s_i2c0_dev) != ESP_OK) {
        return VK_ERR_IO;
    }
    s_i2c0_dev_addr = addr_7bit;
    *out_dev = s_i2c0_dev;
    return VK_OK;
}

vk_err_t vk_i2c_probe(vk_i2c_bus_t bus_id, uint8_t addr_7bit, uint32_t timeout_ms)
{
    vk_err_t err = ensure_i2c_bus(bus_id);
    if (err != VK_OK) {
        return err;
    }
    esp_err_t rc = i2c_master_probe(s_i2c0_bus, addr_7bit, (int)timeout_ms);
    if (rc == ESP_OK) return VK_OK;
    if (rc == ESP_ERR_TIMEOUT) return VK_ERR_TIMEOUT;
    return VK_ERR_IO;
}

vk_err_t vk_i2c_write(vk_i2c_bus_t bus_id, uint8_t addr_7bit,
                      const uint8_t *tx_buf, size_t tx_len,
                      uint32_t timeout_ms)
{
    if (tx_buf == NULL || tx_len == 0u) {
        return VK_ERR_INVALID_ARG;
    }
    i2c_master_dev_handle_t dev = NULL;
    vk_err_t err = ensure_i2c_dev(bus_id, addr_7bit, &dev);
    if (err != VK_OK) {
        return err;
    }
    esp_err_t rc = i2c_master_transmit(dev, tx_buf, tx_len, (int)timeout_ms);
    if (rc == ESP_OK) return VK_OK;
    if (rc == ESP_ERR_TIMEOUT) return VK_ERR_TIMEOUT;
    return VK_ERR_IO;
}

vk_err_t vk_i2c_read(vk_i2c_bus_t bus_id, uint8_t addr_7bit,
                     uint8_t *rx_buf, size_t rx_len,
                     uint32_t timeout_ms)
{
    if (rx_buf == NULL || rx_len == 0u) {
        return VK_ERR_INVALID_ARG;
    }
    i2c_master_dev_handle_t dev = NULL;
    vk_err_t err = ensure_i2c_dev(bus_id, addr_7bit, &dev);
    if (err != VK_OK) {
        return err;
    }
    esp_err_t rc = i2c_master_receive(dev, rx_buf, rx_len, (int)timeout_ms);
    if (rc == ESP_OK) return VK_OK;
    if (rc == ESP_ERR_TIMEOUT) return VK_ERR_TIMEOUT;
    return VK_ERR_IO;
}

vk_err_t vk_i2c_write_read(vk_i2c_bus_t bus_id, uint8_t addr_7bit,
                           const uint8_t *tx_buf, size_t tx_len,
                           uint8_t *rx_buf, size_t rx_len,
                           uint32_t timeout_ms)
{
    if (tx_buf == NULL || tx_len == 0u || rx_buf == NULL || rx_len == 0u) {
        return VK_ERR_INVALID_ARG;
    }
    i2c_master_dev_handle_t dev = NULL;
    vk_err_t err = ensure_i2c_dev(bus_id, addr_7bit, &dev);
    if (err != VK_OK) {
        return err;
    }
    esp_err_t rc = i2c_master_transmit_receive(dev, tx_buf, tx_len, rx_buf, rx_len, (int)timeout_ms);
    if (rc == ESP_OK) return VK_OK;
    if (rc == ESP_ERR_TIMEOUT) return VK_ERR_TIMEOUT;
    return VK_ERR_IO;
}

/* ---------- SPI (Reserved) ---------- */

vk_err_t vk_spi_xfer(vk_spi_bus_t bus_id,
                     const uint8_t *tx_buf, uint8_t *rx_buf,
                     size_t len, uint32_t timeout_ms)
{
    (void)bus_id;
    (void)tx_buf;
    (void)rx_buf;
    (void)len;
    (void)timeout_ms;
    return VK_ERR_NOT_SUPPORTED;
}

/* ---------- GPIO Mapping ---------- */

static bool assign_valid_gpio(uint8_t p, gpio_num_t *out_gpio)
{
    if (p == VK_HW_CFG_PIN_NONE || p > 48u) {
        return false;
    }
    *out_gpio = (gpio_num_t)p;
    return true;
}

static bool map_pin(vk_gpio_pin_t pin_id, gpio_num_t *out_gpio)
{
    const vk_hw_cfg_v1_t *hc = vk_hw_cfg_get_active();

    switch (pin_id) {
    case VK_PIN_BTN_OK:
        return assign_valid_gpio(hc->pin_btn_ok, out_gpio);
    case VK_PIN_BTN_UP:
        return vk_hw_cfg_nav_enabled() && assign_valid_gpio(hc->pin_btn_up, out_gpio);
    case VK_PIN_BTN_DOWN:
        return vk_hw_cfg_nav_enabled() && assign_valid_gpio(hc->pin_btn_down, out_gpio);
    case VK_PIN_BTN_BACK:
        return vk_hw_cfg_nav_enabled() && assign_valid_gpio(hc->pin_btn_back, out_gpio);
    case VK_PIN_SE_RST:
        *out_gpio = VERIKEY_PIN_SE050_ENA;
        return true;
    case VK_PIN_VBUS_SENSE:
        return vk_hw_cfg_battery_enabled() && assign_valid_gpio(hc->pin_vbus_sense, out_gpio);
    case VK_PIN_STATUS_LED:
        return vk_hw_cfg_led_enabled() && assign_valid_gpio(hc->pin_status_led, out_gpio);
    default:
        return false;
    }
}

vk_err_t vk_gpio_config(vk_gpio_pin_t pin_id, const vk_gpio_cfg_t *cfg)
{
    gpio_num_t gpio;
    if (cfg == NULL || !map_pin(pin_id, &gpio)) {
        return VK_ERR_INVALID_ARG;
    }

    gpio_config_t io = {
        .pin_bit_mask = (1ULL << gpio),
        .mode = (cfg->dir == VK_GPIO_DIR_OUTPUT) ? GPIO_MODE_OUTPUT : GPIO_MODE_INPUT,
        .pull_up_en = (cfg->pull == VK_GPIO_PULL_UP) ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
        .pull_down_en = (cfg->pull == VK_GPIO_PULL_DOWN) ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    if (gpio_config(&io) != ESP_OK) {
        return VK_ERR_IO;
    }
    if (cfg->dir == VK_GPIO_DIR_OUTPUT) {
        (void)gpio_set_level(gpio, cfg->initial_high ? 1 : 0);
    }
    return VK_OK;
}

vk_err_t vk_gpio_read(vk_gpio_pin_t pin_id, bool *out_high)
{
    gpio_num_t gpio;
    if (out_high == NULL || !map_pin(pin_id, &gpio)) {
        return VK_ERR_INVALID_ARG;
    }
    *out_high = (gpio_get_level(gpio) != 0);
    return VK_OK;
}

vk_err_t vk_gpio_write(vk_gpio_pin_t pin_id, bool high)
{
    gpio_num_t gpio;
    if (!map_pin(pin_id, &gpio)) {
        return VK_ERR_INVALID_ARG;
    }
    return (gpio_set_level(gpio, high ? 1 : 0) == ESP_OK) ? VK_OK : VK_ERR_IO;
}

vk_err_t vk_gpio_irq_register(vk_gpio_pin_t pin_id,
                              vk_gpio_irq_edge_t edge,
                              vk_gpio_irq_cb_t cb,
                              void *ctx)
{
    (void)pin_id;
    (void)edge;
    (void)cb;
    (void)ctx;
    return VK_ERR_NOT_SUPPORTED;
}

vk_err_t vk_gpio_irq_enable(vk_gpio_pin_t pin_id, bool enable)
{
    (void)pin_id;
    (void)enable;
    return VK_ERR_NOT_SUPPORTED;
}
