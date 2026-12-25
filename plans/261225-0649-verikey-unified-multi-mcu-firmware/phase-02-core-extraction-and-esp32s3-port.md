---
phase: 2
title: "Phase 2: Pure-C Core Extraction, USB Protocol Split & ESP32-S3 Port Migration"
status: in-progress
priority: P1
effort: "4d"
dependencies: [1]
---

# Phase 2: Pure-C Core Extraction, USB Protocol Split & ESP32-S3 Port Migration

## Goal

Refactor the existing ~5,553-line ESP-IDF firmware into SDK-agnostic `firmware/core/` + `firmware/modules/` + `firmware/ports/esp32s3/` (updating all `test_app/`, `board_pins.h`, `docs/`, and ESP32-S3 CI paths in lockstep), add a fast Linux `host-sim` unit test suite and `--check-ota-info` host verifier, and verify zero regression on `ESP32-S3`.

## Context & Verified Evidence

- Existing 14 firmware C files total 5,553 lines (`main/main.c` 150L + `components/{canokey_port,verikey_crypto,verikey_ui,verikey_usb}`).
- **Duplicated Ed25519:** `components/verikey_usb/verikey_ota.c:89-363` duplicates 16-limb `GF(2^255-19)` math from `components/verikey_crypto/ed25519_standalone.c:19-243` and adds `ota_ed25519_verify()` (`:200-363`).
- **USB Layer Split & Concurrency Fixes:**
  - `components/verikey_usb/usb_webusb_driver.c:66-71,227-244` uses a 64-byte static DMA buffer `s_ota_info_buf[64]` — MUST resize to `VK_OTA_INFO_V2_LEN` (76B) with `_Static_assert` and read `detected_features` via `__atomic_load_n` <!-- Red-Team Fix #6 -->.
  - `components/verikey_usb/usb_webusb_driver.c:651-666`, `usb_ccid_driver.c:305-312`, and `usb_ctaphid_bridge.c:62-70` clear `s_webusb_busy` / call mutex-blocking `verikey_transport_release()` from USB callback/CPU0 context — MUST convert to lock-free ISR-safe `s_unmount_pending` + `verikey_webusb_cancel_request()` deferred to `canokey_task` / `canokey_thread` <!-- Red-Team Fix #9 -->.
  - `components/canokey_port/device_port.c:139-166` only guards `s_webusb_busy_lease`, `verikey_ota.c:667` omits `verikey_transport_acquire()`, and `usb_webusb_driver.c:88` keeps `s_oath_selected` unsynchronized with `device_applet_context_reset()` — MUST replace with symmetric `s_busy_transport` + 5s `0x61xx` chain timeout + reset callback <!-- Red-Team Fix #2 -->.
- **Explicit ESP-IDF Project Root & Consumers:** Relocating `main/` and `components/` into `firmware/ports/esp32s3/` touches `test_app/CMakeLists.txt:3`, `test_app/main/CMakeLists.txt:3`, `test_app/main/Kconfig.projbuild:1`, `test_app/sdkconfig.defaults:15`, `main/board_pins.h:23,78-86`, `components/verikey_ui/session_power.c:46-198`, `.github/workflows/firmware-build.yml:9-29,45-64`, `docs/codebase-summary.md`, and `docs/code-standards.md` — all updated in this phase so `ESP32-S3` CI never goes dark or red <!-- Red-Team Fix #7, #14 -->.

## Files to Create / Modify

