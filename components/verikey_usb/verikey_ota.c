/*
 * VeriKey Signed Vendor CTAPHID OTA Receiver Stub
 *
 * Provides an authenticated USB firmware-update entry point over CTAPHID
 * vendor command 0xC0 (no CDC/DFU endpoints needed), paired with
 * CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y and Dual-OTA partitions (ota_0/ota_1).
 *
 * Frame layout (64-byte CTAPHID init frame):
 *   Bytes 0..3 : CID
 *   Byte  4    : 0xC0 (VERIKEY_CTAPHID_VENDOR_OTA)
 *   Bytes 5..6 : Big-endian payload length
 *   Byte  7    : Subcommand (0x01=INFO, 0x02=BEGIN, 0x03=DATA, 0x04=COMMIT)
 *
 * Phase 1: INFO returns current running OTA partition + version; BEGIN/COMMIT
 * reject unsigned images with ERR_AUTH_REQUIRED (0x69) until Phase-4 Secure
 * Boot v2 RSA-3072 release signing keys are provisioned.
 */

#include "verikey_usb.h"

#include <string.h>
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"

static const char *TAG = "vk_ota";

#define OTA_SUBCMD_INFO     0x01
#define OTA_SUBCMD_BEGIN    0x02
#define OTA_SUBCMD_DATA     0x03
#define OTA_SUBCMD_COMMIT   0x04

#define OTA_STATUS_OK               0x00
#define OTA_STATUS_AUTH_REQUIRED    0x69
#define OTA_STATUS_INVALID_CMD      0x01

bool verikey_ota_handle_ctaphid_frame(const uint8_t req[64], uint8_t resp[64])
{
    if (req == NULL || resp == NULL || req[4] != VERIKEY_CTAPHID_VENDOR_OTA) {
        return false;
    }

    memset(resp, 0, 64);
    memcpy(resp, req, 4); /* Echo CID */
    resp[4] = VERIKEY_CTAPHID_VENDOR_OTA;

    const uint8_t subcmd = req[7];
    if (subcmd == OTA_SUBCMD_INFO) {
        const esp_partition_t *running = esp_ota_get_running_partition();
        const esp_app_desc_t *desc = esp_app_get_description();
        resp[5] = 0x00;
        resp[6] = 16;
        resp[7] = OTA_STATUS_OK;
        resp[8] = running ? (uint8_t)(running->subtype - ESP_PARTITION_SUBTYPE_APP_OTA_MIN) : 0xFF;
        if (desc != NULL) {
            memcpy(&resp[9], desc->version, 14);
        }
        return true;
    }

    if (subcmd == OTA_SUBCMD_BEGIN || subcmd == OTA_SUBCMD_DATA || subcmd == OTA_SUBCMD_COMMIT) {
        ESP_LOGW(TAG, "Rejecting unsigned CTAPHID OTA subcmd 0x%02X (requires signed manifest)", subcmd);
        resp[5] = 0x00;
        resp[6] = 1;
        resp[7] = OTA_STATUS_AUTH_REQUIRED;
        return true;
    }

    resp[5] = 0x00;
    resp[6] = 1;
    resp[7] = OTA_STATUS_INVALID_CMD;
    return true;
}
