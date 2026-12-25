# Project Roadmap (Unified `main`)

> **Authority Note:** Only items listed under **Shipped Baseline** represent current repository behavior verified by tests and CI. Items under **Unified Multi-MCU Roadmap** and **Optional `ESP32-S3` `OPTIGA Trust M` Extension** describe planned work in [`../plans/261225-0649-verikey-unified-multi-mcu-firmware/plan.md`](../plans/261225-0649-verikey-unified-multi-mcu-firmware/plan.md) and [`../plans/261206-0705-verikey-thesis-trustm-digital-sign/plan.md`](../plans/261206-0705-verikey-thesis-trustm-digital-sign/plan.md) and must not be treated as shipped capabilities until their corresponding components and tests land. Legacy branches `v2` and `thesis` have been retired and unified onto `main`.

## 1. Shipped Baseline (Implemented on `main`)

### `ESP32-S3` Firmware Baseline & WebUSB Dual-OTA

- **Executable Owners:** [`../main/`](../main/), [`../components/canokey_port/`](../components/canokey_port/), [`../components/verikey_crypto/`](../components/verikey_crypto/), [`../components/verikey_ui/`](../components/verikey_ui/), [`../components/verikey_usb/`](../components/verikey_usb/), [`../test_app/`](../test_app/), [`../firmware/core/include/`](../firmware/core/include/)
- **Shipped Capabilities:**
  - `ESP32-S3-N16R8` `headless-devkit` (`CONFIG_VERIKEY_HEADLESS_DEVKIT=y`, onboard `GPIO0` `BOOT` UP) and `full-hardware` (`0.92"` SSD1306 OLED, 4 tactile buttons, LiPo power path) builds on `ESP-IDF v6.1.1`.
  - 3-interface USB Composite (`0x20A0:0x42D4`, `bcdUSB 0x0210`, `bcdDevice 0x0101`): Interface 0 CTAPHID (FIDO2/WebAuthn), Interface 1 CCID (OpenPGP v3.4, PIV, OATH), and Interface 2 EP0-only WebUSB (`0xFF`) with WebUSB BOS + Microsoft OS 2.0 WinUSB descriptors.
  - Exclusive transport session lease (`verikey_transport_t`), physical `SESSION_UNLOCK` (`0x03`), active UP prompt cancellation (`CANCEL 0x20`), and excluded `applets/admin` (`0x6A82`).
  - `verikey_crypto_hal` with 32-byte `"VKSE050\0"` Key-Reference Envelope (`rsa_key_t.p`), `sar_adc_rng_mutex` ADC1/RNG serialization, `TF-PSA-Crypto` + standalone RFC 8032 `Ed25519` / RFC 7748 `X25519`, and 16-byte-aligned `canokey_lfs` with NVS-backed `AES-256-GCM` record encryption.
  - Ed25519-signed WebUSB Dual-OTA (`ota_0 <-> ota_1`, `<= 2048 B` chunks, `30s` watchdog, `OTA_ABORT`, and deferred boot-health rollback cancellation) with CI auto-signing (`scripts/sign_ota.py`).
  - Pure-C SDK-agnostic HAL contracts (`firmware/core/include/vk_*.h`), 76-byte `OTA_INFO (0x30)` v2 layout contract, and shared `canokey-core` CMake codegen (`firmware/core/cmake/canokey_codegen.cmake`).

### VeriKey Web Manager v1 (Static Web Portal)

- **Executable Owners:** [`../web/`](../web/), [`../wiki/`](../wiki/), [`../.github/workflows/deploy-web-manager.yml`](../.github/workflows/deploy-web-manager.yml)
- **Shipped Capabilities:**
  - Zero-backend, strict-CSP React 19 + TypeScript + MUI v7 Web Manager SPA with 28 tonal color tokens, light/dark schemes, Keystone Monogram brand identity, offline service icons, adaptive Navigation Rail / Navigation Bar, and VitePress `/docs/` wiki deployed on Cloudflare Pages.
  - **Passkeys (`#passkeys`):** Volatile FIDO2 PIN unlock (with expired token `0x33`/`0x38` recovery), capacity bar, RP-grouped discoverable credential listing, and confirmed deletion over CTAP2 `CredentialManagement`.
  - **2FA (`#oath`):** Live 30s TOTP grid (paused on hidden tab or 5-min idle), Touch-to-Reveal (`0x7C`), HOTP (`0x77`), PBKDF2 OATH password validation, and `otpauth://` / QR / manual account enrollment.
  - **PIN & Reset (`#pin-reset`):** FIDO2 PIN set/change, OATH password set/change/remove, and two-step 10-second boot-window FIDO2 Factory Reset (`authenticatorReset 0x07`).
  - **Firmware (`#firmware`):** Same-origin `./firmware/manifest.json` catalog, signed WebUSB Dual-OTA updater, and NVS-preserving discrete 4-segment WebSerial ROM bootloader recovery flasher.

---

## 2. Unified Multi-MCU Firmware & Web Manager Roadmap (Planned, Not Yet Shipped)

Master plan: [`../plans/261225-0649-verikey-unified-multi-mcu-firmware/plan.md`](../plans/261225-0649-verikey-unified-multi-mcu-firmware/plan.md).

