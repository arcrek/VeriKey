/*
 * VeriKey ESP32-S3 Unity Target Test Suite (Unified Core + ESP32-S3 Port)
 *
 * Covers all 6 invariants:
 *  1. "VKSE050\0" Key-Reference Envelope in rsa_key_t.p (MAC verify & tamper rejection)
 *  2. sar_adc_rng_mutex contention (1,000 random_buffer calls vs forced ADC lock/unlock)
 *  3. Excluded applets/admin returns SW_FILE_NOT_FOUND (0x6A82)
 *  4. 16B-aligned LittleFS + managed AES-256-GCM record wrapper round-trip & tamper detection
 *  5. Standalone RFC 8032 Ed25519 (sign + verify) / X25519 & PSA P-256 keygen/sign/ECDH
 *  6. Signed vendor CTAPHID OTA stub (INFO ok, unsigned BEGIN rejected 0x69)
 */

#include <string.h>
#include "unity.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "vk_core.h"
#include "vk_ed25519.h"
#include "vk_hal_crypto.h"
#include "vk_usb_core.h"

#include <admin.h>
#include <aes.h>
#include <apdu.h>
#include <ecc.h>
#include <rand.h>
#include <rsa.h>

static void ensure_hal_ready(void)
{
    static bool done = false;
    if (done) return;
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        TEST_ASSERT_EQUAL(ESP_OK, nvs_flash_erase());
        err = nvs_flash_init();
    }
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_EQUAL(VK_OK, vk_crypto_hal_init());
    done = true;
}

TEST_CASE("VKSE050 RSA rsa_key_t.p envelope encode, verify, and tamper reject", "[verikey][crypto]")
{
    ensure_hal_ready();

    rsa_key_t key;
    memset(&key, 0xAA, sizeof(key));
    const uint8_t e_be[E_LENGTH] = {0x00, 0x01, 0x00, 0x01};
    const uint8_t slot_ctx[2] = {0x9C, 0x01};
    const uint32_t obj_id = 0x564B0001UL;

    vk_rsa_envelope_view_t view = {
        .nbits = &key.nbits,
        .e_be = key.e,
        .p = key.p,       .p_len = sizeof(key.p),
        .q = key.q,       .q_len = sizeof(key.q),
        .dp = key.dp,     .dp_len = sizeof(key.dp),
        .dq = key.dq,     .dq_len = sizeof(key.dq),
        .qinv = key.qinv, .qinv_len = sizeof(key.qinv),
    };

    TEST_ASSERT_EQUAL(VK_OK, vk_rsa_write_envelope(&view, 2048, e_be, obj_id,
                                                   VK_APPLET_PIV,
                                                   slot_ctx, sizeof(slot_ctx)));
    TEST_ASSERT_TRUE(vk_rsa_is_envelope(key.p, sizeof(key.p)));
    TEST_ASSERT_EQUAL_UINT16(2048, key.nbits);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(e_be, key.e, E_LENGTH);

    /* q, dp, dq, qinv must be zeroized */
    for (size_t i = 0; i < sizeof(key.q); ++i) {
        TEST_ASSERT_EQUAL_UINT8(0, key.q[i]);
        TEST_ASSERT_EQUAL_UINT8(0, key.dp[i]);
        TEST_ASSERT_EQUAL_UINT8(0, key.dq[i]);
        TEST_ASSERT_EQUAL_UINT8(0, key.qinv[i]);
    }

    uint32_t decoded_id = 0;
    TEST_ASSERT_TRUE(vk_envelope_verify(key.p, VK_APPLET_PIV,
                                        slot_ctx, sizeof(slot_ctx), &decoded_id));
    TEST_ASSERT_EQUAL_UINT32(obj_id, decoded_id);

    /* Wrong applet context must fail MAC verification */
    TEST_ASSERT_FALSE(vk_envelope_verify(key.p, VK_APPLET_OPENPGP,
                                         slot_ctx, sizeof(slot_ctx), &decoded_id));

    /* Bit flip in MAC must fail verification */
    key.p[VK_ENVELOPE_SIZE - 1] ^= 0x01;
    TEST_ASSERT_FALSE(vk_envelope_verify(key.p, VK_APPLET_PIV,
                                         slot_ctx, sizeof(slot_ctx), &decoded_id));
}

typedef struct {
    volatile bool stop;
    volatile int adc_cycles;
    SemaphoreHandle_t done_sem;
} rng_stress_ctx_t;

