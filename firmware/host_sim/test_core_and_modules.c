/*
 * VeriKey Host-Sim Core & Modules Unit & Security Negative Test Suite
 *
 * Tests:
 *  1. Consolidated Ed25519 RFC 8032 TV1 sign + verify + tamper + non-canonical S reject
 *  2. "VKSE050\0" 32B Key-Reference Envelope + RSA rsa_key_t.p rule & tamper reject
 *  3. 76-byte OTA_INFO (0x30) v2 wire layout & atomic detected_features updates
 *  4. Domain-separated OTA v2 accept, cross-preset reject, & unsigned all-zero 0x69 fail-closed
 *  5. WebUSB allowlist (reject admin 0x6A82, reject CTAP2 0x01/0x02 0x27, s_oath_selected reset,
 *     5s 0x61xx chain expiry, lock-free unmount handoff)
 *  6. Fresh-Edge BTN_OK pre-held rejection & release-then-press confirmation
 *  7. Hybrid OLED boot-probe NACK graceful fallback clearing VK_FEAT_OLED atomically
 */

#include "mock_hal.h"
#include "vk_config.h"
#include "vk_core.h"
#include "vk_ed25519.h"
#include "vk_hal_crypto.h"
#include "vk_hal_ota.h"
#include "vk_hal_platform.h"
#include "vk_hw_cfg.h"
#include "vk_mod_buttons.h"
#include "vk_mod_oled.h"
#include "vk_usb_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <admin.h>
#include <apdu.h>
#include <cose-key.h>
#include <ctap.h>
#include <ctap-internal.h>
#include <device.h>
#include <ecc.h>
#include <fs.h>
#include <rsa.h>
#include <sha.h>

static int s_tests_run = 0;
static int s_tests_failed = 0;

#define VK_ASSERT(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #cond); \
        s_tests_failed++; \
        return; \
    } \
} while (0)

#define RUN_TEST(fn) do { \
    s_tests_run++; \
    int _before = s_tests_failed; \
    fn(); \
    if (s_tests_failed == _before) { \
        printf("[PASS] %s\n", #fn); \
    } \
} while (0)

/* RFC 8032 Test Vector 1 keypair (pub matches VK_OTA_RELEASE_PUBKEY_HEX in host_sim) */
static const uint8_t TV1_SK[32] = {
    0x9d,0x61,0xb1,0x9d,0xef,0xfd,0x5a,0x60,0xba,0x84,0x4a,0xf4,0x92,0xec,0x2c,0xc4,
    0x44,0x49,0xc5,0x69,0x7b,0x32,0x69,0x19,0x70,0x3b,0xac,0x03,0x1c,0xae,0x7f,0x60
};
static const uint8_t TV1_PK[32] = {
    0xd7,0x5a,0x98,0x01,0x82,0xb1,0x0a,0xb7,0xd5,0x4b,0xfe,0xd3,0xc9,0x64,0x07,0x3a,
    0x0e,0xe1,0x72,0xf3,0xda,0xa6,0x23,0x25,0xaf,0x02,0x1a,0x68,0xf7,0x07,0x51,0x1a
};
static const uint8_t TV1_SIG[64] = {
    0xe5,0x56,0x43,0x00,0xc3,0x60,0xac,0x72,0x90,0x86,0xe2,0xcc,0x80,0x6e,0x82,0x8a,
    0x84,0x87,0x7f,0x1e,0xb8,0xe5,0xd9,0x74,0xd8,0x73,0xe0,0x65,0x22,0x49,0x01,0x55,
    0x5f,0xb8,0x82,0x15,0x90,0xa3,0x3b,0xac,0xc6,0x1e,0x39,0x70,0x1c,0xf9,0xb4,0x6b,
    0xd2,0x5b,0xf5,0xf0,0x59,0x5b,0xbe,0x24,0x65,0x51,0x41,0x43,0x8e,0x7a,0x10,0x0b
};

/* ---------- Helper: Scripted BTN_OK Press During Prompt ---------- */

typedef struct {
    uint64_t start_us;
    uint64_t release_at_us;
    uint64_t press_at_us;
} btn_script_t;

static void btn_script_delay_hook(uint64_t now_us, void *ctx)
{
    btn_script_t *s = (btn_script_t *)ctx;
    uint64_t elapsed = now_us - s->start_us;
    if (s->release_at_us > 0 && elapsed >= s->release_at_us && elapsed < s->press_at_us) {
        mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);
    }
    if (s->press_at_us > 0 && elapsed >= s->press_at_us) {
        mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, true);
    }
}

/* ---------- Test 1: Consolidated Ed25519 Sign + Verify ---------- */

static void test_ed25519_sign_and_verify(void)
{
    mock_hal_reset_all();
    VK_ASSERT(vk_crypto_hal_init() == VK_OK);

    uint8_t pk[32] = {0}, sig[64] = {0};
    K__ed25519_publickey(TV1_SK, pk);
    VK_ASSERT(memcmp(pk, TV1_PK, 32) == 0);

    K__ed25519_sign((const uint8_t *)"", 0, TV1_SK, pk, sig);
    VK_ASSERT(memcmp(sig, TV1_SIG, 64) == 0);
    VK_ASSERT(vk_ed25519_verify((const uint8_t *)"", 0, sig, pk));

    /* Bit flip must fail verify */
    sig[10] ^= 0x01;
    VK_ASSERT(!vk_ed25519_verify((const uint8_t *)"", 0, sig, pk));
    sig[10] ^= 0x01;

    /* Non-canonical S == L must fail verify */
    static const uint8_t L_ORDER[32] = {
        0xed,0xd3,0xf5,0x5c,0x1a,0x63,0x12,0x58,0xd6,0x9c,0xf7,0xa2,0xde,0xf9,0xde,0x14,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x10
    };
    uint8_t bad_sig[64];
    memcpy(bad_sig, sig, 32);
    memcpy(bad_sig + 32, L_ORDER, 32);
    VK_ASSERT(!vk_ed25519_verify((const uint8_t *)"", 0, bad_sig, pk));
}

/* ---------- Test 2: VKSE050 Envelope & RSA rsa_key_t.p Rule ---------- */

static void test_vkse050_envelope_and_rsa_rule(void)
{
    mock_hal_reset_all();
    VK_ASSERT(vk_crypto_hal_init() == VK_OK);

    rsa_key_t key;
    memset(&key, 0xCC, sizeof(key));
    const uint8_t e_be[4] = { 0x00, 0x01, 0x00, 0x01 };
    const uint8_t slot_ctx[2] = { 0x9C, 0x01 };
    const uint32_t obj_id = 0x564B0042u;

    vk_rsa_envelope_view_t view = {
        .nbits = &key.nbits, .e_be = key.e,
        .p = key.p, .p_len = sizeof(key.p),
        .q = key.q, .q_len = sizeof(key.q),
        .dp = key.dp, .dp_len = sizeof(key.dp),
        .dq = key.dq, .dq_len = sizeof(key.dq),
        .qinv = key.qinv, .qinv_len = sizeof(key.qinv),
    };

    VK_ASSERT(vk_rsa_write_envelope(&view, 2048, e_be, obj_id,
                                    VK_APPLET_PIV, slot_ctx, sizeof(slot_ctx)) == VK_OK);
    VK_ASSERT(vk_rsa_is_envelope(key.p, sizeof(key.p)));
    VK_ASSERT(key.nbits == 2048);
    VK_ASSERT(memcmp(key.e, e_be, 4) == 0);

    for (size_t i = 0; i < sizeof(key.q); ++i) {
        VK_ASSERT(key.q[i] == 0 && key.dp[i] == 0 && key.dq[i] == 0 && key.qinv[i] == 0);
    }

    uint32_t decoded = 0;
    VK_ASSERT(vk_envelope_verify(key.p, VK_APPLET_PIV, slot_ctx, sizeof(slot_ctx), &decoded));
    VK_ASSERT(decoded == obj_id);

    /* Cross-applet rejection */
    VK_ASSERT(!vk_envelope_verify(key.p, VK_APPLET_OPENPGP, slot_ctx, sizeof(slot_ctx), &decoded));

    /* Bit-flip rejection */
    key.p[VK_ENVELOPE_SIZE - 1] ^= 0x80;
    VK_ASSERT(!vk_envelope_verify(key.p, VK_APPLET_PIV, slot_ctx, sizeof(slot_ctx), &decoded));
}

/* ---------- Test 3: 76-Byte OTA_INFO (0x30) v2 & OLED Boot-Probe Fallback ---------- */

static void test_ota_info_v2_and_oled_probe_fallback(void)
{
    mock_hal_reset_all();
    mock_i2c_set_oled_present(false); /* Inject OLED I2C NACK at boot */
    VK_ASSERT(vk_ui_init(NULL) == VK_OK);

    /* Compiled keeps VK_FEAT_OLED, detected clears VK_FEAT_OLED atomically */
    VK_ASSERT(!vk_mod_oled_is_present());
    VK_ASSERT((vk_features_get_compiled() & VK_FEAT_OLED) != 0u);
    VK_ASSERT((vk_features_get_detected() & VK_FEAT_OLED) == 0u);

    uint8_t info_buf[VK_OTA_INFO_V2_LEN] = {0};
    size_t n = vk_ota_webusb_get_info(info_buf, sizeof(info_buf));
    VK_ASSERT(n == VK_OTA_INFO_V2_LEN);

    vk_ota_info_v2_t info;
    memcpy(&info, info_buf, sizeof(info));
    VK_ASSERT(info.running_slot == 0u);
    VK_ASSERT(info.sig_required == 1u); /* VK_CFG_ALLOW_UNSIGNED_OTA == 0 */
    VK_ASSERT(info.max_chunk_size_le == VK_OTA_MAX_CHUNK_SIZE);
    VK_ASSERT(info.ext_version == VK_OTA_INFO_EXT_VERSION_V2);
    VK_ASSERT(info.mcu_id == VK_MCU_ESP32S3);
    VK_ASSERT(info.ota_format == VK_OTA_FORMAT_ESP_IDF);
    VK_ASSERT((info.compiled_features_le & VK_FEAT_OLED) != 0u);
    VK_ASSERT((info.detected_features_le & VK_FEAT_OLED) == 0u);
    VK_ASSERT(strcmp(info.board_preset, "esp32s3-full") == 0);

    /* Now simulate OLED present */
    mock_i2c_set_oled_present(true);
    VK_ASSERT(vk_mod_oled_init() == VK_OK);
    VK_ASSERT(vk_mod_oled_is_present());
    VK_ASSERT((vk_features_get_detected() & VK_FEAT_OLED) != 0u);
    VK_ASSERT(mock_i2c_get_write_count() > 0u);
}

/* ---------- Test 4: Domain-Separated OTA v2 Accept, Cross-Preset Reject & Unsigned 0x69 ---------- */

