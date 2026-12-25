#ifndef VK_ERR_H
#define VK_ERR_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * VeriKey Unified Error Codes (Pure C, SDK-agnostic)
 *
 * Replaces platform-specific status types (esp_err_t, errno, psa_status_t)
 * across firmware/core/ and firmware/modules/.
 */
typedef enum {
    VK_OK                =   0,
    VK_ERR_INVALID_ARG   =  -1,
    VK_ERR_NO_MEM        =  -2,
    VK_ERR_TIMEOUT       =  -3,
    VK_ERR_BUSY          =  -4,
    VK_ERR_IO            =  -5,
    VK_ERR_NOT_FOUND     =  -6,
    VK_ERR_NOT_SUPPORTED =  -7,
    VK_ERR_AUTH          =  -8,
    VK_ERR_CRYPTO        =  -9,
    VK_ERR_FLASH         = -10,
    VK_ERR_STATE         = -11,
} vk_err_t;

#define VK_IS_OK(err) ((err) == VK_OK)

static inline const char *vk_err_to_name(vk_err_t err)
{
    switch (err) {
    case VK_OK:                return "VK_OK";
    case VK_ERR_INVALID_ARG:   return "VK_ERR_INVALID_ARG";
    case VK_ERR_NO_MEM:        return "VK_ERR_NO_MEM";
    case VK_ERR_TIMEOUT:       return "VK_ERR_TIMEOUT";
    case VK_ERR_BUSY:          return "VK_ERR_BUSY";
    case VK_ERR_IO:            return "VK_ERR_IO";
    case VK_ERR_NOT_FOUND:     return "VK_ERR_NOT_FOUND";
    case VK_ERR_NOT_SUPPORTED: return "VK_ERR_NOT_SUPPORTED";
    case VK_ERR_AUTH:          return "VK_ERR_AUTH";
    case VK_ERR_CRYPTO:        return "VK_ERR_CRYPTO";
    case VK_ERR_FLASH:         return "VK_ERR_FLASH";
    case VK_ERR_STATE:         return "VK_ERR_STATE";
    default:                   return "VK_ERR_UNKNOWN";
    }
}

#ifdef __cplusplus
}
#endif

#endif /* VK_ERR_H */
