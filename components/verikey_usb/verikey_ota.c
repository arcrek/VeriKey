/*
 * VeriKey Signed Dual-OTA Receiver (WebUSB 0x30..0x35 + Isolated CTAPHID 0xC0 Stub)
 *
 * - CTAPHID 0xC0 remains isolated: INFO returns running slot + version;
 *   BEGIN/DATA/COMMIT reject with OTA_STATUS_AUTH_REQUIRED (0x69).
 * - WebUSB Dual-OTA (0x30..0x35) runs strictly on CPU1 via verikey_webusb_service():
 *     * OTA_INFO   (0x30): running slot, sig_required, max_chunk (2048), part_size, version
 *     * OTA_BEGIN  (0x31): [u32 total_size, u8 sha256[32], u8 ed25519_sig[64]]
 *                          validates size, verifies Ed25519 signature (unless opt-in
 *                          CONFIG_VERIKEY_ALLOW_UNSIGNED_OTA=y), requires physical touch
 *                          confirmation, opens esp_ota_begin(..., OTA_WITH_SEQUENTIAL_WRITES)
 *     * OTA_DATA   (0x32): monotonic chunk_idx (wValue) for idempotent retry, <= 2048 B
 *     * OTA_STAT   (0x33): [u8 state, u8 err_code, u16 last_chunk_idx]
 *     * OTA_COMMIT (0x34): verifies streaming SHA-256 + Ed25519 signature + esp_app_desc_t
 *                          0xABCD5432 magic + anti-downgrade (secure_version), calls
 *                          esp_ota_end() + esp_ota_set_boot_partition(), schedules reboot
 *                          >= 500 ms after response via one-shot esp_timer
 *     * OTA_ABORT  (0x35): calls esp_ota_abort() and resets state to IDLE
 * - 30-second idle watchdog automatically calls esp_ota_abort() on stalled sessions.
 */

#include "verikey_usb.h"
#include "verikey_canokey_port.h"
#include "verikey_ui.h"

#include <inttypes.h>
#include <string.h>
#include "sdkconfig.h"
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"

#include <device.h>
#include <sha.h>

static const char *TAG = "vk_ota";

/* ---------- Isolated CTAPHID 0xC0 Stub ---------- */

#define OTA_SUBCMD_INFO     0x01
#define OTA_SUBCMD_BEGIN    0x02
#define OTA_SUBCMD_DATA     0x03
#define OTA_SUBCMD_COMMIT   0x04

#define OTA_STATUS_OK               0x00
#define OTA_STATUS_AUTH_REQUIRED    0x69
#define OTA_STATUS_INVALID_CMD      0x01

bool verikey_ota_handle_ctaphid_frame(const uint8_t req[64], uint8_t resp[64])
{
    if (req == NULL || resp == NULL || req[4] != VERIKEY_CTAPHID_VENDOR_OTA) {
        return false;
    }

    memset(resp, 0, 64);
    memcpy(resp, req, 4); /* Echo CID */
    resp[4] = VERIKEY_CTAPHID_VENDOR_OTA;

    const uint8_t subcmd = req[7];
    if (subcmd == OTA_SUBCMD_INFO) {
        const esp_partition_t *running = esp_ota_get_running_partition();
        const esp_app_desc_t *desc = esp_app_get_description();
        resp[5] = 0x00;
        resp[6] = 16;
        resp[7] = OTA_STATUS_OK;
        resp[8] = running ? (uint8_t)(running->subtype - ESP_PARTITION_SUBTYPE_APP_OTA_MIN) : 0xFF;
        if (desc != NULL) {
            memcpy(&resp[9], desc->version, 14);
        }
        return true;
    }

    if (subcmd == OTA_SUBCMD_BEGIN || subcmd == OTA_SUBCMD_DATA || subcmd == OTA_SUBCMD_COMMIT) {
        ESP_LOGW(TAG, "Rejecting unsigned CTAPHID OTA subcmd 0x%02X (requires signed manifest)", subcmd);
        resp[5] = 0x00;
        resp[6] = 1;
        resp[7] = OTA_STATUS_AUTH_REQUIRED;
        return true;
    }

    resp[5] = 0x00;
    resp[6] = 1;
    resp[7] = OTA_STATUS_INVALID_CMD;
    return true;
}

/* ---------- Self-Contained RFC 8032 Ed25519 Verification (GF(2^255 - 19)) ---------- */

typedef int64_t ota_gf[16];

