/*
 * VeriKey Applet Lifecycle Hooks & Admin Applet Excision
 *
 * 1. applets/admin (default PIN "123456") is excluded from compilation; these
 *    stubs satisfy canokey-core's applets.c and apdu.c references while
 *    returning SW_FILE_NOT_FOUND (0x6A82) for any SELECT / APDU to admin.
 * 2. Thin key lifecycle hooks (import, delete, wrap_ephemeral, reconcile)
 *    bridge openpgp, piv, ctap, and oath to verikey_crypto_hal.
 */

#include "verikey_canokey_port.h"
#include "verikey_crypto_hal.h"

#include "esp_log.h"
#include "esp_mac.h"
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
    if (buf == NULL) return;
    uint8_t mac[6] = {0};
    if (esp_read_mac(mac, ESP_MAC_BASE) == ESP_OK) {
        buf[0] = mac[2];
        buf[1] = mac[3];
        buf[2] = mac[4];
        buf[3] = mac[5];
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

esp_err_t verikey_applet_hooks_import_key(verikey_applet_id_t applet_id,
                                          uint8_t slot_id,
                                          key_type_t key_type,
                                          const void *raw_key, size_t raw_len,
                                          uint8_t *out_buf, size_t out_len)
{
    ESP_LOGI(TAG, "Key import hook: applet=0x%02X slot=0x%02X type=%d len=%u",
             (unsigned)applet_id, (unsigned)slot_id, (int)key_type, (unsigned)raw_len);
    return verikey_crypto_import_key(applet_id, &slot_id, sizeof(slot_id),
                                     key_type, raw_key, raw_len, out_buf, out_len);
}

esp_err_t verikey_applet_hooks_delete_key(verikey_applet_id_t applet_id,
                                          uint8_t slot_id,
                                          const uint8_t *stored_buf, size_t stored_len)
{
    ESP_LOGI(TAG, "Key delete hook: applet=0x%02X slot=0x%02X",
             (unsigned)applet_id, (unsigned)slot_id);
    return verikey_crypto_delete_key(applet_id, &slot_id, sizeof(slot_id),
                                     stored_buf, stored_len);
}

esp_err_t verikey_applet_hooks_wrap_ephemeral(const uint8_t *pt, size_t pt_len,
                                              const uint8_t *aad, size_t aad_len,
                                              uint8_t *out_buf, size_t *out_len)
{
    return verikey_crypto_wrap_ephemeral(pt, pt_len, aad, aad_len, out_buf, out_len);
}

esp_err_t verikey_applet_hooks_reconcile_orphans(void)
{
    return verikey_crypto_reconcile_orphans();
}