static void test_domain_separated_ota_v2(void)
{
    mock_hal_reset_all();
    VK_ASSERT(vk_crypto_hal_init() == VK_OK);
    VK_ASSERT(vk_lfs_init() == VK_OK);
    VK_ASSERT(vk_ui_init(NULL) == VK_OK);
    VK_ASSERT(vk_canokey_init() == VK_OK);
    vk_webusb_proto_init();

    /* Fake 128-byte firmware image */
    uint8_t img[128];
    for (size_t i = 0; i < sizeof(img); ++i) img[i] = (uint8_t)(i ^ 0x5Au);
    uint8_t img_sha[32];
    sha256_raw(img, sizeof(img), img_sha);

    uint8_t begin_payload[VK_OTA_BEGIN_PAYLOAD_LEN];
    memset(begin_payload, 0, sizeof(begin_payload));
    begin_payload[0] = (uint8_t)(sizeof(img) & 0xFFu);
    memcpy(begin_payload + 4, img_sha, 32);

    /* 4a. All-zero unsigned signature MUST fail closed with 0x69 before UP/flash */
    uint8_t rc = vk_ota_webusb_begin(begin_payload, sizeof(begin_payload));
    VK_ASSERT(rc == VK_OTA_ERR_AUTH_REQUIRED);
    VK_ASSERT(mock_ota_get_begin_count() == 0u);

    /* 4b. Cross-preset signature ("esp32s3-headless" on "esp32s3-full") MUST fail with 0x6A */
    char wrong_preset[VK_OTA_BOARD_PRESET_LEN] = {0};
    strcpy(wrong_preset, "esp32s3-headless");
    uint8_t wrong_digest[32];
    VK_ASSERT(vk_ota_compute_v2_digest(VK_MCU_ESP32S3, VK_OTA_FORMAT_ESP_IDF,
                                       wrong_preset, img_sha, wrong_digest) == VK_OK);
    uint8_t wrong_sig[64];
    K__ed25519_sign(wrong_digest, sizeof(wrong_digest), TV1_SK, TV1_PK, wrong_sig);
    memcpy(begin_payload + 36, wrong_sig, 64);

    rc = vk_ota_webusb_begin(begin_payload, sizeof(begin_payload));
    VK_ASSERT(rc == VK_OTA_ERR_BAD_SIGNATURE);
    VK_ASSERT(mock_ota_get_begin_count() == 0u);

    /* 4c. Valid domain-separated signature for "esp32s3-full" + Fresh-Edge BTN_OK -> succeeds */
    char right_preset[VK_OTA_BOARD_PRESET_LEN] = {0};
    strcpy(right_preset, "esp32s3-full");
    uint8_t right_digest[32];
    VK_ASSERT(vk_ota_compute_v2_digest(VK_MCU_ESP32S3, VK_OTA_FORMAT_ESP_IDF,
                                       right_preset, img_sha, right_digest) == VK_OK);
    uint8_t right_sig[64];
    K__ed25519_sign(right_digest, sizeof(right_digest), TV1_SK, TV1_PK, right_sig);
    memcpy(begin_payload + 36, right_sig, 64);

    btn_script_t script = {
        .start_us = vk_time_us(),
        .release_at_us = 0,
        .press_at_us = 20000ULL, /* Press after 20 ms, holds > 40 ms */
    };
    mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);
    mock_set_delay_hook(btn_script_delay_hook, &script);

    rc = vk_ota_webusb_begin(begin_payload, sizeof(begin_payload));
    mock_set_delay_hook(NULL, NULL);
    mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);

    VK_ASSERT(rc == VK_OTA_ERR_OK);
    VK_ASSERT(mock_ota_get_begin_count() == 1u);
    /* Verify OTA_BEGIN acquired symmetric WebUSB transport lease */
    VK_ASSERT(vk_transport_current() == VK_TRANSPORT_USB_WEBUSB);
    VK_ASSERT(vk_transport_get_busy() == VK_TRANSPORT_USB_WEBUSB);

    /* WebUSB APDU_CMD mid-OTA must NOT clear OTA's exclusive busy lease */
    {
        const uint8_t select_oath[] = { 0x00, 0xA4, 0x04, 0x00, 0x07, 0xA0, 0x00, 0x00, 0x05, 0x27, 0x21, 0x01 };
        uint8_t *buf = NULL;
        uint16_t out_len = 0;
        VK_ASSERT(vk_webusb_proto_setup(VK_WEBUSB_REQ_APDU_CMD, false, 0, sizeof(select_oath), &buf, &out_len) == VK_WEBUSB_SETUP_XFER);
        memcpy(buf, select_oath, sizeof(select_oath));
        vk_webusb_proto_data_complete(VK_WEBUSB_REQ_APDU_CMD);
        vk_webusb_proto_service();
        VK_ASSERT(vk_transport_get_busy() == VK_TRANSPORT_USB_WEBUSB);
    }

    /* Stream image and commit */
    VK_ASSERT(vk_ota_webusb_data(0u, img, sizeof(img)) == VK_OTA_ERR_OK);
    VK_ASSERT(mock_ota_get_bytes_written() == sizeof(img));
    VK_ASSERT(vk_ota_webusb_commit() == VK_OTA_ERR_OK);
    VK_ASSERT(mock_ota_get_commit_count() == 1u);

    /* OTA_BEGIN during pre-reboot COMMITTED window must be rejected */
    VK_ASSERT(vk_ota_webusb_begin(begin_payload, sizeof(begin_payload)) == VK_OTA_ERR_BAD_STATE);

    /* Duplicate OTA_COMMIT and host OTA_ABORT during COMMITTED must NOT cancel reboot */
    VK_ASSERT(vk_ota_webusb_commit() == VK_OTA_ERR_BAD_STATE);
    VK_ASSERT(vk_ota_is_committed());

    uint8_t *abuf = NULL;
    uint16_t alen = 0;
    VK_ASSERT(vk_webusb_proto_setup(VK_WEBUSB_REQ_OTA_ABORT, false, 0, 0, &abuf, &alen) == VK_WEBUSB_SETUP_STATUS);
    vk_webusb_proto_service();
    VK_ASSERT(vk_ota_is_committed());
    VK_ASSERT(vk_ota_webusb_begin(begin_payload, sizeof(begin_payload)) == VK_OTA_ERR_BAD_STATE);

    /* Advance past 600ms reboot deadline -> watchdog triggers vk_reboot() */
    uint32_t reboots_before = mock_get_reboot_count();
    mock_time_advance_us(650000ULL);
    vk_ota_service_watchdog();
    VK_ASSERT(mock_get_reboot_count() == reboots_before + 1u);

    vk_ota_webusb_abort();
}

/* ---------- Test 5: Fresh-Edge BTN_OK Pre-Held Rejection ---------- */

static void test_fresh_edge_preheld_btn_ok_rejected(void)
{
    mock_hal_reset_all();
    VK_ASSERT(vk_ui_init(NULL) == VK_OK);

    /* Pre-hold BTN_OK before prompt opens and keep held until timeout */
    mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, true);
    vk_up_result_t res = vk_ui_prompt_confirm("Test", "Pre-held", 200u, NULL, NULL);
    VK_ASSERT(res == VK_UP_RESULT_TIMEOUT);

    /* Pre-held -> brief 20ms contact-chatter glitch (< 40ms debounce) -> MUST NOT confirm */
    btn_script_t glitch_script = {
        .start_us = vk_time_us(),
        .release_at_us = 30000ULL,
        .press_at_us = 50000ULL, /* Only 20ms release < 40ms debounce */
    };
    mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, true);
    mock_set_delay_hook(btn_script_delay_hook, &glitch_script);
    res = vk_ui_prompt_confirm("Test", "Chatter glitch", 200u, NULL, NULL);
    mock_set_delay_hook(NULL, NULL);
    mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);
    VK_ASSERT(res == VK_UP_RESULT_TIMEOUT);

    /* Pre-held -> clean >=40ms release at 30ms..90ms -> fresh press at 90ms -> confirms */
    btn_script_t script = {
        .start_us = vk_time_us(),
        .release_at_us = 30000ULL,
        .press_at_us = 90000ULL,
    };
    mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, true);
    mock_set_delay_hook(btn_script_delay_hook, &script);
    res = vk_ui_prompt_confirm("Test", "Release then press", 500u, NULL, NULL);
    mock_set_delay_hook(NULL, NULL);
    mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);
    VK_ASSERT(res == VK_UP_RESULT_CONFIRMED);
}

/* ---------- Test 6: WebUSB Allowlist, s_oath_selected Reset & Lock-Free Unmount ---------- */

static uint32_t s_ccid_rearm_count = 0;
static void test_ccid_rearm_cb(void) { s_ccid_rearm_count++; }

static void webusb_send_cmd_and_run(uint8_t req, const uint8_t *payload, uint16_t len)
{
    uint8_t *buf = NULL;
    uint16_t out_len = 0;
    vk_webusb_setup_action_t act = vk_webusb_proto_setup(req, false, 0, len, &buf, &out_len);
    if (act == VK_WEBUSB_SETUP_XFER && buf != NULL && payload != NULL) {
        memcpy(buf, payload, len);
        vk_webusb_proto_data_complete(req);
    }
    vk_webusb_proto_service();
}

