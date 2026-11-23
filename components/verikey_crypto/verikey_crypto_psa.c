/*
 * VeriKey Crypto HAL — Phase 1 PSA Crypto (mbedTLS 4.1.1 / TF-PSA-Crypto)
 *
 * - Strong overrides of canokey-crypto weak symbols:
 *     random32, random_buffer (with sar_adc_rng_mutex + bootloader_random_enable)
 *     K__short_weierstrass_{generate,verify_private_key,complete_key,sign,ecdh}
 *     rsa_{generate_key,get_public_key,private}
 *     hmac_sha1, hmac_sha256, hmac_sha512
 * - Persistent 256-bit envelope MAC key in NVS ("vk_crypto" / "env_mac_key")
 * - 32-byte "VKSE050\0" Key-Reference Envelope (including rsa_key_t.p rule)
 * - Applet lifecycle hooks (import, delete, wrap_ephemeral, unwrap_ephemeral, oath_hmac)
 */

#define MBEDTLS_ALLOW_PRIVATE_ACCESS

#include "verikey_crypto_hal.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_random.h"
#include "bootloader_random.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "psa/crypto.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/private/bignum.h"
#include "mbedtls/private/ecp.h"
#include "mbedtls/private/rsa.h"

#include <aes.h>
#include <ecc.h>
#include <hmac.h>
#include <memzero.h>
#include <rand.h>
#include <rsa.h>

static const char *TAG = "vk_crypto";

#define VK_NVS_NAMESPACE        "vk_crypto"
#define VK_NVS_ENV_MAC_KEY      "env_mac_key"
#define VK_NVS_WRAP_KEY         "wrap_aes_key"
#define VK_WRAP_NONCE_LEN       12
#define VK_WRAP_TAG_LEN         16

static SemaphoreHandle_t s_sar_adc_rng_mutex = NULL;
static bool s_hal_initialized = false;
static uint8_t s_envelope_mac_key[32];
static uint8_t s_ephemeral_wrap_key[32];

static esp_err_t load_or_create_nvs_key(nvs_handle_t h, const char *key_name, uint8_t out[32])
{
    size_t len = 32;
    esp_err_t err = nvs_get_blob(h, key_name, out, &len);
    if (err == ESP_OK && len == 32) {
        return ESP_OK;
    }
    random_buffer(out, 32);
    err = nvs_set_blob(h, key_name, out, 32);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    return err;
}

