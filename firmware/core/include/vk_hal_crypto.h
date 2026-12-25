#ifndef VK_HAL_CRYPTO_H
#define VK_HAL_CRYPTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "vk_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * VeriKey Crypto HAL & Key-Reference Envelope ("VKSE050\0") — Pure C Contract
 *
 * Zero SDK or PSA headers: firmware/core/ NEVER includes vendor SDK, RTOS,
 * or PSA Crypto headers directly.
 *
 * 32-byte Key-Reference Envelope layout:
 *   Bytes  0..7 : ASCII magic "VKSE050\0"
 *   Bytes  8..11: Big-endian uint32_t object_id
 *   Bytes 12..31: HMAC-SHA256(persistent_envelope_mac_key,
 *                             object_id_be || applet_id || slot_ctx)[0..19]
 *
 * RSA Layout Rule (preserved across PSA-SW, OPTIGA Trust M, and TF-M):
 *   For rsa_key_t, the 32-byte envelope is stored in rsa_key_t.p[0..31]
 *   while q, dp, dq, qinv are zeroized via vk_zeroize() and nbits + e remain intact.
 *
 * Managed LittleFS AEAD Rule:
 *   `vk_crypto_lfs_encrypt()` and `vk_crypto_lfs_decrypt()` execute AES-256-GCM
 *   using a persistent HAL-owned key handle (NVS-backed on ESP32-S3, TF-M HUK/ITS
 *   key handle on STM32U585) so raw master key bytes NEVER cross into
 *   firmware/core/ or Non-Secure RAM.
 */

#define VK_ENVELOPE_MAGIC           "VKSE050"
#define VK_ENVELOPE_MAGIC_LEN       8u
#define VK_ENVELOPE_OBJID_LEN       4u
#define VK_ENVELOPE_MAC_LEN         20u
#define VK_ENVELOPE_SIZE            32u

_Static_assert(VK_ENVELOPE_MAGIC_LEN + VK_ENVELOPE_OBJID_LEN + VK_ENVELOPE_MAC_LEN ==
               VK_ENVELOPE_SIZE,
               "VeriKey Key-Reference Envelope must be exactly 32 bytes");

#define VK_RSA_PUBLIC_EXP_LEN       4u

#define VK_LFS_AEAD_MAGIC_0         ((uint8_t)'V')
#define VK_LFS_AEAD_MAGIC_1         ((uint8_t)'K')
#define VK_LFS_AEAD_VERSION         0x01u
#define VK_LFS_AEAD_HEADER_LEN      3u
#define VK_LFS_AEAD_NONCE_LEN       12u
#define VK_LFS_AEAD_TAG_LEN         16u
#define VK_LFS_AEAD_OVERHEAD        (VK_LFS_AEAD_HEADER_LEN + VK_LFS_AEAD_NONCE_LEN + VK_LFS_AEAD_TAG_LEN)

_Static_assert(VK_LFS_AEAD_OVERHEAD == 31u, "LFS AEAD record overhead must be 31 bytes");

typedef enum {
    VK_APPLET_CTAP    = 0x01,
    VK_APPLET_OPENPGP = 0x02,
    VK_APPLET_PIV     = 0x03,
    VK_APPLET_OATH    = 0x04,
} vk_applet_id_t;

typedef enum {
    VK_KEY_TYPE_NONE      = 0,
    VK_KEY_TYPE_RSA2048   = 1,
    VK_KEY_TYPE_RSA3072   = 2,
    VK_KEY_TYPE_RSA4096   = 3,
    VK_KEY_TYPE_SECP256R1 = 4,
    VK_KEY_TYPE_SECP256K1 = 5,
    VK_KEY_TYPE_SECP384R1 = 6,
    VK_KEY_TYPE_SECP521R1 = 7,
    VK_KEY_TYPE_ED25519   = 8,
    VK_KEY_TYPE_X25519    = 9,
} vk_key_type_t;

typedef struct __attribute__((packed)) {
    uint8_t magic[VK_ENVELOPE_MAGIC_LEN];
    uint8_t object_id_be[VK_ENVELOPE_OBJID_LEN];
    uint8_t mac[VK_ENVELOPE_MAC_LEN];
} vk_key_envelope_t;

_Static_assert(sizeof(vk_key_envelope_t) == VK_ENVELOPE_SIZE,
               "vk_key_envelope_t size mismatch");

/**
 * Runtime crypto backend capabilities reported by each MCU/SE HAL.
 */
typedef struct {
    bool     hw_rot_present;          /* True on STM32U585 TF-M or ESP32-S3 + OPTIGA Trust M */
    bool     hw_p256_non_exportable;  /* P-256 private keys stay in Secure World / SE */
    bool     hw_rsa_crt;              /* True if raw RSA CRT executes in SE/HW; false if NS mbedTLS */
    bool     hw_secp256k1;            /* True if SECP256K1 executes in SE/HW */
    bool     hw_trng;                 /* Hardware TRNG available */
    bool     hw_monotonic_counter;    /* Hardware monotonic counter available (Trust M / OTP) */
    bool     hw_factory_attestation;  /* Factory attestation cert (e.g. OPTIGA Trust M 0xE0E0) */
    bool     lfs_key_isolated;        /* True when LFS AEAD master key never enters NS RAM */
    uint32_t flags;                   /* Reserved backend-specific capability flags */
} vk_crypto_caps_t;