static void test_webusb_allowlist_lease_and_unmount(void)
{
    mock_hal_reset_all();
    VK_ASSERT(vk_crypto_hal_init() == VK_OK);
    /* Test 6: format wiped mock flash since vk_lfs_init() already mounted in Test 4 */
    VK_ASSERT(vk_lfs_format_and_reset() == VK_OK);
    VK_ASSERT(vk_ui_init(NULL) == VK_OK);
    VK_ASSERT(vk_canokey_init() == VK_OK);
    vk_webusb_proto_init();
    /* Direct admin_process_apdu always returns 0x6A82 */
    CAPDU cap = {0};
    RAPDU rap = {0};
    VK_ASSERT(admin_process_apdu(&cap, &rap) == 0);
    VK_ASSERT(rap.sw == SW_FILE_NOT_FOUND);

    /* Managed LittleFS record AEAD round-trip + AAD/tamper reject */
    const uint8_t rec_pt[] = "VeriKey-HostSim-Secret-Record";
    uint8_t rec_ct[128], rec_dec[128];
    size_t rec_ct_len = sizeof(rec_ct), rec_dec_len = sizeof(rec_dec);
    VK_ASSERT(vk_lfs_encrypt_record("openpgp/sig", rec_pt, sizeof(rec_pt), rec_ct, &rec_ct_len) == VK_OK);
    VK_ASSERT(vk_lfs_decrypt_record("openpgp/sig", rec_ct, rec_ct_len, rec_dec, &rec_dec_len) == VK_OK);
    VK_ASSERT(rec_dec_len == sizeof(rec_pt) && memcmp(rec_pt, rec_dec, sizeof(rec_pt)) == 0);
    rec_dec_len = sizeof(rec_dec);
    VK_ASSERT(vk_lfs_decrypt_record("openpgp/aut", rec_ct, rec_ct_len, rec_dec, &rec_dec_len) == VK_ERR_AUTH);

    /* Unlock WebUSB session via physical Fresh-Edge BTN_OK */
    btn_script_t script = {
        .start_us = vk_time_us(),
        .release_at_us = 0,
        .press_at_us = 20000ULL,
    };
    mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);
    mock_set_delay_hook(btn_script_delay_hook, &script);
    webusb_send_cmd_and_run(VK_WEBUSB_REQ_SESSION_UNLOCK, NULL, 0);
    mock_set_delay_hook(NULL, NULL);
    mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);

    /* SELECT Admin AID (F000000000) via WebUSB APDU_CMD -> rejected with 0x6A82 */
    const uint8_t select_admin[] = { 0x00, 0xA4, 0x04, 0x00, 0x05, 0xF0, 0x00, 0x00, 0x00, 0x00 };
    webusb_send_cmd_and_run(VK_WEBUSB_REQ_APDU_CMD, select_admin, sizeof(select_admin));
    uint8_t *resp = NULL;
    uint16_t resp_len = 0;
    VK_ASSERT(vk_webusb_proto_setup(VK_WEBUSB_REQ_APDU_RESP, true, 0, 256, &resp, &resp_len) == VK_WEBUSB_SETUP_XFER);
    VK_ASSERT(resp_len == 2u && resp[0] == 0x6Au && resp[1] == 0x82u);

    /* CTAP2 MakeCredential (0x01) via WebUSB -> rejected with 0x27 */
    const uint8_t ctap_mc[] = { 0x01 };
    webusb_send_cmd_and_run(VK_WEBUSB_REQ_CTAP_MGMT_CMD, ctap_mc, sizeof(ctap_mc));
    VK_ASSERT(vk_webusb_proto_setup(VK_WEBUSB_REQ_CTAP_MGMT_RESP, true, 0, 256, &resp, &resp_len) == VK_WEBUSB_SETUP_XFER);
    VK_ASSERT(resp_len == 1u && resp[0] == 0x27u);

    /* SELECT OATH with invalid P2 != 0x00 must NOT leave s_oath_selected set */
    const uint8_t select_oath_bad_p2[] = { 0x00, 0xA4, 0x04, 0x01, 0x07, 0xA0, 0x00, 0x00, 0x05, 0x27, 0x21, 0x01 };
    webusb_send_cmd_and_run(VK_WEBUSB_REQ_APDU_CMD, select_oath_bad_p2, sizeof(select_oath_bad_p2));
    VK_ASSERT(vk_webusb_proto_setup(VK_WEBUSB_REQ_APDU_RESP, true, 0, 256, &resp, &resp_len) == VK_WEBUSB_SETUP_XFER);
    VK_ASSERT(resp_len == 2u && resp[0] == 0x6Au && resp[1] == 0x86u);
    VK_ASSERT(!vk_webusb_proto_is_oath_selected());

    /* SELECT OATH AID (A0000005272101) -> succeeds and sets s_oath_selected */
    const uint8_t select_oath[] = { 0x00, 0xA4, 0x04, 0x00, 0x07, 0xA0, 0x00, 0x00, 0x05, 0x27, 0x21, 0x01 };
    webusb_send_cmd_and_run(VK_WEBUSB_REQ_APDU_CMD, select_oath, sizeof(select_oath));
    VK_ASSERT(vk_webusb_proto_setup(VK_WEBUSB_REQ_APDU_RESP, true, 0, 256, &resp, &resp_len) == VK_WEBUSB_SETUP_XFER);
    VK_ASSERT(resp_len >= 2u && resp[resp_len - 2u] == 0x90u && resp[resp_len - 1u] == 0x00u);
    VK_ASSERT(vk_webusb_proto_is_oath_selected());

    /* Extended-length Case 2E APDU (Le=65536) MUST be rejected with SW_WRONG_LENGTH (0x6700) */
    const uint8_t oath_list_ext[] = { 0x00, 0xA1, 0x00, 0x00, 0x00, 0x00, 0x00 };
    webusb_send_cmd_and_run(VK_WEBUSB_REQ_APDU_CMD, oath_list_ext, sizeof(oath_list_ext));
    VK_ASSERT(vk_webusb_proto_setup(VK_WEBUSB_REQ_APDU_RESP, true, 0, 256, &resp, &resp_len) == VK_WEBUSB_SETUP_XFER);
    VK_ASSERT(resp_len == 2u && resp[0] == 0x67u && resp[1] == 0x00u);

    /* Enroll 8 OATH accounts with 40-byte names so LIST triggers 0x61xx chaining */
    for (int i = 0; i < 8; ++i) {
        uint8_t put_apdu[80];
        uint8_t *p = put_apdu;
        *p++ = 0x00; *p++ = 0x01; *p++ = 0x00; *p++ = 0x00; /* PUT */
        *p++ = 0x00; /* Lc placeholder */
        *p++ = 0x71; *p++ = 40; /* NAME tag, 40 bytes */
        memset(p, (int)('A' + i), 40);
        p += 40;
        *p++ = 0x73; *p++ = 10; /* KEY tag: alg(1) + digits(1) + 8B secret */
        *p++ = 0x21; /* TOTP | SHA1 */
        *p++ = 0x06; /* 6 digits */
        memset(p, 0x42 + i, 8);
        p += 8;
        put_apdu[4] = (uint8_t)((p - put_apdu) - 5);
        webusb_send_cmd_and_run(VK_WEBUSB_REQ_APDU_CMD, put_apdu, (uint16_t)(p - put_apdu));
        VK_ASSERT(vk_webusb_proto_setup(VK_WEBUSB_REQ_APDU_RESP, true, 0, 256, &resp, &resp_len) == VK_WEBUSB_SETUP_XFER);
        VK_ASSERT(resp_len == 2u && resp[0] == 0x90u && resp[1] == 0x00u);
    }

    /* LIST (00 A1 00 00) returns SW=0x61xx and holds busy WebUSB lease */
    const uint8_t oath_list[] = { 0x00, 0xA1, 0x00, 0x00 };
    webusb_send_cmd_and_run(VK_WEBUSB_REQ_APDU_CMD, oath_list, sizeof(oath_list));
    VK_ASSERT(vk_webusb_proto_setup(VK_WEBUSB_REQ_APDU_RESP, true, 0, 512, &resp, &resp_len) == VK_WEBUSB_SETUP_XFER);
    VK_ASSERT(resp_len >= 2u && resp[resp_len - 2u] == 0x61u);
    VK_ASSERT(vk_transport_get_busy() == VK_TRANSPORT_USB_WEBUSB);
    VK_ASSERT(vk_transport_acquire(VK_TRANSPORT_USB_CCID) == VK_ERR_BUSY);

    /* Advance mock clock > 5s -> 0x61xx chain times out and releases lease */
    mock_time_advance_us(5100000ULL);
    vk_webusb_proto_service();
    VK_ASSERT(vk_transport_get_busy() == VK_TRANSPORT_NONE);
    VK_ASSERT(!vk_webusb_proto_is_oath_selected());

    /* Re-select OATH, then verify transport handoff to CCID clears s_oath_selected */
    webusb_send_cmd_and_run(VK_WEBUSB_REQ_APDU_CMD, select_oath, sizeof(select_oath));
    VK_ASSERT(vk_webusb_proto_is_oath_selected());
    VK_ASSERT(vk_transport_acquire(VK_TRANSPORT_USB_CCID) == VK_OK);
    VK_ASSERT(!vk_webusb_proto_is_oath_selected());

    /* Symmetric busy lease: active CCID BUFFER_OWNER_CCID automatically blocks WebUSB */
    VK_ASSERT(vk_transport_acquire(VK_TRANSPORT_USB_CCID) == VK_OK);
    VK_ASSERT(acquire_apdu_interface(DEVICE_APPLET_SESSION_CCID, BUFFER_OWNER_CCID) == 0);
    VK_ASSERT(vk_transport_acquire(VK_TRANSPORT_USB_WEBUSB) == VK_ERR_BUSY);

    /* Once CCID reply completes (BUFFER_OWNER_CCID released), sticky idle
     * DEVICE_APPLET_SESSION_CCID must NOT lock out CTAPHID or WebUSB! */
    release_apdu_buffer(BUFFER_OWNER_CCID);
    VK_ASSERT(device_applet_session_owner() == DEVICE_APPLET_SESSION_CCID);
    VK_ASSERT(vk_transport_acquire(VK_TRANSPORT_USB_WEBUSB) == VK_OK);
    VK_ASSERT(device_applet_session_owner() == DEVICE_APPLET_SESSION_NONE);
    VK_ASSERT(vk_transport_acquire(VK_TRANSPORT_USB_CTAPHID) == VK_OK);

    /* CCID deferred open MUST arm Bulk-OUT via rearm_rx after CCID_Init() on core thread */
    s_ccid_rearm_count = 0;
    vk_ccid_proto_init(NULL, NULL, test_ccid_rearm_cb);
    vk_ccid_proto_on_open();
    vk_ccid_proto_service();
    VK_ASSERT(s_ccid_rearm_count == 1u);

    /* CCID unmount clears session owner, BUFFER_OWNER_CCID, and transport lease */
    VK_ASSERT(vk_transport_acquire(VK_TRANSPORT_USB_CCID) == VK_OK);
    VK_ASSERT(acquire_apdu_interface(DEVICE_APPLET_SESSION_CCID, BUFFER_OWNER_CCID) == 0);
    vk_ccid_proto_on_unmount_isr();
    vk_ccid_proto_service();
    VK_ASSERT(device_applet_session_owner() == DEVICE_APPLET_SESSION_NONE);
    VK_ASSERT(vk_transport_current() == VK_TRANSPORT_NONE);

    /* CTAPHID deferred mount preserves post-mount CTAPHID_INIT frames in FIFO order */
    vk_ctaphid_proto_init(NULL, NULL, NULL);
    vk_ctaphid_proto_on_mount();
    uint8_t ping_frame1[64] = { 0x00, 0x00, 0x00, 0x01, 0x81, 0x00, 0x04, 'T', 'E', 'S', 'T' };
    uint8_t ping_frame2[64] = { 0x00, 0x00, 0x00, 0x01, 0x81, 0x00, 0x04, 'D', 'O', 'N', 'E' };
    VK_ASSERT(!vk_ctaphid_proto_on_rx_frame(ping_frame1, NULL));
    VK_ASSERT(!vk_ctaphid_proto_on_rx_frame(ping_frame2, NULL));
    vk_ctaphid_proto_service();
    VK_ASSERT(vk_transport_current() == VK_TRANSPORT_USB_CTAPHID);

    /* CTAPHID self-reacquire MUST succeed while holding BUFFER_OWNER_CTAPHID (e.g. CTAPHID_CANCEL) */
    VK_ASSERT(acquire_apdu_interface(DEVICE_APPLET_SESSION_CTAPHID, BUFFER_OWNER_CTAPHID) == 0);
    VK_ASSERT(vk_transport_acquire(VK_TRANSPORT_USB_CTAPHID) == VK_OK);
    VK_ASSERT(vk_transport_acquire(VK_TRANSPORT_USB_WEBUSB) == VK_ERR_BUSY);
    release_apdu_interface(DEVICE_APPLET_SESSION_CTAPHID, BUFFER_OWNER_CTAPHID);

    vk_ctaphid_proto_on_unmount_isr();
    vk_ctaphid_proto_service();
    VK_ASSERT(vk_transport_current() == VK_TRANSPORT_NONE);

    /* Lock-free WebUSB unmount handoff clears session lock & releases WebUSB cleanly */
    VK_ASSERT(vk_transport_acquire(VK_TRANSPORT_USB_WEBUSB) == VK_OK);
    vk_webusb_proto_on_unmount_isr();
    vk_webusb_proto_service();
    VK_ASSERT(!vk_webusb_proto_is_oath_selected());
    VK_ASSERT(vk_transport_current() == VK_TRANSPORT_NONE);
}

/* ---------- Test 7: OTA_BEGIN Stub Error Mapping (VK_ERR_STATE/NOT_SUPPORTED -> BAD_STATE) ---------- */

static void test_ota_begin_stub_error_mapping(void)
{
    mock_hal_reset_all();
    VK_ASSERT(vk_crypto_hal_init() == VK_OK);
    VK_ASSERT(vk_ui_init(NULL) == VK_OK);
    vk_webusb_proto_init();
    vk_webusb_cancel_clear();

    uint8_t img[128];
    for (size_t i = 0; i < sizeof(img); ++i) img[i] = (uint8_t)(i ^ 0xA5u);
    uint8_t img_sha[32];
    sha256_raw(img, sizeof(img), img_sha);

    uint8_t begin_payload[VK_OTA_BEGIN_PAYLOAD_LEN];
    memset(begin_payload, 0, sizeof(begin_payload));
    begin_payload[0] = (uint8_t)(sizeof(img) & 0xFFu);
    memcpy(begin_payload + 4, img_sha, 32);

    char preset[VK_OTA_BOARD_PRESET_LEN] = {0};
    strcpy(preset, "esp32s3-full");
    uint8_t digest[32];
    VK_ASSERT(vk_ota_compute_v2_digest(VK_MCU_ESP32S3, VK_OTA_FORMAT_ESP_IDF,
                                       preset, img_sha, digest) == VK_OK);
    uint8_t sig[64];
    K__ed25519_sign(digest, sizeof(digest), TV1_SK, TV1_PK, sig);
    memcpy(begin_payload + 36, sig, 64);

    const vk_err_t injected[] = { VK_ERR_STATE, VK_ERR_NOT_SUPPORTED, VK_ERR_FLASH };
    const uint8_t expected[]  = { VK_OTA_ERR_BAD_STATE, VK_OTA_ERR_BAD_STATE, VK_OTA_ERR_FLASH_ERR };

    for (size_t i = 0; i < sizeof(injected) / sizeof(injected[0]); ++i) {
        mock_ota_set_begin_result(injected[i]);
        btn_script_t script = {
            .start_us = vk_time_us(),
            .release_at_us = 0,
            .press_at_us = 20000ULL,
        };
        mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);
        mock_set_delay_hook(btn_script_delay_hook, &script);
        uint32_t begin_before = mock_ota_get_begin_count();
        uint8_t rc = vk_ota_webusb_begin(begin_payload, sizeof(begin_payload));
        mock_set_delay_hook(NULL, NULL);
        mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);

        VK_ASSERT(mock_ota_get_begin_count() == begin_before + 1u);
        VK_ASSERT(rc == expected[i]);
        VK_ASSERT(!vk_ota_is_active());
    }
    mock_ota_set_begin_result(VK_OK);
}

