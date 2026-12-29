/*
 * VeriKey Pure-C SSD1306 / SH1106 0.92" OLED Driver (vk_hal_bus.h)
 *
 * - Zero SDK includes (works identically on ESP-IDF, Zephyr, and host-sim).
 * - Bounded 50 ms I2C timeouts on dedicated VK_I2C_BUS_OLED.
 * - Boot-probe graceful fallback: on I2C NACK, clears VK_FEAT_OLED atomically
 *   in detected_features and falls back to UART logs via vk_log_i().
 */

#include "vk_mod_oled.h"
#include "vk_config.h"
#include "vk_core.h"
#include "vk_hal_bus.h"
#include "vk_hal_platform.h"
#include "vk_hw_cfg.h"

#include <stdio.h>
#include <string.h>

static const char *TAG = "vk_oled";

#if defined(VK_CFG_OLED) && (VK_CFG_OLED == 1)

#define OLED_WIDTH          128u
#define OLED_MAX_PAGES      8u
#define OLED_I2C_TIMEOUT_MS 50u

static uint8_t s_fb[OLED_WIDTH * OLED_MAX_PAGES];
static uint8_t s_oled_pages = 4u;
static uint8_t s_oled_x_offset = 0u;
static uint8_t s_oled_i2c_addr = 0x3Cu;
static bool s_oled_ready = false;
static bool s_oled_powered = false;

/* Compact 5x7 ASCII font (printable 0x20..0x7E) */
static const uint8_t s_font5x7[95][5] = {
    {0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x5F,0x00,0x00}, {0x00,0x07,0x00,0x07,0x00},
    {0x14,0x7F,0x14,0x7F,0x14}, {0x24,0x2A,0x7F,0x2A,0x12}, {0x23,0x13,0x08,0x64,0x62},
    {0x36,0x49,0x55,0x22,0x50}, {0x00,0x05,0x03,0x00,0x00}, {0x00,0x1C,0x22,0x41,0x00},
    {0x00,0x41,0x22,0x1C,0x00}, {0x14,0x08,0x3E,0x08,0x14}, {0x08,0x08,0x3E,0x08,0x08},
    {0x00,0x50,0x30,0x00,0x00}, {0x08,0x08,0x08,0x08,0x08}, {0x00,0x60,0x60,0x00,0x00},
    {0x20,0x10,0x08,0x04,0x02}, {0x3E,0x51,0x49,0x45,0x3E}, {0x00,0x42,0x7F,0x40,0x00},
    {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4B,0x31}, {0x18,0x14,0x12,0x7F,0x10},
    {0x27,0x45,0x45,0x45,0x39}, {0x3C,0x4A,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1E}, {0x00,0x36,0x36,0x00,0x00},
    {0x00,0x56,0x36,0x00,0x00}, {0x08,0x14,0x22,0x41,0x00}, {0x14,0x14,0x14,0x14,0x14},
    {0x00,0x41,0x22,0x14,0x08}, {0x02,0x01,0x51,0x09,0x06}, {0x32,0x49,0x79,0x41,0x3E},
    {0x7E,0x11,0x11,0x11,0x7E}, {0x7F,0x49,0x49,0x49,0x36}, {0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x22,0x1C}, {0x7F,0x49,0x49,0x49,0x41}, {0x7F,0x09,0x09,0x09,0x01},
    {0x3E,0x41,0x49,0x49,0x7A}, {0x7F,0x08,0x08,0x08,0x7F}, {0x00,0x41,0x7F,0x41,0x00},
    {0x20,0x40,0x41,0x3F,0x01}, {0x7F,0x08,0x14,0x22,0x41}, {0x7F,0x40,0x40,0x40,0x40},
    {0x7F,0x02,0x0C,0x02,0x7F}, {0x7F,0x04,0x08,0x10,0x7F}, {0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06}, {0x3E,0x41,0x51,0x21,0x5E}, {0x7F,0x09,0x19,0x29,0x46},
    {0x46,0x49,0x49,0x49,0x31}, {0x01,0x01,0x7F,0x01,0x01}, {0x3F,0x40,0x40,0x40,0x3F},
    {0x1F,0x20,0x40,0x20,0x1F}, {0x3F,0x40,0x38,0x40,0x3F}, {0x63,0x14,0x08,0x14,0x63},
    {0x07,0x08,0x70,0x08,0x07}, {0x61,0x51,0x49,0x45,0x43}, {0x00,0x7F,0x41,0x41,0x00},
    {0x02,0x04,0x08,0x10,0x20}, {0x00,0x41,0x41,0x7F,0x00}, {0x04,0x02,0x01,0x02,0x04},
    {0x40,0x40,0x40,0x40,0x40}, {0x00,0x01,0x02,0x04,0x00}, {0x20,0x54,0x54,0x54,0x78},
    {0x7F,0x48,0x44,0x44,0x38}, {0x38,0x44,0x44,0x44,0x20}, {0x38,0x44,0x44,0x48,0x7F},
    {0x38,0x54,0x54,0x54,0x18}, {0x08,0x7E,0x09,0x01,0x02}, {0x0C,0x52,0x52,0x52,0x3E},
    {0x7F,0x08,0x04,0x04,0x78}, {0x00,0x44,0x7D,0x40,0x00}, {0x20,0x40,0x44,0x3D,0x00},
    {0x7F,0x10,0x28,0x44,0x00}, {0x00,0x41,0x7F,0x40,0x00}, {0x7C,0x04,0x18,0x04,0x78},
    {0x7C,0x08,0x04,0x04,0x78}, {0x38,0x44,0x44,0x44,0x38}, {0x7C,0x14,0x14,0x14,0x08},
    {0x08,0x14,0x14,0x18,0x7C}, {0x7C,0x08,0x04,0x04,0x08}, {0x48,0x54,0x54,0x54,0x20},
    {0x04,0x3F,0x44,0x40,0x20}, {0x3C,0x40,0x40,0x20,0x7C}, {0x1C,0x20,0x40,0x20,0x1C},
    {0x3C,0x40,0x30,0x40,0x3C}, {0x44,0x28,0x10,0x28,0x44}, {0x0C,0x50,0x50,0x50,0x3C},
    {0x44,0x64,0x54,0x4C,0x44}, {0x00,0x08,0x36,0x41,0x00}, {0x00,0x00,0x7F,0x00,0x00},
    {0x00,0x41,0x36,0x08,0x00}, {0x10,0x08,0x08,0x10,0x08}
};