esp_err_t verikey_crypto_hal_init(void)
{
    if (s_hal_initialized) {
        return ESP_OK;
    }

    if (s_sar_adc_rng_mutex == NULL) {
        s_sar_adc_rng_mutex = xSemaphoreCreateMutex();
        if (s_sar_adc_rng_mutex == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    /* Enable SAR ADC entropy source for esp_fill_random() when Wi-Fi/BT are off */
    if (xSemaphoreTake(s_sar_adc_rng_mutex, pdMS_TO_TICKS(1000)) == pdTRUE) {
        bootloader_random_enable();
        xSemaphoreGive(s_sar_adc_rng_mutex);
    }

    psa_status_t st = psa_crypto_init();
    if (st != PSA_SUCCESS) {
        ESP_LOGE(TAG, "psa_crypto_init failed: %d", (int)st);
        return ESP_FAIL;
    }

    nvs_handle_t h;
    esp_err_t err = nvs_open(VK_NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = load_or_create_nvs_key(h, VK_NVS_ENV_MAC_KEY, s_envelope_mac_key);
        if (err == ESP_OK) {
            err = load_or_create_nvs_key(h, VK_NVS_WRAP_KEY, s_ephemeral_wrap_key);
        }
        nvs_close(h);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "NVS unavailable (%s), using ephemeral RAM keys", esp_err_to_name(err));
        random_buffer(s_envelope_mac_key, sizeof(s_envelope_mac_key));
        random_buffer(s_ephemeral_wrap_key, sizeof(s_ephemeral_wrap_key));
    }

    extern void verikey_ed25519_link_anchor(void);
    verikey_ed25519_link_anchor();
    s_hal_initialized = true;
    ESP_LOGI(TAG, "VeriKey Crypto HAL ready (PSA + standalone Ed25519 + SAR ADC RNG)");
    return ESP_OK;
}

/* ---------- SAR ADC RNG / ADC1_CH4 Exclusivity ---------- */

esp_err_t verikey_rng_lock_for_adc(uint32_t timeout_ms)
{
    if (s_sar_adc_rng_mutex == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(s_sar_adc_rng_mutex, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    bootloader_random_disable();
    return ESP_OK;
}

void verikey_rng_unlock_after_adc(void)
{
    if (s_sar_adc_rng_mutex == NULL) {
        return;
    }
    bootloader_random_enable();
    xSemaphoreGive(s_sar_adc_rng_mutex);
}

/* Strong overrides of canokey-crypto RNG */

uint32_t random32(void)
{
    uint32_t val = 0;
    random_buffer((uint8_t *)&val, sizeof(val));
    return val;
}

void random_buffer(uint8_t *buf, size_t len)
{
    if (buf == NULL || len == 0) {
        return;
    }
    if (s_sar_adc_rng_mutex != NULL && !xPortInIsrContext()) {
        if (xSemaphoreTake(s_sar_adc_rng_mutex, portMAX_DELAY) == pdTRUE) {
            esp_fill_random(buf, len);
            xSemaphoreGive(s_sar_adc_rng_mutex);
            return;
        }
    }
    esp_fill_random(buf, len);
}

/* ---------- "VKSE050\0" Key-Reference Envelope ---------- */

bool verikey_envelope_is_magic(const uint8_t *buf, size_t len)
{
    if (buf == NULL || len < VERIKEY_ENVELOPE_SIZE) {
        return false;
    }
    return memcmp(buf, VERIKEY_ENVELOPE_MAGIC, VERIKEY_ENVELOPE_MAGIC_LEN) == 0;
}

static esp_err_t compute_envelope_mac(const uint8_t objid_be[4],
                                      verikey_applet_id_t applet_id,
                                      const uint8_t *slot_ctx, size_t slot_ctx_len,
                                      uint8_t out_mac20[VERIKEY_ENVELOPE_MAC_LEN])
{
    uint8_t full_mac[32];
    HMAC_SHA256_CTX ctx;
    uint8_t app_byte = (uint8_t)applet_id;

    hmac_sha256_Init(&ctx, s_envelope_mac_key, sizeof(s_envelope_mac_key));
    hmac_sha256_Update(&ctx, objid_be, 4);
    hmac_sha256_Update(&ctx, &app_byte, 1);
    if (slot_ctx != NULL && slot_ctx_len > 0) {
        hmac_sha256_Update(&ctx, slot_ctx, slot_ctx_len);
    }
    hmac_sha256_Final(&ctx, full_mac);
    memcpy(out_mac20, full_mac, VERIKEY_ENVELOPE_MAC_LEN);
    mbedtls_platform_zeroize(full_mac, sizeof(full_mac));
    mbedtls_platform_zeroize(&ctx, sizeof(ctx));
    return ESP_OK;
}

esp_err_t verikey_envelope_encode(uint32_t se050_object_id,
                                  verikey_applet_id_t applet_id,
                                  const uint8_t *slot_ctx, size_t slot_ctx_len,
                                  uint8_t out_env[VERIKEY_ENVELOPE_SIZE])
{
    if (out_env == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    verikey_se050_envelope_t env;
    memcpy(env.magic, VERIKEY_ENVELOPE_MAGIC, VERIKEY_ENVELOPE_MAGIC_LEN);
    env.object_id_be[0] = (uint8_t)(se050_object_id >> 24);
    env.object_id_be[1] = (uint8_t)(se050_object_id >> 16);
    env.object_id_be[2] = (uint8_t)(se050_object_id >> 8);
    env.object_id_be[3] = (uint8_t)(se050_object_id);
    compute_envelope_mac(env.object_id_be, applet_id, slot_ctx, slot_ctx_len, env.mac);
    memcpy(out_env, &env, VERIKEY_ENVELOPE_SIZE);
    return ESP_OK;
}

bool verikey_envelope_verify(const uint8_t env[VERIKEY_ENVELOPE_SIZE],
                             verikey_applet_id_t applet_id,
                             const uint8_t *slot_ctx, size_t slot_ctx_len,
                             uint32_t *out_object_id)
{
    if (!verikey_envelope_is_magic(env, VERIKEY_ENVELOPE_SIZE)) {
        return false;
    }
    const verikey_se050_envelope_t *e = (const verikey_se050_envelope_t *)env;
    uint8_t expected[VERIKEY_ENVELOPE_MAC_LEN];
    compute_envelope_mac(e->object_id_be, applet_id, slot_ctx, slot_ctx_len, expected);

    /* Constant-time compare */
    uint8_t diff = 0;
    for (size_t i = 0; i < VERIKEY_ENVELOPE_MAC_LEN; ++i) {
        diff |= (uint8_t)(expected[i] ^ e->mac[i]);
    }
    mbedtls_platform_zeroize(expected, sizeof(expected));
    if (diff != 0) {
        return false;
    }
    if (out_object_id != NULL) {
        *out_object_id = ((uint32_t)e->object_id_be[0] << 24) |
                         ((uint32_t)e->object_id_be[1] << 16) |
                         ((uint32_t)e->object_id_be[2] << 8) |
                         ((uint32_t)e->object_id_be[3]);
    }
    return true;
}

esp_err_t verikey_rsa_write_envelope(rsa_key_t *key,
                                     uint16_t nbits,
                                     const uint8_t e_be[E_LENGTH],
                                     uint32_t se050_object_id,
                                     verikey_applet_id_t applet_id,
                                     const uint8_t *slot_ctx, size_t slot_ctx_len)
{
    if (key == NULL || e_be == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    mbedtls_platform_zeroize(key->p, sizeof(key->p));
    mbedtls_platform_zeroize(key->q, sizeof(key->q));
    mbedtls_platform_zeroize(key->dp, sizeof(key->dp));
    mbedtls_platform_zeroize(key->dq, sizeof(key->dq));
    mbedtls_platform_zeroize(key->qinv, sizeof(key->qinv));
    key->nbits = nbits;
    memcpy(key->e, e_be, E_LENGTH);
    return verikey_envelope_encode(se050_object_id, applet_id, slot_ctx, slot_ctx_len, key->p);
}

bool verikey_rsa_is_envelope(const rsa_key_t *key)
{
    if (key == NULL) {
        return false;
    }
    return verikey_envelope_is_magic(key->p, sizeof(key->p));
}

/* ---------- PSA / mbedTLS 4.1.1 Short-Weierstrass ECC Overrides ---------- */

static bool key_type_to_psa_ecc(key_type_t type, psa_ecc_family_t *fam, size_t *bits, size_t *coord_bytes)
{
    switch (type) {
    case SECP256R1:
        *fam = PSA_ECC_FAMILY_SECP_R1;
        *bits = 256;
        *coord_bytes = 32;
        return true;
    case SECP256K1:
        *fam = PSA_ECC_FAMILY_SECP_K1;
        *bits = 256;
        *coord_bytes = 32;
        return true;
    case SECP384R1:
        *fam = PSA_ECC_FAMILY_SECP_R1;
        *bits = 384;
        *coord_bytes = 48;
        return true;
    case SECP521R1:
        *fam = PSA_ECC_FAMILY_SECP_R1;
        *bits = 521;
        *coord_bytes = 66;
        return true;
    default:
        return false;
    }
}

int K__short_weierstrass_generate(key_type_t type, ecc_key_t *key)
{
    psa_ecc_family_t fam;
    size_t bits = 0, coord = 0;
    if (key == NULL || !key_type_to_psa_ecc(type, &fam, &bits, &coord)) {
        return -1;
    }

    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_ECC_KEY_PAIR(fam));
    psa_set_key_bits(&attr, bits);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_EXPORT | PSA_KEY_USAGE_SIGN_HASH | PSA_KEY_USAGE_DERIVE);
    psa_set_key_algorithm(&attr, PSA_ALG_ECDSA_ANY);

    psa_key_id_t id = 0;
    psa_status_t st = psa_generate_key(&attr, &id);
    if (st != PSA_SUCCESS) {
        return -1;
    }

    uint8_t pub_raw[1 + MAX_EC_PUBLIC_KEY];
    size_t pri_len = 0, pub_len = 0;
    memset(key, 0, sizeof(*key));
    st = psa_export_key(id, key->pri, coord, &pri_len);
    if (st == PSA_SUCCESS) {
        st = psa_export_public_key(id, pub_raw, sizeof(pub_raw), &pub_len);
    }
    psa_destroy_key(id);

    if (st != PSA_SUCCESS || pri_len != coord || pub_len != 1 + 2 * coord || pub_raw[0] != 0x04) {
        mbedtls_platform_zeroize(key, sizeof(*key));
        return -1;
    }
    memcpy(key->pub, pub_raw + 1, 2 * coord);
    return 0;
}

int K__short_weierstrass_verify_private_key(const key_type_t type, const ecc_key_t *key)
{
    psa_ecc_family_t fam;
    size_t bits = 0, coord = 0;
    if (key == NULL || !key_type_to_psa_ecc(type, &fam, &bits, &coord)) {
        return 0;
    }

    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_ECC_KEY_PAIR(fam));
    psa_set_key_bits(&attr, bits);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_SIGN_HASH);
    psa_set_key_algorithm(&attr, PSA_ALG_ECDSA_ANY);

    psa_key_id_t id = 0;
    psa_status_t st = psa_import_key(&attr, key->pri, coord, &id);
    if (st == PSA_SUCCESS) {
        psa_destroy_key(id);
        return 1;
    }
    return 0;
}

int K__short_weierstrass_complete_key(key_type_t type, ecc_key_t *key)
{
    psa_ecc_family_t fam;
    size_t bits = 0, coord = 0;
    if (key == NULL || !key_type_to_psa_ecc(type, &fam, &bits, &coord)) {
        return -1;
    }

    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_ECC_KEY_PAIR(fam));
    psa_set_key_bits(&attr, bits);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_EXPORT);
    psa_set_key_algorithm(&attr, PSA_ALG_ECDSA_ANY);

    psa_key_id_t id = 0;
    psa_status_t st = psa_import_key(&attr, key->pri, coord, &id);
    if (st != PSA_SUCCESS) {
        return -1;
    }

    uint8_t pub_raw[1 + MAX_EC_PUBLIC_KEY];
    size_t pub_len = 0;
    st = psa_export_public_key(id, pub_raw, sizeof(pub_raw), &pub_len);
    psa_destroy_key(id);

    if (st != PSA_SUCCESS || pub_len != 1 + 2 * coord || pub_raw[0] != 0x04) {
        return -1;
    }
    memcpy(key->pub, pub_raw + 1, 2 * coord);
    return 0;
}