/* ---------- Test 8: 32-Bit Idle Timer Wraparound & Cross-Thread Underflow Guard ---------- */

static uint32_t s_idle_poweroff_count = 0;
static void test_idle_poweroff_cb(void) { s_idle_poweroff_count++; }

static void test_32bit_idle_timer_wrap_and_underflow_guard(void)
{
    mock_hal_reset_all();
    s_idle_poweroff_count = 0;

    /* Start near 32-bit ms wraparound (UINT32_MAX - 10s = 4294957295 ms) */
    const uint64_t near_wrap_ms = 0xFFFFD8EFULL;
    mock_time_set_us(near_wrap_ms * 1000ULL);
    VK_ASSERT(vk_ui_init(test_idle_poweroff_cb) == VK_OK);
    vk_webusb_proto_init();

    /* Unlock WebUSB session right before 32-bit ms wrap */
    btn_script_t script = {
        .start_us = vk_time_us(),
        .release_at_us = 0,
        .press_at_us = 20000ULL,
    };
    mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);
    mock_set_delay_hook(btn_script_delay_hook, &script);
    webusb_send_cmd_and_run(VK_WEBUSB_REQ_SESSION_UNLOCK, NULL, 0);
    mock_set_delay_hook(NULL, NULL);
    mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);

    uint8_t *stat_buf = NULL;
    uint16_t stat_len = 0;
    VK_ASSERT(vk_webusb_proto_setup(VK_WEBUSB_REQ_STAT, true, 0, 1, &stat_buf, &stat_len) == VK_WEBUSB_SETUP_XFER);
    VK_ASSERT(stat_len == 1u && stat_buf[0] == VK_WEBUSB_STAT_IDLE);

    /* Simulate cross-thread race where now < last by 1 ms -> MUST NOT underflow or expire */
    uint64_t saved_us = vk_time_us();
    mock_time_set_us(saved_us - 1000ULL);
    vk_ui_service();
    VK_ASSERT(s_idle_poweroff_count == 0u);
    VK_ASSERT(vk_webusb_proto_setup(VK_WEBUSB_REQ_STAT, true, 0, 1, &stat_buf, &stat_len) == VK_WEBUSB_SETUP_XFER);
    VK_ASSERT(stat_len == 1u && stat_buf[0] == VK_WEBUSB_STAT_IDLE);
    mock_time_set_us(saved_us);

    /* Advance 20s across 32-bit ms rollover (< 300s limit) -> stays active & unlocked */
    mock_time_advance_us(20ULL * 1000000ULL);
    vk_ui_service();
    vk_webusb_proto_service();
    VK_ASSERT(s_idle_poweroff_count == 0u);
    VK_ASSERT(vk_webusb_proto_setup(VK_WEBUSB_REQ_STAT, true, 0, 1, &stat_buf, &stat_len) == VK_WEBUSB_SETUP_XFER);
    VK_ASSERT(stat_len == 1u && stat_buf[0] == VK_WEBUSB_STAT_IDLE);

    /* Advance past VK_CFG_IDLE_PIN_CLEAR_SEC (300s) -> fires idle clear & locks WebUSB session */
    mock_time_advance_us(((uint64_t)VK_CFG_IDLE_PIN_CLEAR_SEC) * 1000000ULL);
    vk_ui_service();
    vk_webusb_proto_service();
    VK_ASSERT(s_idle_poweroff_count == 1u);
    VK_ASSERT(vk_webusb_proto_setup(VK_WEBUSB_REQ_STAT, true, 0, 1, &stat_buf, &stat_len) == VK_WEBUSB_SETUP_XFER);
    VK_ASSERT(stat_len == 1u && stat_buf[0] == VK_WEBUSB_STAT_SESSION_LOCKED);
}

/* ---------- Test 9: Interactive UI Menu, Screen Off, & 2-Step Factory Reset ---------- */

typedef struct {
    uint64_t start_us;
    uint32_t step;
    bool     cancel_step1;
    bool     cancel_step2;
} reset_script_t;

static void reset_script_delay_hook(uint64_t now_us, void *ctx)
{
    reset_script_t *s = (reset_script_t *)ctx;
    uint64_t elapsed = now_us - s->start_us;

    /* Reset button states cleanly between prompts */
    mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);
    mock_gpio_set_btn_pressed(VK_PIN_BTN_BACK, false);

    if (s->step == 1u) {
        if (elapsed >= 20000ULL && elapsed < 100000ULL) {
            mock_gpio_set_btn_pressed(s->cancel_step1 ? VK_PIN_BTN_BACK : VK_PIN_BTN_OK, true);
        } else if (elapsed >= 120000ULL) {
            s->step = 2u;
            s->start_us = now_us;
        }
    } else if (s->step == 2u) {
        if (elapsed >= 60000ULL && elapsed < 150000ULL) {
            mock_gpio_set_btn_pressed(s->cancel_step2 ? VK_PIN_BTN_BACK : VK_PIN_BTN_OK, true);
        }
    }
}

static void test_ui_menu_screen_off_and_factory_reset(void)
{
    mock_hal_reset_all();
    s_idle_poweroff_count = 0u;
    VK_ASSERT(vk_crypto_hal_init() == VK_OK);
    VK_ASSERT(vk_lfs_format_and_reset() == VK_OK);
    VK_ASSERT(vk_ui_init(test_idle_poweroff_cb) == VK_OK);
    VK_ASSERT(vk_canokey_init() == VK_OK);
    vk_webusb_proto_init();

    /* Verify OLED page geometry matches compiled height (4 for 128x32, 8 for 128x64) */
    VK_ASSERT(vk_mod_oled_get_pages() == (uint8_t)(VK_CFG_OLED_HEIGHT / 8u));
    VK_ASSERT(vk_mod_oled_is_powered());
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_HOME);

    /* Home -> OK -> Menu -> DOWN (1: Device Info) -> OK -> scroll -> BACK -> Menu */
    vk_ui_handle_button(VK_BTN_OK);
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_MENU);
    vk_ui_handle_button(VK_BTN_DOWN); /* 1: Device Info */
    vk_ui_handle_button(VK_BTN_OK);
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_DEVICE_INFO);
    vk_ui_handle_button(VK_BTN_DOWN);
    vk_ui_handle_button(VK_BTN_DOWN);
    vk_ui_handle_button(VK_BTN_UP);
    vk_ui_handle_button(VK_BTN_BACK);
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_MENU);

    /* Item 2: Lock / Clear PINs -> invokes idle callback and shows auto-dismissing notice */
    vk_ui_handle_button(VK_BTN_DOWN); /* 2: Lock / Clear PINs */
    vk_ui_handle_button(VK_BTN_OK);
    VK_ASSERT(s_idle_poweroff_count == 1u);
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_NOTICE);
    mock_time_advance_us(1600ULL * 1000ULL);
    vk_ui_service();
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_HOME);

    /* Item 3: Screen Off -> powers down OLED; first key wakes & is swallowed */
    vk_ui_handle_button(VK_BTN_OK);   /* Menu (0: Passkeys) */
    vk_ui_handle_button(VK_BTN_DOWN); /* 1: Device Info */
    vk_ui_handle_button(VK_BTN_DOWN); /* 2: Lock / Clear PINs */
    vk_ui_handle_button(VK_BTN_DOWN); /* 3: Screen Off */
    vk_ui_handle_button(VK_BTN_OK);
    VK_ASSERT(vk_ui_is_screen_off());
    VK_ASSERT(!vk_mod_oled_is_powered());
    vk_ui_handle_button(VK_BTN_OK);   /* Must wake to HOME, NOT open MENU */
    VK_ASSERT(!vk_ui_is_screen_off());
    VK_ASSERT(vk_mod_oled_is_powered());
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_HOME);

    /* Incoming UP prompt auto-wakes OLED from Screen Off */
    vk_ui_handle_button(VK_BTN_OK);
    vk_ui_handle_button(VK_BTN_DOWN);
    vk_ui_handle_button(VK_BTN_DOWN);
    vk_ui_handle_button(VK_BTN_DOWN);
    vk_ui_handle_button(VK_BTN_OK);
    VK_ASSERT(vk_ui_is_screen_off());
    {
        btn_script_t wake_script = {
            .start_us = vk_time_us(),
            .release_at_us = 0,
            .press_at_us = 20000ULL,
        };
        mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);
        mock_set_delay_hook(btn_script_delay_hook, &wake_script);
        VK_ASSERT(vk_ui_prompt_confirm("Wake Test", "Incoming UP", 300u, NULL, NULL) == VK_UP_RESULT_CONFIRMED);
        mock_set_delay_hook(NULL, NULL);
        mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);
        VK_ASSERT(!vk_ui_is_screen_off());
        VK_ASSERT(vk_mod_oled_is_powered());
    }

    /* Item 3: Factory Reset blocked while busy transport lease is held */
    vk_transport_set_busy(VK_TRANSPORT_USB_WEBUSB, true);
    vk_ui_handle_button(VK_BTN_OK);
    vk_ui_handle_button(VK_BTN_UP); /* wraps from 0 to 3 (Factory Reset) */
    vk_ui_handle_button(VK_BTN_OK);
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_NOTICE);
    VK_ASSERT(mock_get_reboot_count() == 0u);
    vk_transport_set_busy(VK_TRANSPORT_USB_WEBUSB, false);
    vk_ui_handle_button(VK_BTN_BACK);
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_HOME);

    /* Factory Reset cancelled at Step 1 -> no reboot */
    {
        reset_script_t rs = { .start_us = vk_time_us(), .step = 1u, .cancel_step1 = true, .cancel_step2 = false };
        mock_set_delay_hook(reset_script_delay_hook, &rs);
        vk_ui_handle_button(VK_BTN_OK);
        vk_ui_handle_button(VK_BTN_UP);
        vk_ui_handle_button(VK_BTN_OK);
        mock_set_delay_hook(NULL, NULL);
        mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);
        mock_gpio_set_btn_pressed(VK_PIN_BTN_BACK, false);
        VK_ASSERT(mock_get_reboot_count() == 0u);
        vk_ui_handle_button(VK_BTN_BACK);
    }

    /* Factory Reset confirmed at Step 1, cancelled at Step 2 -> no reboot */
    {
        reset_script_t rs = { .start_us = vk_time_us(), .step = 1u, .cancel_step1 = false, .cancel_step2 = true };
        mock_set_delay_hook(reset_script_delay_hook, &rs);
        vk_ui_handle_button(VK_BTN_OK);
        vk_ui_handle_button(VK_BTN_UP);
        vk_ui_handle_button(VK_BTN_OK);
        mock_set_delay_hook(NULL, NULL);
        mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);
        mock_gpio_set_btn_pressed(VK_PIN_BTN_BACK, false);
        VK_ASSERT(mock_get_reboot_count() == 0u);
        vk_ui_handle_button(VK_BTN_BACK);
    }

    /* Factory Reset confirmed at both Step 1 and Step 2 -> wipes and reboots */
    {
        reset_script_t rs = { .start_us = vk_time_us(), .step = 1u, .cancel_step1 = false, .cancel_step2 = false };
        mock_set_delay_hook(reset_script_delay_hook, &rs);
        vk_ui_handle_button(VK_BTN_OK);
        vk_ui_handle_button(VK_BTN_UP);
        vk_ui_handle_button(VK_BTN_OK);
        mock_set_delay_hook(NULL, NULL);
        mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);
        mock_gpio_set_btn_pressed(VK_PIN_BTN_BACK, false);
        VK_ASSERT(mock_get_reboot_count() == 1u);
    }

    /* Without detected OLED, button presses MUST NOT open blind menu */
    mock_i2c_set_oled_present(false);
    VK_ASSERT(vk_ui_init(test_idle_poweroff_cb) == VK_OK);
    VK_ASSERT(!vk_mod_oled_is_present());
    vk_ui_handle_button(VK_BTN_OK);
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_HOME);
}

