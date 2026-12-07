# Project Roadmap (Core Baseline — `main` / `thesis`)

> **Authority Note:** Only items listed under **Shipped Baseline** represent current repository behavior verified by tests and CI. Items under **Intended Core Direction** describe planned work in [`../plans/261206-0705-verikey-thesis-trustm-digital-sign/plan.md`](../plans/261206-0705-verikey-thesis-trustm-digital-sign/plan.md) and must not be treated as shipped capabilities until their corresponding components and tests land. The 4-phase multifunction hardware expansion roadmap (OLED, biometrics, NFC) has been moved to branch **`v2`**.

## 1. Shipped Baseline (Implemented on `main`)

### Firmware Phase 1 & WebUSB Dual-OTA Baseline

- **Executable Owners:** [`../main/`](../main/), [`../components/canokey_port/`](../components/canokey_port/), [`../components/verikey_crypto/`](../components/verikey_crypto/), [`../components/verikey_ui/`](../components/verikey_ui/), [`../components/verikey_usb/`](../components/verikey_usb/), [`../test_app/`](../test_app/)
- **Shipped Capabilities:**
  - `ESP32-S3-N16R8` `headless-devkit` build (`CONFIG_VERIKEY_HEADLESS_DEVKIT=y`, onboard `GPIO0` `BOOT` UP) on ESP-IDF `v6.1.1` (plus inherited `full-hardware` profile).
  - 3-interface USB Composite (`0x20A0:0x42D4`, `bcdUSB 0x0210`, `bcdDevice 0x0101`): Interface 0 CTAPHID (FIDO2/WebAuthn), Interface 1 CCID (OpenPGP v3.4, PIV, OATH), and Interface 2 EP0-only WebUSB (`0xFF`) with WebUSB BOS + Microsoft OS 2.0 WinUSB descriptors.
  - Exclusive transport session lease (`verikey_transport_t`), physical `SESSION_UNLOCK` (`0x03`), active UP prompt cancellation (`CANCEL 0x20`), and excluded `applets/admin` (`0x6A82`).
  - `verikey_crypto_hal` with 32-byte `"VKSE050\0"` Key-Reference Envelope (`rsa_key_t.p`), `sar_adc_rng_mutex` ADC1/RNG serialization, `TF-PSA-Crypto` + standalone RFC 8032 `Ed25519` / RFC 7748 `X25519`, and 16-byte-aligned `canokey_lfs` with NVS-backed `AES-256-GCM` record encryption.
  - Ed25519-signed WebUSB Dual-OTA (`ota_0 <-> ota_1`, `<= 2048 B` chunks, `30s` watchdog, `OTA_ABORT`, and deferred boot-health rollback cancellation) with CI auto-signing (`scripts/sign_ota.py`).

### VeriKey Web Manager v1 (Static Web Portal)

- **Executable Owners:** [`../web/`](../web/), [`../wiki/`](../wiki/), [`../.github/workflows/deploy-web-manager.yml`](../.github/workflows/deploy-web-manager.yml)
- **Shipped Capabilities:**
  - Zero-backend, strict-CSP React 19 + TypeScript + MUI v7 Web Manager SPA with 28 tonal color tokens, light/dark schemes, Keystone Monogram brand identity, offline service icons, adaptive Navigation Rail / Navigation Bar, and VitePress `/docs/` wiki deployed on Cloudflare Pages.
  - **Passkeys (`#passkeys`):** Volatile FIDO2 PIN unlock (with expired token `0x33`/`0x38` recovery), capacity bar, RP-grouped discoverable credential listing, and confirmed deletion over CTAP2 `CredentialManagement`.
  - **2FA (`#oath`):** Live 30s TOTP grid (paused on hidden tab or 5-min idle), Touch-to-Reveal (`0x7C`), HOTP (`0x77`), PBKDF2 OATH password validation, and `otpauth://` / QR / manual account enrollment.
  - **PIN & Reset (`#pin-reset`):** FIDO2 PIN set/change, OATH password set/change/remove, and two-step 10-second boot-window FIDO2 Factory Reset (`authenticatorReset 0x07`).
  - **Firmware (`#firmware`):** Same-origin `./firmware/manifest.json` catalog, signed WebUSB Dual-OTA updater, and NVS-preserving discrete 4-segment WebSerial ROM bootloader recovery flasher.

---

## 2. Intended Core Direction (`main` / `thesis` — Planned, Not Yet Shipped)

Master plan: [`../plans/261206-0705-verikey-thesis-trustm-digital-sign/plan.md`](../plans/261206-0705-verikey-thesis-trustm-digital-sign/plan.md).

### Core Phase 1: `OPTIGA Trust M` Cutover & ESP32-S3 Hardening