int K__short_weierstrass_sign(key_type_t type, const ecc_key_t *key,
                              const uint8_t *data_or_digest, size_t len, uint8_t *sig)
{
    psa_ecc_family_t fam;
    size_t bits = 0, coord = 0;
    if (key == NULL || data_or_digest == NULL || sig == NULL ||
        !key_type_to_psa_ecc(type, &fam, &bits, &coord)) {
        return -1;
    }

    if (verikey_envelope_is_magic(key->pri, sizeof(key->pri))) {
        /* Phase 4 SE050 hardware dispatch point */
        ESP_LOGE(TAG, "SE050 ECC envelope encountered in Phase 1 software HAL");
        return -1;
    }

    if (len == 0 || len > 64) {
        return -1;
    }

    /* Callers such as canokey-core/applets/ctap/secret.c pass data_or_digest == sig
     * (in-place aliasing). Copy the digest out before psa_sign_hash() writes to sig. */
    uint8_t digest_copy[64];
    memcpy(digest_copy, data_or_digest, len);

    psa_algorithm_t alg = PSA_ALG_ECDSA_ANY;
    if (len == 32) alg = PSA_ALG_ECDSA(PSA_ALG_SHA_256);
    else if (len == 48) alg = PSA_ALG_ECDSA(PSA_ALG_SHA_384);
    else if (len == 64) alg = PSA_ALG_ECDSA(PSA_ALG_SHA_512);
    else if (len == 20) alg = PSA_ALG_ECDSA(PSA_ALG_SHA_1);

    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_ECC_KEY_PAIR(fam));
    psa_set_key_bits(&attr, bits);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_SIGN_HASH);
    psa_set_key_algorithm(&attr, alg);

    psa_key_id_t id = 0;
    psa_status_t st = psa_import_key(&attr, key->pri, coord, &id);
    if (st != PSA_SUCCESS) {
        mbedtls_platform_zeroize(digest_copy, sizeof(digest_copy));
        return -1;
    }

    size_t sig_len = 0;
    st = psa_sign_hash(id, alg, digest_copy, len, sig, 2 * coord, &sig_len);
    psa_destroy_key(id);
    mbedtls_platform_zeroize(digest_copy, sizeof(digest_copy));
    return (st == PSA_SUCCESS && sig_len == 2 * coord) ? 0 : -1;
}

