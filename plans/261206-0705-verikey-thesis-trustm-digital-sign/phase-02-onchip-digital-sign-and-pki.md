---
phase: 2
title: "Phase 2: On-Chip Hardware Digital Sign & PKI Lifecycle (CSR / Local CA / CRL)"
status: pending
priority: P1
effort: "14h"
dependencies: [1]
---

# Phase 2: On-Chip Hardware Digital Sign & PKI Lifecycle

## Goal

Provide **pure on-chip hardware digital signing** where the signing private key is generated inside `OPTIGA Trust M` (`0xE0F2` ECDSA P-256 / `0xE0FC` RSA-2048) and never enters ESP32-S3 SRAM, paired with an X.509 certificate in `0xE0E1`, exposed via both **CCID PIV Slot `9C`** (`OpenSC`/`PKCS#11`/`Adobe`) and a zero-backend **`#sign` view** in `web/` supporting PKCS#10 CSR, Local Thesis CA issuance, PDF (PAdES/CMS) signing, and CRL revocation verification.

## Architecture Decisions

- **1 Hardware Key, 2 Interfaces:** Map `canokey-core` **PIV Slot `9C` (Digital Signature)** through `verikey_crypto_hal` (`"VKSE050\0"` Key-Reference Envelope) directly to `optiga_crypt_ecdsa_sign()` (`0xE0F2`) / `optiga_crypt_rsa_sign()` (`0xE0FC`) so standard desktop tools (`pkcs11-tool`, `openssl`, LibreOffice, Adobe) and the browser `#sign` portal share the exact same hardware-bound key and X.509 certificate (`0xE0E1`).
- **Mandatory Two-Factor Signing Gate:** Every on-chip sign operation requires both **PIV PIN verification** and a fresh **physical `GPIO0` (`BOOT`) User Presence edge** (with onboard LED blinking during `UP_NEEDED`).
- **Zero-Backend Browser PKI & Signing:** All SHA-256 hashing, PKCS#10 CSR DER encoding, PDF ByteRange / CMS-PKCS#7 (PAdES) assembly, signature verification, and CRL revocation checking run 100% client-side inside `web/` under strict CSP (`default-src 'self'`).

## Tasks

- [ ] **Step 1 (Firmware On-Chip Sign Route):** Implement `verikey_trustm_sign_slot_9c()` and `verikey_trustm_keygen_slot_9c()` for `0xE0F2` (ECDSA P-256) and `0xE0FC` (RSA-2048), store/read X.509 cert in `0xE0E1`, and wire `PIV Slot 9C` via `verikey_crypto_hal` with mandatory PIN + Fresh-Edge `GPIO0` UP confirmation.
- [ ] **Step 2 (WebUSB Interface 2 `PIV_AID` Allowlist):** Widen the explicit AID allowlist in `components/verikey_usb/usb_webusb_driver.c` from `{ OATH_AID }` to `{ OATH_AID, PIV_AID }` while keeping `applets/admin` (`0x6A82`) and raw CTAP2 `MakeCredential`/`GetAssertion` strictly blocked.
- [ ] **Step 3 (Browser PIV/Sign Protocol & PKI Client):** Add `web/src/protocols/piv-sign-client.ts` implementing PIV Slot `9C` keygen, `GENERAL AUTHENTICATE` digest signing, PKCS#10 CSR export, X.509 cert import/parse, PDF (PAdES/CMS) & detached file signing/verification, and CRL revocation list checking; extend `web/src/usb/mock-transport.ts` with real WebCrypto P-256 simulation.
- [ ] **Step 4 (Material 3 `#sign` View & Local Thesis CA Tooling):** Add `web/src/views/DigitalSignView.tsx` (`#sign` destination in `AppShell.tsx` / `DeviceContext.tsx`) with Key/CSR/Cert lifecycle panel, drag-and-drop PDF/file signing & verification, and CRL revocation demo toggle; add a reproducible OpenSSL Local Thesis CA script under `scripts/` for demo cert signing and revocation.
- [ ] **Step 5 (Tests):** Add deterministic Vitest suites for CSR DER encoding, X.509 cert validation, 1-byte tamper rejection, and CRL `REVOKED` status handling; verify desktop interop via `pkcs11-tool` / `openssl` over CCID.
