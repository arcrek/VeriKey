/*
 * VeriKey Core UI Manager, Interactive Menu & Capability Registry (Pure C)
 *
 * - Zero SDK includes (works identically on ESP-IDF, Zephyr, and host-sim).
 * - Owns atomic compiled_features / detected_features bitmasks reported in
 *   76-byte OTA_INFO (0x30) v2.
 * - Adapts automatically between 128x64 (8-page rich layout) and 128x32 (4-page
 *   compact layout) OLED panels while degrading cleanly to UART logs when
 *   OLED is absent or disabled.
 * - Implements Home, Menu, Device Info, Quick Actions (Lock/Clear PINs,
 *   Screen Off with wake-swallow, 2-step Fresh-Edge Factory Reset), and
 *   context-rich scrollable User Presence confirmation overlays.
 */

#include "vk_core.h"
#include "vk_config.h"
#include "vk_hal_ota.h"
#include "vk_hal_platform.h"
#include "vk_hw_cfg.h"
#include "vk_mod_buttons.h"
#include "vk_mod_oled.h"
#include "vk_usb_core.h"

#include <stdio.h>
#include <string.h>

static const char *TAG = "vk_ui";

#define VK_UI_LINE_CHARS        21u
#define VK_UI_MAX_DETAIL_LINES  12u
#define VK_UI_MENU_COUNT        5u
#define VK_UI_INFO_LINE_COUNT   8u
#define VK_UI_NOTICE_MS         1500u
#define VK_UI_MENU_IDLE_MS      30000u
#define VK_UI_HOME_REFRESH_MS   1000u
#define VK_UI_CTX_TITLE_MAX     24u
#define VK_UI_CTX_DETAIL_MAX    96u

static volatile uint32_t s_compiled_features = VK_COMPILED_FEATURES_MASK;
static volatile uint32_t s_detected_features = VK_COMPILED_FEATURES_MASK;

static vk_idle_poweroff_cb_t s_idle_poweroff_cb = NULL;
static volatile uint32_t s_last_activity_ms = 0;
static volatile bool s_idle_cleared = false;

/* Interactive UI state (owned exclusively by core task thread / CPU1) */
static vk_ui_screen_t s_screen = VK_UI_SCREEN_HOME;
static uint8_t s_menu_idx = 0u;
static uint8_t s_info_scroll = 0u;
static size_t s_pk_idx = 0u;
static uint8_t s_pk_detail_scroll = 0u;
static uint32_t s_screen_enter_ms = 0u;
static uint32_t s_last_render_ms = 0u;
static bool s_last_usb_mounted = false;
static bool s_ui_dirty = true;
static char s_status_text[24] = "Ready";
static char s_notice_title[24] = "";
static char s_notice_body[48] = "";

/* Pending sanitized context for next UP prompt */
typedef struct {
    bool           valid;
    vk_transport_t transport;
    char           title[VK_UI_CTX_TITLE_MAX];
    char           detail[VK_UI_CTX_DETAIL_MAX];
} vk_pending_ctx_t;

static vk_pending_ctx_t s_pending_ctx;

static const char *const s_menu_items[VK_UI_MENU_COUNT] = {
    "Passkeys",
    "Device Info",
    "Lock / Clear PINs",
    "Screen Off",
    "Factory Reset",
};

/* ---------- Atomic Hardware Capability Registry ---------- */

void vk_features_init(void)
{
    const uint32_t compiled = VK_COMPILED_FEATURES_MASK;
    uint32_t detected = compiled;
    if (!vk_hw_cfg_oled_enabled()) {
        detected &= ~VK_FEAT_OLED;
    }
    if (!vk_hw_cfg_nav_enabled()) {
        detected &= ~VK_FEAT_NAV_BUTTONS;
    }
    vk_atomic_store_u32(&s_compiled_features, compiled);
    vk_atomic_store_u32(&s_detected_features, detected);
}

uint32_t vk_features_get_compiled(void)
{
    return vk_atomic_load_u32(&s_compiled_features);
}

uint32_t vk_features_get_detected(void)
{
    return vk_atomic_load_u32(&s_detected_features);
}

void vk_features_set_detected(uint32_t feat_bit, bool present)
{
    uint32_t cur = vk_atomic_load_u32(&s_detected_features);
    for (;;) {
        uint32_t next = present ? (cur | feat_bit) : (cur & ~feat_bit);
        if (vk_atomic_cas_u32(&s_detected_features, cur, next)) {
            break;
        }
        cur = vk_atomic_load_u32(&s_detected_features);
    }
}

/* ---------- Sanitization & Line Wrapping Helpers ---------- */

static void sanitize_copy(char *dst, size_t dst_len, const char *src, bool allow_newline)
{
    if (dst == NULL || dst_len == 0u) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    size_t j = 0u;
    for (size_t i = 0u; src[i] != '\0' && (j + 1u) < dst_len; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (c >= 0x20u && c <= 0x7Eu) {
            dst[j++] = (char)c;
        } else if (allow_newline && c == '\n') {
            dst[j++] = '\n';
        } else if (c == '\r') {
            continue;
        } else {
            dst[j++] = '?';
        }
    }
    dst[j] = '\0';
}

static size_t split_wrapped_lines(const char *text,
                                  char lines[VK_UI_MAX_DETAIL_LINES][VK_UI_LINE_CHARS + 1u])
{
    if (text == NULL || text[0] == '\0') {
        lines[0][0] = '\0';
        return 1u;
    }

    size_t count = 0u;
    size_t col = 0u;
    for (size_t i = 0u; text[i] != '\0' && count < VK_UI_MAX_DETAIL_LINES; ++i) {
        unsigned char c = (unsigned char)text[i];
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            lines[count][col] = '\0';
            count++;
            col = 0u;
            continue;
        }
        char out_c = (c >= 0x20u && c <= 0x7Eu) ? (char)c : '?';
        lines[count][col++] = out_c;
        if (col == VK_UI_LINE_CHARS) {
            lines[count][col] = '\0';
            count++;
            col = 0u;
        }
    }
    if (count < VK_UI_MAX_DETAIL_LINES && (col > 0u || count == 0u)) {
        lines[count][col] = '\0';
        count++;
    }
    return count;
}

