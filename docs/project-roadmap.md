# Project Roadmap

> **Authority Note:** Only items listed under **Shipped Baseline** represent current repository behavior verified by tests and CI. Items under **Intended Direction** describe planned architecture from [`../plans/`](../plans/) and must not be treated as shipped capabilities until their corresponding components and tests land on `main`.

## 1. Shipped Baseline (Implemented on `main`)

### Firmware Phase 1 & WebUSB Dual-OTA Baseline

- **Executable Owners:** [`../main/`](../main/), [`../components/canokey_port/`](../components/canokey_port/), [`../components/verikey_crypto/`](../components/verikey_crypto/), [`../components/verikey_ui/`](../components/verikey_ui/), [`../components/verikey_usb/`](../components/verikey_usb/), [`../test_app/`](../test_app/)
- **Shipped Capabilities:**
  - `ESP32-S3-N16R8` dual-profile build (`full-hardware` and `headless-devkit` via `CONFIG_VERIKEY_HEADLESS_DEVKIT`) on ESP-IDF `v6.1.1`.
  - 3-interface USB Composite (`0x20A0:0x42D4`, `bcdUSB 0x0210`, `bcdDevice 0x0101`): Interface 0 CTAPHID (FIDO2/WebAuthn), Interface 1 CCID (OpenPGP v3.4, PIV, OATH), and Interface 2 EP0-only WebUSB (`0xFF`) with WebUSB BOS + Microsoft OS 2.0 WinUSB descriptors.
  - Exclusive transport session lease (`verikey_transport_t`), physical `SESSION_UNLOCK` (`0x03`), active UP prompt cancellation (`CANCEL 0x20`), and excluded `applets/admin` (`0x6A82`).
  - `verikey_crypto_hal` with 32-byte `"VKSE050\0"` Key-Reference Envelope (`rsa_key_t.p`), `sar_adc_rng_mutex` ADC1/RNG serialization, `TF-PSA-Crypto` + standalone RFC 8032 `Ed25519` / RFC 7748 `X25519`, and 16-byte-aligned `canokey_lfs` with NVS-backed `AES-256-GCM` record encryption.
  - Ed25519-signed WebUSB Dual-OTA (`ota_0 <-> ota_1`, `<= 2048 B` chunks, `30s` watchdog, `OTA_ABORT`, and deferred boot-health rollback cancellation).

### VeriKey Web Manager v1 (Static Material 3 Portal)

- **Executable Owners:** [`../web/`](../web/), [`../.github/workflows/deploy-web-manager.yml`](../.github/workflows/deploy-web-manager.yml)
- **Shipped Capabilities:**
  - Zero-backend, strict-CSP React 19 + TypeScript + MUI v7 Material 3 SPA with 28 tonal color tokens, light/dark schemes, and adaptive Navigation Rail / Navigation Bar.
  - **Passkeys (`#passkeys`):** Volatile FIDO2 PIN unlock, capacity bar, RP-grouped discoverable credential listing, and confirmed deletion over CTAP2 `CredentialManagement`.
  - **2FA (`#oath`):** Live 30s TOTP grid (paused on hidden tab or 5-min idle), Touch-to-Reveal (`0x7C`), HOTP (`0x77`), PBKDF2 OATH password validation, and `otpauth://` / QR / manual account enrollment.
  - **PIN & Reset (`#pin-reset`):** FIDO2 PIN set/change, OATH password set/change/remove, and two-step 10-second boot-window FIDO2 Factory Reset (`authenticatorReset 0x07`).
  - **Firmware (`#firmware`):** Same-origin `./firmware/manifest.json` catalog, signed WebUSB Dual-OTA updater, and NVS-preserving discrete 4-segment WebSerial ROM bootloader recovery flasher.

---

## 2. Intended Direction (Planned, Not Yet Shipped)

Detailed specifications and pre-execution scout gates for the phases below live in [`../plans/261123-0212-verikey-multifunction-security-key/`](../plans/261123-0212-verikey-multifunction-security-key/) and [`../plans/261123-1038-verikey-web-manager/plan.md`](../plans/261123-1038-verikey-web-manager/plan.md).