int K__short_weierstrass_ecdh(key_type_t type, const uint8_t *priv_key,
                              const uint8_t *receiver_pub_key, uint8_t *out)
{
    psa_ecc_family_t fam;
    size_t bits = 0, coord = 0;
    if (priv_key == NULL || receiver_pub_key == NULL || out == NULL ||
        !key_type_to_psa_ecc(type, &fam, &bits, &coord)) {
        return -1;
    }

    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_ECC_KEY_PAIR(fam));
    psa_set_key_bits(&attr, bits);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_DERIVE);
    psa_set_key_algorithm(&attr, PSA_ALG_ECDH);

    psa_key_id_t id = 0;
    psa_status_t st = psa_import_key(&attr, priv_key, coord, &id);
    if (st != PSA_SUCCESS) {
        return -1;
    }

    uint8_t peer_pub[1 + MAX_EC_PUBLIC_KEY];
    peer_pub[0] = 0x04;
    memcpy(peer_pub + 1, receiver_pub_key, 2 * coord);

    size_t out_len = 0;
    st = psa_raw_key_agreement(PSA_ALG_ECDH, id, peer_pub, 1 + 2 * coord, out, coord, &out_len);
    psa_destroy_key(id);
    return (st == PSA_SUCCESS && out_len == coord) ? 0 : -1;
}

/* ---------- mbedTLS 4.1.1 RSA Overrides (CRT + Envelope Guard) ---------- */