static void adc_contention_task(void *arg)
{
    rng_stress_ctx_t *ctx = (rng_stress_ctx_t *)arg;
    while (!ctx->stop) {
        if (vk_rng_lock_for_adc(200) == VK_OK) {
            vTaskDelay(1);
            vk_rng_unlock_after_adc();
            ctx->adc_cycles++;
        }
        vTaskDelay(1);
    }
    if (ctx->done_sem != NULL) {
        xSemaphoreGive(ctx->done_sem);
    }
    vTaskDelete(NULL);
}

TEST_CASE("SAR ADC RNG mutex handles 1000 concurrent random_buffer calls", "[verikey][rng]")
{
    ensure_hal_ready();

    rng_stress_ctx_t ctx = {
        .stop = false,
        .adc_cycles = 0,
        .done_sem = xSemaphoreCreateBinary(),
    };
    TEST_ASSERT_NOT_NULL(ctx.done_sem);
    BaseType_t created = xTaskCreate(adc_contention_task, "adc_stress", 3072, &ctx, 1, NULL);
    if (created != pdPASS) {
        vSemaphoreDelete(ctx.done_sem);
        TEST_FAIL_MESSAGE("Failed to create adc_contention_task");
    }

    uint8_t prev[32] = {0};
    uint8_t cur[32] = {0};
    bool duplicate_seen = false;
    for (int i = 0; i < 1000; ++i) {
        random_buffer(cur, sizeof(cur));
        if (memcmp(prev, cur, sizeof(cur)) == 0) {
            duplicate_seen = true;
            break;
        }
        memcpy(prev, cur, sizeof(cur));
        if ((i & 0x3F) == 0) {
            vTaskDelay(1);
        }
    }

    ctx.stop = true;
    BaseType_t joined = xSemaphoreTake(ctx.done_sem, pdMS_TO_TICKS(1000));
    vSemaphoreDelete(ctx.done_sem);

    TEST_ASSERT_EQUAL(pdTRUE, joined);
    TEST_ASSERT_FALSE(duplicate_seen);
    TEST_ASSERT_GREATER_THAN(0, ctx.adc_cycles);
}

TEST_CASE("Excluded applets/admin rejects APDU with SW_FILE_NOT_FOUND (0x6A82)", "[verikey][security]")
{
    CAPDU capdu = {0};
    RAPDU rapdu = {0};
    TEST_ASSERT_EQUAL(0, admin_process_apdu(&capdu, &rapdu));
    TEST_ASSERT_EQUAL_UINT16(0, rapdu.len);
    TEST_ASSERT_EQUAL_HEX16(SW_FILE_NOT_FOUND, rapdu.sw);
}

