/*
 * VeriKey STM32U585 Phase 3 Non-TF-M (TZEN=0) Crypto HAL
 *
 * - Temporary TZEN=0 bring-up backend using Zephyr PSA Crypto (mbedTLS 3.6.7)
 *   + STM32U585 hardware TRNG (CONFIG_ENTROPY_GENERATOR=y) + AES-ECB-via-CBC-zero-IV
 *   shim. Replaced in Phase 5 by TF-M hardware RoT (`hal_crypto_tfm.c`).
 * - Persistent keys (`env_mac_key`, `wrap_aes_key`, `lfs_mk`) live in pre-mount
 *   ZMS (`kv_partition`) and fail closed on storage error (zero RAM fallback).
 * - Strong overrides of canokey-crypto weak symbols:
 *     random32, random_buffer
 *     K__short_weierstrass_{generate,verify_private_key,complete_key,sign,ecdh}
 *     rsa_{generate_key,get_public_key,private}
 *     aes{128,192,256}_{enc,dec}, aes_crypt
 */

#define MBEDTLS_ALLOW_PRIVATE_ACCESS

#include "vk_hal_crypto.h"
#include "vk_hal_platform.h"
#include "vk_hal_storage.h"
#include "vk_ed25519.h"

#include <inttypes.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/entropy.h>
#include <zephyr/logging/log.h>
#include <zephyr/random/random.h>

#include <psa/crypto.h>
#include <mbedtls/bignum.h>
#include <mbedtls/ecp.h>
#include <mbedtls/entropy.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/rsa.h>

#include <aes.h>
#include <ecc.h>
#include <hmac.h>
#include <memzero.h>
#include <rand.h>
#include <rsa.h>

LOG_MODULE_REGISTER(vk_stm32_crypto, LOG_LEVEL_INF);

#define VK_KV_CRYPTO_NS         "vk_crypto"
#define VK_KV_ENV_MAC_KEY       "env_mac_key"
#define VK_KV_WRAP_KEY          "wrap_aes_key"
#define VK_KV_LFS_NS            "vk_lfs"
#define VK_KV_LFS_MK            "lfs_mk"

#define VK_WRAP_NONCE_LEN       12u
#define VK_WRAP_TAG_LEN         16u

static bool s_hal_initialized = false;
static uint8_t s_envelope_mac_key[32];
static uint8_t s_ephemeral_wrap_key[32];
static uint8_t s_lfs_master_key[32];

static void crypto_shutdown_zeroize(void)
{
    vk_zeroize(s_envelope_mac_key, sizeof(s_envelope_mac_key));
    vk_zeroize(s_ephemeral_wrap_key, sizeof(s_ephemeral_wrap_key));
    vk_zeroize(s_lfs_master_key, sizeof(s_lfs_master_key));
    s_hal_initialized = false;
}

static vk_err_t load_or_create_kv_key(const char *ns, const char *key_name, uint8_t out[32])
{
    size_t len = 32u;
    vk_err_t err = vk_kv_get(ns, key_name, out, &len);
    if (err == VK_OK && len == 32u) {
        return VK_OK;
    }
    if (err != VK_ERR_NOT_FOUND) {
        vk_zeroize(out, 32u);
        return (err == VK_OK) ? VK_ERR_FLASH : err;
    }
    err = vk_rng_fill(out, 32u);
    if (err != VK_OK) {
        vk_zeroize(out, 32u);
        return err;
    }
    return vk_kv_set(ns, key_name, out, 32u);
}