### Hardware Phase 2: `HLK-ZW111` Biometric User Verification Gate (Intended)

- **Plan Owner:** [`../plans/261123-0212-verikey-multifunction-security-key/phase-02-hlk-zw111-biometric-uv-gate.md`](../plans/261123-0212-verikey-multifunction-security-key/phase-02-hlk-zw111-biometric-uv-gate.md)
- **Intended Scope:** Integrate the `HLK-ZW111` capacitive fingerprint sensor on `UART_NUM_1` (`GPIO17/18`, touch wake `GPIO21`, load switch `GPIO38`) to gate touch-required signing (`VERIKEY_UV_POLICY_BIOMETRIC`) and local OLED administrative menus on live `1:N` matching (`PS_UpChar`/`PS_UpImage` omitted), with a 5-strike NVS-persisted exponential cooldown and headless PIV `9A/9D` policy compatibility.

### Hardware Phase 3: `TI TRF7970A` 13.56 MHz Multi-Card Emulator & NFC CTAP (Intended)

- **Plan Owner:** [`../plans/261123-0212-verikey-multifunction-security-key/phase-03-trf7970a-nfc-badge-and-ctap.md`](../plans/261123-0212-verikey-multifunction-security-key/phase-03-trf7970a-nfc-badge-and-ctap.md)
- **Intended Scope:** Run an IRAM-backed `TRF7970A` SPI driver on `CPU0` (`SPI2_HOST`, `GPIO11–16`) for 13.56 MHz `ISO14443-3A` 4B/7B UID badge capture/emulation (up to 8 NVS-encrypted slots) and `ISO-DEP` (`ISO14443-4`) NFC FIDO2/PIV transport with `FWI >= 10`, proactive pre-flash-write `S(WTX)` frame extension, mandatory biometric/touch UV consent, and full-session USB/NFC transport leasing.

### Hardware Phase 4: `OPTIGA Trust M` (`SLS32AIA010ML`) Cutover & ESP32-S3 Hardening (Intended)

- **Plan Owner:** [`../plans/261123-0212-verikey-multifunction-security-key/phase-04-nxp-se050-cutover-and-hardening.md`](../plans/261123-0212-verikey-multifunction-security-key/phase-04-nxp-se050-cutover-and-hardening.md) *(filename preserved for link stability after the hardware pivot from bare `NXP SE050`)*
- **Intended Scope:** Cut `verikey_crypto_hal` and `lfs_port.c` over to **Infineon OPTIGA™ Trust M (`SLS32AIA010ML` / Adafruit PID 4351)** on dedicated internal `I2C_NUM_1` (`GPIO41/42`, `0x30`, `GPIO10` active-low `RST`) over rotated Shielded Connection (`0xE140`), locking either Path A (V3 native AES-256/HKDF KEK) or Path B (V1/V3 universal P-256 ECDH KEK) at the Step 1 bench probe, with Monotonic Counter (`0xE120–0xE123`) anti-rollback, bounded power-on KATs, and operator-confirmed ESP32-S3 platform hardening (`RSA-3072` Secure Boot v2, Flash/NVS Encryption, ROM Secure Download Mode).

### Web Manager v2 Extension: OpenPGP & PIV Browser Management (Intended)

- **Plan Owner:** [`../plans/261123-1038-verikey-web-manager/plan.md`](../plans/261123-1038-verikey-web-manager/plan.md) (`Extension Trace`)
- **Intended Scope:** Widen the WebUSB Interface 2 APDU AID allowlist in [`../components/verikey_usb/usb_webusb_driver.c`](../components/verikey_usb/usb_webusb_driver.c) to include OpenPGP (`D27600012401`) and PIV (`A000000308000010000100`) and add corresponding Material 3 views and APDU clients in [`../web/`](../web/) while keeping the EP0 transport and WinUSB descriptors unchanged.