/* ---------- Test 10: Scrollable UP Prompt Preserves Fresh-Edge BTN_OK & BACK ---------- */

typedef struct {
    uint64_t start_us;
    bool     finish_with_back;
} scroll_up_script_t;

static void scroll_up_delay_hook(uint64_t now_us, void *ctx)
{
    scroll_up_script_t *s = (scroll_up_script_t *)ctx;
    uint64_t elapsed = now_us - s->start_us;

    /* Pre-held BTN_OK released at 20ms..80ms, then DOWN at 90ms..160ms,
     * UP at 220ms..290ms, then final OK or BACK at 360ms..440ms */
    mock_gpio_set_btn_pressed(VK_PIN_BTN_OK,
                              (elapsed < 20000ULL) || (!s->finish_with_back && elapsed >= 360000ULL));
    mock_gpio_set_btn_pressed(VK_PIN_BTN_BACK,
                              (s->finish_with_back && elapsed >= 360000ULL));
    mock_gpio_set_btn_pressed(VK_PIN_BTN_DOWN,
                              (elapsed >= 90000ULL && elapsed < 160000ULL));
    mock_gpio_set_btn_pressed(VK_PIN_BTN_UP,
                              (elapsed >= 220000ULL && elapsed < 290000ULL));
}

static void test_up_prompt_scroll_preserves_fresh_edge(void)
{
    mock_hal_reset_all();
    VK_ASSERT(vk_ui_init(NULL) == VK_OK);

    const char *long_detail =
        "Line 1: github.com\nLine 2: details\nLine 3: details\nLine 4: details\n"
        "Line 5: details\nLine 6: details\nLine 7: details\nLine 8: bottom";

    /* 10a. Pre-held OK + release + DOWN/UP scroll + fresh OK -> CONFIRMED */
    uint32_t writes_before = mock_i2c_get_write_count();
    scroll_up_script_t sc = { .start_us = vk_time_us(), .finish_with_back = false };
    mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, true);
    mock_set_delay_hook(scroll_up_delay_hook, &sc);
    vk_up_result_t res = vk_ui_prompt_confirm("FIDO2 Login", long_detail, 1000u, NULL, NULL);
    mock_set_delay_hook(NULL, NULL);
    mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);
    mock_gpio_set_btn_pressed(VK_PIN_BTN_DOWN, false);
    mock_gpio_set_btn_pressed(VK_PIN_BTN_UP, false);
    VK_ASSERT(res == VK_UP_RESULT_CONFIRMED);
    /* Initial render + DOWN scroll + UP scroll must issue multiple I2C flushes */
    VK_ASSERT(mock_i2c_get_write_count() > writes_before + 8u);

    /* 10b. Scroll + BACK -> REJECTED */
    sc.start_us = vk_time_us();
    sc.finish_with_back = true;
    mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, true);
    mock_set_delay_hook(scroll_up_delay_hook, &sc);
    res = vk_ui_prompt_confirm("FIDO2 Login", long_detail, 1000u, NULL, NULL);
    mock_set_delay_hook(NULL, NULL);
    mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);
    mock_gpio_set_btn_pressed(VK_PIN_BTN_BACK, false);
    mock_gpio_set_btn_pressed(VK_PIN_BTN_DOWN, false);
    mock_gpio_set_btn_pressed(VK_PIN_BTN_UP, false);
    VK_ASSERT(res == VK_UP_RESULT_REJECTED);
}

/* ---------- Test 11: Read-Only CTAP2 CBOR rp.id Peek & Bounds Safety ---------- */

typedef struct {
    uint64_t       start_us;
    vk_transport_t expected_tr;
    bool           captured;
    vk_transport_t observed_active;
    bool           ccid_preempt_allowed;
    char           title[24];
    char           detail[96];
} up_ctx_capture_t;

static void up_ctx_capture_and_cancel_hook(uint64_t now_us, void *ctx)
{
    up_ctx_capture_t *c = (up_ctx_capture_t *)ctx;
    if (!c->captured) {
        c->observed_active = vk_transport_current();
        c->ccid_preempt_allowed = vk_transport_can_preempt(VK_TRANSPORT_USB_CCID);
        c->captured = vk_ui_get_pending_context(c->expected_tr,
                                                c->title, sizeof(c->title),
                                                c->detail, sizeof(c->detail));
    }
    if ((now_us - c->start_us) >= 30000ULL) {
        mock_gpio_set_btn_pressed(VK_PIN_BTN_BACK, true);
    }
}

typedef struct {
    const uint8_t *buf;
    size_t         len;
} mem_req_src_ctx_t;

static int test_mem_req_read(void *ctx, size_t offset, uint8_t *dst, size_t len)
{
    const mem_req_src_ctx_t *m = (const mem_req_src_ctx_t *)ctx;
    if (!m || !dst || offset > m->len || len > (m->len - offset)) {
        return -1;
    }
    memcpy(dst, m->buf + offset, len);
    return 0;
}