static int rsa_export_mpi(const mbedtls_mpi *val, uint8_t *buf, size_t len)
{
    memset(buf, 0, len);
    return mbedtls_mpi_write_binary(val, buf, len);
}

int rsa_generate_key(rsa_key_t *key, uint16_t nbits)
{
    if (key == NULL || (nbits != 2048 && nbits != 3072 && nbits != 4096)) {
        return -1;
    }

    int ret = -1;
    mbedtls_rsa_context rsa;
    mbedtls_rsa_init(&rsa);

    if (mbedtls_rsa_gen_key(&rsa, mbedtls_rnd, NULL, nbits, 65537) != 0) {
        goto cleanup;
    }

    const size_t pq_len = nbits / 16;
    if (rsa_export_mpi(&rsa.MBEDTLS_PRIVATE(P), key->p, pq_len) != 0 ||
        rsa_export_mpi(&rsa.MBEDTLS_PRIVATE(Q), key->q, pq_len) != 0 ||
        rsa_export_mpi(&rsa.MBEDTLS_PRIVATE(DP), key->dp, pq_len) != 0 ||
        rsa_export_mpi(&rsa.MBEDTLS_PRIVATE(DQ), key->dq, pq_len) != 0 ||
        rsa_export_mpi(&rsa.MBEDTLS_PRIVATE(QP), key->qinv, pq_len) != 0 ||
        rsa_export_mpi(&rsa.MBEDTLS_PRIVATE(E), key->e, E_LENGTH) != 0) {
        goto cleanup;
    }
    key->nbits = nbits;
    ret = 0;

cleanup:
    mbedtls_rsa_free(&rsa);
    return ret;
}

int rsa_get_public_key(rsa_key_t *key, uint8_t *n)
{
    if (key == NULL || n == NULL ||
        (key->nbits != 2048 && key->nbits != 3072 && key->nbits != 4096)) {
        return -1;
    }
    if (verikey_rsa_is_envelope(key)) {
        /* Phase 4 SE050: fetch public modulus N from SE050 object */
        ESP_LOGE(TAG, "SE050 RSA envelope modulus fetch not active in Phase 1");
        return -1;
    }

    int ret = -1;
    const size_t pq_len = key->nbits / 16;
    const size_t n_len = key->nbits / 8;
    mbedtls_mpi p, q, mod;
    mbedtls_mpi_init(&p);
    mbedtls_mpi_init(&q);
    mbedtls_mpi_init(&mod);

    if (mbedtls_mpi_read_binary(&p, key->p, pq_len) == 0 &&
        mbedtls_mpi_read_binary(&q, key->q, pq_len) == 0 &&
        mbedtls_mpi_mul_mpi(&mod, &p, &q) == 0 &&
        mbedtls_mpi_write_binary(&mod, n, n_len) == 0) {
        ret = 0;
    }

    mbedtls_mpi_free(&p);
    mbedtls_mpi_free(&q);
    mbedtls_mpi_free(&mod);
    return ret;
}

int rsa_private(const rsa_key_t *key, const uint8_t *input, uint8_t *output)
{
    if (key == NULL || input == NULL || output == NULL ||
        (key->nbits != 2048 && key->nbits != 3072 && key->nbits != 4096)) {
        return -1;
    }
    if (verikey_rsa_is_envelope(key)) {
        /* Phase 4 SE050 hardware dispatch point */
        ESP_LOGE(TAG, "SE050 RSA envelope encountered in Phase 1 software HAL");
        return -1;
    }

    int ret = -1;
    const size_t pq_len = key->nbits / 16;
    mbedtls_rsa_context rsa;
    mbedtls_mpi p1, q1, phi;
    mbedtls_rsa_init(&rsa);
    mbedtls_mpi_init(&p1);
    mbedtls_mpi_init(&q1);
    mbedtls_mpi_init(&phi);

    if (mbedtls_mpi_read_binary(&rsa.MBEDTLS_PRIVATE(P), key->p, pq_len) != 0 ||
        mbedtls_mpi_read_binary(&rsa.MBEDTLS_PRIVATE(Q), key->q, pq_len) != 0 ||
        mbedtls_mpi_read_binary(&rsa.MBEDTLS_PRIVATE(E), key->e, E_LENGTH) != 0 ||
        mbedtls_mpi_mul_mpi(&rsa.MBEDTLS_PRIVATE(N), &rsa.MBEDTLS_PRIVATE(P), &rsa.MBEDTLS_PRIVATE(Q)) != 0 ||
        mbedtls_mpi_sub_int(&p1, &rsa.MBEDTLS_PRIVATE(P), 1) != 0 ||
        mbedtls_mpi_sub_int(&q1, &rsa.MBEDTLS_PRIVATE(Q), 1) != 0 ||
        mbedtls_mpi_mul_mpi(&phi, &p1, &q1) != 0 ||
        mbedtls_mpi_inv_mod(&rsa.MBEDTLS_PRIVATE(D), &rsa.MBEDTLS_PRIVATE(E), &phi) != 0 ||
        mbedtls_mpi_read_binary(&rsa.MBEDTLS_PRIVATE(DP), key->dp, pq_len) != 0 ||
        mbedtls_mpi_read_binary(&rsa.MBEDTLS_PRIVATE(DQ), key->dq, pq_len) != 0 ||
        mbedtls_mpi_read_binary(&rsa.MBEDTLS_PRIVATE(QP), key->qinv, pq_len) != 0) {
        goto cleanup;
    }
    rsa.MBEDTLS_PRIVATE(len) = key->nbits / 8;
    if (mbedtls_rsa_check_privkey(&rsa) != 0) {
        goto cleanup;
    }
    if (mbedtls_rsa_private(&rsa, mbedtls_rnd, NULL, input, output) == 0) {
        ret = 0;
    }

cleanup:
    mbedtls_mpi_free(&p1);
    mbedtls_mpi_free(&q1);
    mbedtls_mpi_free(&phi);
    mbedtls_rsa_free(&rsa);
    return ret;
}

