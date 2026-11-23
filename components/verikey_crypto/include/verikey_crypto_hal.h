#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include <ecc.h>
#include <rsa.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * VeriKey Crypto HAL & Key-Reference Envelope ("VKSE050\0")
 *
 * 32-byte Key-Reference Envelope layout:
 *   Bytes  0..7 : ASCII magic "VKSE050\0"
 *   Bytes  8..11: Big-endian uint32_t se050_object_id
 *   Bytes 12..31: HMAC-SHA256(persistent_envelope_mac_key,
 *                             object_id_be || applet_id || slot_or_rpid_hash)[0..19]
 *
 * RSA Layout Rule:
 *   For rsa_key_t, the 32-byte envelope is stored in rsa_key_t.p[0..31]
 *   while q, dp, dq, qinv are zeroized and nbits + e remain intact.
 */

#define VERIKEY_ENVELOPE_MAGIC          "VKSE050"
#define VERIKEY_ENVELOPE_MAGIC_LEN      8
#define VERIKEY_ENVELOPE_OBJID_LEN      4
#define VERIKEY_ENVELOPE_MAC_LEN        20
#define VERIKEY_ENVELOPE_SIZE           32

_Static_assert(VERIKEY_ENVELOPE_MAGIC_LEN + VERIKEY_ENVELOPE_OBJID_LEN + VERIKEY_ENVELOPE_MAC_LEN ==
               VERIKEY_ENVELOPE_SIZE,
               "VeriKey Key-Reference Envelope must be exactly 32 bytes");

typedef enum {
    VERIKEY_APPLET_CTAP    = 0x01,
    VERIKEY_APPLET_OPENPGP = 0x02,
    VERIKEY_APPLET_PIV     = 0x03,
    VERIKEY_APPLET_OATH    = 0x04,
} verikey_applet_id_t;

typedef struct __attribute__((packed)) {
    uint8_t magic[VERIKEY_ENVELOPE_MAGIC_LEN];
    uint8_t object_id_be[VERIKEY_ENVELOPE_OBJID_LEN];
    uint8_t mac[VERIKEY_ENVELOPE_MAC_LEN];
} verikey_se050_envelope_t;

_Static_assert(sizeof(verikey_se050_envelope_t) == VERIKEY_ENVELOPE_SIZE,
               "verikey_se050_envelope_t size mismatch");

/**
 * Initialize PSA Crypto, sar_adc_rng_mutex (with bootloader_random_enable()),
 * and load/generate the persistent 256-bit envelope MAC key from NVS.
 */
esp_err_t verikey_crypto_hal_init(void);

/**
 * Serialize SAR ADC access against hardware RNG (ADC_UNIT_1 exclusivity).
 * Call verikey_rng_lock_for_adc() before reading ADC1_CH4 (VBAT_ADC), and
 * verikey_rng_unlock_after_adc() immediately afterward.
 */
esp_err_t verikey_rng_lock_for_adc(uint32_t timeout_ms);
void verikey_rng_unlock_after_adc(void);

/**
 * Envelope encode / verify helpers.
 */
bool verikey_envelope_is_magic(const uint8_t *buf, size_t len);

esp_err_t verikey_envelope_encode(uint32_t se050_object_id,
                                  verikey_applet_id_t applet_id,
                                  const uint8_t *slot_ctx, size_t slot_ctx_len,
                                  uint8_t out_env[VERIKEY_ENVELOPE_SIZE]);

bool verikey_envelope_verify(const uint8_t env[VERIKEY_ENVELOPE_SIZE],
                             verikey_applet_id_t applet_id,
                             const uint8_t *slot_ctx, size_t slot_ctx_len,
                             uint32_t *out_object_id);

/**
 * RSA Key-Reference Envelope helpers (rsa_key_t.p rule).
 */
esp_err_t verikey_rsa_write_envelope(rsa_key_t *key,
                                     uint16_t nbits,
                                     const uint8_t e_be[E_LENGTH],
                                     uint32_t se050_object_id,
                                     verikey_applet_id_t applet_id,
                                     const uint8_t *slot_ctx, size_t slot_ctx_len);

bool verikey_rsa_is_envelope(const rsa_key_t *key);

/**
 * Applet lifecycle hooks (Phase 1 PSA software -> Phase 4 SE050 hardware).
 */
esp_err_t verikey_crypto_import_key(verikey_applet_id_t applet_id,
                                    const uint8_t *slot_ctx, size_t slot_ctx_len,
                                    key_type_t key_type,
                                    const void *raw_key_material, size_t raw_len,
                                    uint8_t *out_storage_buf, size_t out_storage_len);

esp_err_t verikey_crypto_delete_key(verikey_applet_id_t applet_id,
                                    const uint8_t *slot_ctx, size_t slot_ctx_len,
                                    const uint8_t *stored_buf, size_t stored_len);

esp_err_t verikey_crypto_wrap_ephemeral(const uint8_t *plaintext, size_t pt_len,
                                        const uint8_t *aad, size_t aad_len,
                                        uint8_t *out_wrapped, size_t *out_len);

esp_err_t verikey_crypto_unwrap_ephemeral(const uint8_t *wrapped, size_t wrapped_len,
                                          const uint8_t *aad, size_t aad_len,
                                          uint8_t *out_plaintext, size_t *out_len);

esp_err_t verikey_crypto_oath_hmac(uint8_t alg,
                                   const uint8_t *key, size_t key_len,
                                   const uint8_t *msg, size_t msg_len,
                                   uint8_t *out_mac, size_t *out_mac_len);

esp_err_t verikey_crypto_reconcile_orphans(void);

#ifdef __cplusplus
}
#endif