static void test_ctaphid_cbor_peek_and_bounds_safety(void)
{
    mock_hal_reset_all();
    VK_ASSERT(vk_crypto_hal_init() == VK_OK);
    VK_ASSERT(vk_lfs_format_and_reset() == VK_OK);
    VK_ASSERT(vk_ui_init(NULL) == VK_OK);
    VK_ASSERT(vk_canokey_init() == VK_OK);
    vk_ccid_proto_init(NULL, NULL, NULL);
    vk_ctaphid_proto_init(NULL, NULL, NULL);

    char title[24] = {0};
    char detail[96] = {0};

    /* 11a. GetAssertion (0x02): {1: "github.com", 2: h'00010203'} */
    const uint8_t ga_payload[] = {
        0x02,
        0xA2,
        0x01, 0x6A, 'g','i','t','h','u','b','.','c','o','m',
        0x02, 0x44, 0x00, 0x01, 0x02, 0x03
    };
    VK_ASSERT(vk_ctaphid_peek_cbor_context(ga_payload, sizeof(ga_payload),
                                           title, sizeof(title), detail, sizeof(detail)));
    VK_ASSERT(strcmp(title, "FIDO2 Login") == 0);
    VK_ASSERT(strstr(detail, "github.com") != NULL);

    /* 11b. MakeCredential (0x01): {1: h'AA'*32, 2: {"id": "accounts.google.com"}} */
    uint8_t mc_payload[80];
    size_t idx = 0u;
    mc_payload[idx++] = 0x01; /* MakeCredential */
    mc_payload[idx++] = 0xA2; /* map(2) */
    mc_payload[idx++] = 0x01; /* key 1: clientDataHash */
    mc_payload[idx++] = 0x58; mc_payload[idx++] = 32;
    memset(&mc_payload[idx], 0xAA, 32); idx += 32;
    mc_payload[idx++] = 0x02; /* key 2: rp */
    mc_payload[idx++] = 0xA1; /* map(1) */
    mc_payload[idx++] = 0x62; mc_payload[idx++] = 'i'; mc_payload[idx++] = 'd';
    mc_payload[idx++] = 0x73; /* text(19) */
    memcpy(&mc_payload[idx], "accounts.google.com", 19); idx += 19;

    VK_ASSERT(vk_ctaphid_peek_cbor_context(mc_payload, idx,
                                           title, sizeof(title), detail, sizeof(detail)));
    VK_ASSERT(strcmp(title, "FIDO2 Register") == 0);
    VK_ASSERT(strstr(detail, "accounts.google.com") != NULL);

    /* 11c. Wrapped CTAP dispatch boundary (CTAPHID_CBOR + CTAPHID_MSG 80 10 tunneling):
     * Calling ctap_process_apdu_with_src() with CLA=0x80 INS=0x10 CTAP_RESET (0x07)
     * MUST set FIDO2 Reset context (NOT "FIDO U2F") during execution and clear it on return! */
    {
        /* Ensure > 10s uptime so CTAP_RESET returns CTAP2_ERR_NOT_ALLOWED without blocking UP,
         * and verify pending context is always cleared on return. */
        mock_time_advance_us(15ULL * 1000000ULL);
        uint8_t apdu_reset_data[1] = { 0x07 };
        uint8_t rapdu_buf[64] = {0};
        CAPDU cap = {
            .cla = 0x80u,
            .ins = 0x10u,
            .p1 = 0x00u,
            .p2 = 0x00u,
            .lc = 1u,
            .le = 64u,
            .data = apdu_reset_data,
        };
        RAPDU rap = { .data = rapdu_buf, .len = 0u, .sw = 0u };
        vk_ui_set_pending_context(VK_TRANSPORT_USB_CTAPHID, "Stale", "stale.example");
        (void)ctap_process_apdu_with_src(&cap, &rap, CTAP_SRC_HID);
        VK_ASSERT(!vk_ui_get_pending_context(VK_TRANSPORT_USB_CTAPHID,
                                             title, sizeof(title), detail, sizeof(detail)));

        /* Also verify MakeCredential via CTAPHID_CBOR stream wrapper clears context on return */
        uint8_t scratch[512] = {0};
        CTAPHID_TxSource tx_src;
        memset(&tx_src, 0, sizeof(tx_src));
        vk_ui_set_pending_context(VK_TRANSPORT_USB_CTAPHID, "Stale", "stale.example");
        int sret = ctap_process_cbor_stream_with_src((uint8_t *)ga_payload, sizeof(ga_payload),
                                                     scratch, sizeof(scratch),
                                                     &tx_src, CTAP_SRC_HID);
        if (sret == 1 && tx_src.close != NULL) {
            tx_src.close(tx_src.ctx);
        }
        VK_ASSERT(!vk_ui_get_pending_context(VK_TRANSPORT_USB_CTAPHID,
                                             title, sizeof(title), detail, sizeof(detail)));
    }

    /* 11c2. Duplicate CBOR key {1: "github.com", 1: "attacker.com"} MUST NOT display github.com */
    const uint8_t dup_ga[] = {
        0x02, 0xA2,
        0x01, 0x6A, 'g','i','t','h','u','b','.','c','o','m',
        0x01, 0x6C, 'a','t','t','a','c','k','e','r','.','c','o','m'
    };
    VK_ASSERT(vk_ctaphid_peek_cbor_context(dup_ga, sizeof(dup_ga),
                                           title, sizeof(title), detail, sizeof(detail)));
    VK_ASSERT(strstr(detail, "github.com") == NULL);
    VK_ASSERT(strstr(detail, "Verify RP on host") != NULL);

    /* 11c3. Long domain (>60 chars) uses middle ellipsis preserving trailing .evil.com */
    const char *long_rp = "github.com.login.verify.session.auth.portal.00000000000000000000.evil.com";
    size_t long_rp_len = strlen(long_rp);
    uint8_t long_ga[128];
    size_t lpos = 0u;
    long_ga[lpos++] = 0x02;
    long_ga[lpos++] = 0xA1;
    long_ga[lpos++] = 0x01;
    long_ga[lpos++] = 0x78;
    long_ga[lpos++] = (uint8_t)long_rp_len;
    memcpy(&long_ga[lpos], long_rp, long_rp_len);
    lpos += long_rp_len;
    VK_ASSERT(vk_ctaphid_peek_cbor_context(long_ga, lpos,
                                           title, sizeof(title), detail, sizeof(detail)));
    VK_ASSERT(strstr(detail, "...") != NULL);
    VK_ASSERT(strstr(detail, ".evil.com") != NULL);

    /* 11c4. CTAP_SELECTION (0x0B) and CTAP_CONFIG (0x0D) handled explicitly */
    const uint8_t sel_cmd[] = { 0x0B };
    const uint8_t cfg_cmd[] = { 0x0D };
    VK_ASSERT(vk_ctaphid_peek_cbor_context(sel_cmd, sizeof(sel_cmd),
                                           title, sizeof(title), detail, sizeof(detail)));
    VK_ASSERT(strcmp(title, "FIDO2 Select") == 0);
    VK_ASSERT(vk_ctaphid_peek_cbor_context(cfg_cmd, sizeof(cfg_cmd),
                                           title, sizeof(title), detail, sizeof(detail)));
    VK_ASSERT(strcmp(title, "FIDO2 Config") == 0);

    /* 11c5. CTAP2-over-APDU (80 10 ... 07) Reset within 10s triggers UP with "FIDO2 Reset"
     * context (NOT "FIDO U2F") — prove end-to-end by rejecting via BACK! */
    {
        mock_time_set_us(1000000ULL); /* 1s after boot (< 10s reset window) */
        VK_ASSERT(vk_transport_acquire(VK_TRANSPORT_USB_CTAPHID) == VK_OK);
        uint8_t apdu_reset_data[1] = { 0x07 };
        uint8_t rapdu_buf[64] = {0};
        CAPDU cap = {
            .cla = 0x80u,
            .ins = 0x10u,
            .p1 = 0x00u,
            .p2 = 0x00u,
            .lc = 1u,
            .le = 64u,
            .data = apdu_reset_data,
        };
        RAPDU rap = { .data = rapdu_buf, .len = 0u, .sw = 0u };

        /* Capture exact pending UI context during UP wait and reject via BACK */
        up_ctx_capture_t cap_ctx;
        memset(&cap_ctx, 0, sizeof(cap_ctx));
        cap_ctx.start_us = vk_time_us();
        cap_ctx.expected_tr = VK_TRANSPORT_USB_CTAPHID;
        mock_set_delay_hook(up_ctx_capture_and_cancel_hook, &cap_ctx);
        (void)ctap_process_apdu_with_src(&cap, &rap, CTAP_SRC_HID);
        mock_set_delay_hook(NULL, NULL);
        mock_gpio_set_btn_pressed(VK_PIN_BTN_BACK, false);
        VK_ASSERT(cap_ctx.captured);
        VK_ASSERT(cap_ctx.observed_active == VK_TRANSPORT_USB_CTAPHID);
        VK_ASSERT(!cap_ctx.ccid_preempt_allowed);
        VK_ASSERT(strcmp(cap_ctx.title, "FIDO2 Reset") == 0);
        VK_ASSERT(strstr(cap_ctx.detail, "Erase all FIDO2") != NULL);
        /* Reset was rejected -> status byte must NOT be CTAP1_ERR_SUCCESS (0x00) */
        VK_ASSERT(rap.len >= 1u && rap.data[0] != 0x00u);
        VK_ASSERT(!vk_ui_get_pending_context(VK_TRANSPORT_USB_CTAPHID,
                                             title, sizeof(title), detail, sizeof(detail)));

        /* Also verify streamed source wrapper (ctap_process_apdu_source_with_src) with base_offset */
        const uint8_t padded_reset[] = { 0xDE, 0xAD, 0x07 };
        mem_req_src_ctx_t mctx = { .buf = padded_reset, .len = sizeof(padded_reset) };
        ctap_req_src_t rsrc = {
            .read = test_mem_req_read,
            .cancelled = NULL,
            .close = NULL,
            .ctx = &mctx,
            .base_offset = 2u,
            .len = 1u,
        };
        memset(&cap_ctx, 0, sizeof(cap_ctx));
        cap_ctx.start_us = vk_time_us();
        cap_ctx.expected_tr = VK_TRANSPORT_USB_CTAPHID;
        rap.len = 0u;
        rap.sw = 0u;
        mock_set_delay_hook(up_ctx_capture_and_cancel_hook, &cap_ctx);
        (void)ctap_process_apdu_source_with_src(&cap, &rsrc, &rap, CTAP_SRC_HID);
        mock_set_delay_hook(NULL, NULL);
        mock_gpio_set_btn_pressed(VK_PIN_BTN_BACK, false);
        VK_ASSERT(cap_ctx.captured);
        VK_ASSERT(strcmp(cap_ctx.title, "FIDO2 Reset") == 0);
        VK_ASSERT(rap.len >= 1u && rap.data[0] != 0x00u);
        VK_ASSERT(!vk_ui_get_pending_context(VK_TRANSPORT_USB_CTAPHID,
                                             title, sizeof(title), detail, sizeof(detail)));

        /* 11c6. Interleaved CCID drift (s_active_transport == CCID) before CTAPHID dispatch:
         * CTAPHID wrapper MUST re-align s_active_transport to CTAPHID, block CCID preemption,
         * and preserve exact "FIDO2 Reset" warning on OLED! */
        VK_ASSERT(vk_transport_acquire(VK_TRANSPORT_USB_CCID) == VK_OK);
        VK_ASSERT(vk_transport_current() == VK_TRANSPORT_USB_CCID);
        memset(&cap_ctx, 0, sizeof(cap_ctx));
        cap_ctx.start_us = vk_time_us();
        cap_ctx.expected_tr = VK_TRANSPORT_USB_CTAPHID;
        rap.len = 0u;
        rap.sw = 0u;
        mock_set_delay_hook(up_ctx_capture_and_cancel_hook, &cap_ctx);
        (void)ctap_process_apdu_with_src(&cap, &rap, CTAP_SRC_HID);
        mock_set_delay_hook(NULL, NULL);
        mock_gpio_set_btn_pressed(VK_PIN_BTN_BACK, false);
        VK_ASSERT(cap_ctx.captured);
        VK_ASSERT(cap_ctx.observed_active == VK_TRANSPORT_USB_CTAPHID);
        VK_ASSERT(!cap_ctx.ccid_preempt_allowed);
        VK_ASSERT(strcmp(cap_ctx.title, "FIDO2 Reset") == 0);

        /* Raw pipelined CCID XfrBlock packet (OpenPGP Sign 00 2A 9E 9A) MUST NOT pre-set
         * pending UI context before CCID_OutEvent / applet execution. */
        const uint8_t raw_ccid_openpgp_sign[] = {
            0x6F, 0x04, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
            0x00, 0x2A, 0x9E, 0x9A
        };
        vk_ui_clear_pending_context();
        (void)vk_ccid_proto_on_rx_packet(raw_ccid_openpgp_sign, sizeof(raw_ccid_openpgp_sign));
        vk_ccid_proto_replay_pending();
        VK_ASSERT(!vk_ui_get_pending_context(VK_TRANSPORT_USB_CCID,
                                             title, sizeof(title), detail, sizeof(detail)));
        vk_ccid_proto_init(NULL, NULL, NULL);
        vk_transport_release(VK_TRANSPORT_USB_CCID);

        /* 11c7. WebUSB CTAP_RESET (0x07) MUST display "FIDO2 Reset" under VK_TRANSPORT_USB_WEBUSB
         * (NOT generic "WebUSB Confirm")! */
        vk_webusb_proto_init();
        {
            btn_script_t unlock_script = {
                .start_us = vk_time_us(),
                .release_at_us = 0,
                .press_at_us = 20000ULL,
            };
            mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);
            mock_set_delay_hook(btn_script_delay_hook, &unlock_script);
            webusb_send_cmd_and_run(VK_WEBUSB_REQ_SESSION_UNLOCK, NULL, 0);
            mock_set_delay_hook(NULL, NULL);
            mock_gpio_set_btn_pressed(VK_PIN_BTN_OK, false);
        }
        {
            const uint8_t reset_cbor[] = { 0x07 };
            memset(&cap_ctx, 0, sizeof(cap_ctx));
            cap_ctx.start_us = vk_time_us();
            cap_ctx.expected_tr = VK_TRANSPORT_USB_WEBUSB;
            mock_set_delay_hook(up_ctx_capture_and_cancel_hook, &cap_ctx);
            webusb_send_cmd_and_run(VK_WEBUSB_REQ_CTAP_MGMT_CMD, reset_cbor, sizeof(reset_cbor));
            mock_set_delay_hook(NULL, NULL);
            mock_gpio_set_btn_pressed(VK_PIN_BTN_BACK, false);
            VK_ASSERT(cap_ctx.captured);
            VK_ASSERT(cap_ctx.observed_active == VK_TRANSPORT_USB_WEBUSB);
            VK_ASSERT(strcmp(cap_ctx.title, "FIDO2 Reset") == 0);
            VK_ASSERT(strstr(cap_ctx.detail, "Erase all FIDO2") != NULL);
            VK_ASSERT(!vk_ui_get_pending_context(VK_TRANSPORT_USB_WEBUSB,
                                                 title, sizeof(title), detail, sizeof(detail)));
            uint8_t *wresp = NULL;
            uint16_t wresp_len = 0u;
            VK_ASSERT(vk_webusb_proto_setup(VK_WEBUSB_REQ_CTAP_MGMT_RESP, true, 0, 64,
                                            &wresp, &wresp_len) == VK_WEBUSB_SETUP_XFER);
            VK_ASSERT(wresp_len >= 1u && wresp[0] != 0x00u);
        }

        /* 11c8. Same-tick WebUSB busy lease defers CTAPHID RX drain in device_usb_service()
         * so CTAPHID frames are NOT pushed into canokey-core's rx_queue while WebUSB is busy. */
        {
            vk_transport_set_busy(VK_TRANSPORT_USB_WEBUSB, true);
            uint8_t hid_ping[64] = {0};
            hid_ping[0] = 0x12u; hid_ping[1] = 0x34u; hid_ping[2] = 0x56u; hid_ping[3] = 0x78u;
            hid_ping[4] = 0x81u; /* CTAPHID_PING */
            hid_ping[5] = 0x00u; hid_ping[6] = 0x01u;
            hid_ping[7] = 0xAAu;
            VK_ASSERT(!vk_ctaphid_proto_on_rx_frame(hid_ping, NULL));
            device_usb_service();
            /* Release WebUSB busy lease -> next device_usb_service() drains queued HID frame */
            vk_transport_set_busy(VK_TRANSPORT_USB_WEBUSB, false);
            VK_ASSERT(vk_transport_acquire(VK_TRANSPORT_USB_CTAPHID) == VK_OK);
            device_usb_service();
            vk_ctaphid_proto_init(NULL, NULL, NULL);
        }
    }

    /* 11d. Control/non-ASCII sanitization in rpId */
    const uint8_t dirty_ga[] = {
        0x02, 0xA1, 0x01, 0x6B,
        'e','v','i','l', 0x01, 0x7F, 0xFF, '.','c','o','m'
    };
    VK_ASSERT(vk_ctaphid_peek_cbor_context(dirty_ga, sizeof(dirty_ga),
                                           title, sizeof(title), detail, sizeof(detail)));
    VK_ASSERT(strstr(detail, "evil???.com") != NULL);

    /* 11e. Truncated & malformed CBOR fail closed without crashing */
    const uint8_t truncated[] = { 0x02, 0xA2, 0x01, 0x78, 0x20, 'a', 'b' };
    VK_ASSERT(vk_ctaphid_peek_cbor_context(truncated, sizeof(truncated),
                                           title, sizeof(title), detail, sizeof(detail)));
    VK_ASSERT(strcmp(title, "FIDO2 Login") == 0);
    VK_ASSERT(strstr(detail, "Sign in passkey") != NULL);

    const uint8_t garbage[] = { 0x01, 0xFF, 0xFF, 0xBF, 0xBF, 0xA1 };
    VK_ASSERT(vk_ctaphid_peek_cbor_context(garbage, sizeof(garbage),
                                           title, sizeof(title), detail, sizeof(detail)));
    VK_ASSERT(strcmp(title, "FIDO2 Register") == 0);

    const uint8_t unknown_cmd[] = { 0x99, 0xA0 };
    VK_ASSERT(!vk_ctaphid_peek_cbor_context(unknown_cmd, sizeof(unknown_cmd),
                                            title, sizeof(title), detail, sizeof(detail)));

    /* 11f. Zeroization clears pending context */
    vk_ui_set_pending_context(VK_TRANSPORT_USB_CTAPHID, "Test", "stale.example");
    vk_zeroize_session_ram();
    VK_ASSERT(!vk_ui_get_pending_context(VK_TRANSPORT_USB_CTAPHID,
                                         title, sizeof(title), detail, sizeof(detail)));
}