static void format_header_lr(char out[VK_UI_LINE_CHARS + 1u],
                             const char *left,
                             const char *right)
{
    char lbuf[VK_UI_LINE_CHARS + 1u];
    char rbuf[VK_UI_LINE_CHARS + 1u];
    sanitize_copy(lbuf, sizeof(lbuf), left ? left : "", false);
    sanitize_copy(rbuf, sizeof(rbuf), right ? right : "", false);

    memset(out, ' ', VK_UI_LINE_CHARS);
    out[VK_UI_LINE_CHARS] = '\0';

    size_t rlen = strlen(rbuf);
    if (rlen > VK_UI_LINE_CHARS) {
        rlen = VK_UI_LINE_CHARS;
    }
    size_t max_left = (rlen + 1u < VK_UI_LINE_CHARS) ? (VK_UI_LINE_CHARS - rlen - 1u) : 0u;
    size_t llen = strlen(lbuf);
    if (llen > max_left) {
        llen = max_left;
    }
    if (llen > 0u) {
        memcpy(out, lbuf, llen);
    }
    if (rlen > 0u) {
        memcpy(out + (VK_UI_LINE_CHARS - rlen), rbuf, rlen);
    }
}

static uint32_t get_pin_clear_remaining_sec(void)
{
    if (vk_atomic_load_bool(&s_idle_cleared)) {
        return 0u;
    }
    const uint32_t last = vk_atomic_load_u32(&s_last_activity_ms);
    const uint32_t now = vk_time_ms();
    int32_t idle_ms = (int32_t)(now - last);
    if (idle_ms < 0) {
        idle_ms = 0;
    }
    const uint32_t limit_ms = (uint32_t)VK_CFG_IDLE_PIN_CLEAR_SEC * 1000u;
    if ((uint32_t)idle_ms >= limit_ms) {
        return 0u;
    }
    return (limit_ms - (uint32_t)idle_ms + 999u) / 1000u;
}

/* ---------- Pending Operation Context Registry ---------- */

void vk_ui_set_pending_context(vk_transport_t transport,
                               const char *action_title,
                               const char *detail_text)
{
    if (transport == VK_TRANSPORT_NONE) {
        vk_ui_clear_pending_context();
        return;
    }
    s_pending_ctx.transport = transport;
    sanitize_copy(s_pending_ctx.title, sizeof(s_pending_ctx.title),
                  action_title ? action_title : "", false);
    sanitize_copy(s_pending_ctx.detail, sizeof(s_pending_ctx.detail),
                  detail_text ? detail_text : "", true);
    s_pending_ctx.valid = (s_pending_ctx.title[0] != '\0' || s_pending_ctx.detail[0] != '\0');
}

void vk_ui_clear_pending_context(void)
{
    memset(&s_pending_ctx, 0, sizeof(s_pending_ctx));
}

bool vk_ui_get_pending_context(vk_transport_t transport,
                               char *out_title, size_t title_len,
                               char *out_detail, size_t detail_len)
{
    if (!s_pending_ctx.valid || s_pending_ctx.transport != transport) {
        return false;
    }
    if (out_title != NULL && title_len > 0u) {
        sanitize_copy(out_title, title_len, s_pending_ctx.title, false);
    }
    if (out_detail != NULL && detail_len > 0u) {
        sanitize_copy(out_detail, detail_len, s_pending_ctx.detail, true);
    }
    return true;
}

/* ---------- Screen Rendering (Adaptive 128x64 & 128x32) ---------- */

static void render_home_screen(void)
{
    const uint8_t pages = vk_mod_oled_get_pages();
    const bool usb_ok = vk_usb_is_mounted();
    const bool vbus = vk_power_is_vbus_present();
    const uint16_t vbat_mv = vk_power_get_vbat_mv();
    const uint32_t pin_rem = get_pin_clear_remaining_sec();

    char hdr[VK_UI_LINE_CHARS + 1u];
    format_header_lr(hdr, "VERIKEY", usb_ok ? "USB OK" : (vbus ? "USB" : "BAT"));

    char line_status[28];
    const char *st = (s_status_text[0] != '\0') ? s_status_text : (usb_ok ? "Connected" : "Ready");
    snprintf(line_status, sizeof(line_status), "Stat: %.15s", st);

    char line_pins[28];
    if (vk_atomic_load_bool(&s_idle_cleared) || pin_rem == 0u) {
        snprintf(line_pins, sizeof(line_pins), "PINs: Cleared");
    } else {
        snprintf(line_pins, sizeof(line_pins), "PINs: %um%02us left",
                 (unsigned)(pin_rem / 60u), (unsigned)(pin_rem % 60u));
    }

    vk_mod_oled_begin_frame();
    vk_mod_oled_draw_line(0u, hdr, true);
    vk_mod_oled_draw_line(1u, line_status, false);
    vk_mod_oled_draw_line(2u, line_pins, false);

    if (pages >= 6u) {
        char line_pwr[28];
        if (vk_hw_cfg_battery_enabled()) {
            snprintf(line_pwr, sizeof(line_pwr), "Pwr : %s %u.%02uV",
                     vbus ? "USB" : "BAT",
                     (unsigned)(vbat_mv / 1000u),
                     (unsigned)((vbat_mv % 1000u) / 10u));
        } else {
            snprintf(line_pwr, sizeof(line_pwr), "Pwr : USB-C Direct");
        }
        char line_cfg[28];
        snprintf(line_cfg, sizeof(line_cfg), "Cfg : %.15s", VK_CFG_BOARD_PRESET);

        vk_mod_oled_draw_line(3u, line_pwr, false);
        vk_mod_oled_draw_line(4u, "Mode: FIDO2/CCID/Web", false);
        vk_mod_oled_draw_line(5u, line_cfg, false);
        vk_mod_oled_draw_hline((uint8_t)(pages - 2u), 7u);
        vk_mod_oled_draw_line((uint8_t)(pages - 1u),
                              vk_hw_cfg_nav_enabled() ? "[OK]Menu  [v]Info" : "[OK] Ready",
                              false);
    } else if (pages >= 4u) {
        vk_mod_oled_draw_hline(2u, 7u);
        vk_mod_oled_draw_line(3u,
                              vk_hw_cfg_nav_enabled() ? "[OK]Menu  [v]Info" : "[OK] Ready",
                              false);
    }

    vk_mod_oled_flush();
}