vk_err_t vk_crypto_hal_init(void)
{
    if (s_hal_initialized) {
        return VK_OK;
    }

    const struct device *entropy_dev = DEVICE_DT_GET(DT_CHOSEN(zephyr_entropy));
    if (!device_is_ready(entropy_dev)) {
        LOG_ERR("STM32 hardware TRNG device not ready");
        return VK_ERR_CRYPTO;
    }

    psa_status_t st = psa_crypto_init();
    if (st != PSA_SUCCESS) {
        LOG_ERR("psa_crypto_init failed: %d", (int)st);
        return VK_ERR_CRYPTO;
    }

    /* Fail closed on pre-mount ZMS KV error (zero silent ephemeral RAM fallback) */
    vk_err_t err = load_or_create_kv_key(VK_KV_CRYPTO_NS, VK_KV_ENV_MAC_KEY, s_envelope_mac_key);
    if (err == VK_OK) {
        err = load_or_create_kv_key(VK_KV_CRYPTO_NS, VK_KV_WRAP_KEY, s_ephemeral_wrap_key);
    }
    if (err == VK_OK) {
        err = load_or_create_kv_key(VK_KV_LFS_NS, VK_KV_LFS_MK, s_lfs_master_key);
    }
    if (err != VK_OK) {
        LOG_ERR("Persistent crypto key init FAILED (%s) — failing closed", vk_err_to_name(err));
        vk_zeroize(s_envelope_mac_key, sizeof(s_envelope_mac_key));
        vk_zeroize(s_ephemeral_wrap_key, sizeof(s_ephemeral_wrap_key));
        vk_zeroize(s_lfs_master_key, sizeof(s_lfs_master_key));
        return err;
    }

    if (vk_register_shutdown_cb(crypto_shutdown_zeroize) != VK_OK) {
        LOG_WRN("Could not register crypto key shutdown zeroizer");
    }

    vk_ed25519_link_anchor();
    s_hal_initialized = true;
    LOG_INF("VeriKey STM32U585 Non-TF-M Crypto HAL ready (PSA + standalone Ed25519 + HW TRNG)");
    return VK_OK;
}

vk_err_t vk_crypto_get_caps(vk_crypto_caps_t *out_caps)
{
    if (out_caps == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    memset(out_caps, 0, sizeof(*out_caps));
    out_caps->hw_rot_present = false; /* TZEN=0 bring-up; Phase 5 TF-M flips to true */
    out_caps->hw_p256_non_exportable = false;
    out_caps->hw_rsa_crt = false;
    out_caps->hw_secp256k1 = false;
    out_caps->hw_trng = true;
    out_caps->hw_monotonic_counter = false;
    out_caps->hw_factory_attestation = false;
    out_caps->lfs_key_isolated = false;
    return VK_OK;
}

/* ---------- Hardware TRNG (Independent of ADC on STM32U585) ---------- */

vk_err_t vk_rng_lock_for_adc(uint32_t timeout_ms)
{
    ARG_UNUSED(timeout_ms);
    return VK_OK;
}

void vk_rng_unlock_after_adc(void)
{
}

vk_err_t vk_rng_fill(uint8_t *buf, size_t len)
{
    if (buf == NULL || len == 0u) {
        return VK_ERR_INVALID_ARG;
    }
    int rc = -1;
    for (int attempt = 0; attempt < 3; ++attempt) {
        rc = sys_csrand_get(buf, len);
        if (rc == 0) {
            return VK_OK;
        }
    }
    vk_zeroize(buf, len);
    LOG_ERR("STM32 hardware TRNG sys_csrand_get(len=%zu) failed: %d", len, rc);
    return VK_ERR_CRYPTO;
}

static void vk_rng_fill_or_fail_closed(uint8_t *buf, size_t len)
{
    if (vk_rng_fill(buf, len) != VK_OK) {
        LOG_ERR("Fatal hardware TRNG failure — failing closed via cold reboot");
        vk_reboot();
    }
}

static int stm32_mbedtls_rng(void *ctx, unsigned char *out, size_t len)
{
    ARG_UNUSED(ctx);
    if (len == 0u) {
        return 0;
    }
    if (vk_rng_fill(out, len) != VK_OK) {
        return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
    }
    return 0;
}

uint32_t vk_rng_u32(void)
{
    uint32_t val = 0u;
    vk_rng_fill_or_fail_closed((uint8_t *)&val, sizeof(val));
    return val;
}

/* Strong overrides of canokey-crypto RNG */
uint32_t random32(void)
{
    return vk_rng_u32();
}

void random_buffer(uint8_t *buf, size_t len)
{
    if (buf != NULL && len > 0u) {
        vk_rng_fill_or_fail_closed(buf, len);
    }
}

/* ---------- Managed LittleFS AES-256-GCM Record Encryption ---------- */

vk_err_t vk_crypto_lfs_encrypt(const char *record_id,
                               const uint8_t *plaintext, size_t pt_len,
                               uint8_t *out_buf, size_t *inout_len)
{
    if (!s_hal_initialized) {
        return VK_ERR_STATE;
    }
    if (record_id == NULL || plaintext == NULL || out_buf == NULL || inout_len == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    if (*inout_len < VK_LFS_AEAD_OVERHEAD || pt_len > *inout_len - VK_LFS_AEAD_OVERHEAD) {
        return VK_ERR_NO_MEM;
    }

    out_buf[0] = VK_LFS_AEAD_MAGIC_0;
    out_buf[1] = VK_LFS_AEAD_MAGIC_1;
    out_buf[2] = VK_LFS_AEAD_VERSION;
    uint8_t *nonce = out_buf + VK_LFS_AEAD_HEADER_LEN;
    uint8_t *ct = nonce + VK_LFS_AEAD_NONCE_LEN;
    if (vk_rng_fill(nonce, VK_LFS_AEAD_NONCE_LEN) != VK_OK) {
        return VK_ERR_CRYPTO;
    }

    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&attr, 256);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_ENCRYPT);
    psa_set_key_algorithm(&attr, PSA_ALG_GCM);

    psa_key_id_t id = 0;
    if (psa_import_key(&attr, s_lfs_master_key, sizeof(s_lfs_master_key), &id) != PSA_SUCCESS) {
        return VK_ERR_CRYPTO;
    }
    size_t ct_len = 0;
    psa_status_t st = psa_aead_encrypt(id, PSA_ALG_GCM,
                                       nonce, VK_LFS_AEAD_NONCE_LEN,
                                       (const uint8_t *)record_id, strlen(record_id),
                                       plaintext, pt_len,
                                       ct, pt_len + VK_LFS_AEAD_TAG_LEN, &ct_len);
    psa_destroy_key(id);
    if (st != PSA_SUCCESS) {
        return VK_ERR_CRYPTO;
    }
    *inout_len = VK_LFS_AEAD_HEADER_LEN + VK_LFS_AEAD_NONCE_LEN + ct_len;
    return VK_OK;
}