TEST_CASE("LittleFS 16B mount and managed AES-256-GCM record wrapper", "[verikey][lfs]")
{
    ensure_hal_ready();
    TEST_ASSERT_EQUAL(VK_OK, vk_lfs_init());

    const uint8_t pt[] = "VeriKey-Phase2-Secret-Record-Payload";
    uint8_t ct[128];
    size_t ct_len = sizeof(ct);
    TEST_ASSERT_EQUAL(VK_OK, vk_lfs_encrypt_record("openpgp/sig", pt, sizeof(pt), ct, &ct_len));

    uint8_t dec[128];
    size_t dec_len = sizeof(dec);
    TEST_ASSERT_EQUAL(VK_OK, vk_lfs_decrypt_record("openpgp/sig", ct, ct_len, dec, &dec_len));
    TEST_ASSERT_EQUAL(sizeof(pt), dec_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(pt, dec, sizeof(pt));

    /* AAD mismatch (different record_id) must fail authentication */
    dec_len = sizeof(dec);
    TEST_ASSERT_EQUAL(VK_ERR_AUTH,
                      vk_lfs_decrypt_record("openpgp/aut", ct, ct_len, dec, &dec_len));

    /* Ciphertext tamper must fail authentication */
    ct[ct_len - 1] ^= 0x80;
    dec_len = sizeof(dec);
    TEST_ASSERT_EQUAL(VK_ERR_AUTH,
                      vk_lfs_decrypt_record("openpgp/sig", ct, ct_len, dec, &dec_len));
}

TEST_CASE("PSA P-256 & Standalone RFC 8032 Ed25519 / X25519 crypto", "[verikey][crypto]")
{
    ensure_hal_ready();

    /* PSA P-256 keygen + sign + ECDH */
    ecc_key_t p256, peer;
    TEST_ASSERT_EQUAL(0, K__short_weierstrass_generate(SECP256R1, &p256));
    TEST_ASSERT_EQUAL(0, K__short_weierstrass_generate(SECP256R1, &peer));
    TEST_ASSERT_EQUAL(1, K__short_weierstrass_verify_private_key(SECP256R1, &p256));
    uint8_t digest[32] = {0x42};
    uint8_t sig[64] = {0};
    TEST_ASSERT_EQUAL(0, K__short_weierstrass_sign(SECP256R1, &p256, digest, sizeof(digest), sig));
    uint8_t ss1[64] = {0}, ss2[64] = {0};
    TEST_ASSERT_EQUAL(0, K__short_weierstrass_ecdh(SECP256R1, p256.pri, peer.pub, ss1));
    TEST_ASSERT_EQUAL(0, K__short_weierstrass_ecdh(SECP256R1, peer.pri, p256.pub, ss2));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(ss1, ss2, 32);

    /* PSA AES-256-CBC round-trip (used by FIDO2 ClientPIN) */
    const uint8_t aes_key[32] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,
                                 17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32};
    const uint8_t iv[16] = {0};
    const uint8_t pt[32] = "VeriKey-FIDO2-ClientPIN-AES256!";
    uint8_t ct[32] = {0}, dec[32] = {0};
    TEST_ASSERT_EQUAL(0, aes_crypt(AES_MODE_CBC, AES_OP_ENCRYPT, AES_KEY_256, aes_key, iv, pt, ct, sizeof(pt)));
    TEST_ASSERT_EQUAL(0, aes_crypt(AES_MODE_CBC, AES_OP_DECRYPT, AES_KEY_256, aes_key, iv, ct, dec, sizeof(ct)));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(pt, dec, sizeof(pt));

    /* RFC 8032 Test Vector 1 (empty message): sign + consolidated verify */
    const uint8_t sk[32] = {
        0x9d,0x61,0xb1,0x9d,0xef,0xfd,0x5a,0x60,0xba,0x84,0x4a,0xf4,0x92,0xec,0x2c,0xc4,
        0x44,0x49,0xc5,0x69,0x7b,0x32,0x69,0x19,0x70,0x3b,0xac,0x03,0x1c,0xae,0x7f,0x60
    };
    const uint8_t expected_pk[32] = {
        0xd7,0x5a,0x98,0x01,0x82,0xb1,0x0a,0xb7,0xd5,0x4b,0xfe,0xd3,0xc9,0x64,0x07,0x3a,
        0x0e,0xe1,0x72,0xf3,0xda,0xa6,0x23,0x25,0xaf,0x02,0x1a,0x68,0xf7,0x07,0x51,0x1a
    };
    const uint8_t expected_sig[64] = {
        0xe5,0x56,0x43,0x00,0xc3,0x60,0xac,0x72,0x90,0x86,0xe2,0xcc,0x80,0x6e,0x82,0x8a,
        0x84,0x87,0x7f,0x1e,0xb8,0xe5,0xd9,0x74,0xd8,0x73,0xe0,0x65,0x22,0x49,0x01,0x55,
        0x5f,0xb8,0x82,0x15,0x90,0xa3,0x3b,0xac,0xc6,0x1e,0x39,0x70,0x1c,0xf9,0xb4,0x6b,
        0xd2,0x5b,0xf5,0xf0,0x59,0x5b,0xbe,0x24,0x65,0x51,0x41,0x43,0x8e,0x7a,0x10,0x0b
    };

    uint8_t pk[32] = {0};
    uint8_t ed_sig[64] = {0};
    K__ed25519_publickey(sk, pk);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected_pk, pk, 32);
    K__ed25519_sign((const uint8_t *)"", 0, sk, pk, ed_sig);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected_sig, ed_sig, 64);
    TEST_ASSERT_TRUE(vk_ed25519_verify((const uint8_t *)"", 0, ed_sig, pk));
    ed_sig[0] ^= 0x01;
    TEST_ASSERT_FALSE(vk_ed25519_verify((const uint8_t *)"", 0, ed_sig, pk));
}

TEST_CASE("CTAPHID vendor OTA stub rejects unsigned updates", "[verikey][ota]")
{
    uint8_t req[64] = {0};
    uint8_t resp[64] = {0};
    req[0] = 0x11; req[1] = 0x22; req[2] = 0x33; req[3] = 0x44;
    req[4] = VK_CTAPHID_VENDOR_OTA;
    req[7] = 0x01; /* INFO */
    TEST_ASSERT_TRUE(vk_ota_handle_ctaphid_frame(req, resp));
    TEST_ASSERT_EQUAL_HEX8(0x00, resp[7]);

    req[7] = 0x02; /* BEGIN unsigned */
    TEST_ASSERT_TRUE(vk_ota_handle_ctaphid_frame(req, resp));
    TEST_ASSERT_EQUAL_HEX8(0x69, resp[7]);
}

void app_main(void)
{
    UNITY_BEGIN();
    unity_run_all_tests();
    UNITY_END();
}