static void render_menu_screen(void)
{
    const uint8_t pages = vk_mod_oled_get_pages();
    const uint8_t body_rows = (pages >= 4u) ? (uint8_t)(pages - 2u) : 1u;

    uint8_t first = 0u;
    if (s_menu_idx >= body_rows) {
        first = (uint8_t)(s_menu_idx - body_rows + 1u);
    }

    char right[12];
    snprintf(right, sizeof(right), "(%u/%u)", (unsigned)(s_menu_idx + 1u), (unsigned)VK_UI_MENU_COUNT);
    char hdr[VK_UI_LINE_CHARS + 1u];
    format_header_lr(hdr, "MENU", right);

    vk_mod_oled_begin_frame();
    vk_mod_oled_draw_line(0u, hdr, true);

    for (uint8_t r = 0u; r < body_rows; ++r) {
        uint8_t idx = (uint8_t)(first + r);
        if (idx >= VK_UI_MENU_COUNT) {
            break;
        }
        bool selected = (idx == s_menu_idx);
        char row[VK_UI_LINE_CHARS + 1u];
        snprintf(row, sizeof(row), "%c %s", selected ? '>' : ' ', s_menu_items[idx]);
        vk_mod_oled_draw_line((uint8_t)(1u + r), row, selected);
    }

    if (pages >= 4u) {
        vk_mod_oled_draw_hline((uint8_t)(pages - 2u), 7u);
        vk_mod_oled_draw_line((uint8_t)(pages - 1u), "[OK]Open  [BK]Back", false);
    }
    vk_mod_oled_flush();
}

static void build_device_info_lines(char lines[VK_UI_INFO_LINE_COUNT][VK_UI_LINE_CHARS + 1u])
{
    vk_ota_backend_info_t ota_info;
    memset(&ota_info, 0, sizeof(ota_info));
    bool has_ota_info = (vk_ota_get_backend_info(&ota_info) == VK_OK);

    const char *fw = (has_ota_info && ota_info.fw_version[0] != '\0') ? ota_info.fw_version : "dev";
    const char *preset = (has_ota_info && ota_info.board_preset[0] != '\0')
                             ? ota_info.board_preset
                             : VK_CFG_BOARD_PRESET;

    uint8_t uid[16] = {0};
    size_t uid_len = 0u;
    char uid_str[12] = "00000000";
    if (vk_get_device_uid(uid, sizeof(uid), &uid_len) == VK_OK && uid_len >= 4u) {
        snprintf(uid_str, sizeof(uid_str), "%02X%02X%02X%02X",
                 (unsigned)uid[uid_len - 4u], (unsigned)uid[uid_len - 3u],
                 (unsigned)uid[uid_len - 2u], (unsigned)uid[uid_len - 1u]);
    }

    uint32_t feat = vk_features_get_detected();
    char feat_str[20] = "";
    if (feat & VK_FEAT_OLED)          strncat(feat_str, "OLED ", sizeof(feat_str) - strlen(feat_str) - 1u);
    if (feat & VK_FEAT_NAV_BUTTONS)   strncat(feat_str, "NAV ", sizeof(feat_str) - strlen(feat_str) - 1u);
    if (feat & VK_FEAT_NFC_PN7160)    strncat(feat_str, "NFC ", sizeof(feat_str) - strlen(feat_str) - 1u);
    if (feat & VK_FEAT_OPTIGA_TRUSTM) strncat(feat_str, "SE ", sizeof(feat_str) - strlen(feat_str) - 1u);
    if (feat & VK_FEAT_STM32_TFM_ROT) strncat(feat_str, "TFM ", sizeof(feat_str) - strlen(feat_str) - 1u);
    if (feat_str[0] == '\0') {
        strncpy(feat_str, "BASIC", sizeof(feat_str) - 1u);
    }

    const vk_hw_cfg_v1_t *hc = vk_hw_cfg_get_active();
    snprintf(lines[0], VK_UI_LINE_CHARS + 1u, "FW  : %.15s", fw);
    snprintf(lines[1], VK_UI_LINE_CHARS + 1u, "Cfg : %.15s", preset);
    snprintf(lines[2], VK_UI_LINE_CHARS + 1u, "UID : %.15s", uid_str);
    if (vk_hw_cfg_oled_enabled()) {
        snprintf(lines[3], VK_UI_LINE_CHARS + 1u, "OLED: 128x%u @%02X",
                 (unsigned)vk_hw_cfg_oled_height(),
                 (unsigned)vk_hw_cfg_oled_i2c_addr());
    } else {
        snprintf(lines[3], VK_UI_LINE_CHARS + 1u, "OLED: Disabled");
    }
    snprintf(lines[4], VK_UI_LINE_CHARS + 1u, "Feat: %.15s", feat_str);
    snprintf(lines[5], VK_UI_LINE_CHARS + 1u, "PIN : %us idle clr", (unsigned)VK_CFG_IDLE_PIN_CLEAR_SEC);
    if (vk_hw_cfg_battery_enabled()) {
        uint16_t mv = vk_power_get_vbat_mv();
        snprintf(lines[6], VK_UI_LINE_CHARS + 1u, "Pwr : %s %u.%02uV",
                 vk_power_is_vbus_present() ? "USB" : "BAT",
                 (unsigned)(mv / 1000u), (unsigned)((mv % 1000u) / 10u));
    } else {
        snprintf(lines[6], VK_UI_LINE_CHARS + 1u, "Pwr : USB-C Direct");
    }
    snprintf(lines[7], VK_UI_LINE_CHARS + 1u, "HWC : %s OK=%u",
             vk_hw_cfg_is_loaded_from_partition() ? "part" : "def",
             (unsigned)hc->pin_btn_ok);
}

