---
title: "VeriKey Thesis: Headless ESP32-S3 + OPTIGA Trust M Security Key & Hardware Digital Signer"
description: "Graduation thesis branch scope combining shipped Phase 1 + Web Manager v1 with OPTIGA Trust M (SLS32AIA010ML) hardware root-of-trust, ESP32-S3 platform hardening, On-Chip Digital Sign (PIV 9C + WebUSB #sign), Hardware Key Attestation (0xE0E0), Tamper-Evident Audit Log (0xE120), Security Posture & Live Benchmark, and PKI CSR/CRL lifecycle."
status: pending
priority: P1
effort: "46h"
branch: main
tags: [thesis, baseline, security, optiga-trust-m, digital-sign, pki, attestation, audit-log, benchmark]
blockedBy: []
blocks: []
created: 2026-12-06
---

# VeriKey Core Baseline & Thesis Scope (`main` synced with `thesis`)

## Overview

This plan defines the focused core baseline on `main` (synced with `thesis`; the 4-phase multifunction expansion with OLED, biometrics, and NFC has been moved to branch `v2`). It builds directly on VeriKey's shipped **Phase 1 Firmware** (`ESP32-S3-N16R8`, USB Composite `CTAPHID` + `CCID` + EP0 `WebUSB`, `canokey-core`, Ed25519-signed Dual-OTA, `AES-256-GCM` LittleFS) and **Web Manager v1** (`web/`), narrowing the physical hardware strictly to **`ESP32-S3-N16R8` (headless USB-C) + `Infineon OPTIGA™ Trust M` (`SLS32AIA010ML` / Adafruit PID 4351)** while adding **On-Chip Hardware Digital Signing** and four high-value security/evaluation capabilities.

## Architecture Map

```mermaid
flowchart LR
    subgraph Host["Host OS & Mobile USB-C (Zero-Backend)"]
        OS["OS FIDO2 / PKCS#11 / OpenSC / GPG / Adobe"]
        WEB["Static M3 Web Manager (Passkeys, 2FA, #sign, #security, OTA)"]
    end

    subgraph ESP["ESP32-S3-N16R8 (Headless USB-C, CONFIG_SPIRAM=n, Secure Boot v2 + Flash Enc)"]
        USB["CPU0: TinyUSB Composite (ITF0 CTAPHID, ITF1 CCID, ITF2 EP0 WebUSB)"]
        CORE["CPU1: canokey-core + Exclusive Lease + Signed Dual-OTA + Audit/Diag"]
        BTN["Onboard BOOT (GPIO0) Fresh-Edge UP + Onboard LED"]
        HAL["verikey_crypto_hal (Strict Trust M Mode)"]
    end

    subgraph SE["Infineon OPTIGA Trust M SLS32AIA010ML (I2C_NUM_1 GPIO41/42, 0x30, RST GPIO10)"]
        KEK["Root KEK [PENDING: Path A V3 0xE200 | Path B V1/V3 0xE0F1] + TRNG + Monotonic Counter 0xE120"]
        SIGN["On-Chip Sign Key (0xE0F2 P-256 / 0xE0FC RSA-2048) + X.509 Cert (0xE0E1) + Factory Cert (0xE0E0)"]
    end

    OS <--> USB
    WEB <--> USB
    USB --> CORE
    CORE <--> BTN
    CORE --> HAL
    HAL -->|"Shielded I2C (0xE140): KEK + TRNG + Counter"| KEK
    HAL -->|"Shielded I2C (0xE140): Digest -> On-Chip Sign & Attest"| SIGN
```

## Pending Hardware Decision Gate

- **`SLS32AIA010ML` V1 vs V3 KEK Path (`PENDING — Chưa chốt`):** Inherited from [`../261123-0212-verikey-multifunction-security-key/phase-04-nxp-se050-cutover-and-hardening.md`](../261123-0212-verikey-multifunction-security-key/phase-04-nxp-se050-cutover-and-hardening.md). Do not lock **Path A (V3 native AES-256/HKDF `0xE200`)** or **Path B (V1/V3 universal P-256 ECDH `0xE0F1`)** until the Step 1 live bench probe reads OID `0xE0C2` and tests `0xE200` on the actual chip. Note that **On-Chip Digital Sign (`0xE0F2`/`0xE0FC`), X.509 storage (`0xE0E1`), Factory Attestation (`0xE0E0`), Shielded Connection (`0xE140`), and Monotonic Counter (`0xE120`) work identically on both V1 and V3**.

## Phases

| # | Phase | Status |
|---|---|---|
| 0 | Shipped Baseline on `main` (Phase 1 Firmware + Web Manager v1) | Completed (Inherited) |
| 1 | [Phase 1: OPTIGA Trust M Core Cutover & ESP32-S3 Hardening](./phase-01-trustm-core-and-hardening.md) | Pending (Decision Gate: V1 vs V3) |
| 2 | [Phase 2: On-Chip Hardware Digital Sign & PKI Lifecycle (CSR / Local CA / CRL)](./phase-02-onchip-digital-sign-and-pki.md) | Pending |
| 3 | [Phase 3: Hardware Key Attestation (0xE0E0), Tamper-Evident Audit Log & Diagnostics/Benchmark](./phase-03-attestation-audit-and-diagnostics.md) | Pending |
| 4 | [Phase 4: Threat Model Evaluation, Fault Injection & Thesis Defense Readiness](./phase-04-evaluation-and-defense.md) | Pending |

