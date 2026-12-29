/*
 * VeriKey Linux Host-Sim Mock HAL (Deterministic Time, Flash, Bus, OTA, SHA-256/512)
 *
 * Zero external library dependencies: provides RFC 6234 SHA-256 / SHA-512
 * strong overrides for canokey-crypto plus in-memory LittleFS flash, KV,
 * deterministic clock, I2C NACK injection, and scripted BTN_OK edges.
 */

#include "mock_hal.h"
#include "vk_config.h"
#include "vk_ed25519.h"
#include "vk_hal_bus.h"
#include "vk_hal_crypto.h"
#include "vk_hal_ota.h"
#include "vk_hal_platform.h"
#include "vk_hal_storage.h"
#include "vk_usb_core.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <hmac.h>
#include <rand.h>
#include <sha.h>
#include <usb_device.h>

/* Satisfy canokey-core's extern usb_device */
USBD_HandleTypeDef usb_device;

/* ========================================================================
 * RFC 6234 Software SHA-256 & SHA-512 Strong Overrides for Host-Sim
 * ======================================================================== */

static inline uint32_t rotr32(uint32_t x, uint32_t n) { return (x >> n) | (x << (32u - n)); }
static inline uint64_t rotr64(uint64_t x, uint64_t n) { return (x >> n) | (x << (64u - n)); }

static const uint32_t K256[64] = {
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
    0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
    0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
    0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
    0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
    0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
};

