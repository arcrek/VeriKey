/*
 * VeriKey "VKSE050\0" 32-Byte Key-Reference Envelope & RSA rsa_key_t.p Rule
 *
 * Pure C, zero SDK includes. Delegates persistent MAC computation to
 * vk_crypto_envelope_mac() so the envelope MAC key never enters core/NS RAM.
 */

#include "vk_hal_crypto.h"
#include "vk_hal_platform.h"

#include <string.h>

bool vk_envelope_is_magic(const uint8_t *buf, size_t len)
{
    if (buf == NULL || len < VK_ENVELOPE_SIZE) {
        return false;
    }
    return memcmp(buf, VK_ENVELOPE_MAGIC, VK_ENVELOPE_MAGIC_LEN) == 0;
}

vk_err_t vk_envelope_encode(uint32_t object_id,
                            vk_applet_id_t applet_id,
                            const uint8_t *slot_ctx, size_t slot_ctx_len,
                            uint8_t out_env[VK_ENVELOPE_SIZE])
{
    if (out_env == NULL) {
        return VK_ERR_INVALID_ARG;
    }

    vk_key_envelope_t env;
    memcpy(env.magic, VK_ENVELOPE_MAGIC, VK_ENVELOPE_MAGIC_LEN);
    env.object_id_be[0] = (uint8_t)(object_id >> 24);
    env.object_id_be[1] = (uint8_t)(object_id >> 16);
    env.object_id_be[2] = (uint8_t)(object_id >> 8);
    env.object_id_be[3] = (uint8_t)(object_id);

    vk_err_t err = vk_crypto_envelope_mac(env.object_id_be, applet_id,
                                          slot_ctx, slot_ctx_len, env.mac);
    if (err != VK_OK) {
        vk_zeroize(&env, sizeof(env));
        return err;
    }

    memcpy(out_env, &env, VK_ENVELOPE_SIZE);
    vk_zeroize(&env, sizeof(env));
    return VK_OK;
}

bool vk_envelope_verify(const uint8_t env[VK_ENVELOPE_SIZE],
                        vk_applet_id_t applet_id,
                        const uint8_t *slot_ctx, size_t slot_ctx_len,
                        uint32_t *out_object_id)
{
    if (!vk_envelope_is_magic(env, VK_ENVELOPE_SIZE)) {
        return false;
    }

    vk_key_envelope_t decoded;
    memcpy(&decoded, env, VK_ENVELOPE_SIZE);

    uint8_t expected[VK_ENVELOPE_MAC_LEN];
    if (vk_crypto_envelope_mac(decoded.object_id_be, applet_id,
                               slot_ctx, slot_ctx_len, expected) != VK_OK) {
        vk_zeroize(expected, sizeof(expected));
        return false;
    }

    /* Constant-time MAC comparison */
    uint8_t diff = 0;
    for (size_t i = 0; i < VK_ENVELOPE_MAC_LEN; ++i) {
        diff |= (uint8_t)(expected[i] ^ decoded.mac[i]);
    }
    vk_zeroize(expected, sizeof(expected));

    if (diff != 0) {
        return false;
    }
    if (out_object_id != NULL) {
        *out_object_id = ((uint32_t)decoded.object_id_be[0] << 24) |
                         ((uint32_t)decoded.object_id_be[1] << 16) |
                         ((uint32_t)decoded.object_id_be[2] << 8) |
                         ((uint32_t)decoded.object_id_be[3]);
    }
    return true;
}

vk_err_t vk_rsa_write_envelope(const vk_rsa_envelope_view_t *view,
                               uint16_t nbits,
                               const uint8_t e_be[VK_RSA_PUBLIC_EXP_LEN],
                               uint32_t object_id,
                               vk_applet_id_t applet_id,
                               const uint8_t *slot_ctx, size_t slot_ctx_len)
{
    if (view == NULL || e_be == NULL ||
        view->nbits == NULL || view->e_be == NULL ||
        view->p == NULL || view->p_len < VK_ENVELOPE_SIZE ||
        view->q == NULL || view->dp == NULL ||
        view->dq == NULL || view->qinv == NULL) {
        return VK_ERR_INVALID_ARG;
    }

    vk_zeroize(view->p, view->p_len);
    vk_zeroize(view->q, view->q_len);
    vk_zeroize(view->dp, view->dp_len);
    vk_zeroize(view->dq, view->dq_len);
    vk_zeroize(view->qinv, view->qinv_len);

    *(view->nbits) = nbits;
    memcpy(view->e_be, e_be, VK_RSA_PUBLIC_EXP_LEN);

    return vk_envelope_encode(object_id, applet_id, slot_ctx, slot_ctx_len, view->p);
}

bool vk_rsa_is_envelope(const uint8_t *rsa_p, size_t rsa_p_len)
{
    return vk_envelope_is_magic(rsa_p, rsa_p_len);
}