/* ---------- PSA Hardware-Accelerated AES-ECB/CBC Overrides ----------
 * ESP-IDF v6.1.1 enables PSA_ALG_CBC_NO_PADDING (hardware AES on ESP32-S3)
 * but omits PSA_WANT_ALG_ECB_NO_PADDING, causing canokey-crypto's aes.c
 * (which calls PSA_ALG_ECB_NO_PADDING) to fail with PSA_ERROR_NOT_SUPPORTED.
 * Single-block AES-CBC with a zero IV is mathematically identical to AES-ECB.
 */

static int psa_aes_cbc_op(bool encrypt, size_t keybits, const uint8_t *key,
                          const uint8_t iv[AES_BLOCK_SIZE],
                          const uint8_t *in, uint8_t *out, size_t len)
{
    if (key == NULL || iv == NULL || in == NULL || out == NULL || (len % AES_BLOCK_SIZE) != 0) {
        return -1;
    }
    if (len == 0) {
        return 0;
    }

    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&attr, keybits);
    psa_set_key_usage_flags(&attr, encrypt ? PSA_KEY_USAGE_ENCRYPT : PSA_KEY_USAGE_DECRYPT);
    psa_set_key_algorithm(&attr, PSA_ALG_CBC_NO_PADDING);

    psa_key_id_t id = 0;
    if (psa_import_key(&attr, key, keybits / 8, &id) != PSA_SUCCESS) {
        return -1;
    }

    psa_cipher_operation_t op = PSA_CIPHER_OPERATION_INIT;
    psa_status_t st = encrypt ? psa_cipher_encrypt_setup(&op, id, PSA_ALG_CBC_NO_PADDING)
                              : psa_cipher_decrypt_setup(&op, id, PSA_ALG_CBC_NO_PADDING);
    if (st == PSA_SUCCESS) {
        st = psa_cipher_set_iv(&op, iv, AES_BLOCK_SIZE);
    }

    size_t out_len = 0, fin_len = 0;
    if (st == PSA_SUCCESS) {
        st = psa_cipher_update(&op, in, len, out, len, &out_len);
    }
    if (st == PSA_SUCCESS) {
        st = psa_cipher_finish(&op, out + out_len, len - out_len, &fin_len);
    }

    psa_cipher_abort(&op);
    psa_destroy_key(id);
    return (st == PSA_SUCCESS && (out_len + fin_len) == len) ? 0 : -1;
}

static int psa_aes_ecb_block(bool encrypt, size_t keybits, const uint8_t *in, uint8_t *out, const uint8_t *key)
{
    static const uint8_t zero_iv[AES_BLOCK_SIZE] = {0};
    return psa_aes_cbc_op(encrypt, keybits, key, zero_iv, in, out, AES_BLOCK_SIZE);
}

int aes128_enc(const uint8_t *in, uint8_t *out, const uint8_t *key) { return psa_aes_ecb_block(true,  128, in, out, key); }
int aes128_dec(const uint8_t *in, uint8_t *out, const uint8_t *key) { return psa_aes_ecb_block(false, 128, in, out, key); }
int aes192_enc(const uint8_t *in, uint8_t *out, const uint8_t *key) { return psa_aes_ecb_block(true,  192, in, out, key); }
int aes192_dec(const uint8_t *in, uint8_t *out, const uint8_t *key) { return psa_aes_ecb_block(false, 192, in, out, key); }
int aes256_enc(const uint8_t *in, uint8_t *out, const uint8_t *key) { return psa_aes_ecb_block(true,  256, in, out, key); }
int aes256_dec(const uint8_t *in, uint8_t *out, const uint8_t *key) { return psa_aes_ecb_block(false, 256, in, out, key); }