static void render_device_info_screen(void)
{
    const uint8_t pages = vk_mod_oled_get_pages();
    const uint8_t body_rows = (pages >= 4u) ? (uint8_t)(pages - 2u) : 1u;
    const uint8_t max_scroll = (VK_UI_INFO_LINE_COUNT > body_rows)
                                   ? (uint8_t)(VK_UI_INFO_LINE_COUNT - body_rows)
                                   : 0u;
    if (s_info_scroll > max_scroll) {
        s_info_scroll = max_scroll;
    }

    char info_lines[VK_UI_INFO_LINE_COUNT][VK_UI_LINE_CHARS + 1u];
    build_device_info_lines(info_lines);

    char right[12];
    snprintf(right, sizeof(right), "%u/%u", (unsigned)(s_info_scroll + 1u), (unsigned)(max_scroll + 1u));
    char hdr[VK_UI_LINE_CHARS + 1u];
    format_header_lr(hdr, "DEVICE INFO", right);

    vk_mod_oled_begin_frame();
    vk_mod_oled_draw_line(0u, hdr, true);
    for (uint8_t r = 0u; r < body_rows; ++r) {
        uint8_t idx = (uint8_t)(s_info_scroll + r);
        if (idx >= VK_UI_INFO_LINE_COUNT) {
            break;
        }
        vk_mod_oled_draw_line((uint8_t)(1u + r), info_lines[idx], false);
    }
    if (pages >= 4u) {
        vk_mod_oled_draw_hline((uint8_t)(pages - 2u), 7u);
        vk_mod_oled_draw_line((uint8_t)(pages - 1u), "[^v]Scroll [BK]Back", false);
    }
    vk_mod_oled_flush();
}

static void render_notice_screen(void)
{
    const uint8_t pages = vk_mod_oled_get_pages();
    const uint8_t body_rows = (pages >= 4u) ? (uint8_t)(pages - 2u) : 1u;

    char hdr[VK_UI_LINE_CHARS + 1u];
    format_header_lr(hdr, s_notice_title[0] ? s_notice_title : "NOTICE", "");

    char lines[VK_UI_MAX_DETAIL_LINES][VK_UI_LINE_CHARS + 1u];
    size_t line_cnt = split_wrapped_lines(s_notice_body, lines);

    vk_mod_oled_begin_frame();
    vk_mod_oled_draw_line(0u, hdr, true);
    for (uint8_t r = 0u; r < body_rows && r < line_cnt; ++r) {
        vk_mod_oled_draw_line((uint8_t)(1u + r), lines[r], false);
    }
    if (pages >= 4u) {
        vk_mod_oled_draw_hline((uint8_t)(pages - 2u), 7u);
        vk_mod_oled_draw_line((uint8_t)(pages - 1u), "[OK/BK] Home", false);
    }
    vk_mod_oled_flush();
}

static const char *passkey_alg_name(int32_t alg)
{
    switch (alg) {
    case -7:   return "ES256 (P-256)";
    case -8:   return "EdDSA (Ed25519)";
    case -35:  return "ES384 (P-384)";
    case -36:  return "ES512 (P-521)";
    case -49:  return "ML-DSA-65";
    case -257: return "RS256";
    default:   return "COSE";
    }
}

static size_t build_passkey_detail_lines(const vk_passkey_info_t *pk,
                                         char lines[VK_UI_MAX_DETAIL_LINES][VK_UI_LINE_CHARS + 1u])
{
    char detail_buf[256];
    char rp_clean[65];
    char user_clean[65];
    char name_clean[65];

    sanitize_copy(rp_clean, sizeof(rp_clean), pk->rp_id, false);
    sanitize_copy(user_clean, sizeof(user_clean), pk->user_name, false);
    sanitize_copy(name_clean, sizeof(name_clean), pk->display_name, false);

    const char *alg_str = passkey_alg_name(pk->alg_type);
    if (name_clean[0] != '\0' && strcmp(name_clean, user_clean) != 0) {
        snprintf(detail_buf, sizeof(detail_buf),
                 "RP: %s\nUser: %s\nName: %s\nAlg: %s",
                 rp_clean[0] ? rp_clean : "(unknown)",
                 user_clean[0] ? user_clean : "(none)",
                 name_clean,
                 alg_str);
    } else {
        snprintf(detail_buf, sizeof(detail_buf),
                 "RP: %s\nUser: %s\nAlg: %s",
                 rp_clean[0] ? rp_clean : "(unknown)",
                 user_clean[0] ? user_clean : "(none)",
                 alg_str);
    }
    return split_wrapped_lines(detail_buf, lines);
}

static void render_passkeys_screen(void)
{
    const uint8_t pages = vk_mod_oled_get_pages();
    const uint8_t body_rows = (pages >= 4u) ? (uint8_t)(pages - 2u) : 1u;
    const size_t total = vk_passkeys_count();

    char right[24];
    if (total == 0u) {
        snprintf(right, sizeof(right), "(0)");
    } else {
        if (s_pk_idx >= total) {
            s_pk_idx = total - 1u;
        }
        snprintf(right, sizeof(right), "(%u/%u)",
                 (unsigned)(s_pk_idx + 1u), (unsigned)total);
    }

    char hdr[VK_UI_LINE_CHARS + 1u];
    format_header_lr(hdr, "PASSKEYS", right);

    vk_mod_oled_begin_frame();
    vk_mod_oled_draw_line(0u, hdr, true);

    if (total == 0u) {
        vk_mod_oled_draw_line(1u, "No passkeys stored", false);
        if (body_rows >= 2u) {
            vk_mod_oled_draw_line(2u, "(Discoverable only)", false);
        }
        if (pages >= 4u) {
            vk_mod_oled_draw_hline((uint8_t)(pages - 2u), 7u);
            vk_mod_oled_draw_line((uint8_t)(pages - 1u), "[BK] Back", false);
        }
        vk_mod_oled_flush();
        return;
    }

    size_t first = 0u;
    if (s_pk_idx >= body_rows) {
        first = s_pk_idx - body_rows + 1u;
    }

    for (uint8_t r = 0u; r < body_rows; ++r) {
        size_t idx = first + r;
        if (idx >= total) {
            break;
        }
        vk_passkey_info_t pk;
        if (!vk_passkeys_get(idx, &pk)) {
            break;
        }
        char rp_clean[20];
        sanitize_copy(rp_clean, sizeof(rp_clean), pk.rp_id, false);
        bool selected = (idx == s_pk_idx);
        char row[VK_UI_LINE_CHARS + 1u];
        snprintf(row, sizeof(row), "%c %.19s", selected ? '>' : ' ',
                 rp_clean[0] ? rp_clean : "(unknown)");
        vk_mod_oled_draw_line((uint8_t)(1u + r), row, selected);
    }

    if (pages >= 4u) {
        vk_mod_oled_draw_hline((uint8_t)(pages - 2u), 7u);
        vk_mod_oled_draw_line((uint8_t)(pages - 1u), "[OK]View  [BK]Back", false);
    }
    vk_mod_oled_flush();
}