- **Plan Owner:** [`../plans/261206-0705-verikey-thesis-trustm-digital-sign/phase-01-trustm-core-and-hardening.md`](../plans/261206-0705-verikey-thesis-trustm-digital-sign/phase-01-trustm-core-and-hardening.md)
- **Decision Gate (`PENDING — Chưa chốt`):** Step 1 live bench probe of `SLS32AIA010ML` OID `0xE0C2` / `0xE200` locks **Path A (V3 native AES-256/HKDF `0xE200`)** vs **Path B (V1/V3 universal P-256 ECDH `0xE0F1`)**.
- **Intended Scope:** Integrate `Infineon/optiga-trust-m` over `I2C_NUM_1` (`GPIO41/42`, `0x30`, `GPIO10` active-low `TRUSTM_RST`) with rotated Shielded Connection (`0xE140`), TRNG mixing, Monotonic Counter (`0xE120–0xE123`) anti-rollback, `CONFIG_VERIKEY_TRUSTM_STRICT=y`, bounded Power-On KATs, and operator-confirmed ESP32-S3 hardening (`RSA-3072` Secure Boot v2, Flash/NVS Encryption, JTAG disable) on a dedicated demo board.

### Core Phase 2: On-Chip Hardware Digital Sign & PKI Lifecycle (`#sign`)

- **Plan Owner:** [`../plans/261206-0705-verikey-thesis-trustm-digital-sign/phase-02-onchip-digital-sign-and-pki.md`](../plans/261206-0705-verikey-thesis-trustm-digital-sign/phase-02-onchip-digital-sign-and-pki.md)
- **Intended Scope:** Generate non-exportable signing keys directly inside `OPTIGA Trust M` (`0xE0F2` ECDSA P-256 / `0xE0FC` RSA-2048) + X.509 cert (`0xE0E1`), wire into **PIV Slot `9C`** (CCID PKCS#11/OpenSC/Adobe) and widen WebUSB Interface 2 allowlist to `{ OATH_AID, PIV_AID }`. Add Web Manager `#sign` view supporting PKCS#10 CSR export, Local Thesis CA cert issuance/import, zero-backend PDF (PAdES/CMS) & file signing/verification, and **CRL revocation checks**.

### Core Phase 3: Hardware Key Attestation (`0xE0E0`), Tamper-Evident Audit Log & Diagnostics/Benchmark (`#security`)

- **Plan Owner:** [`../plans/261206-0705-verikey-thesis-trustm-digital-sign/phase-03-attestation-audit-and-diagnostics.md`](../plans/261206-0705-verikey-thesis-trustm-digital-sign/phase-03-attestation-audit-and-diagnostics.md)
- **Intended Scope:** Extend EP0-only WebUSB Interface 2 (`0x40–0x44`, 0 extra endpoints) to deliver:
  1. **Hardware Key Attestation (`0xE0E0`):** Infineon Factory Device Cert chain proving on-chip key provenance (`SIGN_ATTEST 0x44`).
  2. **Tamper-Evident Audit Log (`0xE120`):** Hash-chained LittleFS security log bound to Trust M Monotonic Counter (`AUDIT_INFO 0x42`, `AUDIT_READ 0x43`) detecting flash rollback or deletion.
  3. **Security Posture & Live Crypto Benchmark (`#security`):** Live eFuse/Trust M/PSRAM/Shielded I²C posture (`DIAG_POSTURE 0x40`) and `PSA Software` vs `Trust M On-Chip` signing latency benchmark (`BENCH_RUN 0x41`) with CSV export.

### Core Phase 4: Threat Model Evaluation, Fault Injection & Defense Readiness

- **Plan Owner:** [`../plans/261206-0705-verikey-thesis-trustm-digital-sign/phase-04-evaluation-and-defense.md`](../plans/261206-0705-verikey-thesis-trustm-digital-sign/phase-04-evaluation-and-defense.md)
- **Intended Scope:** Execute hardware-in-the-loop verification, negative/fault-injection tests (missing Trust M fail-closed, LittleFS byte flip, audit/PIN rollback detection, CRL revocation, unsigned/downgrade OTA), benchmark CSV capture, and cross-OS + mobile USB-C interop matrix.

---

## 3. Deferred / Future Work (Moved to Branch `v2`)

Preserved in [`../plans/261123-0212-verikey-multifunction-security-key/plan.md`](../plans/261123-0212-verikey-multifunction-security-key/plan.md) on branch **`v2`** so `main` stays focused on the core headless USB-C baseline:

- **Exterior `0.92"` OLED (`I2C_NUM_0`), 4 External Tactile Buttons, & LiPo Battery / Deep Sleep**
- **Hardware Phase 2 (`v2`):** `HLK-ZW111` Capacitive Fingerprint Biometric UV Gate
- **Hardware Phase 3 (`v2`):** `TI TRF7970A` 13.56 MHz Multi-Card NFC Emulator & NFC CTAP
- **BLE Wireless Transport:** Rejected on the core baseline (see Decision Ledger in [`./system-architecture.md`](./system-architecture.md))
- **Web Manager OpenPGP UI (`v2`):** Deferred (OpenPGP v3.4 remains usable via standard `gpg` CLI over CCID Interface 1)