- **Phase 1 — Branch Unification, Core HAL Contracts & Shared Build CMake:** Consolidate `main`/`v2`/`thesis` onto `main`, lock pure-C HAL headers (`vk_err.h`, `vk_config.h`, `vk_hal_{platform,storage,crypto,ota,bus}.h`), and extract shared `canokey_codegen.cmake`.
- **Phase 2 — Pure-C Core Extraction, USB Protocol Split & `ESP32-S3` Port Migration:** Extract `firmware/core/` (consolidated Ed25519 sign/verify, symmetric transport lease, lock-free unmount handoff, 76B `OTA_INFO` v2, domain-separated OTA v2) + hybrid `firmware/modules/{oled_ssd1306,input_buttons}` + native `firmware/ports/esp32s3/` (`ESP-IDF v6.1.1`) + Linux `host-sim` test suite with zero regression on `ESP32-S3`.
- **Phase 3 — `STM32U585` Zephyr Non-TF-M Bring-Up (`TZEN=0`):** Stand up `firmware/ports/stm32u585/` on `Zephyr RTOS` (`usbd` 3-interface composite `0x20A0:0x42D4`, `WeAct STM32U585CIU6` LDO-only devicetree, hybrid OLED/Nav boot-probe fallback, internal flash LittleFS + independent NVS/ZMS KV store).
- **Phase 4 — Optional NFC Module (`NXP PN7160` NCI 2.0):** Add `firmware/modules/nfc_pn7160/` (`PN7160A1HN` I²C primary at `0x28` on dedicated bus separate from OLED, modular transport for `PN7160B1HN` SPI) supporting ISO-DEP FIDO2/PIV HCE, 13.56 MHz Reader scanning, and Type-4 Tag/UID emulation with mandatory physical Fresh-Edge `BTN_OK` UP (wrapping `is_nfc()` and `wait_for_user_presence()`).
- **Phase 5 — `STM32U585` TrustZone (`TF-M /ns`), Hardware RoT & MCUboot Dual-Bank OTA:** Enable `weact_stm32u585/stm32u585xx/ns` on pure 2 MB internal flash (contiguous Bank 1 Secure `SECWM1` + NS Slot 0 + Bank 2 Secondary + `canokey_lfs`), `TF-M PROFILE_MEDIUM` (HUK/ITS/P-256/AES/HMAC/TRNG) + compact NS mbedTLS (raw CRT RSA + `SECP256K1`/`384R1`/`521R1`, encrypted at rest and zeroized immediately), production MCUboot BL2 signing keys, hardware anti-rollback, Active Tamper (`TAMP`), and operator-confirmed `RDP Level 2` provisioning.
- **Phase 6 — Multi-Target OTA Signing, WebUSB `OTA_INFO` v2 & Web Manager:** Upgrade `sign_ota.py` and `manifest.json` v2 to domain-separated signatures, add capability-aware UI and cross-MCU/cross-preset OTA guards in `web/`, verify SHA-256 + Ed25519 signatures before WebSerial/WebDFU flashing, and integrate official signed `stm32u585-<preset>-recovery-nontfm.bin` (`TZEN=0`, badged *"Non-TrustZone / Quick-Start (no HUK/TF-M)"*) for one-click WebDFU alongside SWD `.hex` TF-M provisioning.
- **Phase 7 — Unified Multi-MCU CI, Release Packaging & End-to-End Verification:** Build and test `host-sim`, `esp32s3-{headless,full}`, `stm32u585-{headless,full}` (TF-M `/ns` + `TZEN=0` WebDFU recovery), `scripts/test_sign_ota.py`, and `web/` in unified CI and release workflows.

---

## 3. Optional `ESP32-S3` Extension Track: `OPTIGA Trust M` & On-Chip Digital Sign (Preserved Seam)

Master plan preserved intact on `main`: [`../plans/261206-0705-verikey-thesis-trustm-digital-sign/plan.md`](../plans/261206-0705-verikey-thesis-trustm-digital-sign/plan.md).

- **Scope (`ESP32-S3` Only, `VK_CFG_SE_TRUSTM=1`):** Pluggable `firmware/modules/se_trustm/` implementing `vk_hal_crypto.h` over `I2C_NUM_1` (`GPIO41/42`, `0x30`, `TRUSTM_RST` `GPIO10`) with Shielded Connection (`0xE140`), On-Chip Hardware Digital Sign (`0xE0F2`/`0xE0FC` + X.509 `0xE0E1` mapped to PIV Slot `9C` and `#sign`), Hardware Key Attestation (`0xE0E0`), Tamper-Evident Audit Log (`0xE120`), Security Posture & Crypto Benchmark (`#security`, `0x40–0x44`), and Web Manager views gated on `detectedFeatures & VK_FEAT_OPTIGA_TRUSTM`.

---

## 4. Explicitly Dropped / Out-of-Scope Tracks

- **`HLK-ZW111` Capacitive Fingerprint Sensor:** Permanently dropped (2026-12-16); replaced by physical Fresh-Edge `BTN_OK` UP + host protocol PINs.
- **`TI TRF7970A` / `ST25R3916B` NFC Transceivers:** Superseded by `NXP PN7160` (NCI 2.0).
- **BLE Wireless Transport:** Rejected across all targets.
- **Web Manager OpenPGP UI:** Future extension after Phase 7 (OpenPGP v3.4 remains usable via standard `gpg` CLI over CCID Interface 1).