static void render_passkey_detail_screen(void)
{
    const uint8_t pages = vk_mod_oled_get_pages();
    const uint8_t body_rows = (pages >= 4u) ? (uint8_t)(pages - 2u) : 1u;

    vk_passkey_info_t pk;
    if (!vk_passkeys_get(s_pk_idx, &pk)) {
        s_screen = VK_UI_SCREEN_PASSKEYS;
        render_passkeys_screen();
        return;
    }

    char lines[VK_UI_MAX_DETAIL_LINES][VK_UI_LINE_CHARS + 1u];
    size_t line_cnt = build_passkey_detail_lines(&pk, lines);
    uint8_t max_scroll = (line_cnt > body_rows) ? (uint8_t)(line_cnt - body_rows) : 0u;
    if (s_pk_detail_scroll > max_scroll) {
        s_pk_detail_scroll = max_scroll;
    }

    char right[12];
    snprintf(right, sizeof(right), "%u/%u",
             (unsigned)(s_pk_detail_scroll + 1u), (unsigned)(max_scroll + 1u));
    char hdr[VK_UI_LINE_CHARS + 1u];
    format_header_lr(hdr, "PASSKEY", right);

    vk_mod_oled_begin_frame();
    vk_mod_oled_draw_line(0u, hdr, true);
    for (uint8_t r = 0u; r < body_rows; ++r) {
        size_t idx = (size_t)s_pk_detail_scroll + r;
        if (idx >= line_cnt) {
            break;
        }
        vk_mod_oled_draw_line((uint8_t)(1u + r), lines[idx], false);
    }
    if (pages >= 4u) {
        vk_mod_oled_draw_hline((uint8_t)(pages - 2u), 7u);
        vk_mod_oled_draw_line((uint8_t)(pages - 1u), "[^v]Scroll [BK]Back", false);
    }
    vk_mod_oled_flush();
}

static void render_current_screen(void)
{
    if (!vk_mod_oled_is_present() || s_screen == VK_UI_SCREEN_SLEEP_OFF) {
        s_ui_dirty = false;
        return;
    }

    switch (s_screen) {
    case VK_UI_SCREEN_MENU:
        render_menu_screen();
        break;
    case VK_UI_SCREEN_PASSKEYS:
        render_passkeys_screen();
        break;
    case VK_UI_SCREEN_PASSKEY_DETAIL:
        render_passkey_detail_screen();
        break;
    case VK_UI_SCREEN_DEVICE_INFO:
        render_device_info_screen();
        break;
    case VK_UI_SCREEN_NOTICE:
        render_notice_screen();
        break;
    case VK_UI_SCREEN_HOME:
    default:
        render_home_screen();
        break;
    }

    s_last_render_ms = vk_time_ms();
    s_last_usb_mounted = vk_usb_is_mounted();
    s_ui_dirty = false;
}

static void show_notice(const char *title, const char *body)
{
    sanitize_copy(s_notice_title, sizeof(s_notice_title), title ? title : "Notice", false);
    sanitize_copy(s_notice_body, sizeof(s_notice_body), body ? body : "", true);
    s_screen = VK_UI_SCREEN_NOTICE;
    s_screen_enter_ms = vk_time_ms();
    s_ui_dirty = true;
    render_current_screen();
}

/* ---------- Scrollable UP Confirm Overlay ---------- */

typedef struct {
    char     title[24];
    char     lines[VK_UI_MAX_DETAIL_LINES][VK_UI_LINE_CHARS + 1u];
    size_t   line_count;
    uint8_t  scroll_off;
    uint32_t rem_sec;
} up_prompt_view_t;

static void render_up_prompt(const up_prompt_view_t *v)
{
    if (!vk_mod_oled_is_present()) {
        return;
    }

    const uint8_t pages = vk_mod_oled_get_pages();
    const uint8_t body_rows = (pages >= 4u) ? (uint8_t)(pages - 2u) : 1u;

    char left[20];
    snprintf(left, sizeof(left), "! %.16s", v->title);
    char right[8];
    snprintf(right, sizeof(right), "%us", (unsigned)v->rem_sec);
    char hdr[VK_UI_LINE_CHARS + 1u];
    format_header_lr(hdr, left, right);

    vk_mod_oled_begin_frame();
    vk_mod_oled_draw_line(0u, hdr, true);

    for (uint8_t r = 0u; r < body_rows; ++r) {
        size_t idx = (size_t)v->scroll_off + r;
        if (idx >= v->line_count) {
            break;
        }
        vk_mod_oled_draw_line((uint8_t)(1u + r), v->lines[idx], false);
    }

    if (pages >= 4u) {
        vk_mod_oled_draw_hline((uint8_t)(pages - 2u), 7u);
        const char *footer = "[Press OK]";
        if (vk_hw_cfg_nav_enabled()) {
            footer = (v->line_count > body_rows)
                         ? "[OK]Yes [BK]No ^v"
                         : "[OK] Yes  [BK] No";
        }
        vk_mod_oled_draw_line((uint8_t)(pages - 1u), footer, false);
    }

    vk_mod_oled_flush();
}