static void sha256_transform(uint32_t state[8], const uint8_t block[64])
{
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = ((uint32_t)block[4*i] << 24) | ((uint32_t)block[4*i+1] << 16) |
               ((uint32_t)block[4*i+2] << 8) | (uint32_t)block[4*i+3];
    }
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = rotr32(w[i-15], 7) ^ rotr32(w[i-15], 18) ^ (w[i-15] >> 3);
        uint32_t s1 = rotr32(w[i-2], 17) ^ rotr32(w[i-2], 19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    uint32_t a=state[0], b=state[1], c=state[2], d=state[3];
    uint32_t e=state[4], f=state[5], g=state[6], h=state[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + S1 + ch + K256[i] + w[i];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    state[0]+=a; state[1]+=b; state[2]+=c; state[3]+=d;
    state[4]+=e; state[5]+=f; state[6]+=g; state[7]+=h;
}

void sha256_init(sha256_ctx_t *ctx)
{
    ctx->digest_buf[0] = 0x6a09e667u; ctx->digest_buf[1] = 0xbb67ae85u;
    ctx->digest_buf[2] = 0x3c6ef372u; ctx->digest_buf[3] = 0xa54ff53au;
    ctx->digest_buf[4] = 0x510e527fu; ctx->digest_buf[5] = 0x9b05688cu;
    ctx->digest_buf[6] = 0x1f83d9abu; ctx->digest_buf[7] = 0x5be0cd19u;
    ctx->digest_buf[8] = 0u; /* bit count low */
    ctx->digest_buf[9] = 0u; /* bit count high */
    ctx->block_buf_size = 0;
}

void sha256_update(sha256_ctx_t *ctx, const uint8_t *data, size_t len)
{
    uint64_t total = ((uint64_t)ctx->digest_buf[9] << 32) | ctx->digest_buf[8];
    total += (uint64_t)len;
    ctx->digest_buf[8] = (uint32_t)(total & 0xFFFFFFFFULL);
    ctx->digest_buf[9] = (uint32_t)(total >> 32);

    while (len > 0) {
        size_t take = 64u - ctx->block_buf_size;
        if (take > len) take = len;
        memcpy(ctx->block_buf + ctx->block_buf_size, data, take);
        ctx->block_buf_size = (uint8_t)(ctx->block_buf_size + take);
        data += take;
        len -= take;
        if (ctx->block_buf_size == 64u) {
            sha256_transform(ctx->digest_buf, ctx->block_buf);
            ctx->block_buf_size = 0;
        }
    }
}

void sha256_final(sha256_ctx_t *ctx, uint8_t digest[SHA256_DIGEST_LENGTH])
{
    uint64_t total_bits = ((((uint64_t)ctx->digest_buf[9] << 32) | ctx->digest_buf[8]) * 8ULL);
    ctx->block_buf[ctx->block_buf_size++] = 0x80u;
    if (ctx->block_buf_size > 56u) {
        memset(ctx->block_buf + ctx->block_buf_size, 0, 64u - ctx->block_buf_size);
        sha256_transform(ctx->digest_buf, ctx->block_buf);
        ctx->block_buf_size = 0;
    }
    memset(ctx->block_buf + ctx->block_buf_size, 0, 56u - ctx->block_buf_size);
    for (int i = 0; i < 8; ++i) {
        ctx->block_buf[56 + i] = (uint8_t)(total_bits >> (56 - 8 * i));
    }
    sha256_transform(ctx->digest_buf, ctx->block_buf);
    for (int i = 0; i < 8; ++i) {
        digest[4*i]     = (uint8_t)(ctx->digest_buf[i] >> 24);
        digest[4*i + 1] = (uint8_t)(ctx->digest_buf[i] >> 16);
        digest[4*i + 2] = (uint8_t)(ctx->digest_buf[i] >> 8);
        digest[4*i + 3] = (uint8_t)(ctx->digest_buf[i]);
    }
}

static const uint64_t K512[80] = {
    0x428a2f98d728ae22ULL,0x7137449123ef65cdULL,0xb5c0fbcfec4d3b2fULL,0xe9b5dba58189dbbcULL,
    0x3956c25bf348b538ULL,0x59f111f1b605d019ULL,0x923f82a4af194f9bULL,0xab1c5ed5da6d8118ULL,
    0xd807aa98a3030242ULL,0x12835b0145706fbeULL,0x243185be4ee4b28cULL,0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL,0x80deb1fe3b1696b1ULL,0x9bdc06a725c71235ULL,0xc19bf174cf692694ULL,
    0xe49b69c19ef14ad2ULL,0xefbe4786384f25e3ULL,0x0fc19dc68b8cd5b5ULL,0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL,0x4a7484aa6ea6e483ULL,0x5cb0a9dcbd41fbd4ULL,0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL,0xa831c66d2db43210ULL,0xb00327c898fb213fULL,0xbf597fc7beef0ee4ULL,
    0xc6e00bf33da88fc2ULL,0xd5a79147930aa725ULL,0x06ca6351e003826fULL,0x142929670a0e6e70ULL,
    0x27b70a8546d22ffcULL,0x2e1b21385c26c926ULL,0x4d2c6dfc5ac42aedULL,0x53380d139d95b3dfULL,
    0x650a73548baf63deULL,0x766a0abb3c77b2a8ULL,0x81c2c92e47edaee6ULL,0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL,0xa81a664bbc423001ULL,0xc24b8b70d0f89791ULL,0xc76c51a30654be30ULL,
    0xd192e819d6ef5218ULL,0xd69906245565a910ULL,0xf40e35855771202aULL,0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL,0x1e376c085141ab53ULL,0x2748774cdf8eeb99ULL,0x34b0bcb5e19b48a8ULL,
    0x391c0cb3c5c95a63ULL,0x4ed8aa4ae3418acbULL,0x5b9cca4f7763e373ULL,0x682e6ff3d6b2b8a3ULL,
    0x748f82ee5defb2fcULL,0x78a5636f43172f60ULL,0x84c87814a1f0ab72ULL,0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL,0xa4506cebde82bde9ULL,0xbef9a3f7b2c67915ULL,0xc67178f2e372532bULL,
    0xca273eceea26619cULL,0xd186b8c721c0c207ULL,0xeada7dd6cde0eb1eULL,0xf57d4f7fee6ed178ULL,
    0x06f067aa72176fbaULL,0x0a637dc5a2c898a6ULL,0x113f9804bef90daeULL,0x1b710b35131c471bULL,
    0x28db77f523047d84ULL,0x32caab7b40c72493ULL,0x3c9ebe0a15c9bebcULL,0x431d67c49c100d4cULL,
    0x4cc5d4becb3e42b6ULL,0x597f299cfc657e2aULL,0x5fcb6fab3ad6faecULL,0x6c44198c4a475817ULL
};

static void sha512_transform(uint64_t state[8], const uint8_t block[128])
{
    uint64_t w[80];
    for (int i = 0; i < 16; ++i) {
        w[i] = ((uint64_t)block[8*i] << 56) | ((uint64_t)block[8*i+1] << 48) |
               ((uint64_t)block[8*i+2] << 40) | ((uint64_t)block[8*i+3] << 32) |
               ((uint64_t)block[8*i+4] << 24) | ((uint64_t)block[8*i+5] << 16) |
               ((uint64_t)block[8*i+6] << 8) | (uint64_t)block[8*i+7];
    }
    for (int i = 16; i < 80; ++i) {
        uint64_t s0 = rotr64(w[i-15], 1) ^ rotr64(w[i-15], 8) ^ (w[i-15] >> 7);
        uint64_t s1 = rotr64(w[i-2], 19) ^ rotr64(w[i-2], 61) ^ (w[i-2] >> 6);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    uint64_t a=state[0], b=state[1], c=state[2], d=state[3];
    uint64_t e=state[4], f=state[5], g=state[6], h=state[7];
    for (int i = 0; i < 80; ++i) {
        uint64_t S1 = rotr64(e, 14) ^ rotr64(e, 18) ^ rotr64(e, 41);
        uint64_t ch = (e & f) ^ ((~e) & g);
        uint64_t t1 = h + S1 + ch + K512[i] + w[i];
        uint64_t S0 = rotr64(a, 28) ^ rotr64(a, 34) ^ rotr64(a, 39);
        uint64_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint64_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    state[0]+=a; state[1]+=b; state[2]+=c; state[3]+=d;
    state[4]+=e; state[5]+=f; state[6]+=g; state[7]+=h;
}

static void sha512_load_state(const sha512_ctx_t *ctx, uint64_t state[8], uint64_t *total)
{
    memcpy(state, ctx->digest_buf, 8 * sizeof(uint64_t));
    memcpy(total, &ctx->digest_buf[16], sizeof(uint64_t));
}

static void sha512_store_state(sha512_ctx_t *ctx, const uint64_t state[8], uint64_t total)
{
    memcpy(ctx->digest_buf, state, 8 * sizeof(uint64_t));
    memcpy(&ctx->digest_buf[16], &total, sizeof(uint64_t));
}

void sha512_init(sha512_ctx_t *ctx)
{
    uint64_t state[8] = {
        0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL,
        0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
        0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL,
        0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL
    };
    sha512_store_state(ctx, state, 0ULL);
    ctx->block_buf_size = 0;
}

void sha512_update(sha512_ctx_t *ctx, const uint8_t *data, size_t len)
{
    uint64_t state[8], total = 0;
    sha512_load_state(ctx, state, &total);
    total += (uint64_t)len;

    while (len > 0) {
        size_t take = 128u - ctx->block_buf_size;
        if (take > len) take = len;
        memcpy(ctx->block_buf + ctx->block_buf_size, data, take);
        ctx->block_buf_size = (uint8_t)(ctx->block_buf_size + take);
        data += take;
        len -= take;
        if (ctx->block_buf_size == 128u) {
            sha512_transform(state, ctx->block_buf);
            ctx->block_buf_size = 0;
        }
    }
    sha512_store_state(ctx, state, total);
}

void sha512_final(sha512_ctx_t *ctx, uint8_t digest[SHA512_DIGEST_LENGTH])
{
    uint64_t state[8], total = 0;
    sha512_load_state(ctx, state, &total);
    uint64_t total_bits = total * 8ULL;

    ctx->block_buf[ctx->block_buf_size++] = 0x80u;
    if (ctx->block_buf_size > 112u) {
        memset(ctx->block_buf + ctx->block_buf_size, 0, 128u - ctx->block_buf_size);
        sha512_transform(state, ctx->block_buf);
        ctx->block_buf_size = 0;
    }
    memset(ctx->block_buf + ctx->block_buf_size, 0, 112u - ctx->block_buf_size);
    memset(ctx->block_buf + 112u, 0, 8u);
    for (int i = 0; i < 8; ++i) {
        ctx->block_buf[120 + i] = (uint8_t)(total_bits >> (56 - 8 * i));
    }
    sha512_transform(state, ctx->block_buf);
    for (int i = 0; i < 8; ++i) {
        for (int b = 0; b < 8; ++b) {
            digest[8*i + b] = (uint8_t)(state[i] >> (56 - 8 * b));
        }
    }
}

/* ========================================================================
 * Mock Platform, Storage, Crypto, OTA, Bus & USB State
 * ======================================================================== */

#define MOCK_FLASH_BLOCK_SIZE  4096u
#define MOCK_FLASH_BLOCK_COUNT 32u

static uint64_t s_mock_time_us = 1000000ULL;
static bool s_mock_usb_mounted = true;
static bool s_mock_oled_present = true;
static uint32_t s_mock_i2c_writes = 0u;
static bool s_mock_btn_pressed[16];
static mock_delay_hook_t s_delay_hook = NULL;
static void *s_delay_hook_ctx = NULL;

static uint8_t s_mock_flash[MOCK_FLASH_BLOCK_SIZE * MOCK_FLASH_BLOCK_COUNT];
static uint8_t s_mock_plat_cfg[VK_PLAT_CFG_PAGE_SIZE];

static uint8_t s_mock_env_mac_key[32];
static uint32_t s_prng_state = 0x564B1234u;

static uint8_t s_mock_ota_mcu = VK_MCU_ESP32S3;
static uint8_t s_mock_ota_fmt = VK_OTA_FORMAT_ESP_IDF;
static char s_mock_ota_preset[VK_OTA_BOARD_PRESET_LEN] = VK_CFG_BOARD_PRESET;
static vk_err_t s_mock_ota_begin_result = VK_OK;
static vk_err_t s_mock_ota_hdr_result = VK_OK;
static uint32_t s_mock_ota_begin_cnt = 0;
static uint32_t s_mock_ota_commit_cnt = 0;
static uint32_t s_mock_ota_written = 0;
static uint32_t s_mock_reboot_cnt = 0;

void mock_hal_reset_all(void)
{
    s_mock_time_us = 1000000ULL;
    s_mock_usb_mounted = true;
    s_mock_oled_present = true;
    s_mock_i2c_writes = 0u;
    memset(s_mock_btn_pressed, 0, sizeof(s_mock_btn_pressed));
    s_delay_hook = NULL;
    s_delay_hook_ctx = NULL;
    memset(s_mock_flash, 0xFF, sizeof(s_mock_flash));
    memset(s_mock_plat_cfg, 0xFF, sizeof(s_mock_plat_cfg));
    for (size_t i = 0; i < sizeof(s_mock_env_mac_key); ++i) {
        s_mock_env_mac_key[i] = (uint8_t)(0xA5u ^ i);
    }
    s_mock_ota_mcu = VK_MCU_ESP32S3;
    s_mock_ota_fmt = VK_OTA_FORMAT_ESP_IDF;
    memset(s_mock_ota_preset, 0, sizeof(s_mock_ota_preset));
    strncpy(s_mock_ota_preset, VK_CFG_BOARD_PRESET, sizeof(s_mock_ota_preset));
    s_mock_ota_begin_result = VK_OK;
    s_mock_ota_hdr_result = VK_OK;
    s_mock_ota_begin_cnt = 0;
    s_mock_ota_commit_cnt = 0;
    s_mock_ota_written = 0;
    s_mock_reboot_cnt = 0;
}

void mock_time_set_us(uint64_t us) { s_mock_time_us = us; }
void mock_time_advance_us(uint64_t delta_us) { s_mock_time_us += delta_us; }
void mock_usb_set_mounted(bool mounted) { s_mock_usb_mounted = mounted; }
void mock_i2c_set_oled_present(bool present) { s_mock_oled_present = present; }
uint32_t mock_i2c_get_write_count(void) { return s_mock_i2c_writes; }
void mock_gpio_set_btn_pressed(vk_gpio_pin_t pin, bool pressed) {
    if ((unsigned)pin < 16u) s_mock_btn_pressed[(unsigned)pin] = pressed;
}
void mock_set_delay_hook(mock_delay_hook_t hook, void *ctx) {
    s_delay_hook = hook;
    s_delay_hook_ctx = ctx;
}
void mock_ota_set_preset(const char *preset) {
    memset(s_mock_ota_preset, 0, sizeof(s_mock_ota_preset));
    if (preset) strncpy(s_mock_ota_preset, preset, sizeof(s_mock_ota_preset));
}
void mock_ota_set_mcu_and_format(uint8_t mcu_id, uint8_t ota_format) {
    s_mock_ota_mcu = mcu_id;
    s_mock_ota_fmt = ota_format;
}
void mock_ota_set_begin_result(vk_err_t res) { s_mock_ota_begin_result = res; }
void mock_ota_set_header_result(vk_err_t res) { s_mock_ota_hdr_result = res; }
uint32_t mock_ota_get_begin_count(void) { return s_mock_ota_begin_cnt; }
uint32_t mock_ota_get_commit_count(void) { return s_mock_ota_commit_cnt; }
uint32_t mock_ota_get_bytes_written(void) { return s_mock_ota_written; }
uint32_t mock_get_reboot_count(void) { return s_mock_reboot_cnt; }

/* ---------- Platform HAL ---------- */

uint64_t vk_time_us(void) { return s_mock_time_us; }
uint32_t vk_time_ms(void) { return (uint32_t)(s_mock_time_us / 1000ULL); }

void vk_delay_ms(uint32_t ms)
{
    s_mock_time_us += (uint64_t)ms * 1000ULL;
    if (s_delay_hook != NULL) {
        s_delay_hook(s_mock_time_us, s_delay_hook_ctx);
    }
}

vk_err_t vk_timeout_set(vk_timeout_cb_t cb, uint16_t timeout_ms)
{
    (void)cb;
    (void)timeout_ms;
    return VK_OK;
}

void vk_zeroize(void *buf, size_t len)
{
    volatile uint8_t *p = (volatile uint8_t *)buf;
    if (p == NULL) return;
    while (len--) {
        *p++ = 0;
    }
}

struct vk_mutex { int locked; };

vk_err_t vk_mutex_create(vk_mutex_t *out_mutex)
{
    struct vk_mutex *m = (struct vk_mutex *)calloc(1, sizeof(struct vk_mutex));
    if (!m) return VK_ERR_NO_MEM;
    *out_mutex = m;
    return VK_OK;
}

void vk_mutex_destroy(vk_mutex_t mutex) { free(mutex); }
vk_err_t vk_mutex_lock(vk_mutex_t mutex, uint32_t timeout_ms) {
    (void)timeout_ms;
    if (!mutex) return VK_ERR_INVALID_ARG;
    mutex->locked = 1;
    return VK_OK;
}
void vk_mutex_unlock(vk_mutex_t mutex) {
    if (mutex) mutex->locked = 0;
}

void vk_log_write(vk_log_level_t level, const char *tag, const char *fmt, ...)
{
    (void)level; (void)tag; (void)fmt;
}

void vk_reboot(void) { s_mock_reboot_cnt++; }

vk_err_t vk_get_device_uid(uint8_t *out_uid, size_t max_len, size_t *out_len)
{
    if (!out_uid || max_len < 6u) return VK_ERR_INVALID_ARG;
    const uint8_t uid[6] = { 0x56, 0x4B, 0x11, 0x22, 0x33, 0x44 };
    memcpy(out_uid, uid, 6u);
    if (out_len) *out_len = 6u;
    return VK_OK;
}

vk_err_t vk_register_shutdown_cb(vk_shutdown_cb_t cb) { (void)cb; return VK_OK; }
vk_err_t vk_power_hal_init(void) { return VK_OK; }
bool vk_power_is_vbus_present(void) { return true; }
uint16_t vk_power_get_vbat_mv(void) { return 5000u; }
vk_err_t vk_power_enter_sleep(uint32_t wake_sources_mask) { (void)wake_sources_mask; return VK_OK; }
void vk_power_set_activity_led(bool on) { (void)on; }

bool vk_usb_is_mounted(void) { return s_mock_usb_mounted; }
bool vk_usb_is_suspended(void) { return false; }

/* ---------- Storage HAL ---------- */

vk_err_t vk_flash_init(vk_flash_cfg_t *out_cfg)
{
    if (!out_cfg) return VK_ERR_INVALID_ARG;
    out_cfg->read_size = 16u;
    out_cfg->prog_size = 16u;
    out_cfg->block_size = MOCK_FLASH_BLOCK_SIZE;
    out_cfg->block_count = MOCK_FLASH_BLOCK_COUNT;
    out_cfg->block_cycles = 500u;
    return VK_OK;
}

vk_err_t vk_flash_read(uint32_t block, uint32_t off, void *buf, size_t size)
{
    size_t addr = (size_t)block * MOCK_FLASH_BLOCK_SIZE + off;
    if (addr + size > sizeof(s_mock_flash)) return VK_ERR_FLASH;
    memcpy(buf, s_mock_flash + addr, size);
    return VK_OK;
}

vk_err_t vk_flash_prog(uint32_t block, uint32_t off, const void *buf, size_t size)
{
    size_t addr = (size_t)block * MOCK_FLASH_BLOCK_SIZE + off;
    if (addr + size > sizeof(s_mock_flash)) return VK_ERR_FLASH;
    memcpy(s_mock_flash + addr, buf, size);
    return VK_OK;
}

vk_err_t vk_flash_erase(uint32_t block)
{
    size_t addr = (size_t)block * MOCK_FLASH_BLOCK_SIZE;
    if (addr + MOCK_FLASH_BLOCK_SIZE > sizeof(s_mock_flash)) return VK_ERR_FLASH;
    memset(s_mock_flash + addr, 0xFF, MOCK_FLASH_BLOCK_SIZE);
    return VK_OK;
}

vk_err_t vk_flash_sync(void) { return VK_OK; }

vk_err_t vk_plat_cfg_read(size_t off, void *buf, size_t len)
{
    if (!buf || off + len > sizeof(s_mock_plat_cfg)) return VK_ERR_INVALID_ARG;
    memcpy(buf, s_mock_plat_cfg + off, len);
    return VK_OK;
}

vk_err_t vk_plat_cfg_write(const void *page, size_t len)
{
    if (!page || len != sizeof(s_mock_plat_cfg)) return VK_ERR_INVALID_ARG;
    memcpy(s_mock_plat_cfg, page, len);
    return VK_OK;
}

vk_err_t vk_kv_get(const char *ns, const char *key, void *out_buf, size_t *inout_len)
{
    (void)ns; (void)key; (void)out_buf; (void)inout_len;
    return VK_ERR_NOT_FOUND;
}
vk_err_t vk_kv_set(const char *ns, const char *key, const void *buf, size_t len)
{
    (void)ns; (void)key; (void)buf; (void)len;
    return VK_OK;
}
vk_err_t vk_kv_delete(const char *ns, const char *key)
{
    (void)ns; (void)key;
    return VK_OK;
}

/* ---------- Crypto HAL ---------- */

vk_err_t vk_crypto_hal_init(void)
{
    vk_ed25519_link_anchor();
    return VK_OK;
}

vk_err_t vk_crypto_get_caps(vk_crypto_caps_t *out_caps)
{
    if (!out_caps) return VK_ERR_INVALID_ARG;
    memset(out_caps, 0, sizeof(*out_caps));
    out_caps->hw_trng = true;
    out_caps->lfs_key_isolated = true;
    return VK_OK;
}

uint32_t vk_rng_u32(void)
{
    s_prng_state ^= s_prng_state << 13;
    s_prng_state ^= s_prng_state >> 17;
    s_prng_state ^= s_prng_state << 5;
    return s_prng_state;
}

vk_err_t vk_rng_fill(uint8_t *buf, size_t len)
{
    if (!buf) return VK_ERR_INVALID_ARG;
    for (size_t i = 0; i < len; ++i) {
        buf[i] = (uint8_t)(vk_rng_u32() & 0xFFu);
    }
    return VK_OK;
}

uint32_t random32(void) { return vk_rng_u32(); }
void random_buffer(uint8_t *buf, size_t len) { (void)vk_rng_fill(buf, len); }

vk_err_t vk_rng_lock_for_adc(uint32_t timeout_ms) { (void)timeout_ms; return VK_OK; }
void vk_rng_unlock_after_adc(void) {}

vk_err_t vk_crypto_envelope_mac(const uint8_t objid_be[VK_ENVELOPE_OBJID_LEN],
                                vk_applet_id_t applet_id,
                                const uint8_t *slot_ctx, size_t slot_ctx_len,
                                uint8_t out_mac[VK_ENVELOPE_MAC_LEN])
{
    uint8_t full[32];
    HMAC_SHA256_CTX ctx;
    uint8_t app_b = (uint8_t)applet_id;
    hmac_sha256_Init(&ctx, s_mock_env_mac_key, sizeof(s_mock_env_mac_key));
    hmac_sha256_Update(&ctx, objid_be, VK_ENVELOPE_OBJID_LEN);
    hmac_sha256_Update(&ctx, &app_b, 1u);
    if (slot_ctx && slot_ctx_len > 0u) {
        hmac_sha256_Update(&ctx, slot_ctx, slot_ctx_len);
    }
    hmac_sha256_Final(&ctx, full);
    memcpy(out_mac, full, VK_ENVELOPE_MAC_LEN);
    return VK_OK;
}

vk_err_t vk_crypto_sha256(const uint8_t *data, size_t len, uint8_t out_digest[32])
{
    sha256_raw(data, len, out_digest);
    return VK_OK;
}

vk_err_t vk_crypto_lfs_encrypt(const char *record_id,
                               const uint8_t *plaintext, size_t pt_len,
                               uint8_t *out_buf, size_t *inout_len)
{
    if (!record_id || !plaintext || !out_buf || !inout_len) return VK_ERR_INVALID_ARG;
    if (*inout_len < pt_len + VK_LFS_AEAD_OVERHEAD) return VK_ERR_NO_MEM;
    out_buf[0] = VK_LFS_AEAD_MAGIC_0;
    out_buf[1] = VK_LFS_AEAD_MAGIC_1;
    out_buf[2] = VK_LFS_AEAD_VERSION;
    (void)vk_rng_fill(out_buf + 3, VK_LFS_AEAD_NONCE_LEN);
    memcpy(out_buf + 3 + VK_LFS_AEAD_NONCE_LEN, plaintext, pt_len);
    uint8_t tag[32];
    HMAC_SHA256_CTX ctx;
    hmac_sha256_Init(&ctx, s_mock_env_mac_key, sizeof(s_mock_env_mac_key));
    hmac_sha256_Update(&ctx, (const uint8_t *)record_id, strlen(record_id));
    hmac_sha256_Update(&ctx, out_buf + 3, VK_LFS_AEAD_NONCE_LEN + pt_len);
    hmac_sha256_Final(&ctx, tag);
    memcpy(out_buf + 3 + VK_LFS_AEAD_NONCE_LEN + pt_len, tag, VK_LFS_AEAD_TAG_LEN);
    *inout_len = pt_len + VK_LFS_AEAD_OVERHEAD;
    return VK_OK;
}

vk_err_t vk_crypto_lfs_decrypt(const char *record_id,
                               const uint8_t *ciphertext, size_t ct_len,
                               uint8_t *out_buf, size_t *inout_len)
{
    if (!record_id || !ciphertext || !out_buf || !inout_len || ct_len < VK_LFS_AEAD_OVERHEAD)
        return VK_ERR_INVALID_ARG;
    if (ciphertext[0] != VK_LFS_AEAD_MAGIC_0 ||
        ciphertext[1] != VK_LFS_AEAD_MAGIC_1 ||
        ciphertext[2] != VK_LFS_AEAD_VERSION) return VK_ERR_AUTH;
    size_t pt_len = ct_len - VK_LFS_AEAD_OVERHEAD;
    if (*inout_len < pt_len) return VK_ERR_NO_MEM;
    uint8_t tag[32];
    HMAC_SHA256_CTX ctx;
    hmac_sha256_Init(&ctx, s_mock_env_mac_key, sizeof(s_mock_env_mac_key));
    hmac_sha256_Update(&ctx, (const uint8_t *)record_id, strlen(record_id));
    hmac_sha256_Update(&ctx, ciphertext + 3, VK_LFS_AEAD_NONCE_LEN + pt_len);
    hmac_sha256_Final(&ctx, tag);
    if (memcmp(tag, ciphertext + 3 + VK_LFS_AEAD_NONCE_LEN + pt_len, VK_LFS_AEAD_TAG_LEN) != 0)
        return VK_ERR_AUTH;
    memcpy(out_buf, ciphertext + 3 + VK_LFS_AEAD_NONCE_LEN, pt_len);
    *inout_len = pt_len;
    return VK_OK;
}

vk_err_t vk_crypto_import_key(vk_applet_id_t applet_id, const uint8_t *slot_ctx, size_t slot_ctx_len,
                              vk_key_type_t key_type, const void *raw_key_material, size_t raw_len,
                              uint8_t *out_storage_buf, size_t out_storage_len)
{
    (void)applet_id; (void)slot_ctx; (void)slot_ctx_len; (void)key_type;
    if (!raw_key_material || !out_storage_buf || raw_len > out_storage_len) return VK_ERR_INVALID_ARG;
    memcpy(out_storage_buf, raw_key_material, raw_len);
    return VK_OK;
}
vk_err_t vk_crypto_delete_key(vk_applet_id_t applet_id, const uint8_t *slot_ctx, size_t slot_ctx_len,
                              const uint8_t *stored_buf, size_t stored_len)
{
    (void)applet_id; (void)slot_ctx; (void)slot_ctx_len; (void)stored_buf; (void)stored_len;
    return VK_OK;
}
vk_err_t vk_crypto_wrap_ephemeral(const uint8_t *pt, size_t pt_len, const uint8_t *aad, size_t aad_len,
                                  uint8_t *out_wrapped, size_t *inout_len)
{
    (void)aad; (void)aad_len;
    if (!pt || !out_wrapped || !inout_len || *inout_len < pt_len) return VK_ERR_INVALID_ARG;
    memcpy(out_wrapped, pt, pt_len);
    *inout_len = pt_len;
    return VK_OK;
}
vk_err_t vk_crypto_unwrap_ephemeral(const uint8_t *wrapped, size_t wrapped_len, const uint8_t *aad, size_t aad_len,
                                    uint8_t *out_pt, size_t *inout_len)
{
    (void)aad; (void)aad_len;
    if (!wrapped || !out_pt || !inout_len || *inout_len < wrapped_len) return VK_ERR_INVALID_ARG;
    memcpy(out_pt, wrapped, wrapped_len);
    *inout_len = wrapped_len;
    return VK_OK;
}
vk_err_t vk_crypto_oath_hmac(uint8_t alg, const uint8_t *key, size_t key_len,
                             const uint8_t *msg, size_t msg_len,
                             uint8_t *out_mac, size_t *inout_mac_len)
{
    (void)alg;
    if (!key || !msg || !out_mac || !inout_mac_len || *inout_mac_len < 32u) return VK_ERR_INVALID_ARG;
    hmac_sha256(key, key_len, msg, msg_len, out_mac);
    *inout_mac_len = 32u;
    return VK_OK;
}
vk_err_t vk_crypto_reconcile_orphans(void) { return VK_OK; }

/* ---------- OTA HAL ---------- */

vk_err_t vk_ota_get_backend_info(vk_ota_backend_info_t *out_info)
{
    if (!out_info) return VK_ERR_INVALID_ARG;
    memset(out_info, 0, sizeof(*out_info));
    out_info->running_slot = 0u;
    out_info->mcu_id = s_mock_ota_mcu;
    out_info->ota_format = s_mock_ota_fmt;
    out_info->flags = 0u;
    out_info->max_image_size = 2u * 1024u * 1024u;
    out_info->min_header_size = 64u;
    strncpy(out_info->fw_version, "v2.0.0-sim", VK_OTA_VERSION_STR_LEN);
    memcpy(out_info->board_preset, s_mock_ota_preset, VK_OTA_BOARD_PRESET_LEN);
    return VK_OK;
}

vk_err_t vk_ota_begin(uint32_t total_size)
{
    (void)total_size;
    s_mock_ota_begin_cnt++;
    if (s_mock_ota_begin_result != VK_OK) {
        return s_mock_ota_begin_result;
    }
    s_mock_ota_written = 0;
    return VK_OK;
}

vk_err_t vk_ota_write(const uint8_t *data, size_t len)
{
    (void)data;
    s_mock_ota_written += (uint32_t)len;
    return VK_OK;
}

vk_err_t vk_ota_verify_header(const uint8_t *header_buf, size_t header_len, uint32_t total_size)
{
    (void)header_buf; (void)header_len; (void)total_size;
    return s_mock_ota_hdr_result;
}

vk_err_t vk_ota_commit(void)
{
    s_mock_ota_commit_cnt++;
    return VK_OK;
}

void vk_ota_abort(void) {}
vk_err_t vk_ota_confirm_boot_health(void) { return VK_OK; }

/* ---------- Bus & GPIO HAL ---------- */

vk_err_t vk_i2c_probe(vk_i2c_bus_t bus_id, uint8_t addr_7bit, uint32_t timeout_ms)
{
    (void)addr_7bit; (void)timeout_ms;
    if (bus_id == VK_I2C_BUS_OLED) {
        return s_mock_oled_present ? VK_OK : VK_ERR_IO;
    }
    return VK_ERR_NOT_SUPPORTED;
}

vk_err_t vk_i2c_write(vk_i2c_bus_t bus_id, uint8_t addr_7bit,
                      const uint8_t *tx_buf, size_t tx_len, uint32_t timeout_ms)
{
    (void)addr_7bit; (void)tx_buf; (void)tx_len; (void)timeout_ms;
    if (bus_id == VK_I2C_BUS_OLED && s_mock_oled_present) {
        s_mock_i2c_writes++;
        return VK_OK;
    }
    return VK_ERR_IO;
}

vk_err_t vk_i2c_read(vk_i2c_bus_t bus_id, uint8_t addr_7bit,
                     uint8_t *rx_buf, size_t rx_len, uint32_t timeout_ms)
{
    (void)bus_id; (void)addr_7bit; (void)rx_buf; (void)rx_len; (void)timeout_ms;
    return VK_ERR_NOT_SUPPORTED;
}

vk_err_t vk_i2c_write_read(vk_i2c_bus_t bus_id, uint8_t addr_7bit,
                           const uint8_t *tx_buf, size_t tx_len,
                           uint8_t *rx_buf, size_t rx_len, uint32_t timeout_ms)
{
    (void)bus_id; (void)addr_7bit; (void)tx_buf; (void)tx_len; (void)rx_buf; (void)rx_len; (void)timeout_ms;
    return VK_ERR_NOT_SUPPORTED;
}

vk_err_t vk_spi_xfer(vk_spi_bus_t bus_id, const uint8_t *tx_buf, uint8_t *rx_buf,
                     size_t len, uint32_t timeout_ms)
{
    (void)bus_id; (void)tx_buf; (void)rx_buf; (void)len; (void)timeout_ms;
    return VK_ERR_NOT_SUPPORTED;
}

vk_err_t vk_gpio_config(vk_gpio_pin_t pin_id, const vk_gpio_cfg_t *cfg)
{
    (void)pin_id; (void)cfg;
    return VK_OK;
}

vk_err_t vk_gpio_read(vk_gpio_pin_t pin_id, bool *out_high)
{
    if (!out_high || (unsigned)pin_id >= 16u) return VK_ERR_INVALID_ARG;
    /* Active-low buttons: pressed -> low (false), released -> high (true) */
    *out_high = !s_mock_btn_pressed[(unsigned)pin_id];
    return VK_OK;
}

vk_err_t vk_gpio_write(vk_gpio_pin_t pin_id, bool high)
{
    (void)pin_id; (void)high;
    return VK_OK;
}

vk_err_t vk_gpio_irq_register(vk_gpio_pin_t pin_id, vk_gpio_irq_edge_t edge,
                              vk_gpio_irq_cb_t cb, void *ctx)
{
    (void)pin_id; (void)edge; (void)cb; (void)ctx;
    return VK_OK;
}

vk_err_t vk_gpio_irq_enable(vk_gpio_pin_t pin_id, bool enable)
{
    (void)pin_id; (void)enable;
    return VK_OK;
}