- Create in `firmware/core/`:
  - `firmware/core/CMakeLists.txt`
  - `firmware/core/crypto/ed25519_standalone.c` (moved + adds `vk_ed25519_verify()` from `verikey_ota.c:200-363`)
  - `firmware/core/crypto/vk_envelope.c` (extracted `"VKSE050\0"` envelope + RSA `rsa_key_t.p` logic using `vk_zeroize()`)
  - `firmware/core/canokey/vk_device_port.c` (symmetric `s_busy_transport` across all 4 transports, `apdu_session_can_preempt()` guard, reset callback clearing `s_oath_selected`, lock-free unmount handoff) <!-- Red-Team Fix #2, #9 -->
  - `firmware/core/canokey/vk_applet_hooks.c` (keeping `admin_process_apdu()` -> `0x6A82`)
  - `firmware/core/canokey/vk_lfs_core.c` (LittleFS mount + `platform_config_page_*` via `vk_plat_cfg_*` + encrypted record wrapper delegating AEAD to `vk_crypto_lfs_{encrypt,decrypt}()`, failing closed on KV/key errors with zero ephemeral RAM fallback, gating `ensure_fido_dev_attestation()` behind explicit dev-only flag) <!-- Red-Team Fix #3, #10, #11 -->
  - `firmware/core/usb/usb_desc_shared.h` (VID `0x20A0`, PID `0x42D4`, `bcdUSB 0x0210`, `bcdDevice 0x0101`, BOS WebUSB + 178B MS OS 2.0 tables)
  - `firmware/core/usb/usb_proto_ctaphid.c` (CTAPHID 64B routing, vendor `0xC0` stub, symmetric transport lease)
  - `firmware/core/usb/usb_proto_ccid.c` (CCID bulk/notify protocol bridge to `canokey-core`)
  - `firmware/core/usb/usb_proto_webusb.c` (`0x00..0x35` dispatcher, `SESSION_UNLOCK`, AID allowlist, CTAP2 mgmt allowlist `{0x04,0x06,0x07,0x0A,0x41}`, `CANCEL 0x20`, 5s `0x61xx` chain timeout, reset callback for `s_oath_selected`, lock-free `on_unmount` flag) <!-- Red-Team Fix #2, #9 -->
  - `firmware/core/usb/usb_proto_ota.c` (76-byte `OTA_INFO (0x30)` v2 with atomic `detected_features` read, domain-separated Ed25519 signature verification over `SHA256("VeriKey-OTA-v2" || mcu_id || ota_format || board_preset || SHA256(bin))` at `OTA_BEGIN` before UP prompt/flash erase, calls `verikey_transport_acquire(VERIKEY_TRANSPORT_USB_WEBUSB)` on `OTA_BEGIN`, `#if defined(VK_CFG_ALLOW_UNSIGNED_OTA) && (VK_CFG_ALLOW_UNSIGNED_OTA == 1)`, 30s watchdog) <!-- Red-Team Fix #2, #6, #8, #11 -->
  - `firmware/core/ui/vk_ui_manager.c` (atomic `compiled_features` / `detected_features` registry, Fresh-Edge `BTN_OK` UP prompt coordinator, optional OLED menu state machine)
- Create in `firmware/modules/`:
  - `firmware/modules/oled_ssd1306/oled_ssd1306.c` & `include/vk_mod_oled.h` (pure-C SSD1306/SH1106 on `vk_i2c_write` + boot-probe fallback clearing `VK_FEAT_OLED` atomically on NACK)
  - `firmware/modules/input_buttons/input_buttons.c` & `include/vk_mod_buttons.h` (pure-C debounce 40ms + Fresh-Edge UP; `BTN_OK` mandatory, `UP/DOWN/BACK` gated by `VK_CFG_NAV_BUTTONS`)