static void up_prompt_nav_cb(vk_btn_t btn, uint32_t remaining_ms, void *ctx)
{
    up_prompt_view_t *v = (up_prompt_view_t *)ctx;
    if (v == NULL || !vk_mod_oled_is_present()) {
        return;
    }

    const uint8_t pages = vk_mod_oled_get_pages();
    const uint8_t body_rows = (pages >= 4u) ? (uint8_t)(pages - 2u) : 1u;
    const uint8_t max_scroll = (v->line_count > body_rows)
                                   ? (uint8_t)(v->line_count - body_rows)
                                   : 0u;

    bool changed = false;
    uint32_t new_sec = (remaining_ms + 999u) / 1000u;
    if (new_sec != v->rem_sec) {
        v->rem_sec = new_sec;
        changed = true;
    }

    if (btn == VK_BTN_UP && v->scroll_off > 0u) {
        v->scroll_off--;
        changed = true;
    } else if (btn == VK_BTN_DOWN && v->scroll_off < max_scroll) {
        v->scroll_off++;
        changed = true;
    }

    if (changed) {
        render_up_prompt(v);
    }
}

/* ---------- Local Quick Actions ---------- */

static void run_local_factory_reset(void)
{
    if (vk_transport_get_busy() != VK_TRANSPORT_NONE || vk_ota_is_active()) {
        show_notice("Busy", "Active USB/OTA task\nCannot reset now");
        return;
    }

    vk_up_result_t step1 = vk_ui_prompt_confirm("Reset Step 1/2",
                                                "Erase all keys,\npasskeys, OATH\nand PINs?",
                                                VK_CFG_UP_TIMEOUT_MS,
                                                NULL,
                                                NULL);
    if (step1 != VK_UP_RESULT_CONFIRMED) {
        show_notice("Factory Reset", "Cancelled");
        return;
    }

    vk_up_result_t step2 = vk_ui_prompt_confirm("WIPE ALL 2/2",
                                                "IRREVERSIBLE!\nPress OK to wipe\nand reboot now.",
                                                VK_CFG_UP_TIMEOUT_MS,
                                                NULL,
                                                NULL);
    if (step2 != VK_UP_RESULT_CONFIRMED) {
        show_notice("Factory Reset", "Cancelled");
        return;
    }

    if (vk_mod_oled_is_present()) {
        vk_mod_oled_begin_frame();
        vk_mod_oled_draw_line(0u, "FACTORY RESET", true);
        vk_mod_oled_draw_line(2u, "Wiping storage...", false);
        vk_mod_oled_flush();
    }

    if (vk_factory_reset() == VK_OK) {
        vk_reboot();
    } else {
        show_notice("Factory Reset", "Wipe failed!");
    }
}

static void activate_menu_item(uint8_t idx)
{
    switch (idx) {
    case 0u: /* Passkeys */
        s_screen = VK_UI_SCREEN_PASSKEYS;
        s_pk_idx = 0u;
        s_pk_detail_scroll = 0u;
        s_screen_enter_ms = vk_time_ms();
        s_ui_dirty = true;
        render_current_screen();
        break;
    case 1u: /* Device Info */
        s_screen = VK_UI_SCREEN_DEVICE_INFO;
        s_info_scroll = 0u;
        s_screen_enter_ms = vk_time_ms();
        s_ui_dirty = true;
        render_current_screen();
        break;
    case 2u: /* Lock / Clear PINs */
        vk_atomic_store_bool(&s_idle_cleared, true);
        if (s_idle_poweroff_cb != NULL) {
            s_idle_poweroff_cb();
        }
        vk_zeroize_session_ram();
        show_notice("PIN Cache", "All PINs cleared\nand session locked");
        break;
    case 3u: /* Screen Off */
        s_screen = VK_UI_SCREEN_SLEEP_OFF;
        s_ui_dirty = false;
        vk_mod_oled_set_power(false);
        break;
    case 4u: /* Factory Reset */
        run_local_factory_reset();
        break;
    default:
        s_screen = VK_UI_SCREEN_HOME;
        s_ui_dirty = true;
        render_current_screen();
        break;
    }
}

/* ---------- Public Core UI API ---------- */

vk_err_t vk_ui_init(vk_idle_poweroff_cb_t idle_poweroff_cb)
{
    s_idle_poweroff_cb = idle_poweroff_cb;
    vk_atomic_store_u32(&s_last_activity_ms, vk_time_ms());
    vk_atomic_store_bool(&s_idle_cleared, false);

    s_screen = VK_UI_SCREEN_HOME;
    s_menu_idx = 0u;
    s_info_scroll = 0u;
    s_pk_idx = 0u;
    s_pk_detail_scroll = 0u;
    s_screen_enter_ms = vk_time_ms();
    s_last_render_ms = s_screen_enter_ms;
    s_ui_dirty = true;
    strncpy(s_status_text, "Ready", sizeof(s_status_text) - 1u);
    s_status_text[sizeof(s_status_text) - 1u] = '\0';
    vk_ui_clear_pending_context();

    vk_features_init();

    vk_err_t err = vk_power_hal_init();
    if (err != VK_OK) {
        vk_log_w(TAG, "Power HAL init warning: %s", vk_err_to_name(err));
    }

    /* Hybrid OLED boot-probe: failure degrades gracefully to UART logs */
    (void)vk_mod_oled_init();

    /* Mandatory BTN_OK (plus optional Nav buttons when VK_CFG_NAV_BUTTONS == 1) */
    err = vk_mod_buttons_init();
    if (err != VK_OK) {
        vk_log_e(TAG, "Mandatory button init failed: %s", vk_err_to_name(err));
        return err;
    }

    return VK_OK;
}

void vk_ui_clear(void)
{
    vk_mod_oled_clear();
}

void vk_ui_show_3lines(const char *line0, const char *line1, const char *line2)
{
    vk_mod_oled_show_3lines(line0, line1, line2);
}

void vk_ui_show_status(const char *status_line, uint16_t vbat_mv, bool vbus_present)
{
    sanitize_copy(s_status_text, sizeof(s_status_text),
                  status_line ? status_line : "Ready", false);

    if (!vk_mod_oled_is_present()) {
        vk_mod_oled_show_status(s_status_text, vbat_mv, vbus_present);
        return;
    }

    if (s_screen == VK_UI_SCREEN_SLEEP_OFF) {
        return;
    }

    s_screen = VK_UI_SCREEN_HOME;
    s_ui_dirty = true;
    render_current_screen();
}

