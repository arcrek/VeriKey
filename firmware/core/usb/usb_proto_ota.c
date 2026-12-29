/*
 * VeriKey Signed Dual-OTA Protocol Core (Pure C, SDK-agnostic)
 *
 * - Emits backward-compatible 76-byte OTA_INFO (0x30) v2 payload (bytes 0..39
 *   identical to v1; bytes 40..75 report ext_version, mcu_id, ota_format,
 *   compiled_features, atomic detected_features, and board_preset[24]).
 * - Verifies domain-separated Ed25519 signature over:
 *     SHA256("VeriKey-OTA-v2" || mcu_id || ota_format || board_preset[24] || SHA256(bin))
 *   at BOTH OTA_BEGIN (before UP prompt or flash erase) and OTA_COMMIT.
 * - Uses `#if defined(VK_CFG_ALLOW_UNSIGNED_OTA) && (VK_CFG_ALLOW_UNSIGNED_OTA == 1)`
 *   (NEVER `#ifdef`) so unsigned OTA is strictly fail-closed (0x69) by default.
 * - Acquires symmetric WebUSB transport lease on OTA_BEGIN.
 * - Consolidates Ed25519 verification onto firmware/core/crypto/ed25519_standalone.c.
 */

#include "vk_usb_core.h"
#include "vk_config.h"
#include "vk_core.h"
#include "vk_ed25519.h"
#include "vk_hal_ota.h"
#include "vk_hal_platform.h"

#include <stdio.h>
#include <string.h>

#include <device.h>
#include <sha.h>

static const char *TAG = "vk_ota";

/* ---------- Isolated CTAPHID 0xC0 Stub ---------- */

#define OTA_SUBCMD_INFO          0x01u
#define OTA_SUBCMD_BEGIN         0x02u
#define OTA_SUBCMD_DATA          0x03u
#define OTA_SUBCMD_COMMIT        0x04u

#define OTA_STATUS_OK            0x00u
#define OTA_STATUS_INVALID_CMD   0x01u
#define OTA_STATUS_AUTH_REQUIRED 0x69u

#define OTA_IDLE_TIMEOUT_US      (30ULL * 1000000ULL)
#define OTA_REBOOT_DELAY_MS      600u
#define OTA_HEADER_CAPTURE_MAX   512u

/* Atomic packed OTA_STAT snapshot: [7:0]=state, [15:8]=err, [31:16]=last_chunk_idx */
static volatile uint32_t s_ota_stat_packed =
    ((uint32_t)VK_OTA_STATE_IDLE) | ((uint32_t)VK_OTA_ERR_OK << 8) | (0xFFFFu << 16);
static volatile bool s_ota_waiting_up = false;

static uint8_t s_ota_state = VK_OTA_STATE_IDLE;
static uint8_t s_ota_err = VK_OTA_ERR_OK;
static uint16_t s_ota_last_chunk_idx = 0xFFFFu;
static bool s_has_last_chunk = false;
static bool s_ota_session_open = false;
static bool s_ota_holds_lease = false;
static uint32_t s_total_size = 0;
static uint32_t s_bytes_written = 0;
static uint16_t s_next_chunk_idx = 0;
static uint64_t s_last_activity_us = 0;
static uint64_t s_reboot_deadline_us = 0;
static uint8_t s_expected_sha256[32];
static uint8_t s_expected_sig[64];
static uint8_t s_header_buf[OTA_HEADER_CAPTURE_MAX];
static size_t s_header_captured = 0;
static sha256_ctx_t s_sha256_ctx;

static void ota_publish_stat(uint8_t state, uint8_t err, uint16_t last_idx)
{
    s_ota_state = state;
    s_ota_err = err;
    s_ota_last_chunk_idx = last_idx;
    uint32_t packed = (uint32_t)state | ((uint32_t)err << 8) | ((uint32_t)last_idx << 16);
    vk_atomic_store_u32(&s_ota_stat_packed, packed);
}