## Scope Boundaries (Explicitly Included vs Deferred)

### Included on Core Baseline (`main` / `thesis`)
- **Minimal USB-C Hardware:** `ESP32-S3-N16R8` (`CONFIG_VERIKEY_HEADLESS_DEVKIT=y`, using onboard `GPIO0` `BOOT` for Fresh-Edge UP + onboard status LED) + `Infineon OPTIGA™ Trust M` (`SLS32AIA010ML` / Adafruit PID 4351) on `I2C_NUM_1` (`GPIO41/42`, `0x30`, `GPIO10` active-low `TRUSTM_RST`).
- **Two Explicit Cryptographic Isolation Models:**
  1. **KEK-Wrapped Applet Storage (`canokey-core`):** FIDO2 (`rk=true`/`rk=false`), OpenPGP (`Ed25519`/`RSA-4096`), and OATH remain 100% functional behind a Trust M-rooted KEK with `< 5 ms` `DRAM_ATTR` lifetime + ESP32-S3 Secure Boot v2 + Flash/NVS Encryption + `CONFIG_SPIRAM=n`.
  2. **Pure On-Chip Hardware Signing (`0xE0F2`/`0xE0FC` + `0xE0E1`):** Digital Signature private key is generated inside `OPTIGA Trust M` and never enters ESP32-S3 SRAM; exposed over both **CCID PIV Slot `9C`** (`OpenSC`/`PKCS#11`/`Adobe`) and **WebUSB Interface 2** (`#sign`).
- **Four Thesis Value-Add Features (Zero Extra Hardware):**
  1. **Hardware Key Attestation (`0xE0E0`):** Factory Infineon Root CA → Trust M Device Cert → On-Chip Signing Key provenance proof.
  2. **Tamper-Evident Audit Log (`0xE120`):** Hash-chained LittleFS log bound to Trust M Monotonic Counter detecting flash rollback or deletion.
  3. **Security Posture & Live Crypto Benchmark (`#security`):** Live WebUSB telemetry (Secure Boot v2, Flash/NVS Enc, `SPIRAM=n`, Trust M UID, Shielded I²C `0xE140`, KAT status, Monotonic Counter) + live `PSA Software` vs `Trust M On-Chip` signing latency benchmark with CSV export.
  4. **PKI Lifecycle & CRL Revocation:** On-chip keygen → PKCS#10 CSR export → Local Thesis CA X.509 cert issuance/import (`0xE0E1`) → client-side PDF (PAdES/CMS) signing & CRL revocation verification.

### Explicitly Excluded / Deferred to Future Work (Moved to Branch `v2`)
- **`0.92"` OLED (`I2C_NUM_0`) & 4 External Tactile Buttons (`GPIO1/2/4/7`)** — replaced on `main`/`thesis` by headless USB-C operation (`GPIO0` `BOOT` + onboard LED); preserved on branch `v2`.
- **LiPo Battery, Charging Circuit, `VBAT_ADC`/`VBUS_SENSE`, & Deep Sleep** — device is USB-C bus-powered (desktop + mobile USB-C OTG on Android / iPhone 15+); battery/deep-sleep roadmap preserved on branch `v2`.
- **BLE Wireless Transport** — rejected because iOS/Android discontinued CTAP-BLE, Safari/Chrome iOS lack Web Bluetooth, headless pairing degrades to MITM-prone Just Works, and radio stacks expand attack surface.
- **Hardware Phase 2 (`HLK-ZW111` Fingerprint) & Hardware Phase 3 (`TI TRF7970A` NFC)** — moved to branch `v2` (preserved in [`../261123-0212-verikey-multifunction-security-key/`](../261123-0212-verikey-multifunction-security-key/)).
- **Crypto Wallet (BIP-39), HID Keyboard Auto-Type, & Backend/Cloud Services** — rejected for WYSIWYS, 5-IN-EP DWC2/BadUSB, and zero-backend constraints.

## Success Criteria

- [ ] Phase 1 baseline verified on physical `ESP32-S3-N16R8` (`test_verikey_phase1.c` + `scripts/verify_phase1_host.py`).
- [ ] `OPTIGA Trust M` (`SLS32AIA010ML`) bench probe locks Path A or Path B; `CONFIG_VERIKEY_TRUSTM_STRICT=y` boots fail-closed on missing Trust M, passes Shielded I²C (`0xE140`) rotation, Monotonic Counter (`0xE120`) anti-rollback, and bounded KATs.
- [ ] On-chip Digital Sign (`0xE0F2`/`0xE0FC` + `0xE0E1`) passes both `PIV Slot 9C` (`pkcs11-tool` / OpenSC) and Web Manager `#sign` (CSR → Local CA → X.509 import → PDF/File sign & verify → CRL revocation rejection).
- [ ] Hardware Key Attestation (`0xE0E0`), Tamper-Evident Audit Log (`0xE120` hash-chain + rollback tamper detection), and Security Posture & Live Benchmark (CSV export) pass automated and hardware tests.
- [ ] Secondary demo board hardened with `RSA-3072` Secure Boot v2, Flash/NVS Encryption, and JTAG disable; Threat Model & quantitative benchmark tables compiled for thesis defense.