void vk_ui_set_activity_led(bool on)
{
    vk_power_set_activity_led(on);
}

void vk_ui_power_off(void)
{
    s_screen = VK_UI_SCREEN_SLEEP_OFF;
    vk_mod_oled_power_off();
    vk_power_set_activity_led(false);
}

vk_up_result_t vk_ui_prompt_confirm(const char *action_title,
                                    const char *detail_line,
                                    uint32_t timeout_ms,
                                    vk_up_poll_cb_t poll_cb,
                                    void *poll_ctx)
{
    if (timeout_ms == 0u) {
        timeout_ms = VK_CFG_UP_TIMEOUT_MS;
    }

    /* Auto-wake OLED if user put screen to sleep */
    if (vk_mod_oled_is_present() && s_screen == VK_UI_SCREEN_SLEEP_OFF) {
        s_screen = VK_UI_SCREEN_HOME;
        vk_mod_oled_set_power(true);
    }

    if (!vk_mod_oled_is_present()) {
        vk_mod_oled_show_3lines(action_title ? action_title : "Confirm?",
                                detail_line ? detail_line : "Touch required",
                                "[Press OK]");
        vk_up_result_t res = vk_mod_buttons_wait_up(timeout_ms, poll_cb, poll_ctx);
        vk_ui_set_activity_led(false);
        if (res == VK_UP_RESULT_CONFIRMED) {
            vk_ui_record_activity();
        }
        return res;
    }

    up_prompt_view_t view;
    memset(&view, 0, sizeof(view));
    sanitize_copy(view.title, sizeof(view.title),
                  action_title ? action_title : "Confirm?", false);
    view.line_count = split_wrapped_lines(detail_line ? detail_line : "Touch required",
                                          view.lines);
    view.scroll_off = 0u;
    view.rem_sec = (timeout_ms + 999u) / 1000u;

    render_up_prompt(&view);

    vk_up_result_t res = vk_mod_buttons_wait_up_ex(timeout_ms,
                                                   poll_cb,
                                                   poll_ctx,
                                                   up_prompt_nav_cb,
                                                   &view);
    vk_ui_set_activity_led(false);
    if (res == VK_UP_RESULT_CONFIRMED) {
        vk_ui_record_activity();
    }

    s_screen = VK_UI_SCREEN_HOME;
    s_ui_dirty = true;
    return res;
}

void vk_ui_handle_button(vk_btn_t btn)
{
    if (btn == VK_BTN_NONE) {
        return;
    }

    /* Without a detected OLED, never allow blind menu navigation */
    if (!vk_mod_oled_is_present()) {
        vk_ui_show_status(vk_usb_is_mounted() ? "USB Connected" : "Ready",
                          vk_power_get_vbat_mv(),
                          vk_power_is_vbus_present());
        return;
    }

    /* Wake from Screen Off and swallow the waking button press */
    if (s_screen == VK_UI_SCREEN_SLEEP_OFF) {
        s_screen = VK_UI_SCREEN_HOME;
        s_screen_enter_ms = vk_time_ms();
        s_ui_dirty = true;
        vk_mod_oled_set_power(true);
        render_current_screen();
        return;
    }

    s_screen_enter_ms = vk_time_ms();

    if (!vk_hw_cfg_nav_enabled()) {
        vk_ui_show_status(vk_usb_is_mounted() ? "USB Connected" : "Ready",
                          vk_power_get_vbat_mv(),
                          vk_power_is_vbus_present());
        return;
    }

    switch (s_screen) {
    case VK_UI_SCREEN_HOME:
        if (btn == VK_BTN_OK || btn == VK_BTN_UP) {
            s_screen = VK_UI_SCREEN_MENU;
            s_menu_idx = 0u;
        } else if (btn == VK_BTN_DOWN) {
            s_screen = VK_UI_SCREEN_DEVICE_INFO;
            s_info_scroll = 0u;
        }
        s_ui_dirty = true;
        render_current_screen();
        break;

    case VK_UI_SCREEN_MENU:
        if (btn == VK_BTN_UP) {
            s_menu_idx = (s_menu_idx == 0u) ? (uint8_t)(VK_UI_MENU_COUNT - 1u)
                                            : (uint8_t)(s_menu_idx - 1u);
            s_ui_dirty = true;
            render_current_screen();
        } else if (btn == VK_BTN_DOWN) {
            s_menu_idx = (uint8_t)((s_menu_idx + 1u) % VK_UI_MENU_COUNT);
            s_ui_dirty = true;
            render_current_screen();
        } else if (btn == VK_BTN_BACK) {
            s_screen = VK_UI_SCREEN_HOME;
            s_ui_dirty = true;
            render_current_screen();
        } else if (btn == VK_BTN_OK) {
            activate_menu_item(s_menu_idx);
        }
        break;

    case VK_UI_SCREEN_PASSKEYS: {
        const size_t total = vk_passkeys_count();
        if (btn == VK_BTN_BACK || total == 0u) {
            s_screen = VK_UI_SCREEN_MENU;
        } else if (btn == VK_BTN_UP) {
            s_pk_idx = (s_pk_idx == 0u) ? (total - 1u) : (s_pk_idx - 1u);
        } else if (btn == VK_BTN_DOWN) {
            s_pk_idx = (s_pk_idx + 1u) % total;
        } else if (btn == VK_BTN_OK) {
            s_screen = VK_UI_SCREEN_PASSKEY_DETAIL;
            s_pk_detail_scroll = 0u;
        }
        s_ui_dirty = true;
        render_current_screen();
        break;
    }

    case VK_UI_SCREEN_PASSKEY_DETAIL: {
        if (btn == VK_BTN_BACK || btn == VK_BTN_OK) {
            s_screen = VK_UI_SCREEN_PASSKEYS;
        } else {
            vk_passkey_info_t pk;
            if (vk_passkeys_get(s_pk_idx, &pk)) {
                char lines[VK_UI_MAX_DETAIL_LINES][VK_UI_LINE_CHARS + 1u];
                size_t line_cnt = build_passkey_detail_lines(&pk, lines);
                const uint8_t pages = vk_mod_oled_get_pages();
                const uint8_t body_rows = (pages >= 4u) ? (uint8_t)(pages - 2u) : 1u;
                const uint8_t max_scroll = (line_cnt > body_rows)
                                               ? (uint8_t)(line_cnt - body_rows)
                                               : 0u;
                if (btn == VK_BTN_UP && s_pk_detail_scroll > 0u) {
                    s_pk_detail_scroll--;
                } else if (btn == VK_BTN_DOWN && s_pk_detail_scroll < max_scroll) {
                    s_pk_detail_scroll++;
                }
            }
        }
        s_ui_dirty = true;
        render_current_screen();
        break;
    }

    case VK_UI_SCREEN_DEVICE_INFO: {
        const uint8_t pages = vk_mod_oled_get_pages();
        const uint8_t body_rows = (pages >= 4u) ? (uint8_t)(pages - 2u) : 1u;
        const uint8_t max_scroll = (VK_UI_INFO_LINE_COUNT > body_rows)
                                       ? (uint8_t)(VK_UI_INFO_LINE_COUNT - body_rows)
                                       : 0u;
        if (btn == VK_BTN_UP && s_info_scroll > 0u) {
            s_info_scroll--;
        } else if (btn == VK_BTN_DOWN && s_info_scroll < max_scroll) {
            s_info_scroll++;
        } else if (btn == VK_BTN_BACK) {
            s_screen = VK_UI_SCREEN_MENU;
        } else if (btn == VK_BTN_OK) {
            s_screen = VK_UI_SCREEN_HOME;
        }
        s_ui_dirty = true;
        render_current_screen();
        break;
    }

    case VK_UI_SCREEN_NOTICE:
        s_screen = VK_UI_SCREEN_HOME;
        s_ui_dirty = true;
        render_current_screen();
        break;

    default:
        s_screen = VK_UI_SCREEN_HOME;
        s_ui_dirty = true;
        render_current_screen();
        break;
    }
}