static const ota_gf OTA_GF0 = {0};
static const ota_gf OTA_GF1 = {1};
static const ota_gf OTA_D_ED = {
    0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070,
    0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203
};
static const ota_gf OTA_D2_ED = {
    0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0,
    0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406
};
static const ota_gf OTA_I_ED = {
    0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43,
    0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83
};
static const ota_gf OTA_X_BASE = {
    0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c,
    0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169
};
static const ota_gf OTA_Y_BASE = {
    0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666,
    0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666
};

static const uint8_t OTA_ED25519_L[32] = {
    0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58,
    0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10
};

static void ota_set25519(ota_gf r, const ota_gf a)
{
    for (int i = 0; i < 16; ++i) r[i] = a[i];
}

static void ota_car25519(ota_gf o)
{
    for (int i = 0; i < 16; ++i) {
        o[i] += (1LL << 16);
        int64_t c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c << 16;
    }
}

static void ota_sel25519(ota_gf p, ota_gf q, int b)
{
    int64_t c = ~(int64_t)(b - 1);
    for (int i = 0; i < 16; ++i) {
        int64_t t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

static void ota_pack25519(uint8_t o[32], const ota_gf n)
{
    ota_gf m, t;
    for (int i = 0; i < 16; ++i) t[i] = n[i];
    ota_car25519(t);
    ota_car25519(t);
    ota_car25519(t);
    for (int j = 0; j < 2; ++j) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; ++i) {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        int b = (int)((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        ota_sel25519(t, m, 1 - b);
    }
    for (int i = 0; i < 16; ++i) {
        o[2 * i] = (uint8_t)(t[i] & 0xff);
        o[2 * i + 1] = (uint8_t)(t[i] >> 8);
    }
}

static void ota_unpack25519(ota_gf o, const uint8_t n[32])
{
    for (int i = 0; i < 16; ++i) {
        o[i] = (int64_t)n[2 * i] + ((int64_t)n[2 * i + 1] << 8);
    }
    o[15] &= 0x7fff;
}

static void ota_gf_add(ota_gf o, const ota_gf a, const ota_gf b)
{
    for (int i = 0; i < 16; ++i) o[i] = a[i] + b[i];
}

static void ota_gf_sub(ota_gf o, const ota_gf a, const ota_gf b)
{
    for (int i = 0; i < 16; ++i) o[i] = a[i] - b[i];
}

static void ota_gf_mul(ota_gf o, const ota_gf a, const ota_gf b)
{
    int64_t t[31] = {0};
    for (int i = 0; i < 16; ++i) {
        for (int j = 0; j < 16; ++j) {
            t[i + j] += a[i] * b[j];
        }
    }
    for (int i = 0; i < 15; ++i) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; ++i) o[i] = t[i];
    ota_car25519(o);
    ota_car25519(o);
}

static void ota_gf_sq(ota_gf o, const ota_gf a)
{
    ota_gf_mul(o, a, a);
}

static void ota_inv25519(ota_gf o, const ota_gf i)
{
    ota_gf c;
    ota_set25519(c, i);
    for (int a = 253; a >= 0; --a) {
        ota_gf_sq(c, c);
        if (a != 2 && a != 4) ota_gf_mul(c, c, i);
    }
    ota_set25519(o, c);
}

static void ota_pow2523(ota_gf o, const ota_gf i)
{
    ota_gf c;
    ota_set25519(c, i);
    for (int a = 250; a >= 0; --a) {
        ota_gf_sq(c, c);
        if (a != 1) ota_gf_mul(c, c, i);
    }
    ota_set25519(o, c);
}

static int ota_neq25519(const ota_gf a, const ota_gf b)
{
    uint8_t c[32], d[32];
    ota_pack25519(c, a);
    ota_pack25519(d, b);
    uint32_t diff = 0;
    for (int i = 0; i < 32; ++i) diff |= (uint32_t)(c[i] ^ d[i]);
    return diff != 0;
}

static uint8_t ota_par25519(const ota_gf a)
{
    uint8_t d[32];
    ota_pack25519(d, a);
    return (uint8_t)(d[0] & 1);
}

static void ota_pt_add(ota_gf p[4], ota_gf q[4])
{
    ota_gf a, b, c, d, t, e, f, g, h;
    ota_gf_sub(a, p[1], p[0]);
    ota_gf_sub(t, q[1], q[0]);
    ota_gf_mul(a, a, t);
    ota_gf_add(b, p[0], p[1]);
    ota_gf_add(t, q[0], q[1]);
    ota_gf_mul(b, b, t);
    ota_gf_mul(c, p[3], q[3]);
    ota_gf_mul(c, c, OTA_D2_ED);
    ota_gf_mul(d, p[2], q[2]);
    ota_gf_add(d, d, d);
    ota_gf_sub(e, b, a);
    ota_gf_sub(f, d, c);
    ota_gf_add(g, d, c);
    ota_gf_add(h, b, a);
    ota_gf_mul(p[0], e, f);
    ota_gf_mul(p[1], h, g);
    ota_gf_mul(p[2], g, f);
    ota_gf_mul(p[3], e, h);
}

static void ota_pt_cswap(ota_gf p[4], ota_gf q[4], uint8_t b)
{
    for (int i = 0; i < 4; ++i) ota_sel25519(p[i], q[i], b);
}

static void ota_scalarmult_pt(ota_gf p[4], ota_gf q[4], const uint8_t s[32])
{
    ota_set25519(p[0], OTA_GF0);
    ota_set25519(p[1], OTA_GF1);
    ota_set25519(p[2], OTA_GF1);
    ota_set25519(p[3], OTA_GF0);
    for (int i = 255; i >= 0; --i) {
        uint8_t b = (uint8_t)((s[i / 8] >> (i & 7)) & 1);
        ota_pt_cswap(p, q, b);
        ota_pt_add(q, p);
        ota_pt_add(p, p);
        ota_pt_cswap(p, q, b);
    }
}

static void ota_scalarbase_pt(ota_gf p[4], const uint8_t s[32])
{
    ota_gf q[4];
    ota_set25519(q[0], OTA_X_BASE);
    ota_set25519(q[1], OTA_Y_BASE);
    ota_set25519(q[2], OTA_GF1);
    ota_gf_mul(q[3], OTA_X_BASE, OTA_Y_BASE);
    ota_scalarmult_pt(p, q, s);
}

static void ota_pack_pt(uint8_t r[32], ota_gf p[4])
{
    ota_gf tx, ty, zi;
    ota_inv25519(zi, p[2]);
    ota_gf_mul(tx, p[0], zi);
    ota_gf_mul(ty, p[1], zi);
    ota_pack25519(r, ty);
    r[31] ^= (uint8_t)(ota_par25519(tx) << 7);
}

static int ota_unpackneg_pt(ota_gf r[4], const uint8_t p[32])
{
    ota_gf t, chk, num, den, den2, den4, den6;
    ota_set25519(r[2], OTA_GF1);
    ota_unpack25519(r[1], p);
    ota_gf_sq(num, r[1]);
    ota_gf_mul(den, num, OTA_D_ED);
    ota_gf_sub(num, num, r[2]);
    ota_gf_add(den, r[2], den);

    ota_gf_sq(den2, den);
    ota_gf_sq(den4, den2);
    ota_gf_mul(den6, den4, den2);
    ota_gf_mul(t, den6, num);
    ota_gf_mul(t, t, den);

    ota_pow2523(t, t);
    ota_gf_mul(t, t, num);
    ota_gf_mul(t, t, den);
    ota_gf_mul(t, t, den);
    ota_gf_mul(r[0], t, den);

    ota_gf_sq(chk, r[0]);
    ota_gf_mul(chk, chk, den);
    if (ota_neq25519(chk, num)) {
        ota_gf_mul(r[0], r[0], OTA_I_ED);
    }

    ota_gf_sq(chk, r[0]);
    ota_gf_mul(chk, chk, den);
    if (ota_neq25519(chk, num)) {
        return -1;
    }

    if (ota_par25519(r[0]) == (uint8_t)(p[31] >> 7)) {
        ota_gf_sub(r[0], OTA_GF0, r[0]);
    }
    ota_gf_mul(r[3], r[0], r[1]);
    return 0;
}

static void ota_modL(uint8_t r[32], int64_t x[64])
{
    for (int i = 63; i >= 32; --i) {
        int64_t carry = 0;
        for (int j = i - 32; j < i - 12; ++j) {
            x[j] += carry - 16 * x[i] * OTA_ED25519_L[j - (i - 32)];
            carry = (x[j] + 128) >> 8;
            x[j] -= carry << 8;
        }
        x[i - 12] += carry;
        x[i] = 0;
    }
    int64_t carry = 0;
    for (int j = 0; j < 32; ++j) {
        x[j] += carry - (x[31] >> 4) * OTA_ED25519_L[j];
        carry = x[j] >> 8;
        x[j] &= 255;
    }
    for (int j = 0; j < 32; ++j) x[j] -= carry * OTA_ED25519_L[j];
    for (int i = 0; i < 32; ++i) {
        x[i + 1] += x[i] >> 8;
        r[i] = (uint8_t)(x[i] & 255);
    }
}

static void ota_reduce_scalar(uint8_t r[64])
{
    int64_t x[64];
    for (int i = 0; i < 64; ++i) x[i] = (int64_t)r[i];
    for (int i = 0; i < 64; ++i) r[i] = 0;
    ota_modL(r, x);
}

static bool ota_scalar_is_canonical(const uint8_t s[32])
{
    /* Reject S >= L to prevent Ed25519 signature malleability */
    for (int i = 31; i >= 0; --i) {
        if (s[i] < OTA_ED25519_L[i]) return true;
        if (s[i] > OTA_ED25519_L[i]) return false;
    }
    return false; /* S == L */
}

static bool ota_ct_memeq(const uint8_t *a, const uint8_t *b, size_t len)
{
    uint8_t diff = 0;
    for (size_t i = 0; i < len; ++i) {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return diff == 0;
}

static bool ota_ed25519_verify(const uint8_t *msg, size_t msg_len,
                               const uint8_t sig[64], const uint8_t pk[32])
{
    if (!ota_scalar_is_canonical(sig + 32)) {
        return false;
    }

    ota_gf p[4], q[4];
    if (ota_unpackneg_pt(q, pk) != 0) {
        return false;
    }

    uint8_t h[64];
    sha512_ctx_t ctx;
    sha512_init(&ctx);
    sha512_update(&ctx, sig, 32);
    sha512_update(&ctx, pk, 32);
    if (msg_len > 0) {
        sha512_update(&ctx, msg, msg_len);
    }
    sha512_final(&ctx, h);
    ota_reduce_scalar(h);

    /* Compute R' = S*B + k*(-A) = S*B - k*A and compare against R = sig[0..31] */
    ota_scalarmult_pt(p, q, h);
    ota_scalarbase_pt(q, sig + 32);
    ota_pt_add(p, q);

    uint8_t r_check[32];
    ota_pack_pt(r_check, p);
    return ota_ct_memeq(r_check, sig, 32);
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool ota_load_release_pubkey(uint8_t out_pk[32])
{
    const char *hex = CONFIG_VERIKEY_OTA_RELEASE_PUBKEY_HEX;
    if (hex == NULL || strlen(hex) != 64) {
        return false;
    }
    bool all_zero = true;
    for (int i = 0; i < 32; ++i) {
        int hi = hex_nibble(hex[2 * i]);
        int lo = hex_nibble(hex[2 * i + 1]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        out_pk[i] = (uint8_t)((hi << 4) | lo);
        if (out_pk[i] != 0) {
            all_zero = false;
        }
    }
    return !all_zero;
}

static bool ota_is_all_zero(const uint8_t *buf, size_t len)
{
    for (size_t i = 0; i < len; ++i) {
        if (buf[i] != 0) return false;
    }
    return true;
}

/* ---------- WebUSB Dual-OTA State Machine (CPU1) ---------- */

#define OTA_IDLE_TIMEOUT_US     (30LL * 1000000LL)
#define OTA_REBOOT_DELAY_MS     600U
#define OTA_APP_DESC_OFFSET     (sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t))
#define OTA_HEADER_CAPTURE_LEN  (OTA_APP_DESC_OFFSET + sizeof(esp_app_desc_t))

static volatile uint8_t s_ota_state = VERIKEY_OTA_STATE_IDLE;
static volatile uint8_t s_ota_err = VERIKEY_OTA_ERR_OK;
static volatile uint16_t s_ota_last_chunk_idx = 0xFFFF;
static volatile bool s_ota_waiting_up = false;

static esp_ota_handle_t s_ota_handle = 0;
static const esp_partition_t *s_update_part = NULL;
static uint32_t s_total_size = 0;
static uint32_t s_bytes_written = 0;
static uint16_t s_next_chunk_idx = 0;
static int64_t s_last_activity_us = 0;
static uint8_t s_expected_sha256[32];
static uint8_t s_expected_sig[64];
static uint8_t s_header_buf[OTA_HEADER_CAPTURE_LEN];
static sha256_ctx_t s_sha256_ctx;
static esp_timer_handle_t s_reboot_timer = NULL;

static void ota_reboot_timer_cb(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "Rebooting into newly committed OTA firmware...");
    esp_restart();
}

static bool ota_up_poll_cb(void *ctx)
{
    (void)ctx;
    if (!device_usb_ready() || verikey_webusb_cancel_is_set()) {
        return true;
    }
    return false;
}

static void ota_fail_and_abort(uint8_t err_code)
{
    if (s_ota_handle != 0) {
        (void)esp_ota_abort(s_ota_handle);
        s_ota_handle = 0;
    }
    s_update_part = NULL;
    s_total_size = 0;
    s_bytes_written = 0;
    s_next_chunk_idx = 0;
    s_ota_err = err_code;
    s_ota_state = VERIKEY_OTA_STATE_ERROR;
    verikey_transport_set_webusb_busy(false);
}

static uint8_t ota_verify_signature(const uint8_t digest[32], const uint8_t sig[64])
{
    uint8_t pubkey[32] = {0};
    const bool has_pubkey = ota_load_release_pubkey(pubkey);

#ifdef CONFIG_VERIKEY_ALLOW_UNSIGNED_OTA
    if (ota_is_all_zero(sig, 64)) {
        ESP_LOGW(TAG, "CONFIG_VERIKEY_ALLOW_UNSIGNED_OTA=y: accepting unsigned dev OTA (touch required)");
        return VERIKEY_OTA_ERR_OK;
    }
    if (!has_pubkey) {
        ESP_LOGW(TAG, "CONFIG_VERIKEY_ALLOW_UNSIGNED_OTA=y: no release pubkey configured, skipping sig check");
        return VERIKEY_OTA_ERR_OK;
    }
#else
    if (!has_pubkey || ota_is_all_zero(sig, 64)) {
        ESP_LOGW(TAG, "Rejecting unsigned OTA (CONFIG_VERIKEY_ALLOW_UNSIGNED_OTA=n)");
        return VERIKEY_OTA_ERR_AUTH_REQUIRED;
    }
#endif

    if (!ota_ed25519_verify(digest, 32, sig, pubkey)) {
        ESP_LOGE(TAG, "OTA Ed25519 release signature verification FAILED");
        return VERIKEY_OTA_ERR_BAD_SIGNATURE;
    }
    return VERIKEY_OTA_ERR_OK;
}

size_t verikey_ota_webusb_get_info(uint8_t *out_buf, size_t max_len)
{
    if (out_buf == NULL || max_len < 40) {
        return 0;
    }
    memset(out_buf, 0, 40);

    const esp_partition_t *running = esp_ota_get_running_partition();
    const esp_partition_t *next = esp_ota_get_next_update_partition(NULL);
    const esp_app_desc_t *desc = esp_app_get_description();

    uint8_t running_slot = 0xFF;
    if (running != NULL && running->subtype >= ESP_PARTITION_SUBTYPE_APP_OTA_MIN) {
        running_slot = (uint8_t)(running->subtype - ESP_PARTITION_SUBTYPE_APP_OTA_MIN);
    }

#ifdef CONFIG_VERIKEY_ALLOW_UNSIGNED_OTA
    const uint8_t sig_required = 0;
#else
    const uint8_t sig_required = 1;
#endif

    const uint16_t max_chunk = (uint16_t)VERIKEY_OTA_MAX_CHUNK_SIZE;
    const uint32_t part_size = (next != NULL) ? next->size : 0U;

    out_buf[0] = running_slot;
    out_buf[1] = sig_required;
    out_buf[2] = (uint8_t)(max_chunk & 0xFF);
    out_buf[3] = (uint8_t)(max_chunk >> 8);
    out_buf[4] = (uint8_t)(part_size & 0xFF);
    out_buf[5] = (uint8_t)((part_size >> 8) & 0xFF);
    out_buf[6] = (uint8_t)((part_size >> 16) & 0xFF);
    out_buf[7] = (uint8_t)((part_size >> 24) & 0xFF);
    if (desc != NULL) {
        memcpy(&out_buf[8], desc->version, 32);
    }
    return 40;
}

size_t verikey_ota_webusb_get_stat(uint8_t *out_buf, size_t max_len)
{
    if (out_buf == NULL || max_len < 4) {
        return 0;
    }
    const uint16_t last_idx = s_ota_last_chunk_idx;
    out_buf[0] = s_ota_state;
    out_buf[1] = s_ota_err;
    out_buf[2] = (uint8_t)(last_idx & 0xFF);
    out_buf[3] = (uint8_t)(last_idx >> 8);
    return 4;
}

uint8_t verikey_ota_webusb_begin(const uint8_t *payload, size_t len)
{
    if (payload == NULL || len != VERIKEY_OTA_BEGIN_PAYLOAD_LEN) {
        ota_fail_and_abort(VERIKEY_OTA_ERR_INVALID_PARAM);
        return VERIKEY_OTA_ERR_INVALID_PARAM;
    }

    if (s_ota_handle != 0) {
        (void)esp_ota_abort(s_ota_handle);
        s_ota_handle = 0;
    }

    uint32_t total_size = (uint32_t)payload[0] |
                          ((uint32_t)payload[1] << 8) |
                          ((uint32_t)payload[2] << 16) |
                          ((uint32_t)payload[3] << 24);

    const esp_partition_t *next = esp_ota_get_next_update_partition(NULL);
    if (next == NULL || total_size < OTA_HEADER_CAPTURE_LEN || total_size > next->size) {
        ESP_LOGE(TAG, "Invalid OTA size %" PRIu32 " (part_size=%" PRIu32 ")",
                 total_size, next ? next->size : 0U);
        ota_fail_and_abort(VERIKEY_OTA_ERR_SIZE_TOO_LARGE);
        return VERIKEY_OTA_ERR_SIZE_TOO_LARGE;
    }

    memcpy(s_expected_sha256, payload + 4, 32);
    memcpy(s_expected_sig, payload + 36, 64);

    /* Fast-fail signature check BEFORE touching flash or prompting user */
    uint8_t sig_err = ota_verify_signature(s_expected_sha256, s_expected_sig);
    if (sig_err != VERIKEY_OTA_ERR_OK) {
        ota_fail_and_abort(sig_err);
        return sig_err;
    }

    /* Physical User Presence confirmation required for all OTA updates */
    s_ota_state = VERIKEY_OTA_STATE_WAIT_UP;
    s_ota_err = VERIKEY_OTA_ERR_OK;
    __atomic_store_n(&s_ota_waiting_up, true, __ATOMIC_RELEASE);
    verikey_up_result_t up = verikey_ui_prompt_confirm("Firmware Update",
                                                       "Press OK to flash",
                                                       CONFIG_VERIKEY_UP_TIMEOUT_MS,
                                                       ota_up_poll_cb,
                                                       NULL);
    __atomic_store_n(&s_ota_waiting_up, false, __ATOMIC_RELEASE);

    verikey_oled_show_status("Ready",
                             verikey_power_get_vbat_mv(),
                             verikey_power_is_vbus_present());

    if (up != VERIKEY_UP_RESULT_CONFIRMED) {
        ESP_LOGW(TAG, "OTA begin rejected/cancelled by user (res=%d)", (int)up);
        ota_fail_and_abort(VERIKEY_OTA_ERR_USER_DENIED);
        return VERIKEY_OTA_ERR_USER_DENIED;
    }

    /* Hold WebUSB transport lease during OTA flashing */
    verikey_transport_set_webusb_busy(true);

    /* Sequential sector-by-sector erase avoids multi-second flash stalls */
    esp_err_t err = esp_ota_begin(next, OTA_WITH_SEQUENTIAL_WRITES, &s_ota_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_begin failed: %s", esp_err_to_name(err));
        ota_fail_and_abort(VERIKEY_OTA_ERR_FLASH_ERR);
        return VERIKEY_OTA_ERR_FLASH_ERR;
    }

    s_update_part = next;
    s_total_size = total_size;
    s_bytes_written = 0;
    s_next_chunk_idx = 0;
    s_ota_last_chunk_idx = 0xFFFF;
    memset(s_header_buf, 0, sizeof(s_header_buf));
    sha256_init(&s_sha256_ctx);
    s_last_activity_us = esp_timer_get_time();
    s_ota_err = VERIKEY_OTA_ERR_OK;
    s_ota_state = VERIKEY_OTA_STATE_RECEIVING;
    verikey_power_record_activity();

    ESP_LOGI(TAG, "OTA begun on partition '%s' (size=%" PRIu32 " bytes)",
             next->label, total_size);
    return VERIKEY_OTA_ERR_OK;
}

uint8_t verikey_ota_webusb_data(uint16_t chunk_idx, const uint8_t *payload, size_t len)
{
    if (s_ota_state != VERIKEY_OTA_STATE_RECEIVING || s_ota_handle == 0) {
        s_ota_err = VERIKEY_OTA_ERR_BAD_STATE;
        return VERIKEY_OTA_ERR_BAD_STATE;
    }
    if (payload == NULL || len == 0 || len > VERIKEY_OTA_MAX_CHUNK_SIZE) {
        ota_fail_and_abort(VERIKEY_OTA_ERR_INVALID_PARAM);
        return VERIKEY_OTA_ERR_INVALID_PARAM;
    }

    /* Idempotent retry of the immediately preceding chunk */
    if (s_ota_last_chunk_idx != 0xFFFF && chunk_idx == s_ota_last_chunk_idx) {
        s_last_activity_us = esp_timer_get_time();
        return VERIKEY_OTA_ERR_OK;
    }

    if (chunk_idx != s_next_chunk_idx) {
        ESP_LOGW(TAG, "OTA chunk sequence mismatch: got %u, expected %u",
                 chunk_idx, s_next_chunk_idx);
        s_ota_err = VERIKEY_OTA_ERR_SEQ_MISMATCH;
        return VERIKEY_OTA_ERR_SEQ_MISMATCH;
    }

    if (s_bytes_written + (uint32_t)len > s_total_size) {
        ota_fail_and_abort(VERIKEY_OTA_ERR_SIZE_TOO_LARGE);
        return VERIKEY_OTA_ERR_SIZE_TOO_LARGE;
    }

    /* Capture image header + esp_app_desc_t bytes for COMMIT magic & anti-downgrade check */
    if (s_bytes_written < sizeof(s_header_buf)) {
        size_t copy_len = sizeof(s_header_buf) - s_bytes_written;
        if (copy_len > len) {
            copy_len = len;
        }
        memcpy(s_header_buf + s_bytes_written, payload, copy_len);
    }

    esp_err_t err = esp_ota_write(s_ota_handle, payload, len);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_write failed at offset %" PRIu32 ": %s",
                 s_bytes_written, esp_err_to_name(err));
        ota_fail_and_abort(VERIKEY_OTA_ERR_FLASH_ERR);
        return VERIKEY_OTA_ERR_FLASH_ERR;
    }

    sha256_update(&s_sha256_ctx, payload, len);
    s_bytes_written += (uint32_t)len;
    s_ota_last_chunk_idx = chunk_idx;
    s_next_chunk_idx++;
    s_last_activity_us = esp_timer_get_time();
    s_ota_err = VERIKEY_OTA_ERR_OK;
    verikey_power_record_activity();
    return VERIKEY_OTA_ERR_OK;
}

uint8_t verikey_ota_webusb_commit(void)
{
    if (s_ota_state != VERIKEY_OTA_STATE_RECEIVING || s_ota_handle == 0 || s_update_part == NULL) {
        ota_fail_and_abort(VERIKEY_OTA_ERR_BAD_STATE);
        return VERIKEY_OTA_ERR_BAD_STATE;
    }
    if (s_bytes_written != s_total_size) {
        ESP_LOGE(TAG, "OTA commit size mismatch: wrote %" PRIu32 " of %" PRIu32,
                 s_bytes_written, s_total_size);
        ota_fail_and_abort(VERIKEY_OTA_ERR_INVALID_PARAM);
        return VERIKEY_OTA_ERR_INVALID_PARAM;
    }

    s_ota_state = VERIKEY_OTA_STATE_VERIFYING;

    /* 1. Verify streaming SHA-256 digest */
    uint8_t actual_sha256[32];
    sha256_final(&s_sha256_ctx, actual_sha256);
    if (!ota_ct_memeq(actual_sha256, s_expected_sha256, 32)) {
        ESP_LOGE(TAG, "OTA SHA-256 mismatch");
        ota_fail_and_abort(VERIKEY_OTA_ERR_BAD_HASH);
        return VERIKEY_OTA_ERR_BAD_HASH;
    }

    /* 2. Re-verify Ed25519 signature against computed digest */
    uint8_t sig_err = ota_verify_signature(actual_sha256, s_expected_sig);
    if (sig_err != VERIKEY_OTA_ERR_OK) {
        ota_fail_and_abort(sig_err);
        return sig_err;
    }

    /* 3. Verify esp_app_desc_t magic (0xABCD5432) and anti-downgrade (secure_version) */
    esp_app_desc_t new_desc;
    memcpy(&new_desc, s_header_buf + OTA_APP_DESC_OFFSET, sizeof(new_desc));
    if (new_desc.magic_word != ESP_APP_DESC_MAGIC_WORD) {
        ESP_LOGE(TAG, "OTA image invalid esp_app_desc_t magic: 0x%08" PRIX32, new_desc.magic_word);
        ota_fail_and_abort(VERIKEY_OTA_ERR_BAD_MAGIC);
        return VERIKEY_OTA_ERR_BAD_MAGIC;
    }

    const esp_app_desc_t *running_desc = esp_app_get_description();
    if (running_desc != NULL && new_desc.secure_version < running_desc->secure_version) {
        ESP_LOGE(TAG, "OTA anti-downgrade rejected (new secure_version=%" PRIu32 " < current=%" PRIu32 ")",
                 new_desc.secure_version, running_desc->secure_version);
        ota_fail_and_abort(VERIKEY_OTA_ERR_DOWNGRADE);
        return VERIKEY_OTA_ERR_DOWNGRADE;
    }

    /* 4. Finalize OTA image & switch boot partition */
    esp_err_t err = esp_ota_end(s_ota_handle);
    s_ota_handle = 0;
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_end failed: %s", esp_err_to_name(err));
        ota_fail_and_abort(VERIKEY_OTA_ERR_FLASH_ERR);
        return VERIKEY_OTA_ERR_FLASH_ERR;
    }

    err = esp_ota_set_boot_partition(s_update_part);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_set_boot_partition failed: %s", esp_err_to_name(err));
        ota_fail_and_abort(VERIKEY_OTA_ERR_FLASH_ERR);
        return VERIKEY_OTA_ERR_FLASH_ERR;
    }

    s_ota_err = VERIKEY_OTA_ERR_OK;
    s_ota_state = VERIKEY_OTA_STATE_COMMITTED;
    verikey_transport_set_webusb_busy(false);

    ESP_LOGI(TAG, "OTA committed (version='%.32s', slot='%s'); rebooting in %u ms",
             new_desc.version, s_update_part->label, OTA_REBOOT_DELAY_MS);

    /* Schedule >= 500 ms delayed reboot so host receives USB ACK + OTA_STAT cleanly */
    if (s_reboot_timer == NULL) {
        const esp_timer_create_args_t args = {
            .callback = ota_reboot_timer_cb,
            .name = "ota_reboot",
        };
        if (esp_timer_create(&args, &s_reboot_timer) != ESP_OK) {
            esp_restart();
        }
    }
    esp_timer_stop(s_reboot_timer);
    esp_timer_start_once(s_reboot_timer, (uint64_t)OTA_REBOOT_DELAY_MS * 1000ULL);
    return VERIKEY_OTA_ERR_OK;
}