/* ---------- Test 12: Read-Only Passkeys List & Detail OLED Menu ---------- */

static void test_passkeys_list_and_detail_menu(void)
{
    mock_hal_reset_all();
    VK_ASSERT(vk_crypto_hal_init() == VK_OK);
    VK_ASSERT(vk_lfs_format_and_reset() == VK_OK);
    VK_ASSERT(vk_ui_init(NULL) == VK_OK);
    VK_ASSERT(vk_canokey_init() == VK_OK);

    /* Empty store -> count 0, menu opens empty screen and BACK returns to MENU */
    VK_ASSERT(vk_passkeys_count() == 0u);
    vk_ui_handle_button(VK_BTN_OK); /* Menu (0: Passkeys) */
    vk_ui_handle_button(VK_BTN_OK); /* Passkeys (empty) */
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_PASSKEYS);
    vk_ui_handle_button(VK_BTN_BACK);
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_MENU);
    vk_ui_handle_button(VK_BTN_BACK);
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_HOME);

    /* Seed 2 live RPs + 1 deleted tombstone RP in DC_META_FILE */
    CTAP_rp_meta metas[3];
    memset(metas, 0, sizeof(metas));

    const char *rp0 = "github.com";
    sha256_raw((const uint8_t *)rp0, strlen(rp0), metas[0].rp_id_hash);
    memcpy(metas[0].rp_id, rp0, strlen(rp0));
    metas[0].rp_id_len = (uint8_t)strlen(rp0);
    metas[0].live_count = 1u;
    metas[0].deleted = false;

    const char *rp_del = "deleted.example";
    sha256_raw((const uint8_t *)rp_del, strlen(rp_del), metas[1].rp_id_hash);
    memcpy(metas[1].rp_id, rp_del, strlen(rp_del));
    metas[1].rp_id_len = (uint8_t)strlen(rp_del);
    metas[1].live_count = 0u;
    metas[1].deleted = true;

    const char *rp2 = "accounts.google.com";
    sha256_raw((const uint8_t *)rp2, strlen(rp2), metas[2].rp_id_hash);
    memcpy(metas[2].rp_id, rp2, strlen(rp2));
    metas[2].rp_id_len = (uint8_t)strlen(rp2);
    metas[2].live_count = 1u;
    metas[2].deleted = false;

    VK_ASSERT(write_file(DC_META_FILE, metas, 0, sizeof(metas), 1) == 0);

    /* Seed 2 live passkeys + 1 deleted tombstone in DC_FILE */
    CTAP_discoverable_credential dcs[3];
    memset(dcs, 0, sizeof(dcs));

    memcpy(dcs[0].credential_id.rp_id_hash, metas[0].rp_id_hash, SHA256_DIGEST_LENGTH);
    dcs[0].credential_id.alg_type = COSE_ALG_ES256;
    strncpy(dcs[0].user.name, "alice@example.com", USER_NAME_LIMIT - 1u);
    strncpy(dcs[0].user.display_name, "Alice", DISPLAY_NAME_LIMIT - 1u);
    dcs[0].deleted = false;

    memcpy(dcs[1].credential_id.rp_id_hash, metas[1].rp_id_hash, SHA256_DIGEST_LENGTH);
    dcs[1].credential_id.alg_type = COSE_ALG_ES256;
    strncpy(dcs[1].user.name, "ghost@deleted.example", USER_NAME_LIMIT - 1u);
    dcs[1].deleted = true;

    memcpy(dcs[2].credential_id.rp_id_hash, metas[2].rp_id_hash, SHA256_DIGEST_LENGTH);
    dcs[2].credential_id.alg_type = COSE_ALG_EDDSA;
    strncpy(dcs[2].user.name, "bob@gmail.com", USER_NAME_LIMIT - 1u);
    strncpy(dcs[2].user.display_name, "bob@gmail.com", DISPLAY_NAME_LIMIT - 1u);
    dcs[2].deleted = false;

    VK_ASSERT(write_file(DC_FILE, dcs, 0, sizeof(dcs), 1) == 0);

    /* Verify read-only enumeration skips deleted tombstones */
    VK_ASSERT(vk_passkeys_count() == 2u);
    vk_passkey_info_t pk;
    VK_ASSERT(vk_passkeys_get(0u, &pk));
    VK_ASSERT(strcmp(pk.rp_id, "github.com") == 0);
    VK_ASSERT(strcmp(pk.user_name, "alice@example.com") == 0);
    VK_ASSERT(strcmp(pk.display_name, "Alice") == 0);
    VK_ASSERT(pk.alg_type == COSE_ALG_ES256);

    VK_ASSERT(vk_passkeys_get(1u, &pk));
    VK_ASSERT(strcmp(pk.rp_id, "accounts.google.com") == 0);
    VK_ASSERT(strcmp(pk.user_name, "bob@gmail.com") == 0);
    VK_ASSERT(pk.alg_type == COSE_ALG_EDDSA);

    VK_ASSERT(!vk_passkeys_get(2u, &pk));

    /* Navigate Menu -> Passkeys -> scroll -> Detail -> scroll -> BACK -> idle return */
    vk_ui_handle_button(VK_BTN_OK);   /* Menu (0: Passkeys) */
    vk_ui_handle_button(VK_BTN_OK);   /* Passkeys (idx 0) */
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_PASSKEYS);
    vk_ui_handle_button(VK_BTN_DOWN); /* idx 1 */
    vk_ui_handle_button(VK_BTN_OK);   /* Detail for idx 1 */
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_PASSKEY_DETAIL);
    vk_ui_handle_button(VK_BTN_DOWN);
    vk_ui_handle_button(VK_BTN_UP);
    vk_ui_handle_button(VK_BTN_BACK);
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_PASSKEYS);

    /* Idle 31s on Passkeys screen auto-returns to HOME for privacy */
    mock_time_advance_us(31ULL * 1000000ULL);
    vk_ui_service();
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_HOME);
}

/* ---------- Test 13: hw_cfg v1 Golden Vectors, ESP32-S3 Validation & Runtime Switching ---------- */

