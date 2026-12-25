#ifndef VK_ED25519_H
#define VK_ED25519_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * VeriKey Consolidated RFC 8032 Ed25519 & RFC 7748 X25519 Interface
 *
 * Single GF(2^255 - 19) implementation in firmware/core/crypto/ed25519_standalone.c
 * serving both canokey-core (K__ed25519_* / K__x25519 strong overrides) and
 * WebUSB OTA signature verification (vk_ed25519_verify).
 */

/**
 * Linker anchor called during crypto HAL init so static archive linking
 * always pulls in ed25519_standalone.c to override weak canokey-crypto stubs.
 */
void vk_ed25519_link_anchor(void);

/**
 * Verify an RFC 8032 Ed25519 signature in constant time with canonical-S
 * rejection (rejects S >= L to prevent signature malleability).
 */
bool vk_ed25519_verify(const uint8_t *msg, size_t msg_len,
                       const uint8_t sig[64], const uint8_t pk[32]);

#ifdef __cplusplus
}
#endif

#endif /* VK_ED25519_H */
