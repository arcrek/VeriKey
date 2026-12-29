/*
 * VeriKey STM32U585 Phase 3 Non-TF-M OTA Stub HAL
 *
 * - Reports full 76-byte OTA_INFO (0x30) v2 metadata (mcu_id=0x02,
 *   ota_format=0x02 MCUBOOT, fw_version, compiled/detected features,
 *   and board_preset).
 * - Rejects OTA_BEGIN with VK_ERR_STATE (mapped to VK_OTA_ERR_BAD_STATE)
 *   until Phase 5 MCUboot Dual-Bank backend (hal_ota_mcuboot.c) lands.
 */

#include "vk_hal_ota.h"
#include "vk_config.h"

#include <string.h>
#include <zephyr/devicetree.h>

#if DT_NODE_EXISTS(DT_NODELABEL(slot0_partition))
#define VK_STM32_SLOT_MAX_SIZE  ((uint32_t)DT_REG_SIZE(DT_NODELABEL(slot0_partition)))
#else
#define VK_STM32_SLOT_MAX_SIZE  (768u * 1024u)
#endif

vk_err_t vk_ota_get_backend_info(vk_ota_backend_info_t *out_info)
{
    if (out_info == NULL) {
        return VK_ERR_INVALID_ARG;
    }

    memset(out_info, 0, sizeof(*out_info));
    out_info->running_slot = 0u;
    out_info->mcu_id = VK_MCU_STM32U585;
    out_info->ota_format = VK_OTA_FORMAT_MCUBOOT;
    out_info->flags = 0u;
    out_info->max_image_size = VK_STM32_SLOT_MAX_SIZE;
    out_info->min_header_size = 32u;

    const char *ver = CONFIG_VERIKEY_FW_VERSION;
    if (ver != NULL) {
        size_t len = strlen(ver);
        if (len > VK_OTA_VERSION_STR_LEN) {
            len = VK_OTA_VERSION_STR_LEN;
        }
        memcpy(out_info->fw_version, ver, len);
    }

    const char *preset = VK_CFG_BOARD_PRESET;
    if (preset != NULL) {
        size_t len = strlen(preset);
        if (len > VK_OTA_BOARD_PRESET_LEN) {
            len = VK_OTA_BOARD_PRESET_LEN;
        }
        memcpy(out_info->board_preset, preset, len);
    }

    return VK_OK;
}

vk_err_t vk_ota_begin(uint32_t total_size)
{
    (void)total_size;
    return VK_ERR_STATE;
}

vk_err_t vk_ota_write(const uint8_t *data, size_t len)
{
    (void)data;
    (void)len;
    return VK_ERR_STATE;
}

vk_err_t vk_ota_verify_header(const uint8_t *header_buf, size_t header_len, uint32_t total_size)
{
    (void)header_buf;
    (void)header_len;
    (void)total_size;
    return VK_ERR_STATE;
}

vk_err_t vk_ota_commit(void)
{
    return VK_ERR_STATE;
}

void vk_ota_abort(void)
{
}

vk_err_t vk_ota_confirm_boot_health(void)
{
    /* No MCUboot pending swap in Phase 3 TZEN=0 bring-up */
    return VK_OK;
}
