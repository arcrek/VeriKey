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
#include "vk_mod_buttons.h"
#include "vk_mod_oled.h"
#include "vk_usb_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <admin.h>
#include <apdu.h>
#include <device.h>
#include <ecc.h>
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

int main(void)
{
    printf("=== VeriKey Host-Sim Test Suite ===\n");
    RUN_TEST(test_ed25519_sign_and_verify);
    RUN_TEST(test_vkse050_envelope_and_rsa_rule);
    RUN_TEST(test_ota_info_v2_and_oled_probe_fallback);
    RUN_TEST(test_domain_separated_ota_v2);
    RUN_TEST(test_fresh_edge_preheld_btn_ok_rejected);
    RUN_TEST(test_webusb_allowlist_lease_and_unmount);
    RUN_TEST(test_ota_begin_stub_error_mapping);
    RUN_TEST(test_32bit_idle_timer_wrap_and_underflow_guard);

    printf("=== Results: %d run, %d failed ===\n", s_tests_run, s_tests_failed);
    return (s_tests_failed == 0) ? EXIT_SUCCESS : EXIT_FAILURE;
}