- Create / Lock ESP-IDF Project Root in `firmware/ports/esp32s3/` <!-- Red-Team Fix #7 -->:
  - `firmware/ports/esp32s3/CMakeLists.txt` (canonical ESP-IDF project root; remove legacy root `CMakeLists.txt` / `main/` / `components/` after migration)
  - `firmware/ports/esp32s3/partitions.csv`, `sdkconfig.defaults` (enable `CONFIG_BOOTLOADER_APP_ANTI_ROLLBACK=y` and `CONFIG_APP_SECURE_VERSION=1` <!-- Red-Team Fix #5 -->, keep `CONFIG_SPIRAM=n` and `CONFIG_ESP_COREDUMP_ENABLE_TO_NONE=y`), `sdkconfig.devkit` (`esp32s3-headless` overlay)
  - `firmware/ports/esp32s3/main/main.c` (deferred OTA boot confirmation requires `verikey_usb_is_mounted()` — or explicit physical `BTN_OK` confirm on battery boot — never auto-confirming on `!vbus_present` alone! <!-- Red-Team Fix #8 -->)
  - `firmware/ports/esp32s3/main/Kconfig.projbuild` (independent `CONFIG_VERIKEY_MOD_OLED`, `CONFIG_VERIKEY_MOD_NAV_BUTTONS`, `CONFIG_VERIKEY_HEADLESS_BOOT_BTN`, `CONFIG_VERIKEY_HAS_BATTERY_SENSE` default `n` on devkits, decoupled `CONFIG_VERIKEY_HEADLESS_LED_GPIO`, `CONFIG_VERIKEY_BOARD_PRESET`) <!-- Red-Team Fix #7 -->
  - `firmware/ports/esp32s3/main/board_pins.h` (updated to `CONFIG_VERIKEY_HEADLESS_BOOT_BTN`, `CONFIG_VERIKEY_HAS_BATTERY_SENSE`, and `CONFIG_VERIKEY_HEADLESS_LED_GPIO`, preserving all `_Static_assert` guards) <!-- Red-Team Fix #7 -->
  - `firmware/ports/esp32s3/hal/{esp_platform.c,esp_storage.c,esp_crypto_psa.c,esp_ota.c,esp_bus.c}` (fail closed on NVS key error — remove silent ephemeral fallback in `esp_storage.c`/`esp_crypto_psa.c` <!-- Red-Team Fix #3 -->; `esp_crypto_psa.c` keeps `sar_adc_rng_mutex`, `OPTIGA Trust M` seam, and `vk_crypto_lfs_{encrypt,decrypt}()`)
  - `firmware/ports/esp32s3/usb/tusb_adapter.c` (`s_ota_info_buf[VK_OTA_INFO_V2_LEN]` with `_Static_assert(sizeof(s_ota_info_buf) >= 76)`, lock-free unmount callback setting atomic flag only) <!-- Red-Team Fix #6, #9 -->
- Create in `firmware/host_sim/`:
  - `firmware/host_sim/{CMakeLists.txt,mock_hal.c,test_core_and_modules.c}` (tests: Ed25519 RFC 8032 TV1 + verify, `VKSE050` envelope, 76B `OTA_INFO` v2, domain-separated OTA signature accept & cross-preset reject at `OTA_BEGIN`, unsigned all-zero signature fail-closed `0x69` with `VK_CFG_ALLOW_UNSIGNED_OTA=0`, WebUSB allowlist/reject `admin` `0x6A82` + `s_oath_selected` reset + 5s chain expiry, Fresh-Edge pre-held `BTN_OK` rejection, OLED boot-probe NACK graceful fallback) <!-- Red-Team Fix #2, #8, #11 -->
- Modify in Lockstep <!-- Red-Team Fix #6, #7, #14 -->:
  - `test_app/CMakeLists.txt`, `test_app/main/CMakeLists.txt`, `test_app/main/Kconfig.projbuild` (`source "../../firmware/ports/esp32s3/main/Kconfig.projbuild"`), `test_app/sdkconfig.defaults` (replace `CONFIG_VERIKEY_HEADLESS_DEVKIT=y` with `CONFIG_VERIKEY_HEADLESS_BOOT_BTN=y`, `CONFIG_VERIKEY_MOD_OLED=n`, `CONFIG_VERIKEY_MOD_NAV_BUTTONS=n`, `CONFIG_VERIKEY_HAS_BATTERY_SENSE=n`), `test_app/main/test_verikey_phase1.c`
  - `.github/workflows/firmware-build.yml` (update `paths:` to watch `firmware/**`, point `idf.py` to `-C firmware/ports/esp32s3`, and add `host-sim` job immediately so ESP32-S3 CI stays green across Phases 2–6)
  - `scripts/verify_phase1_host.py` (add `--check-ota-info` validating 76-byte `OTA_INFO (0x30)` over WebUSB right now so Phases 2–5 can verify hardware directly)
  - `docs/codebase-summary.md`, `docs/code-standards.md` (update file paths from `components/`/`main/` to `firmware/{core,modules,ports/esp32s3}`)

## Requirements

- [x] Zero direct ESP-IDF, FreeRTOS, Zephyr, STM32, or `psa/crypto.h` includes anywhere under `firmware/core/` or `firmware/modules/`.
- [x] Single Ed25519 implementation (`firmware/core/crypto/ed25519_standalone.c`) serving both `canokey-core` and WebUSB OTA signature verification.
- [x] `s_ota_info_buf` sized to `VK_OTA_INFO_V2_LEN` (76B) with `_Static_assert`; `OTA_INFO (0x30)` emits full 76-byte payload with bytes `0..39` identical to v1 and atomic `detected_features` reads.
- [x] On-device `OTA_BEGIN` verifies domain-separated Ed25519 signature (`"VeriKey-OTA-v2" || mcu_id || ota_format || board_preset || SHA256(bin)`) before UP prompt or flash erase; `VK_CFG_ALLOW_UNSIGNED_OTA=0` rejects all-zero signatures with `0x69`.
- [x] Deferred OTA rollback cancellation never triggers on `!vbus_present` alone; requires `verikey_usb_is_mounted()` (or explicit physical `BTN_OK` confirmation on battery boot).
- [x] Symmetric `s_busy_transport` lease + lock-free ISR-safe USB unmount handoff + `s_oath_selected` reset hook implemented and verified in `host-sim`.
- [ ] `ESP32-S3` builds cleanly for `esp32s3-headless` and `esp32s3-full`, `test_app/` passes all 6 Unity tests, `firmware-build.yml` stays green, and `scripts/verify_phase1_host.py --test-fido2 --check-ota-info` passes on hardware.

## Implementation Steps

1. Move `ed25519_standalone.c` into `firmware/core/crypto/` and port `ota_ed25519_verify()` (`verikey_ota.c:200-363`) onto its shared `gf` primitives as `vk_ed25519_verify()`.
2. Extract `vk_envelope.c`, `vk_device_port.c` (with symmetric `s_busy_transport` & reset hooks), `vk_applet_hooks.c`, and `vk_lfs_core.c` (using `vk_crypto_lfs_{encrypt,decrypt}()`, fail-closed on KV error) into `firmware/core/`.
3. Split `components/verikey_usb/` into `firmware/core/usb/` (protocol state machines, 76B `OTA_INFO` v2, domain-separated OTA verify, lock-free unmount flag, BOS/MSOS20 descriptor bytes) and `firmware/ports/esp32s3/usb/tusb_adapter.c` (`s_ota_info_buf[VK_OTA_INFO_V2_LEN]`, TinyUSB callbacks + `usbd_defer_func`).
4. Rewrite `oled_ssd1306.c` in `firmware/modules/oled_ssd1306/` on `vk_i2c_write` (pure-C SSD1306/SH1106 + 50 ms boot-probe graceful fallback) and port `input_buttons.c` into `firmware/modules/input_buttons/`.
5. Stand up `firmware/ports/esp32s3/` (HAL impls, updated `Kconfig.projbuild` with `CONFIG_VERIKEY_HAS_BATTERY_SENSE` & `CONFIG_VERIKEY_HEADLESS_LED_GPIO`, updated `board_pins.h`, `CONFIG_BOOTLOADER_APP_ANTI_ROLLBACK=y`, fixed deferred OTA confirm in `main.c`), update `test_app/`, `.github/workflows/firmware-build.yml`, `docs/codebase-summary.md`, and `docs/code-standards.md`, then delete superseded root `main/` and `components/`.
6. Add `--check-ota-info` to `scripts/verify_phase1_host.py` and build + run `firmware/host_sim/` covering all core/module unit & negative security tests.
7. Build both `esp32s3-headless` and `esp32s3-full`, flash `test_app/` (6 Unity tests) and firmware onto `ESP32-S3`, and run `verify_phase1_host.py --test-fido2 --check-ota-info`.

## Todo

- [x] Consolidate Ed25519 sign + verify in `firmware/core/crypto/ed25519_standalone.c`
- [x] Extract `canokey_port` + LittleFS core (symmetric lease, fail-closed KV, `vk_crypto_lfs_*`) into `firmware/core/canokey/`
- [x] Split `verikey_usb` into `firmware/core/usb/` (76B `OTA_INFO` v2, domain-separated OTA, lock-free unmount) and `ports/esp32s3/usb/tusb_adapter.c` (`s_ota_info_buf[76]`)
- [x] Port `oled_ssd1306` (pure-C I²C + probe fallback) and `input_buttons` into `firmware/modules/`
- [x] Complete `firmware/ports/esp32s3/`, update `test_app/`, `firmware-build.yml`, `docs/codebase-summary.md`, `docs/code-standards.md`, and remove legacy `components/`/`main/`
- [x] Add `--check-ota-info` to `scripts/verify_phase1_host.py` and pass `firmware/host_sim/` unit & negative tests
- [ ] Verify `ESP32-S3` builds, `test_app/` (6 Unity tests), and `verify_phase1_host.py --test-fido2 --check-ota-info`

## Verification & Success Criteria

- `grep -rn "esp_err\.h\|freertos/\|zephyr/\|stm32u5xx\|psa/crypto\.h" firmware/core/ firmware/modules/` exits with 0 matches.
- `cmake -S firmware/host_sim -B build_host && cmake --build build_host && ctest --test-dir build_host --output-on-failure` passes 100% (including unsigned-OTA `0x69` and cross-preset signature rejection).
- `idf.py -C firmware/ports/esp32s3 build && idf.py -C firmware/ports/esp32s3 size` passes for both `esp32s3-headless` and `esp32s3-full`; `test_app/` passes all 6 Unity tests; `scripts/verify_phase1_host.py --test-fido2 --check-ota-info` passes on `ESP32-S3`.

## Risk Assessment

- **CPU0↔CPU1 Unmount & Buffer Races:** Mitigated by lock-free `s_unmount_pending` flag in USB callbacks and `host-sim` concurrency/state-transition tests.
- **Breaking Existing `ESP32-S3` OTA During Transition From v1 Raw Digest to v2 Domain-Separated Signature:** Document cleanly that `sign_ota.py` emits v2 domain-separated signatures for all unified firmware releases; devices already on v1 flash the first v2 release via WebSerial recovery (or optional one-time v1 fallback flag during local dev).