static bool hex_to_bytes_64(const char *hex, uint8_t out[64])
{
    if (strlen(hex) != 128u) {
        return false;
    }
    for (size_t i = 0u; i < 64u; ++i) {
        uint8_t hi = 0u, lo = 0u;
        char c0 = hex[i * 2u];
        char c1 = hex[i * 2u + 1u];
        if (c0 >= '0' && c0 <= '9') hi = (uint8_t)(c0 - '0');
        else if (c0 >= 'a' && c0 <= 'f') hi = (uint8_t)(10 + (c0 - 'a'));
        else if (c0 >= 'A' && c0 <= 'F') hi = (uint8_t)(10 + (c0 - 'A'));
        else return false;
        if (c1 >= '0' && c1 <= '9') lo = (uint8_t)(c1 - '0');
        else if (c1 >= 'a' && c1 <= 'f') lo = (uint8_t)(10 + (c1 - 'a'));
        else if (c1 >= 'A' && c1 <= 'F') lo = (uint8_t)(10 + (c1 - 'A'));
        else return false;
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

static void test_hw_cfg_v1_vectors_validation_and_runtime_switch(void)
{
    mock_hal_reset_all();

    /* 13a. Verify all 4 canonical golden vectors from scripts/hw_cfg_vectors.json byte-for-byte */
    uint8_t expected[64];

    /* Vector 1: bare-devkit (must also match vk_hw_cfg_default_headless byte-for-byte) */
    vk_hw_cfg_v1_t bare;
    vk_hw_cfg_default_headless(&bare);
    VK_ASSERT(hex_to_bytes_64(
        "564b4843010040000000000020003cffff00ffffffffffff0000000000000000"
        "00000000000000000000000000000000000000000000000000000000faf03bb4",
        expected));
    VK_ASSERT(bare.crc32_le == 0xb43bf0fau);
    VK_ASSERT(memcmp(&bare, expected, 64u) == 0);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bare) == VK_HW_CFG_OK);

    /* Vector 2: breadboard-oled64 */
    vk_hw_cfg_v1_t bb64;
    memset(&bb64, 0, sizeof(bb64));
    bb64.flags          = VK_HW_FLAG_OLED_EN | VK_HW_FLAG_NAV_EN;
    bb64.oled_height    = 64u;
    bb64.oled_x_offset  = 0u;
    bb64.oled_i2c_addr  = 0x3Cu;
    bb64.pin_oled_sda   = 8u;
    bb64.pin_oled_scl   = 9u;
    bb64.pin_btn_ok     = 1u;
    bb64.pin_btn_up     = 2u;
    bb64.pin_btn_down   = 4u;
    bb64.pin_btn_back   = 7u;
    bb64.pin_vbat_adc   = VK_HW_CFG_PIN_NONE;
    bb64.pin_vbus_sense = VK_HW_CFG_PIN_NONE;
    bb64.pin_status_led = VK_HW_CFG_PIN_NONE;
    vk_hw_cfg_finalize(&bb64);
    VK_ASSERT(hex_to_bytes_64(
        "564b4843010040000300000040003c080901020407ffffff0000000000000000"
        "00000000000000000000000000000000000000000000000000000000d3529731",
        expected));
    VK_ASSERT(bb64.crc32_le == 0x319752d3u);
    VK_ASSERT(memcmp(&bb64, expected, 64u) == 0);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bb64) == VK_HW_CFG_OK);

    /* Vector 3: full-lipo-oled32 */
    vk_hw_cfg_v1_t lipo32;
    memset(&lipo32, 0, sizeof(lipo32));
    lipo32.flags          = VK_HW_FLAG_OLED_EN | VK_HW_FLAG_NAV_EN | VK_HW_FLAG_BATTERY_EN;
    lipo32.oled_height    = 32u;
    lipo32.oled_x_offset  = 0u;
    lipo32.oled_i2c_addr  = 0x3Cu;
    lipo32.pin_oled_sda   = 8u;
    lipo32.pin_oled_scl   = 9u;
    lipo32.pin_btn_ok     = 1u;
    lipo32.pin_btn_up     = 2u;
    lipo32.pin_btn_down   = 4u;
    lipo32.pin_btn_back   = 7u;
    lipo32.pin_vbat_adc   = 5u;
    lipo32.pin_vbus_sense = 6u;
    lipo32.pin_status_led = VK_HW_CFG_PIN_NONE;
    vk_hw_cfg_finalize(&lipo32);
    VK_ASSERT(hex_to_bytes_64(
        "564b4843010040000700000020003c0809010204070506ff0000000000000000"
        "000000000000000000000000000000000000000000000000000000007b0d758b",
        expected));
    VK_ASSERT(lipo32.crc32_le == 0x8b750d7bu);
    VK_ASSERT(memcmp(&lipo32, expected, 64u) == 0);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&lipo32) == VK_HW_CFG_OK);

    /* Vector 4: custom-sh1106-led */
    vk_hw_cfg_v1_t sh1106;
    memset(&sh1106, 0, sizeof(sh1106));
    sh1106.flags          = VK_HW_FLAG_OLED_EN | VK_HW_FLAG_LED_EN | VK_HW_FLAG_LED_ACTIVE_LOW;
    sh1106.oled_height    = 64u;
    sh1106.oled_x_offset  = 2u;
    sh1106.oled_i2c_addr  = 0x3Du;
    sh1106.pin_oled_sda   = 17u;
    sh1106.pin_oled_scl   = 18u;
    sh1106.pin_btn_ok     = 0u;
    sh1106.pin_btn_up     = VK_HW_CFG_PIN_NONE;
    sh1106.pin_btn_down   = VK_HW_CFG_PIN_NONE;
    sh1106.pin_btn_back   = VK_HW_CFG_PIN_NONE;
    sh1106.pin_vbat_adc   = VK_HW_CFG_PIN_NONE;
    sh1106.pin_vbus_sense = VK_HW_CFG_PIN_NONE;
    sh1106.pin_status_led = 48u;
    vk_hw_cfg_finalize(&sh1106);
    VK_ASSERT(hex_to_bytes_64(
        "564b4843010040001900000040023d111200ffffffffff300000000000000000"
        "000000000000000000000000000000000000000000000000000000001555eae2",
        expected));
    VK_ASSERT(sh1106.crc32_le == 0xe2ea5515u);
    VK_ASSERT(memcmp(&sh1106, expected, 64u) == 0);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&sh1106) == VK_HW_CFG_OK);

    /* 13b. Negative validation tests */
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(NULL) == VK_HW_CFG_ERR_NULL);

    vk_hw_cfg_v1_t bad = bare;
    bad.crc32_le ^= 0x00000001u;
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_CRC);

    bad = bare;
    bad.magic[0] = 'X';
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_MAGIC);

    bad = bare;
    bad.version = 2u;
    bad.crc32_le = vk_hw_cfg_crc32((const uint8_t *)&bad, 60u);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_VERSION);

    bad = bare;
    bad.struct_size = 60u;
    bad.crc32_le = vk_hw_cfg_crc32((const uint8_t *)&bad, 60u);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_SIZE);

    bad = bare;
    bad.flags = (1u << 5);
    vk_hw_cfg_finalize(&bad);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_UNKNOWN_FLAGS);

    /* NAV without OLED */
    bad = bare;
    bad.flags = VK_HW_FLAG_NAV_EN;
    bad.pin_btn_up = 2u;
    bad.pin_btn_down = 4u;
    bad.pin_btn_back = 7u;
    vk_hw_cfg_finalize(&bad);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_NAV_WITHOUT_OLED);

    /* Invalid OLED params */
    bad = bb64;
    bad.oled_height = 48u;
    vk_hw_cfg_finalize(&bad);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_OLED_PARAMS);

    bad = bb64;
    bad.oled_x_offset = 5u;
    vk_hw_cfg_finalize(&bad);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_OLED_PARAMS);

    bad = bb64;
    bad.oled_i2c_addr = 0x3Eu;
    vk_hw_cfg_finalize(&bad);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_OLED_PARAMS);

    /* Forbidden ESP32-S3 GPIOs: 3, 19, 20, 26, 33, 45, 46, >48 */
    const uint8_t forbidden_pins[] = { 3u, 19u, 20u, 26u, 33u, 45u, 46u, 49u };
    for (size_t i = 0u; i < sizeof(forbidden_pins); ++i) {
        bad = bare;
        bad.pin_btn_ok = forbidden_pins[i];
        vk_hw_cfg_finalize(&bad);
        VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_FORBIDDEN_PIN);
    }

    /* GPIO0 rejected for LED, SDA, SCL, VBUS, and BTN_OK when battery enabled */
    bad = sh1106;
    bad.pin_status_led = 0u;
    bad.pin_btn_ok = 1u;
    vk_hw_cfg_finalize(&bad);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_PIN_ROLE);

    bad = bb64;
    bad.pin_oled_sda = 0u;
    vk_hw_cfg_finalize(&bad);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_PIN_ROLE);

    bad = lipo32;
    bad.pin_vbus_sense = 0u;
    vk_hw_cfg_finalize(&bad);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_PIN_ROLE);

    bad = lipo32;
    bad.pin_btn_ok = 0u;
    vk_hw_cfg_finalize(&bad);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_PIN_ROLE);

    /* VBAT outside ADC1 (1..10) */
    bad = lipo32;
    bad.pin_vbat_adc = 11u;
    vk_hw_cfg_finalize(&bad);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_PIN_ROLE);

    /* VBUS and BTN_OK outside RTC GPIO (1..21) when battery enabled */
    bad = lipo32;
    bad.pin_vbus_sense = 22u;
    vk_hw_cfg_finalize(&bad);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_PIN_ROLE);

    bad = lipo32;
    bad.pin_btn_ok = 38u;
    vk_hw_cfg_finalize(&bad);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_PIN_ROLE);

    /* Pin conflicts among active pins */
    bad = bb64;
    bad.pin_oled_scl = bad.pin_oled_sda;
    vk_hw_cfg_finalize(&bad);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_PIN_CONFLICT);

    bad = lipo32;
    bad.pin_vbus_sense = bad.pin_vbat_adc;
    vk_hw_cfg_finalize(&bad);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_PIN_CONFLICT);

    bad = sh1106;
    bad.pin_status_led = bad.pin_oled_sda;
    vk_hw_cfg_finalize(&bad);
    VK_ASSERT(vk_hw_cfg_validate_esp32s3(&bad) == VK_HW_CFG_ERR_PIN_CONFLICT);

    VK_ASSERT(strcmp(vk_hw_cfg_err_to_name(VK_HW_CFG_OK), "OK") == 0);
    VK_ASSERT(strcmp(vk_hw_cfg_err_to_name(VK_HW_CFG_ERR_PIN_CONFLICT), "ERR_PIN_CONFLICT") == 0);

    /* 13c. Headless fallback (NULL -> bare headless): OLED & NAV disabled in detected_features */
    vk_hw_cfg_set_active(NULL, false);
    VK_ASSERT(!vk_hw_cfg_is_loaded_from_partition());
    VK_ASSERT(!vk_hw_cfg_oled_enabled());
    VK_ASSERT(!vk_hw_cfg_nav_enabled());
    VK_ASSERT(!vk_hw_cfg_battery_enabled());
    VK_ASSERT(!vk_hw_cfg_led_enabled());
    VK_ASSERT(vk_hw_cfg_get_active()->pin_btn_ok == 0u);
    VK_ASSERT(vk_ui_init(NULL) == VK_OK);
    VK_ASSERT(!vk_mod_oled_is_present());
    VK_ASSERT(vk_mod_oled_get_pages() == 0u);
    VK_ASSERT((vk_features_get_detected() & VK_FEAT_OLED) == 0u);
    VK_ASSERT((vk_features_get_detected() & VK_FEAT_NAV_BUTTONS) == 0u);
    vk_ui_handle_button(VK_BTN_OK);
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_HOME);

    /* 13d. Runtime switching: 128x32 (full-lipo-oled32) -> 128x64 (breadboard-oled64) -> SH1106 OLED-only */
    mock_i2c_set_oled_present(true);
    vk_hw_cfg_set_active(&lipo32, true);
    VK_ASSERT(vk_hw_cfg_is_loaded_from_partition());
    VK_ASSERT(vk_hw_cfg_oled_enabled());
    VK_ASSERT(vk_hw_cfg_nav_enabled());
    VK_ASSERT(vk_hw_cfg_battery_enabled());
    VK_ASSERT(vk_hw_cfg_oled_height() == 32u);
    VK_ASSERT(vk_ui_init(NULL) == VK_OK);
    VK_ASSERT(vk_mod_oled_is_present());
    VK_ASSERT(vk_mod_oled_get_pages() == 4u);
    VK_ASSERT((vk_features_get_detected() & VK_FEAT_OLED) != 0u);
    VK_ASSERT((vk_features_get_detected() & VK_FEAT_NAV_BUTTONS) != 0u);
    vk_ui_handle_button(VK_BTN_OK);
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_MENU);
    vk_ui_handle_button(VK_BTN_DOWN);
    vk_ui_handle_button(VK_BTN_OK);
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_DEVICE_INFO);
    vk_ui_handle_button(VK_BTN_OK);
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_HOME);

    /* Switch at runtime to 128x64 */
    vk_hw_cfg_set_active(&bb64, true);
    VK_ASSERT(!vk_hw_cfg_battery_enabled());
    VK_ASSERT(vk_hw_cfg_oled_height() == 64u);
    VK_ASSERT(vk_ui_init(NULL) == VK_OK);
    VK_ASSERT(vk_mod_oled_is_present());
    VK_ASSERT(vk_mod_oled_get_pages() == 8u);
    vk_ui_handle_button(VK_BTN_OK);
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_MENU);

    /* Switch at runtime to SH1106 128x64 + LED (OLED ON, NAV OFF) */
    vk_hw_cfg_set_active(&sh1106, true);
    VK_ASSERT(vk_hw_cfg_oled_enabled());
    VK_ASSERT(!vk_hw_cfg_nav_enabled());
    VK_ASSERT(vk_hw_cfg_led_enabled());
    VK_ASSERT(vk_hw_cfg_led_active_low());
    VK_ASSERT(vk_hw_cfg_oled_x_offset() == 2u);
    VK_ASSERT(vk_hw_cfg_oled_i2c_addr() == 0x3Du);
    VK_ASSERT(vk_ui_init(NULL) == VK_OK);
    VK_ASSERT(vk_mod_oled_is_present());
    VK_ASSERT(vk_mod_oled_get_pages() == 8u);
    VK_ASSERT((vk_features_get_detected() & VK_FEAT_OLED) != 0u);
    VK_ASSERT((vk_features_get_detected() & VK_FEAT_NAV_BUTTONS) == 0u);
    vk_ui_handle_button(VK_BTN_OK);
    VK_ASSERT(vk_ui_get_screen() == VK_UI_SCREEN_HOME);

    /* Restore compile-time defaults */
    vk_hw_cfg_v1_t def;
    vk_hw_cfg_from_compile_defaults(&def);
    vk_hw_cfg_set_active(&def, false);
}

int main(void)
{
    printf("=== VeriKey Host-Sim Test Suite (OLED %ux%u) ===\n",
           128u, (unsigned)VK_CFG_OLED_HEIGHT);
    RUN_TEST(test_ed25519_sign_and_verify);
    RUN_TEST(test_vkse050_envelope_and_rsa_rule);
    RUN_TEST(test_ota_info_v2_and_oled_probe_fallback);
    RUN_TEST(test_domain_separated_ota_v2);
    RUN_TEST(test_fresh_edge_preheld_btn_ok_rejected);
    RUN_TEST(test_webusb_allowlist_lease_and_unmount);
    RUN_TEST(test_ota_begin_stub_error_mapping);
    RUN_TEST(test_32bit_idle_timer_wrap_and_underflow_guard);
    RUN_TEST(test_ui_menu_screen_off_and_factory_reset);
    RUN_TEST(test_up_prompt_scroll_preserves_fresh_edge);
    RUN_TEST(test_ctaphid_cbor_peek_and_bounds_safety);
    RUN_TEST(test_passkeys_list_and_detail_menu);
    RUN_TEST(test_hw_cfg_v1_vectors_validation_and_runtime_switch);

    printf("=== Results: %d run, %d failed ===\n", s_tests_run, s_tests_failed);
    return (s_tests_failed == 0) ? EXIT_SUCCESS : EXIT_FAILURE;
}