static vk_err_t oled_send_cmds(const uint8_t *cmds, size_t len)
{
    uint8_t pkt[32];
    if (len + 1u > sizeof(pkt)) {
        return VK_ERR_INVALID_ARG;
    }
    pkt[0] = 0x00u; /* Co=0, D/C#=0: command stream */
    memcpy(pkt + 1u, cmds, len);
    return vk_i2c_write(VK_I2C_BUS_OLED, s_oled_i2c_addr,
                        pkt, len + 1u, OLED_I2C_TIMEOUT_MS);
}

static void draw_text_page(uint8_t page, const char *text, bool inverted)
{
    if (page >= s_oled_pages || page >= OLED_MAX_PAGES) {
        return;
    }
    uint8_t *row = &s_fb[(size_t)page * OLED_WIDTH];
    memset(row, inverted ? 0xFFu : 0x00u, OLED_WIDTH);
    if (text == NULL) {
        return;
    }

    uint8_t x = inverted ? 1u : 0u;
    for (size_t i = 0; text[i] != '\0' && (x + 6u) <= OLED_WIDTH; ++i) {
        unsigned char uc = (unsigned char)text[i];
        char c = (uc >= 0x20u && uc <= 0x7Eu) ? (char)uc : '?';
        const uint8_t *glyph = s_font5x7[c - 0x20];
        if (inverted) {
            for (uint8_t col = 0; col < 5u; ++col) {
                row[x + col] = (uint8_t)(~glyph[col]);
            }
            row[x + 5u] = 0xFFu;
        } else {
            memcpy(&row[x], glyph, 5u);
            row[x + 5u] = 0x00u;
        }
        x = (uint8_t)(x + 6u);
    }
}