vk_err_t vk_crypto_lfs_decrypt(const char *record_id,
                               const uint8_t *ciphertext, size_t ct_len,
                               uint8_t *out_buf, size_t *inout_len)
{
    if (!s_hal_initialized) {
        return VK_ERR_STATE;
    }
    if (record_id == NULL || ciphertext == NULL || out_buf == NULL || inout_len == NULL ||
        ct_len < VK_LFS_AEAD_OVERHEAD) {
        return VK_ERR_INVALID_ARG;
    }
    if (ciphertext[0] != VK_LFS_AEAD_MAGIC_0 ||
        ciphertext[1] != VK_LFS_AEAD_MAGIC_1 ||
        ciphertext[2] != VK_LFS_AEAD_VERSION) {
        return VK_ERR_AUTH;
    }

    const uint8_t *nonce = ciphertext + VK_LFS_AEAD_HEADER_LEN;
    const uint8_t *ct = nonce + VK_LFS_AEAD_NONCE_LEN;
    const size_t enc_len = ct_len - (VK_LFS_AEAD_HEADER_LEN + VK_LFS_AEAD_NONCE_LEN);

    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&attr, 256);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_DECRYPT);
    psa_set_key_algorithm(&attr, PSA_ALG_GCM);

    psa_key_id_t id = 0;
    if (psa_import_key(&attr, s_lfs_master_key, sizeof(s_lfs_master_key), &id) != PSA_SUCCESS) {
        return VK_ERR_CRYPTO;
    }
    size_t pt_len = 0;
    psa_status_t st = psa_aead_decrypt(id, PSA_ALG_GCM,
                                       nonce, VK_LFS_AEAD_NONCE_LEN,
                                       (const uint8_t *)record_id, strlen(record_id),
                                       ct, enc_len,
                                       out_buf, *inout_len, &pt_len);
    psa_destroy_key(id);
    if (st != PSA_SUCCESS) {
        return VK_ERR_AUTH;
    }
    *inout_len = pt_len;
    return VK_OK;
}

/* ---------- Envelope MAC & SHA-256 ---------- */