vk_ui_screen_t vk_ui_get_screen(void)
{
    return s_screen;
}

bool vk_ui_is_screen_off(void)
{
    return (s_screen == VK_UI_SCREEN_SLEEP_OFF);
}

void vk_ui_record_activity(void)
{
    vk_atomic_store_u32(&s_last_activity_ms, vk_time_ms());
    vk_atomic_store_bool(&s_idle_cleared, false);
}

void vk_ui_service(void)
{
    /* Load last activity BEFORE current time and use signed delta so a concurrent
     * vk_ui_record_activity() on another thread/core cannot underflow to ~49.7d,
     * while preserving wrap-safe 32-bit ms arithmetic up to ~24.8 days. */
    const uint32_t last = vk_atomic_load_u32(&s_last_activity_ms);
    const uint32_t now = vk_time_ms();
    const int32_t idle_ms = (int32_t)(now - last);

    /* 1. 5-minute idle applet PIN-cache clear (active on both USB and battery) */
    const int32_t pin_clear_ms = (int32_t)((uint32_t)VK_CFG_IDLE_PIN_CLEAR_SEC * 1000u);
    if (!vk_atomic_load_bool(&s_idle_cleared) && idle_ms >= pin_clear_ms) {
        vk_atomic_store_bool(&s_idle_cleared, true);
        if (s_idle_poweroff_cb != NULL) {
            vk_log_i(TAG, "Idle %us reached — clearing cached applet PINs",
                     (unsigned)VK_CFG_IDLE_PIN_CLEAR_SEC);
            s_idle_poweroff_cb();
        }
        s_ui_dirty = true;
    }

    /* 2. Interactive screen timers & 1 Hz Home refresh (no I2C spam on 5ms loop) */
    if (vk_mod_oled_is_present() && s_screen != VK_UI_SCREEN_SLEEP_OFF) {
        const int32_t screen_elapsed = (int32_t)(now - s_screen_enter_ms);
        if (s_screen == VK_UI_SCREEN_NOTICE && screen_elapsed >= (int32_t)VK_UI_NOTICE_MS) {
            s_screen = VK_UI_SCREEN_HOME;
            s_ui_dirty = true;
        } else if ((s_screen == VK_UI_SCREEN_MENU ||
                    s_screen == VK_UI_SCREEN_DEVICE_INFO ||
                    s_screen == VK_UI_SCREEN_PASSKEYS ||
                    s_screen == VK_UI_SCREEN_PASSKEY_DETAIL) &&
                   screen_elapsed >= (int32_t)VK_UI_MENU_IDLE_MS) {
            s_screen = VK_UI_SCREEN_HOME;
            s_ui_dirty = true;
        }

        if (s_screen == VK_UI_SCREEN_HOME) {
            bool usb_now = vk_usb_is_mounted();
            int32_t since_render = (int32_t)(now - s_last_render_ms);
            if (usb_now != s_last_usb_mounted) {
                strncpy(s_status_text, usb_now ? "USB Connected" : "Ready",
                        sizeof(s_status_text) - 1u);
                s_status_text[sizeof(s_status_text) - 1u] = '\0';
                s_ui_dirty = true;
            } else if (since_render >= (int32_t)VK_UI_HOME_REFRESH_MS) {
                s_ui_dirty = true;
            }
        }

        if (s_ui_dirty) {
            render_current_screen();
        }
    }

    /* 3. Battery-only deep sleep (skipped when battery sense is disabled or VBUS=1) */
    if (vk_hw_cfg_battery_enabled()) {
        const int32_t sleep_ms = (int32_t)((uint32_t)VK_CFG_IDLE_SLEEP_SEC * 1000u);
        if (!vk_power_is_vbus_present() && idle_ms >= sleep_ms) {
            vk_ui_power_off();
            if (s_idle_poweroff_cb != NULL) {
                s_idle_poweroff_cb();
            }
            (void)vk_power_enter_sleep(VK_WAKE_SRC_BTN_OK | VK_WAKE_SRC_VBUS);
        }
    }
}