static void flush_fb(void)
{
    if (!s_oled_ready || !s_oled_powered) {
        return;
    }
    const uint8_t col_off = s_oled_x_offset;
    uint8_t row_pkt[1u + OLED_WIDTH];
    row_pkt[0] = 0x40u; /* Co=0, D/C#=1: GDDRAM data stream */

    for (uint8_t page = 0; page < s_oled_pages && page < OLED_MAX_PAGES; ++page) {
        uint8_t page_cmds[3] = {
            (uint8_t)(0xB0u | page),
            (uint8_t)(0x00u | (col_off & 0x0Fu)),
            (uint8_t)(0x10u | ((col_off >> 4) & 0x0Fu)),
        };
        if (oled_send_cmds(page_cmds, sizeof(page_cmds)) != VK_OK) {
            vk_log_w(TAG, "OLED page %u cmd failed — isolated on OLED I2C bus", (unsigned)page);
            return;
        }
        memcpy(row_pkt + 1u, &s_fb[(size_t)page * OLED_WIDTH], OLED_WIDTH);
        if (vk_i2c_write(VK_I2C_BUS_OLED, s_oled_i2c_addr,
                         row_pkt, sizeof(row_pkt), OLED_I2C_TIMEOUT_MS) != VK_OK) {
            vk_log_w(TAG, "OLED page %u data flush failed", (unsigned)page);
            return;
        }
    }
}

vk_err_t vk_mod_oled_init(void)
{
    s_oled_ready = false;
    s_oled_powered = false;

    if (!vk_hw_cfg_oled_enabled()) {
        s_oled_pages = 0u;
        vk_features_set_detected(VK_FEAT_OLED, false);
        vk_log_i(TAG, "OLED disabled in hw_cfg; using headless UART logs");
        return VK_OK;
    }

    const uint8_t height = vk_hw_cfg_oled_height();
    s_oled_pages    = (uint8_t)(height / 8u);
    s_oled_x_offset = vk_hw_cfg_oled_x_offset();
    s_oled_i2c_addr = vk_hw_cfg_oled_i2c_addr();

    /* Bounded 50 ms boot probe so a missing or disconnected OLED never stalls boot */
    vk_err_t err = vk_i2c_probe(VK_I2C_BUS_OLED, s_oled_i2c_addr, OLED_I2C_TIMEOUT_MS);
    if (err != VK_OK) {
        vk_features_set_detected(VK_FEAT_OLED, false);
        vk_log_w(TAG, "OLED 0x%02X NACK/absent (%s); falling back to headless UART logs",
                 (unsigned)s_oled_i2c_addr, vk_err_to_name(err));
        return err;
    }

    const uint8_t mux_ratio = (uint8_t)(height - 1u);
    const uint8_t com_pins  = (height == 32u) ? 0x02u : 0x12u;

    const uint8_t init_seq[] = {
        0xAEu,            /* Display OFF */
        0xD5u, 0x80u,     /* Clock divide ratio / oscillator freq */
        0xA8u, mux_ratio, /* Multiplex ratio (31 for 128x32, 63 for 128x64) */
        0xD3u, 0x00u,     /* Display offset = 0 */
        0x40u,            /* Start line = 0 */
        0x8Du, 0x14u,     /* Enable charge pump */
        0x20u, 0x02u,     /* Page addressing mode (compatible with SSD1306 & SH1106) */
        0xA1u,            /* Segment remap (col 127 -> SEG0) */
        0xC8u,            /* COM output scan direction remapped */
        0xDAu, com_pins,  /* COM pins hardware configuration */
        0x81u, 0x7Fu,     /* Contrast */
        0xD9u, 0xF1u,     /* Pre-charge period */
        0xDBu, 0x40u,     /* VCOMH deselect level */
        0xA4u,            /* Entire display ON follows RAM */
        0xA6u,            /* Normal (non-inverted) display */
        0xAFu,            /* Display ON */
    };

    err = oled_send_cmds(init_seq, sizeof(init_seq));
    if (err != VK_OK) {
        vk_features_set_detected(VK_FEAT_OLED, false);
        vk_log_w(TAG, "OLED init sequence failed (%s); falling back to headless UART logs",
                 vk_err_to_name(err));
        return err;
    }

    memset(s_fb, 0, sizeof(s_fb));
    s_oled_ready = true;
    s_oled_powered = true;
    vk_features_set_detected(VK_FEAT_OLED, true);
    vk_mod_oled_show_3lines("VeriKey v1.0", "USB FIDO2/CCID", "Ready");
    return VK_OK;
}

bool vk_mod_oled_is_present(void)
{
    return s_oled_ready;
}

bool vk_mod_oled_is_powered(void)
{
    return s_oled_ready && s_oled_powered;
}

uint8_t vk_mod_oled_get_pages(void)
{
    if (!vk_hw_cfg_oled_enabled()) {
        return 0u;
    }
    return s_oled_ready ? s_oled_pages : (uint8_t)(vk_hw_cfg_oled_height() / 8u);
}