vk_err_t vk_crypto_envelope_mac(const uint8_t objid_be[VK_ENVELOPE_OBJID_LEN],
                                vk_applet_id_t applet_id,
                                const uint8_t *slot_ctx, size_t slot_ctx_len,
                                uint8_t out_mac[VK_ENVELOPE_MAC_LEN])
{
    if (!s_hal_initialized) {
        return VK_ERR_STATE;
    }
    if (objid_be == NULL || out_mac == NULL) {
        return VK_ERR_INVALID_ARG;
    }

    uint8_t full_mac[32];
    HMAC_SHA256_CTX ctx;
    uint8_t app_byte = (uint8_t)applet_id;

    hmac_sha256_Init(&ctx, s_envelope_mac_key, sizeof(s_envelope_mac_key));
    hmac_sha256_Update(&ctx, objid_be, VK_ENVELOPE_OBJID_LEN);
    hmac_sha256_Update(&ctx, &app_byte, 1u);
    if (slot_ctx != NULL && slot_ctx_len > 0u) {
        hmac_sha256_Update(&ctx, slot_ctx, slot_ctx_len);
    }
    hmac_sha256_Final(&ctx, full_mac);
    memcpy(out_mac, full_mac, VK_ENVELOPE_MAC_LEN);
    vk_zeroize(full_mac, sizeof(full_mac));
    vk_zeroize(&ctx, sizeof(ctx));
    return VK_OK;
}

vk_err_t vk_crypto_sha256(const uint8_t *data, size_t len, uint8_t out_digest[32])
{
    if (out_digest == NULL || (data == NULL && len != 0u)) {
        return VK_ERR_INVALID_ARG;
    }
    size_t hash_len = 0;
    psa_status_t st = psa_hash_compute(PSA_ALG_SHA_256, data, len, out_digest, 32u, &hash_len);
    return (st == PSA_SUCCESS && hash_len == 32u) ? VK_OK : VK_ERR_CRYPTO;
}