int aes_crypt(aes_mode_t mode, aes_operation_t operation, aes_key_size_t key_size,
              const uint8_t *key, const uint8_t iv[AES_BLOCK_SIZE],
              const uint8_t *in, uint8_t *out, size_t len)
{
    size_t keybits = 0;
    switch (key_size) {
    case AES_KEY_128: keybits = 128; break;
    case AES_KEY_192: keybits = 192; break;
    case AES_KEY_256: keybits = 256; break;
    default: return -1;
    }
    if (operation != AES_OP_ENCRYPT && operation != AES_OP_DECRYPT) return -1;
    if ((len % AES_BLOCK_SIZE) != 0) return -1;
    if (len == 0) return 0;
    if (in == NULL || out == NULL || key == NULL) return -1;

    const bool enc = (operation == AES_OP_ENCRYPT);
    if (mode == AES_MODE_CBC) {
        if (iv == NULL) return -1;
        return psa_aes_cbc_op(enc, keybits, key, iv, in, out, len);
    }
    if (mode == AES_MODE_ECB) {
        for (size_t off = 0; off < len; off += AES_BLOCK_SIZE) {
            if (psa_aes_ecb_block(enc, keybits, in + off, out + off, key) != 0) {
                return -1;
            }
        }
        return 0;
    }
    return -1;
}

/* ---------- PSA One-Shot HMAC Helper (used by OATH & Envelope) ---------- */

static bool psa_hmac_oneshot(psa_algorithm_t hash_alg,
                             const uint8_t *key, size_t keylen,
                             const uint8_t *msg, size_t msglen,
                             uint8_t *out, size_t out_size)
{
    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_HMAC);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_SIGN_MESSAGE);
    psa_set_key_algorithm(&attr, PSA_ALG_HMAC(hash_alg));

    psa_key_id_t id = 0;
    if (psa_import_key(&attr, key, keylen, &id) != PSA_SUCCESS) {
        return false;
    }
    size_t mac_len = 0;
    psa_status_t st = psa_mac_compute(id, PSA_ALG_HMAC(hash_alg),
                                      msg, msglen, out, out_size, &mac_len);
    psa_destroy_key(id);
    return st == PSA_SUCCESS && mac_len == out_size;
}

/* ---------- Applet Lifecycle Hooks (Phase 1 PSA -> Phase 4 SE050) ---------- */

esp_err_t verikey_crypto_import_key(verikey_applet_id_t applet_id,
                                    const uint8_t *slot_ctx, size_t slot_ctx_len,
                                    key_type_t key_type,
                                    const void *raw_key_material, size_t raw_len,
                                    uint8_t *out_storage_buf, size_t out_storage_len)
{
    (void)applet_id;
    (void)slot_ctx;
    (void)slot_ctx_len;
    (void)key_type;
    if (raw_key_material == NULL || out_storage_buf == NULL || raw_len > out_storage_len) {
        return ESP_ERR_INVALID_ARG;
    }
    /* Phase 1: store raw key material in record-encrypted LittleFS; Phase 4 imports into SE050 and writes envelope */
    memcpy(out_storage_buf, raw_key_material, raw_len);
    return ESP_OK;
}

esp_err_t verikey_crypto_delete_key(verikey_applet_id_t applet_id,
                                    const uint8_t *slot_ctx, size_t slot_ctx_len,
                                    const uint8_t *stored_buf, size_t stored_len)
{
    uint32_t obj_id = 0;
    if (stored_buf != NULL && stored_len >= VERIKEY_ENVELOPE_SIZE &&
        verikey_envelope_verify(stored_buf, applet_id, slot_ctx, slot_ctx_len, &obj_id)) {
        ESP_LOGI(TAG, "Delete hook for SE050 object 0x%08" PRIx32 " (Phase 4)", obj_id);
    }
    return ESP_OK;
}