/**
 * Pure-C descriptor view of rsa_key_t fields for applying the rsa_key_t.p
 * Key-Reference Envelope invariant without coupling this header to rsa.h.
 */
typedef struct {
    uint16_t *nbits;
    uint8_t  *e_be;     /* length VK_RSA_PUBLIC_EXP_LEN (4 bytes) */
    uint8_t  *p;
    size_t    p_len;
    uint8_t  *q;
    size_t    q_len;
    uint8_t  *dp;
    size_t    dp_len;
    uint8_t  *dq;
    size_t    dq_len;
    uint8_t  *qinv;
    size_t    qinv_len;
} vk_rsa_envelope_view_t;

/* ---------- Initialization & Capabilities ---------- */

vk_err_t vk_crypto_hal_init(void);
vk_err_t vk_crypto_get_caps(vk_crypto_caps_t *out_caps);

/* ---------- Hardware / CSPRNG Randomness ---------- */

vk_err_t vk_rng_fill(uint8_t *buf, size_t len);
uint32_t vk_rng_u32(void);

/**
 * Serialize SAR ADC access against hardware RNG on platforms that share ADC1
 * (e.g. ESP32-S3 ADC1_CH4 VBAT vs bootloader_random_enable). No-op returning
 * VK_OK on platforms with an independent TRNG (e.g. STM32U585).
 */
vk_err_t vk_rng_lock_for_adc(uint32_t timeout_ms);
void vk_rng_unlock_after_adc(void);

/* ---------- Managed LittleFS AES-256-GCM Record Encryption ---------- */

/**
 * Authenticate-and-encrypt a LittleFS record using the HAL-owned persistent
 * 256-bit AES-GCM key handle (never exporting raw key bytes into core/NS RAM).
 * Wire format: 'V','K',0x01 || 12B nonce || ciphertext || 16B GCM tag.
 * AAD is bound to record_id (strlen(record_id) bytes).
 */
vk_err_t vk_crypto_lfs_encrypt(const char *record_id,
                               const uint8_t *plaintext, size_t pt_len,
                               uint8_t *out_buf, size_t *inout_len);

vk_err_t vk_crypto_lfs_decrypt(const char *record_id,
                               const uint8_t *ciphertext, size_t ct_len,
                               uint8_t *out_buf, size_t *inout_len);

/* ---------- "VKSE050\0" Key-Reference Envelope Helpers ---------- */

bool vk_envelope_is_magic(const uint8_t *buf, size_t len);

/**
 * Compute 20-byte truncated HMAC-SHA256 using the HAL-owned persistent
 * envelope MAC key (never exported to core/NS RAM).
 */
vk_err_t vk_crypto_envelope_mac(const uint8_t objid_be[VK_ENVELOPE_OBJID_LEN],
                                vk_applet_id_t applet_id,
                                const uint8_t *slot_ctx, size_t slot_ctx_len,
                                uint8_t out_mac[VK_ENVELOPE_MAC_LEN]);

vk_err_t vk_envelope_encode(uint32_t object_id,
                            vk_applet_id_t applet_id,
                            const uint8_t *slot_ctx, size_t slot_ctx_len,
                            uint8_t out_env[VK_ENVELOPE_SIZE]);

bool vk_envelope_verify(const uint8_t env[VK_ENVELOPE_SIZE],
                        vk_applet_id_t applet_id,
                        const uint8_t *slot_ctx, size_t slot_ctx_len,
                        uint32_t *out_object_id);

vk_err_t vk_rsa_write_envelope(const vk_rsa_envelope_view_t *view,
                               uint16_t nbits,
                               const uint8_t e_be[VK_RSA_PUBLIC_EXP_LEN],
                               uint32_t object_id,
                               vk_applet_id_t applet_id,
                               const uint8_t *slot_ctx, size_t slot_ctx_len);

bool vk_rsa_is_envelope(const uint8_t *rsa_p, size_t rsa_p_len);

/* ---------- Applet Key Lifecycle & Digest Hooks (SE / TF-M / PSA-SW Seam) ---------- */

vk_err_t vk_crypto_import_key(vk_applet_id_t applet_id,
                              const uint8_t *slot_ctx, size_t slot_ctx_len,
                              vk_key_type_t key_type,
                              const void *raw_key_material, size_t raw_len,
                              uint8_t *out_storage_buf, size_t out_storage_len);

vk_err_t vk_crypto_delete_key(vk_applet_id_t applet_id,
                              const uint8_t *slot_ctx, size_t slot_ctx_len,
                              const uint8_t *stored_buf, size_t stored_len);

vk_err_t vk_crypto_wrap_ephemeral(const uint8_t *plaintext, size_t pt_len,
                                  const uint8_t *aad, size_t aad_len,
                                  uint8_t *out_wrapped, size_t *inout_len);

vk_err_t vk_crypto_unwrap_ephemeral(const uint8_t *wrapped, size_t wrapped_len,
                                    const uint8_t *aad, size_t aad_len,
                                    uint8_t *out_plaintext, size_t *inout_len);

vk_err_t vk_crypto_oath_hmac(uint8_t alg,
                             const uint8_t *key, size_t key_len,
                             const uint8_t *msg, size_t msg_len,
                             uint8_t *out_mac, size_t *inout_mac_len);

vk_err_t vk_crypto_sha256(const uint8_t *data, size_t len, uint8_t out_digest[32]);

vk_err_t vk_crypto_reconcile_orphans(void);

#ifdef __cplusplus
}
#endif

#endif /* VK_HAL_CRYPTO_H */