void verikey_ota_webusb_abort(void)
{
    if (s_ota_handle != 0) {
        (void)esp_ota_abort(s_ota_handle);
        s_ota_handle = 0;
        ESP_LOGW(TAG, "OTA session aborted");
    }
    s_update_part = NULL;
    s_total_size = 0;
    s_bytes_written = 0;
    s_next_chunk_idx = 0;
    s_ota_last_chunk_idx = 0xFFFF;
    s_ota_err = VERIKEY_OTA_ERR_OK;
    s_ota_state = VERIKEY_OTA_STATE_IDLE;
    __atomic_store_n(&s_ota_waiting_up, false, __ATOMIC_RELEASE);
    verikey_transport_set_webusb_busy(false);
}

void verikey_ota_service_watchdog(void)
{
    if (s_ota_state != VERIKEY_OTA_STATE_RECEIVING) {
        return;
    }
    if ((esp_timer_get_time() - s_last_activity_us) >= OTA_IDLE_TIMEOUT_US) {
        ESP_LOGW(TAG, "OTA 30s idle watchdog expired; aborting stalled update");
        ota_fail_and_abort(VERIKEY_OTA_ERR_TIMEOUT);
    }
}

bool verikey_ota_is_active(void)
{
    uint8_t st = s_ota_state;
    return (st == VERIKEY_OTA_STATE_WAIT_UP ||
            st == VERIKEY_OTA_STATE_RECEIVING ||
            st == VERIKEY_OTA_STATE_VERIFYING);
}

bool verikey_ota_is_waiting_up(void)
{
    return __atomic_load_n(&s_ota_waiting_up, __ATOMIC_ACQUIRE);
}
