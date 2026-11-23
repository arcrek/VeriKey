# Research Report 01: Porting `canokeys/canokey-core` to ESP-IDF (`ESP32-S3-N16R8`)

**Date:** 2026-11-23
**Local Host Verification:** `/home/arcrek/esp/esp-idf` is `v6.1.1` bundling `mbedTLS 4.1.1` (`/home/arcrek/esp/esp-idf/components/mbedtls/mbedtls/include/mbedtls/build_info.h:39`).

## Key Findings

1. **Upstream Layout (`canokeys/canokey-core`, Apache-2.0):**
   - Submodules: `canokey-crypto`, `littlefs` (BSD-3-Clause), `tinycbor` (MIT).
   - Applets: `applets/admin`, `applets/ctap` (FIDO2 CTAP2 + U2F — note directory is `applets/ctap`, not `applets/fido2`), `applets/ndef`, `applets/oath`, `applets/openpgp` (v3.4), `applets/piv` (NIST SP 800-73-4).
   - Reference ESP32 WIP port: `ZenithalHourlyRate/canokey-esp32` (by upstream maintainer Hongren Zheng).

2. **Crypto HAL (`canokey-crypto`) & Phase-4 SE050 Key-Reference Envelope:**
   - `canokey-crypto/src/*.c` symbols are marked `__attribute__((weak))`.
   - In ESP-IDF `v6.1.1` (`mbedTLS 4.1.1`), low-level legacy `mbedtls_ecdsa_*` / `mbedtls_rsa_*` C APIs are superseded by **PSA Crypto (`psa/crypto.h`)**.
   - Because `canokey-core` applets pass stateless private-key byte buffers stored in LittleFS (`pri_key`), `verikey_crypto_hal` must implement a **Key-Reference Envelope** (`"VKSE050\0" + 4-byte SE050 ObjectID + 20-byte HMAC tag`) inside private-key slots so Phase 1–3 store PSA/raw software keys while Phase 4 stores non-exportable `NXP SE050` hardware Object IDs without rewriting `applets/ctap`, `applets/openpgp`, or `applets/piv`.
   - `canokey-crypto` streaming hash structs (`sha256_ctx_t` in `sha.h`) have fixed sizes; keep `canokey-crypto`'s streaming hash struct contract intact or delegate one-shot/PSA operations carefully without overflowing caller-allocated structs.

3. **LittleFS Flash Alignment for ESP32-S3 Flash Encryption:**
   - `read_size = 16`, `prog_size = 16`, `block_size = 4096`, `cache_size = 128` on a dedicated `256 KB` `data` partition (`subtype = 0x83`) ensures compatibility with ESP32-S3 16-byte XTS-AES Flash Encryption blocks in Phase 4 without reformatting.
   - Increase `CONFIG_ESP_TASK_WDT_TIMEOUT_S=60` so RSA-2048/4096 software key generation in Phase 1 does not trigger the default 5-second Task Watchdog.

4. **Device & USB Transport Hooks:**
   - `include/device.h` hooks implemented by platform: `device_delay`, `device_get_tick`, `device_set_timeout`, `device_spinlock_lock`, `device_spinlock_unlock`, `device_atomic_compare_and_swap`, `led_on`, `led_off`. Core provides `device_loop`, `set_touch_result`, `set_nfc_state`, and `wait_for_user_presence` (which sends CTAPHID `UP_NEEDED` keepalives).
   - Preserving `interfaces/USB/class/ctaphid` and `interfaces/USB/class/ccid` state machines over TinyUSB endpoints preserves **CCID `RDR_to_PC_DataBlock` Time Extensions (`bStatus = 0x80`)**, extended APDU chaining, and CTAPHID/CCID mutex arbitration.