static bool ct_memeq(const uint8_t *a, const uint8_t *b, size_t len)
{
    uint8_t diff = 0;
    for (size_t i = 0; i < len; ++i) {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return diff == 0;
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
    const char *hex = VK_OTA_RELEASE_PUBKEY_HEX;
    if (hex == NULL || strlen(hex) != 64u) {
        return false;
    }
    bool all_zero = true;
    for (size_t i = 0; i < 32u; ++i) {
        int hi = hex_nibble(hex[2u * i]);
        int lo = hex_nibble(hex[2u * i + 1u]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        out_pk[i] = (uint8_t)((hi << 4) | lo);
        if (out_pk[i] != 0u) {
            all_zero = false;
        }
    }
    return !all_zero;
}

static bool ota_is_all_zero(const uint8_t *buf, size_t len)
{
    for (size_t i = 0; i < len; ++i) {
        if (buf[i] != 0u) return false;
    }
    return true;
}

static void ota_reboot_cb(void)
{
    vk_log_i(TAG, "Rebooting into newly committed OTA firmware...");
    vk_reboot();
}

static bool ota_up_poll_cb(void *ctx)
{
    (void)ctx;
    if (!device_usb_ready() || vk_webusb_cancel_is_set() || vk_webusb_ota_abort_is_pending()) {
        return true;
    }
    return false;
}

static void ota_fail_and_abort(uint8_t err_code)
{
    if (s_ota_session_open) {
        vk_ota_abort();
        s_ota_session_open = false;
    }
    s_total_size = 0;
    s_bytes_written = 0;
    s_next_chunk_idx = 0;
    s_has_last_chunk = false;
    s_header_captured = 0;
    s_reboot_deadline_us = 0;
    ota_publish_stat(VK_OTA_STATE_ERROR, err_code, s_ota_last_chunk_idx);
    if (s_ota_holds_lease) {
        s_ota_holds_lease = false;
        vk_transport_set_busy(VK_TRANSPORT_USB_WEBUSB, false);
    }
}

vk_err_t vk_ota_compute_v2_digest(uint8_t mcu_id,
                                  uint8_t ota_format,
                                  const char board_preset[VK_OTA_BOARD_PRESET_LEN],
                                  const uint8_t image_sha256[32],
                                  uint8_t out_digest[32])
{
    if (board_preset == NULL || image_sha256 == NULL || out_digest == NULL) {
        return VK_ERR_INVALID_ARG;
    }

    uint8_t preimage[VK_OTA_SIG_V2_PREIMAGE_LEN];
    memset(preimage, 0, sizeof(preimage));

    memcpy(preimage, VK_OTA_SIG_DOMAIN_V2, VK_OTA_SIG_DOMAIN_V2_LEN);
    preimage[VK_OTA_SIG_DOMAIN_V2_LEN] = mcu_id;
    preimage[VK_OTA_SIG_DOMAIN_V2_LEN + 1u] = ota_format;

    /* Copy up to 24 bytes NUL-padded board_preset */
    size_t preset_len = 0;
    while (preset_len < VK_OTA_BOARD_PRESET_LEN && board_preset[preset_len] != '\0') {
        preimage[VK_OTA_SIG_DOMAIN_V2_LEN + 2u + preset_len] = (uint8_t)board_preset[preset_len];
        preset_len++;
    }

    memcpy(preimage + VK_OTA_SIG_DOMAIN_V2_LEN + 2u + VK_OTA_BOARD_PRESET_LEN,
           image_sha256, 32u);

    sha256_raw(preimage, sizeof(preimage), out_digest);
    vk_zeroize(preimage, sizeof(preimage));
    return VK_OK;
}

static uint8_t ota_verify_signature(const vk_ota_backend_info_t *info,
                                    const uint8_t image_sha256[32],
                                    const uint8_t sig[64])
{
    uint8_t pubkey[32] = {0};
    const bool has_pubkey = ota_load_release_pubkey(pubkey);

#if defined(VK_CFG_ALLOW_UNSIGNED_OTA) && (VK_CFG_ALLOW_UNSIGNED_OTA == 1)
    if (ota_is_all_zero(sig, 64u)) {
        vk_log_w(TAG, "VK_CFG_ALLOW_UNSIGNED_OTA=1: accepting unsigned dev OTA (touch required)");
        return VK_OTA_ERR_OK;
    }
    if (!has_pubkey) {
        vk_log_w(TAG, "VK_CFG_ALLOW_UNSIGNED_OTA=1: no release pubkey configured, skipping sig check");
        return VK_OTA_ERR_OK;
    }
#else
    if (!has_pubkey || ota_is_all_zero(sig, 64u)) {
        vk_log_w(TAG, "Rejecting unsigned OTA (VK_CFG_ALLOW_UNSIGNED_OTA=0)");
        return VK_OTA_ERR_AUTH_REQUIRED;
    }
#endif

    uint8_t domain_digest[32];
    if (vk_ota_compute_v2_digest(info->mcu_id, info->ota_format,
                                 info->board_preset, image_sha256,
                                 domain_digest) != VK_OK) {
        return VK_OTA_ERR_BAD_SIGNATURE;
    }

    bool ok = vk_ed25519_verify(domain_digest, sizeof(domain_digest), sig, pubkey);
    vk_zeroize(domain_digest, sizeof(domain_digest));
    if (!ok) {
        vk_log_e(TAG, "OTA v2 domain-separated Ed25519 signature verification FAILED");
        return VK_OTA_ERR_BAD_SIGNATURE;
    }
    return VK_OTA_ERR_OK;
}

/* ---------- CTAPHID 0xC0 Isolated Vendor Stub ---------- */

bool vk_ota_handle_ctaphid_frame(const uint8_t req[64], uint8_t resp[64])
{
    if (req == NULL || resp == NULL || req[4] != VK_CTAPHID_VENDOR_OTA) {
        return false;
    }

    memset(resp, 0, 64u);
    memcpy(resp, req, 4u); /* Echo CID */
    resp[4] = VK_CTAPHID_VENDOR_OTA;

    const uint8_t subcmd = req[7];
    if (subcmd == OTA_SUBCMD_INFO) {
        vk_ota_backend_info_t info;
        memset(&info, 0, sizeof(info));
        info.running_slot = 0xFFu;
        (void)vk_ota_get_backend_info(&info);

        resp[5] = 0x00u;
        resp[6] = 16u;
        resp[7] = OTA_STATUS_OK;
        resp[8] = info.running_slot;
        memcpy(&resp[9], info.fw_version, 14u);
        return true;
    }

    if (subcmd == OTA_SUBCMD_BEGIN || subcmd == OTA_SUBCMD_DATA || subcmd == OTA_SUBCMD_COMMIT) {
        vk_log_w(TAG, "Rejecting unsigned CTAPHID OTA subcmd 0x%02X (requires signed manifest)",
                 (unsigned)subcmd);
        resp[5] = 0x00u;
        resp[6] = 1u;
        resp[7] = OTA_STATUS_AUTH_REQUIRED;
        return true;
    }

    resp[5] = 0x00u;
    resp[6] = 1u;
    resp[7] = OTA_STATUS_INVALID_CMD;
    return true;
}

/* ---------- WebUSB Dual-OTA API (Core Thread) ---------- */

static void write_le16(uint8_t *dst, uint16_t v)
{
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void write_le32(uint8_t *dst, uint32_t v)
{
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8) & 0xFFu);
    dst[2] = (uint8_t)((v >> 16) & 0xFFu);
    dst[3] = (uint8_t)((v >> 24) & 0xFFu);
}

size_t vk_ota_webusb_get_info(uint8_t *out_buf, size_t max_len)
{
    if (out_buf == NULL || max_len < VK_OTA_INFO_V1_LEN) {
        return 0u;
    }

    vk_ota_backend_info_t info;
    memset(&info, 0, sizeof(info));
    info.running_slot = 0xFFu;
    (void)vk_ota_get_backend_info(&info);

#if defined(VK_CFG_ALLOW_UNSIGNED_OTA) && (VK_CFG_ALLOW_UNSIGNED_OTA == 1)
    const uint8_t sig_required = 0u;
#else
    const uint8_t sig_required = 1u;
#endif

    const size_t emit_len = (max_len >= VK_OTA_INFO_V2_LEN) ? VK_OTA_INFO_V2_LEN : VK_OTA_INFO_V1_LEN;
    memset(out_buf, 0, emit_len);

    /* Bytes 0..39: identical to v1 wire layout */
    out_buf[0] = info.running_slot;
    out_buf[1] = sig_required;
    write_le16(&out_buf[2], (uint16_t)VK_OTA_MAX_CHUNK_SIZE);
    write_le32(&out_buf[4], info.max_image_size);
    memcpy(&out_buf[8], info.fw_version, VK_OTA_VERSION_STR_LEN);

    if (emit_len >= VK_OTA_INFO_V2_LEN) {
        /* Bytes 40..75: v2 multi-MCU & atomic capability extension */
        const uint32_t compiled = vk_features_get_compiled();
        const uint32_t detected = vk_features_get_detected();

        out_buf[40] = VK_OTA_INFO_EXT_VERSION_V2;
        out_buf[41] = info.mcu_id;
        out_buf[42] = info.ota_format;
        out_buf[43] = info.flags;
        write_le32(&out_buf[44], compiled);
        write_le32(&out_buf[48], detected);
        memcpy(&out_buf[52], info.board_preset, VK_OTA_BOARD_PRESET_LEN);
    }

    return emit_len;
}

size_t vk_ota_webusb_get_stat(uint8_t *out_buf, size_t max_len)
{
    if (out_buf == NULL || max_len < 4u) {
        return 0u;
    }
    const uint32_t packed = vk_atomic_load_u32(&s_ota_stat_packed);
    out_buf[0] = (uint8_t)(packed & 0xFFu);
    out_buf[1] = (uint8_t)((packed >> 8) & 0xFFu);
    write_le16(&out_buf[2], (uint16_t)((packed >> 16) & 0xFFFFu));
    return 4u;
}

uint8_t vk_ota_webusb_begin(const uint8_t *payload, size_t len)
{
    if (s_ota_state == VK_OTA_STATE_COMMITTED) {
        return VK_OTA_ERR_BAD_STATE;
    }
    if (payload == NULL || len != VK_OTA_BEGIN_PAYLOAD_LEN) {
        ota_fail_and_abort(VK_OTA_ERR_INVALID_PARAM);
        return VK_OTA_ERR_INVALID_PARAM;
    }

    if (s_ota_session_open) {
        vk_ota_abort();
        s_ota_session_open = false;
    }

    vk_ota_backend_info_t info;
    memset(&info, 0, sizeof(info));
    if (vk_ota_get_backend_info(&info) != VK_OK) {
        ota_fail_and_abort(VK_OTA_ERR_FLASH_ERR);
        return VK_OTA_ERR_FLASH_ERR;
    }

    uint32_t total_size = (uint32_t)payload[0] |
                          ((uint32_t)payload[1] << 8) |
                          ((uint32_t)payload[2] << 16) |
                          ((uint32_t)payload[3] << 24);

    if (total_size < info.min_header_size || total_size > info.max_image_size) {
        vk_log_e(TAG, "Invalid OTA size %u (min=%u, max=%u)",
                 (unsigned)total_size, (unsigned)info.min_header_size,
                 (unsigned)info.max_image_size);
        ota_fail_and_abort(VK_OTA_ERR_SIZE_TOO_LARGE);
        return VK_OTA_ERR_SIZE_TOO_LARGE;
    }

    memcpy(s_expected_sha256, payload + 4u, 32u);
    memcpy(s_expected_sig, payload + 36u, 64u);

    /* Fast-fail domain-separated signature check BEFORE touching flash or prompting UP */
    uint8_t sig_err = ota_verify_signature(&info, s_expected_sha256, s_expected_sig);
    if (sig_err != VK_OTA_ERR_OK) {
        ota_fail_and_abort(sig_err);
        return sig_err;
    }

    /* Acquire symmetric WebUSB transport lease before prompting/flashing */
    if (vk_transport_acquire(VK_TRANSPORT_USB_WEBUSB) != VK_OK) {
        ota_fail_and_abort(VK_OTA_ERR_BAD_STATE);
        return VK_OTA_ERR_BAD_STATE;
    }
    vk_transport_set_busy(VK_TRANSPORT_USB_WEBUSB, true);
    s_ota_holds_lease = true;

    /* Physical User Presence confirmation required for all OTA updates */
    ota_publish_stat(VK_OTA_STATE_WAIT_UP, VK_OTA_ERR_OK, 0xFFFFu);
    vk_atomic_store_bool(&s_ota_waiting_up, true);
    char ota_detail[96];
    snprintf(ota_detail, sizeof(ota_detail), "Size: %u KB\n%s\nCfg : %.15s",
             (unsigned)((total_size + 1023u) / 1024u),
#if defined(VK_CFG_ALLOW_UNSIGNED_OTA) && (VK_CFG_ALLOW_UNSIGNED_OTA == 1)
             "Sig : DEV UNSIGNED",
#else
             "Sig : Ed25519 OK",
#endif
             info.board_preset);
    vk_up_result_t up = vk_ui_prompt_confirm("Firmware OTA",
                                             ota_detail,
                                             VK_CFG_UP_TIMEOUT_MS,
                                             ota_up_poll_cb,
                                             NULL);
    vk_atomic_store_bool(&s_ota_waiting_up, false);

    vk_ui_show_status("Ready",
                      vk_power_get_vbat_mv(),
                      vk_power_is_vbus_present());

    if (up != VK_UP_RESULT_CONFIRMED) {
        vk_log_w(TAG, "OTA begin rejected/cancelled by user (res=%d)", (int)up);
        ota_fail_and_abort(VK_OTA_ERR_USER_DENIED);
        return VK_OTA_ERR_USER_DENIED;
    }

    vk_err_t err = vk_ota_begin(total_size);
    if (err != VK_OK) {
        uint8_t ota_err = (err == VK_ERR_STATE || err == VK_ERR_NOT_SUPPORTED)
                              ? VK_OTA_ERR_BAD_STATE
                              : VK_OTA_ERR_FLASH_ERR;
        vk_log_e(TAG, "vk_ota_begin failed: %s", vk_err_to_name(err));
        ota_fail_and_abort(ota_err);
        return ota_err;
    }

    s_ota_session_open = true;
    s_total_size = total_size;
    s_bytes_written = 0;
    s_next_chunk_idx = 0;
    s_has_last_chunk = false;
    s_reboot_deadline_us = 0;
    memset(s_header_buf, 0, sizeof(s_header_buf));
    s_header_captured = 0;
    sha256_init(&s_sha256_ctx);
    s_last_activity_us = vk_time_us();
    ota_publish_stat(VK_OTA_STATE_RECEIVING, VK_OTA_ERR_OK, 0xFFFFu);
    vk_ui_record_activity();

    vk_log_i(TAG, "OTA begun (size=%u bytes, preset='%.24s')",
             (unsigned)total_size, info.board_preset);
    return VK_OTA_ERR_OK;
}

uint8_t vk_ota_webusb_data(uint16_t chunk_idx, const uint8_t *payload, size_t len)
{
    if (s_ota_state != VK_OTA_STATE_RECEIVING || !s_ota_session_open) {
        ota_publish_stat(s_ota_state, VK_OTA_ERR_BAD_STATE, s_ota_last_chunk_idx);
        return VK_OTA_ERR_BAD_STATE;
    }
    if (payload == NULL || len == 0u || len > VK_OTA_MAX_CHUNK_SIZE) {
        ota_fail_and_abort(VK_OTA_ERR_INVALID_PARAM);
        return VK_OTA_ERR_INVALID_PARAM;
    }

    /* Idempotent retry of the immediately preceding chunk */
    if (s_has_last_chunk && chunk_idx == s_ota_last_chunk_idx) {
        s_last_activity_us = vk_time_us();
        return VK_OTA_ERR_OK;
    }

    if (chunk_idx != s_next_chunk_idx) {
        vk_log_w(TAG, "OTA chunk sequence mismatch: got %u, expected %u",
                 (unsigned)chunk_idx, (unsigned)s_next_chunk_idx);
        ota_publish_stat(s_ota_state, VK_OTA_ERR_SEQ_MISMATCH, s_ota_last_chunk_idx);
        return VK_OTA_ERR_SEQ_MISMATCH;
    }

    if (len > (size_t)(s_total_size - s_bytes_written)) {
        ota_fail_and_abort(VK_OTA_ERR_SIZE_TOO_LARGE);
        return VK_OTA_ERR_SIZE_TOO_LARGE;
    }

    if (s_bytes_written < sizeof(s_header_buf)) {
        size_t copy_len = sizeof(s_header_buf) - s_bytes_written;
        if (copy_len > len) {
            copy_len = len;
        }
        memcpy(s_header_buf + s_bytes_written, payload, copy_len);
        if (s_bytes_written + copy_len > s_header_captured) {
            s_header_captured = s_bytes_written + copy_len;
        }
    }

    vk_err_t err = vk_ota_write(payload, len);
    if (err != VK_OK) {
        vk_log_e(TAG, "vk_ota_write failed at offset %u: %s",
                 (unsigned)s_bytes_written, vk_err_to_name(err));
        ota_fail_and_abort(VK_OTA_ERR_FLASH_ERR);
        return VK_OTA_ERR_FLASH_ERR;
    }

    sha256_update(&s_sha256_ctx, payload, len);
    s_bytes_written += (uint32_t)len;
    s_has_last_chunk = true;
    s_next_chunk_idx++;
    s_last_activity_us = vk_time_us();
    ota_publish_stat(VK_OTA_STATE_RECEIVING, VK_OTA_ERR_OK, chunk_idx);
    vk_ui_record_activity();
    return VK_OTA_ERR_OK;
}

uint8_t vk_ota_webusb_commit(void)
{
    if (s_ota_state == VK_OTA_STATE_COMMITTED) {
        return VK_OTA_ERR_BAD_STATE;
    }
    if (s_ota_state != VK_OTA_STATE_RECEIVING || !s_ota_session_open) {
        ota_fail_and_abort(VK_OTA_ERR_BAD_STATE);
        return VK_OTA_ERR_BAD_STATE;
    }
    if (s_bytes_written != s_total_size) {
        vk_log_e(TAG, "OTA commit size mismatch: wrote %u of %u",
                 (unsigned)s_bytes_written, (unsigned)s_total_size);
        ota_fail_and_abort(VK_OTA_ERR_INVALID_PARAM);
        return VK_OTA_ERR_INVALID_PARAM;
    }

    ota_publish_stat(VK_OTA_STATE_VERIFYING, VK_OTA_ERR_OK, s_ota_last_chunk_idx);

    /* 1. Verify streaming SHA-256 digest */
    uint8_t actual_sha256[32];
    sha256_final(&s_sha256_ctx, actual_sha256);
    if (!ct_memeq(actual_sha256, s_expected_sha256, 32u)) {
        vk_log_e(TAG, "OTA SHA-256 mismatch");
        ota_fail_and_abort(VK_OTA_ERR_BAD_HASH);
        return VK_OTA_ERR_BAD_HASH;
    }

    /* 2. Re-verify domain-separated Ed25519 signature against computed digest */
    vk_ota_backend_info_t info;
    memset(&info, 0, sizeof(info));
    if (vk_ota_get_backend_info(&info) != VK_OK) {
        ota_fail_and_abort(VK_OTA_ERR_FLASH_ERR);
        return VK_OTA_ERR_FLASH_ERR;
    }

    uint8_t sig_err = ota_verify_signature(&info, actual_sha256, s_expected_sig);
    if (sig_err != VK_OTA_ERR_OK) {
        ota_fail_and_abort(sig_err);
        return sig_err;
    }

    /* 3. Platform header / magic / anti-downgrade check */
    vk_err_t herr = vk_ota_verify_header(s_header_buf, s_header_captured, s_total_size);
    if (herr == VK_ERR_INVALID_ARG) {
        ota_fail_and_abort(VK_OTA_ERR_BAD_MAGIC);
        return VK_OTA_ERR_BAD_MAGIC;
    }
    if (herr == VK_ERR_AUTH) {
        ota_fail_and_abort(VK_OTA_ERR_DOWNGRADE);
        return VK_OTA_ERR_DOWNGRADE;
    }
    if (herr != VK_OK) {
        ota_fail_and_abort(VK_OTA_ERR_FLASH_ERR);
        return VK_OTA_ERR_FLASH_ERR;
    }

    /* 4. Finalize secondary slot & switch boot target */
    vk_err_t cerr = vk_ota_commit();
    s_ota_session_open = false;
    if (cerr != VK_OK) {
        vk_log_e(TAG, "vk_ota_commit failed: %s", vk_err_to_name(cerr));
        ota_fail_and_abort(VK_OTA_ERR_FLASH_ERR);
        return VK_OTA_ERR_FLASH_ERR;
    }

    ota_publish_stat(VK_OTA_STATE_COMMITTED, VK_OTA_ERR_OK, s_ota_last_chunk_idx);
    if (s_ota_holds_lease) {
        s_ota_holds_lease = false;
        vk_transport_set_busy(VK_TRANSPORT_USB_WEBUSB, false);
    }

    s_reboot_deadline_us = vk_time_us() + ((uint64_t)OTA_REBOOT_DELAY_MS * 1000ULL);
    vk_log_i(TAG, "OTA committed; scheduling reboot in %u ms", (unsigned)OTA_REBOOT_DELAY_MS);
    if (vk_timeout_set(ota_reboot_cb, OTA_REBOOT_DELAY_MS) != VK_OK) {
        vk_reboot();
    }
    return VK_OTA_ERR_OK;
}

void vk_ota_webusb_abort(void)
{
    if (s_ota_session_open) {
        vk_ota_abort();
        s_ota_session_open = false;
        vk_log_w(TAG, "OTA session aborted");
    }
    s_total_size = 0;
    s_bytes_written = 0;
    s_next_chunk_idx = 0;
    s_has_last_chunk = false;
    s_header_captured = 0;
    s_reboot_deadline_us = 0;
    ota_publish_stat(VK_OTA_STATE_IDLE, VK_OTA_ERR_OK, 0xFFFFu);
    vk_atomic_store_bool(&s_ota_waiting_up, false);
    if (s_ota_holds_lease) {
        s_ota_holds_lease = false;
        vk_transport_set_busy(VK_TRANSPORT_USB_WEBUSB, false);
    }
}

void vk_ota_service_watchdog(void)
{
    if (s_ota_state == VK_OTA_STATE_COMMITTED && s_reboot_deadline_us != 0ULL) {
        if (vk_time_us() >= s_reboot_deadline_us) {
            s_reboot_deadline_us = 0ULL;
            vk_log_i(TAG, "OTA reboot deadline reached; rebooting now...");
            vk_reboot();
        }
        return;
    }
    if (s_ota_state != VK_OTA_STATE_RECEIVING) {
        return;
    }
    uint64_t now = vk_time_us();
    if (now >= s_last_activity_us && (now - s_last_activity_us) >= OTA_IDLE_TIMEOUT_US) {
        vk_log_w(TAG, "OTA 30s idle watchdog expired; aborting stalled update");
        ota_fail_and_abort(VK_OTA_ERR_TIMEOUT);
    }
}

bool vk_ota_is_active(void)
{
    uint8_t st = (uint8_t)(vk_atomic_load_u32(&s_ota_stat_packed) & 0xFFu);
    return (st == VK_OTA_STATE_WAIT_UP ||
            st == VK_OTA_STATE_RECEIVING ||
            st == VK_OTA_STATE_VERIFYING);
}

bool vk_ota_is_committed(void)
{
    uint8_t st = (uint8_t)(vk_atomic_load_u32(&s_ota_stat_packed) & 0xFFu);
    return (st == VK_OTA_STATE_COMMITTED);
}

bool vk_ota_is_waiting_up(void)
{
    return vk_atomic_load_bool(&s_ota_waiting_up);
}
