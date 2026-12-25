/*
 * VeriKey Applet Lifecycle Hooks & Admin Applet Excision (Pure C, SDK-agnostic)
 *
 * - applets/admin is excluded from compilation; these stubs satisfy canokey-core
 *   references while returning SW_FILE_NOT_FOUND (0x6A82) for any SELECT/APDU.
 * - Derives 4-byte device serial via vk_get_device_uid() (no SDK MAC calls).
 */

#include "vk_core.h"
#include "vk_hal_crypto.h"
#include "vk_hal_platform.h"

#include <admin.h>
#include <apdu.h>
#include <device-config.h>

static const char *TAG = "vk_hooks";

/* ---------- Runtime device_config_* Readers (replacing excluded admin.c) ---------- */

uint8_t device_config_is_led_normally_on(void) { return 0; }
uint8_t device_config_is_ndef_enabled(void) { return 0; }
uint8_t device_config_is_webusb_landing_enabled(void) { return 0; }
uint8_t device_config_is_pass_enabled(void) { return 0; }
uint8_t device_config_is_openpgp_ccid_enabled(void) { return 1; }
uint8_t device_config_is_openpgp_nfc_enabled(void) { return 1; }
uint8_t device_config_is_piv_ccid_enabled(void) { return 1; }
uint8_t device_config_is_piv_nfc_enabled(void) { return 1; }
uint8_t device_config_is_webauthn_enabled(void) { return 1; }

void device_config_fill_serial(uint8_t *buf)
{
    if (buf == NULL) {
        return;
    }
    uint8_t uid[16] = {0};
    size_t uid_len = 0;
    if (vk_get_device_uid(uid, sizeof(uid), &uid_len) == VK_OK && uid_len >= 4u) {
        buf[0] = uid[uid_len - 4u];
        buf[1] = uid[uid_len - 3u];
        buf[2] = uid[uid_len - 2u];
        buf[3] = uid[uid_len - 1u];
    } else {
        buf[0] = 0x56;
        buf[1] = 0x4B;
        buf[2] = 0x00;
        buf[3] = 0x01;
    }
}

/* ---------- Excluded applets/admin Stubs (returns 0x6A82) ---------- */

int admin_install(uint8_t reset)
{
    (void)reset;
    return 0;
}

void admin_poweroff(void)
{
    /* Admin applet is permanently disabled */
}

int admin_process_apdu(const CAPDU *capdu, RAPDU *rapdu)
{
    (void)capdu;
    if (rapdu != NULL) {
        rapdu->len = 0;
        rapdu->sw = SW_FILE_NOT_FOUND; /* 0x6A82 */
    }
    return 0;
}

/* ---------- Applet Key Lifecycle Hooks ---------- */

vk_err_t vk_applet_hooks_import_key(vk_applet_id_t applet_id,
                                    uint8_t slot_id,
                                    vk_key_type_t key_type,
                                    const void *raw_key, size_t raw_len,
                                    uint8_t *out_buf, size_t out_len)
{
    vk_log_i(TAG, "Key import hook: applet=0x%02X slot=0x%02X type=%d len=%u",
             (unsigned)applet_id, (unsigned)slot_id, (int)key_type, (unsigned)raw_len);
    return vk_crypto_import_key(applet_id, &slot_id, sizeof(slot_id),
                                key_type, raw_key, raw_len, out_buf, out_len);
}

vk_err_t vk_applet_hooks_delete_key(vk_applet_id_t applet_id,
                                    uint8_t slot_id,
                                    const uint8_t *stored_buf, size_t stored_len)
{
    vk_log_i(TAG, "Key delete hook: applet=0x%02X slot=0x%02X",
             (unsigned)applet_id, (unsigned)slot_id);
    return vk_crypto_delete_key(applet_id, &slot_id, sizeof(slot_id),
                                stored_buf, stored_len);
}

vk_err_t vk_applet_hooks_wrap_ephemeral(const uint8_t *pt, size_t pt_len,
                                        const uint8_t *aad, size_t aad_len,
                                        uint8_t *out_buf, size_t *inout_len)
{
    return vk_crypto_wrap_ephemeral(pt, pt_len, aad, aad_len, out_buf, inout_len);
}

vk_err_t vk_applet_hooks_reconcile_orphans(void)
{
    return vk_crypto_reconcile_orphans();
}