void vk_mod_oled_set_power(bool on)
{
    if (!s_oled_ready || s_oled_powered == on) {
        return;
    }
    const uint8_t cmd = on ? 0xAFu : 0xAEu;
    if (oled_send_cmds(&cmd, 1u) == VK_OK) {
        s_oled_powered = on;
        if (on) {
            flush_fb();
        }
    }
}

void vk_mod_oled_clear(void)
{
    if (!s_oled_ready) {
        return;
    }
    memset(s_fb, 0, sizeof(s_fb));
    flush_fb();
}

void vk_mod_oled_begin_frame(void)
{
    memset(s_fb, 0, sizeof(s_fb));
}

void vk_mod_oled_draw_line(uint8_t page, const char *text, bool inverted)
{
    draw_text_page(page, text, inverted);
}

void vk_mod_oled_draw_hline(uint8_t page, uint8_t bit_row)
{
    if (page >= s_oled_pages || page >= OLED_MAX_PAGES || bit_row >= 8u) {
        return;
    }
    uint8_t *row = &s_fb[(size_t)page * OLED_WIDTH];
    const uint8_t mask = (uint8_t)(1u << bit_row);
    for (size_t x = 0; x < OLED_WIDTH; ++x) {
        row[x] |= mask;
    }
}

void vk_mod_oled_flush(void)
{
    flush_fb();
}

void vk_mod_oled_show_3lines(const char *line0, const char *line1, const char *line2)
{
    if (!s_oled_ready) {
        vk_log_i(TAG, "[OLED] %s | %s | %s",
                 line0 ? line0 : "",
                 line1 ? line1 : "",
                 line2 ? line2 : "");
        return;
    }
    memset(s_fb, 0, sizeof(s_fb));
    draw_text_page(0u, line0, false);
    draw_text_page(1u, line1, false);
    draw_text_page(2u, line2, false);
    flush_fb();
}

void vk_mod_oled_show_status(const char *status_line, uint16_t vbat_mv, bool vbus_present)
{
    if (!s_oled_ready) {
        vk_log_i(TAG, "[OLED] VeriKey | %s | %s %umV",
                 status_line ? status_line : "Ready",
                 vbus_present ? "USB" : "BAT",
                 (unsigned)vbat_mv);
        return;
    }
    char line2[24];
    snprintf(line2, sizeof(line2), "%s %u.%02uV",
             vbus_present ? "USB" : "BAT",
             (unsigned)(vbat_mv / 1000u),
             (unsigned)((vbat_mv % 1000u) / 10u));
    vk_mod_oled_show_3lines("VeriKey", status_line ? status_line : "Ready", line2);
}

void vk_mod_oled_power_off(void)
{
    vk_mod_oled_set_power(false);
}

#else /* VK_CFG_OLED == 0 — Compile-time minimal headless build */

vk_err_t vk_mod_oled_init(void)
{
    vk_features_set_detected(VK_FEAT_OLED, false);
    vk_log_i(TAG, "OLED module disabled at compile time (VK_CFG_OLED=0); using UART logs");
    return VK_OK;
}

bool vk_mod_oled_is_present(void)
{
    return false;
}

bool vk_mod_oled_is_powered(void)
{
    return false;
}

uint8_t vk_mod_oled_get_pages(void)
{
    return 0u;
}

void vk_mod_oled_set_power(bool on)
{
    (void)on;
}

void vk_mod_oled_clear(void) {}

void vk_mod_oled_begin_frame(void) {}

void vk_mod_oled_draw_line(uint8_t page, const char *text, bool inverted)
{
    (void)page;
    (void)text;
    (void)inverted;
}

void vk_mod_oled_draw_hline(uint8_t page, uint8_t bit_row)
{
    (void)page;
    (void)bit_row;
}

void vk_mod_oled_flush(void) {}

void vk_mod_oled_show_3lines(const char *line0, const char *line1, const char *line2)
{
    vk_log_i(TAG, "[OLED] %s | %s | %s",
             line0 ? line0 : "",
             line1 ? line1 : "",
             line2 ? line2 : "");
}

void vk_mod_oled_show_status(const char *status_line, uint16_t vbat_mv, bool vbus_present)
{
    vk_log_i(TAG, "[OLED] VeriKey | %s | %s %umV",
             status_line ? status_line : "Ready",
             vbus_present ? "USB" : "BAT",
             (unsigned)vbat_mv);
}

void vk_mod_oled_power_off(void) {}

#endif /* VK_CFG_OLED == 1 */