esp_err_t verikey_crypto_wrap_ephemeral(const uint8_t *plaintext, size_t pt_len,
                                        const uint8_t *aad, size_t aad_len,
                                        uint8_t *out_wrapped, size_t *out_len)
{
    if (plaintext == NULL || out_wrapped == NULL || out_len == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    const size_t needed = VK_WRAP_NONCE_LEN + pt_len + VK_WRAP_TAG_LEN;
    if (*out_len < needed) {
        return ESP_ERR_INVALID_SIZE;
    }

    uint8_t *nonce = out_wrapped;
    uint8_t *ct = out_wrapped + VK_WRAP_NONCE_LEN;
    random_buffer(nonce, VK_WRAP_NONCE_LEN);

    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&attr, 256);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_ENCRYPT);
    psa_set_key_algorithm(&attr, PSA_ALG_GCM);

    psa_key_id_t id = 0;
    if (psa_import_key(&attr, s_ephemeral_wrap_key, sizeof(s_ephemeral_wrap_key), &id) != PSA_SUCCESS) {
        return ESP_FAIL;
    }
    size_t ct_len = 0;
    psa_status_t st = psa_aead_encrypt(id, PSA_ALG_GCM,
                                       nonce, VK_WRAP_NONCE_LEN,
                                       aad, aad_len,
                                       plaintext, pt_len,
                                       ct, pt_len + VK_WRAP_TAG_LEN, &ct_len);
    psa_destroy_key(id);
    if (st != PSA_SUCCESS) {
        return ESP_FAIL;
    }
    *out_len = VK_WRAP_NONCE_LEN + ct_len;
    return ESP_OK;
}

esp_err_t verikey_crypto_unwrap_ephemeral(const uint8_t *wrapped, size_t wrapped_len,
                                          const uint8_t *aad, size_t aad_len,
                                          uint8_t *out_plaintext, size_t *out_len)
{
    if (wrapped == NULL || out_plaintext == NULL || out_len == NULL ||
        wrapped_len < VK_WRAP_NONCE_LEN + VK_WRAP_TAG_LEN) {
        return ESP_ERR_INVALID_ARG;
    }

    const uint8_t *nonce = wrapped;
    const uint8_t *ct = wrapped + VK_WRAP_NONCE_LEN;
    const size_t ct_len = wrapped_len - VK_WRAP_NONCE_LEN;

    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&attr, 256);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_DECRYPT);
    psa_set_key_algorithm(&attr, PSA_ALG_GCM);

    psa_key_id_t id = 0;
    if (psa_import_key(&attr, s_ephemeral_wrap_key, sizeof(s_ephemeral_wrap_key), &id) != PSA_SUCCESS) {
        return ESP_FAIL;
    }
    size_t pt_len = 0;
    psa_status_t st = psa_aead_decrypt(id, PSA_ALG_GCM,
                                       nonce, VK_WRAP_NONCE_LEN,
                                       aad, aad_len,
                                       ct, ct_len,
                                       out_plaintext, *out_len, &pt_len);
    psa_destroy_key(id);
    if (st != PSA_SUCCESS) {
        return ESP_ERR_INVALID_MAC;
    }
    *out_len = pt_len;
    return ESP_OK;
}

esp_err_t verikey_crypto_oath_hmac(uint8_t alg,
                                   const uint8_t *key, size_t key_len,
                                   const uint8_t *msg, size_t msg_len,
                                   uint8_t *out_mac, size_t *out_mac_len)
{
    if (key == NULL || msg == NULL || out_mac == NULL || out_mac_len == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    switch (alg & 0x0F) {
    case 0x01: /* OATH_ALG_SHA1 */
        if (*out_mac_len < SHA1_DIGEST_LENGTH) return ESP_ERR_INVALID_SIZE;
        if (!psa_hmac_oneshot(PSA_ALG_SHA_1, key, key_len, msg, msg_len, out_mac, SHA1_DIGEST_LENGTH)) {
            hmac_sha1(key, key_len, msg, msg_len, out_mac);
        }
        *out_mac_len = SHA1_DIGEST_LENGTH;
        return ESP_OK;
    case 0x02: /* OATH_ALG_SHA256 */
        if (*out_mac_len < SHA256_DIGEST_LENGTH) return ESP_ERR_INVALID_SIZE;
        if (!psa_hmac_oneshot(PSA_ALG_SHA_256, key, key_len, msg, msg_len, out_mac, SHA256_DIGEST_LENGTH)) {
            hmac_sha256(key, key_len, msg, msg_len, out_mac);
        }
        *out_mac_len = SHA256_DIGEST_LENGTH;
        return ESP_OK;
    case 0x03: /* OATH_ALG_SHA512 */
        if (*out_mac_len < SHA512_DIGEST_LENGTH) return ESP_ERR_INVALID_SIZE;
        if (!psa_hmac_oneshot(PSA_ALG_SHA_512, key, key_len, msg, msg_len, out_mac, SHA512_DIGEST_LENGTH)) {
            hmac_sha512(key, key_len, msg, msg_len, out_mac);
        }
        *out_mac_len = SHA512_DIGEST_LENGTH;
        return ESP_OK;
    default:
        return ESP_ERR_NOT_SUPPORTED;
    }
}

esp_err_t verikey_crypto_reconcile_orphans(void)
{
    /* Phase 1: no external SE050 NVM objects to reconcile; Phase 4 scans LittleFS vs SE050 */
    return ESP_OK;
}