/* ---------- PSA Short-Weierstrass ECC Overrides ---------- */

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
        vk_zeroize(key, sizeof(*key));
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

    if (vk_envelope_is_magic(key->pri, sizeof(key->pri))) {
        LOG_ERR("Hardware RoT ECC envelope encountered in Non-TF-M build");
        return -1;
    }

    if (len == 0 || len > 66u) {
        return -1;
    }
    if (type != SECP521R1 && len > 64u) {
        return -1;
    }

    uint8_t digest_copy[66];
    memcpy(digest_copy, data_or_digest, len);

    const uint8_t *hash_ptr = digest_copy;
    size_t hash_len = len;
    psa_algorithm_t alg = PSA_ALG_ECDSA_ANY;

    if (type == SECP521R1 && len == 66u) {
        if (digest_copy[0] == 0u && digest_copy[1] == 0u) {
            hash_ptr = digest_copy + 2u;
            hash_len = 64u;
            alg = PSA_ALG_ECDSA(PSA_ALG_SHA_512);
        } else {
            hash_ptr = digest_copy + 1u;
            hash_len = 65u;
            alg = PSA_ALG_ECDSA_ANY;
        }
    } else if (len == 32u) {
        alg = PSA_ALG_ECDSA(PSA_ALG_SHA_256);
    } else if (len == 48u) {
        alg = PSA_ALG_ECDSA(PSA_ALG_SHA_384);
    } else if (len == 64u) {
        alg = PSA_ALG_ECDSA(PSA_ALG_SHA_512);
    } else if (len == 20u) {
        alg = PSA_ALG_ECDSA(PSA_ALG_SHA_1);
    }

    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_ECC_KEY_PAIR(fam));
    psa_set_key_bits(&attr, bits);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_SIGN_HASH);
    psa_set_key_algorithm(&attr, alg);

    psa_key_id_t id = 0;
    psa_status_t st = psa_import_key(&attr, key->pri, coord, &id);
    if (st != PSA_SUCCESS) {
        vk_zeroize(digest_copy, sizeof(digest_copy));
        return -1;
    }

    size_t sig_len = 0;
    st = psa_sign_hash(id, alg, hash_ptr, hash_len, sig, 2 * coord, &sig_len);
    psa_destroy_key(id);
    vk_zeroize(digest_copy, sizeof(digest_copy));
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
    if (vk_envelope_is_magic(priv_key, coord)) {
        LOG_ERR("Hardware RoT ECC envelope encountered in ECDH in Non-TF-M build");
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

/* ---------- mbedTLS 3.6 RSA CRT Overrides ---------- */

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

    if (mbedtls_rsa_gen_key(&rsa, stm32_mbedtls_rng, NULL, nbits, 65537) != 0) {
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
    if (ret != 0) {
        vk_zeroize(key, sizeof(*key));
    }
    mbedtls_rsa_free(&rsa);
    return ret;
}

int rsa_get_public_key(rsa_key_t *key, uint8_t *n)
{
    if (key == NULL || n == NULL ||
        (key->nbits != 2048 && key->nbits != 3072 && key->nbits != 4096)) {
        return -1;
    }
    if (vk_rsa_is_envelope(key->p, sizeof(key->p))) {
        LOG_ERR("Hardware RoT RSA envelope modulus fetch in Non-TF-M build");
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
    if (vk_rsa_is_envelope(key->p, sizeof(key->p))) {
        LOG_ERR("Hardware RoT RSA envelope encountered in Non-TF-M build");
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
    if (mbedtls_rsa_private(&rsa, stm32_mbedtls_rng, NULL, input, output) == 0) {
        ret = 0;
    }

cleanup:
    mbedtls_mpi_free(&p1);
    mbedtls_mpi_free(&q1);
    mbedtls_mpi_free(&phi);
    mbedtls_rsa_free(&rsa);
    return ret;
}

/* ---------- PSA AES-CBC + AES-ECB-via-CBC-Zero-IV Shim ---------- */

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

/* ---------- PSA One-Shot HMAC Helper & Applet Lifecycle Hooks ---------- */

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

vk_err_t vk_crypto_import_key(vk_applet_id_t applet_id,
                              const uint8_t *slot_ctx, size_t slot_ctx_len,
                              vk_key_type_t key_type,
                              const void *raw_key_material, size_t raw_len,
                              uint8_t *out_storage_buf, size_t out_storage_len)
{
    ARG_UNUSED(applet_id);
    ARG_UNUSED(slot_ctx);
    ARG_UNUSED(slot_ctx_len);
    ARG_UNUSED(key_type);
    if (raw_key_material == NULL || out_storage_buf == NULL || raw_len > out_storage_len) {
        return VK_ERR_INVALID_ARG;
    }
    memcpy(out_storage_buf, raw_key_material, raw_len);
    return VK_OK;
}

vk_err_t vk_crypto_delete_key(vk_applet_id_t applet_id,
                              const uint8_t *slot_ctx, size_t slot_ctx_len,
                              const uint8_t *stored_buf, size_t stored_len)
{
    uint32_t obj_id = 0;
    if (stored_buf != NULL && stored_len >= VK_ENVELOPE_SIZE &&
        vk_envelope_verify(stored_buf, applet_id, slot_ctx, slot_ctx_len, &obj_id)) {
        LOG_INF("Delete hook for hardware RoT object 0x%08" PRIx32, obj_id);
    }
    return VK_OK;
}

vk_err_t vk_crypto_wrap_ephemeral(const uint8_t *plaintext, size_t pt_len,
                                  const uint8_t *aad, size_t aad_len,
                                  uint8_t *out_wrapped, size_t *inout_len)
{
    if (!s_hal_initialized) {
        return VK_ERR_STATE;
    }
    if (plaintext == NULL || out_wrapped == NULL || inout_len == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    const size_t overhead = VK_WRAP_NONCE_LEN + VK_WRAP_TAG_LEN;
    if (*inout_len < overhead || pt_len > *inout_len - overhead) {
        return VK_ERR_NO_MEM;
    }

    uint8_t *nonce = out_wrapped;
    uint8_t *ct = out_wrapped + VK_WRAP_NONCE_LEN;
    if (vk_rng_fill(nonce, VK_WRAP_NONCE_LEN) != VK_OK) {
        return VK_ERR_CRYPTO;
    }

    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&attr, 256);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_ENCRYPT);
    psa_set_key_algorithm(&attr, PSA_ALG_GCM);

    psa_key_id_t id = 0;
    if (psa_import_key(&attr, s_ephemeral_wrap_key, sizeof(s_ephemeral_wrap_key), &id) != PSA_SUCCESS) {
        return VK_ERR_CRYPTO;
    }
    size_t ct_len = 0;
    psa_status_t st = psa_aead_encrypt(id, PSA_ALG_GCM,
                                       nonce, VK_WRAP_NONCE_LEN,
                                       aad, aad_len,
                                       plaintext, pt_len,
                                       ct, pt_len + VK_WRAP_TAG_LEN, &ct_len);
    psa_destroy_key(id);
    if (st != PSA_SUCCESS) {
        return VK_ERR_CRYPTO;
    }
    *inout_len = VK_WRAP_NONCE_LEN + ct_len;
    return VK_OK;
}

vk_err_t vk_crypto_unwrap_ephemeral(const uint8_t *wrapped, size_t wrapped_len,
                                    const uint8_t *aad, size_t aad_len,
                                    uint8_t *out_plaintext, size_t *inout_len)
{
    if (!s_hal_initialized) {
        return VK_ERR_STATE;
    }
    if (wrapped == NULL || out_plaintext == NULL || inout_len == NULL ||
        wrapped_len < VK_WRAP_NONCE_LEN + VK_WRAP_TAG_LEN) {
        return VK_ERR_INVALID_ARG;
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
        return VK_ERR_CRYPTO;
    }
    size_t pt_len = 0;
    psa_status_t st = psa_aead_decrypt(id, PSA_ALG_GCM,
                                       nonce, VK_WRAP_NONCE_LEN,
                                       aad, aad_len,
                                       ct, ct_len,
                                       out_plaintext, *inout_len, &pt_len);
    psa_destroy_key(id);
    if (st != PSA_SUCCESS) {
        return VK_ERR_AUTH;
    }
    *inout_len = pt_len;
    return VK_OK;
}

vk_err_t vk_crypto_oath_hmac(uint8_t alg,
                             const uint8_t *key, size_t key_len,
                             const uint8_t *msg, size_t msg_len,
                             uint8_t *out_mac, size_t *inout_mac_len)
{
    if (key == NULL || msg == NULL || out_mac == NULL || inout_mac_len == NULL) {
        return VK_ERR_INVALID_ARG;
    }
    switch (alg & 0x0Fu) {
    case 0x01u: /* OATH_ALG_SHA1 */
        if (*inout_mac_len < SHA1_DIGEST_LENGTH) return VK_ERR_NO_MEM;
        if (!psa_hmac_oneshot(PSA_ALG_SHA_1, key, key_len, msg, msg_len, out_mac, SHA1_DIGEST_LENGTH)) {
            hmac_sha1(key, key_len, msg, msg_len, out_mac);
        }
        *inout_mac_len = SHA1_DIGEST_LENGTH;
        return VK_OK;
    case 0x02u: /* OATH_ALG_SHA256 */
        if (*inout_mac_len < SHA256_DIGEST_LENGTH) return VK_ERR_NO_MEM;
        if (!psa_hmac_oneshot(PSA_ALG_SHA_256, key, key_len, msg, msg_len, out_mac, SHA256_DIGEST_LENGTH)) {
            hmac_sha256(key, key_len, msg, msg_len, out_mac);
        }
        *inout_mac_len = SHA256_DIGEST_LENGTH;
        return VK_OK;
    case 0x03u: /* OATH_ALG_SHA512 */
        if (*inout_mac_len < SHA512_DIGEST_LENGTH) return VK_ERR_NO_MEM;
        if (!psa_hmac_oneshot(PSA_ALG_SHA_512, key, key_len, msg, msg_len, out_mac, SHA512_DIGEST_LENGTH)) {
            hmac_sha512(key, key_len, msg, msg_len, out_mac);
        }
        *inout_mac_len = SHA512_DIGEST_LENGTH;
        return VK_OK;
    default:
        return VK_ERR_NOT_SUPPORTED;
    }
}

vk_err_t vk_crypto_reconcile_orphans(void)
{
    return VK_OK;
}
