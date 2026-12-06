---
phase: 1
title: "Phase 1: OPTIGA Trust M Core Cutover & ESP32-S3 Hardening"
status: pending
priority: P1
effort: "14h"
dependencies: []
decision_gate: "PENDING — SLS32AIA010ML V1 vs V3 (Path A V3 AES-256/HKDF 0xE200 vs Path B V1/V3 P-256 ECDH 0xE0F1)"
---

# Phase 1: OPTIGA Trust M Core Cutover & ESP32-S3 Hardening

## Goal

Cut VeriKey's headless `ESP32-S3-N16R8` firmware over from Phase-1 NVS software keys to **Infineon OPTIGA™ Trust M (`SLS32AIA010ML` / Adafruit PID 4351)** on `I2C_NUM_1` (`GPIO41/42`, `0x30`, `GPIO10` active-low `TRUSTM_RST`), preserving full `canokey-core` functionality while enforcing fail-closed hardware root-of-trust and ESP32-S3 platform hardening.

## Inherited Design Authority

Detailed hardware prep, OID allocations, Shielded Connection (`0xE140`) dual-slot NVS rotation, and eFuse `KEY0..KEY4` mapping follow [`../261123-0212-verikey-multifunction-security-key/phase-04-nxp-se050-cutover-and-hardening.md`](../261123-0212-verikey-multifunction-security-key/phase-04-nxp-se050-cutover-and-hardening.md), simplified for USB-C headless operation (no OLED `I2C_NUM_0`, no LiPo deep-sleep power gating).

## Tasks

- [ ] **Step 1 (STOP GATE — Hardware Bench Probe):** Wire Adafruit 4351 (`3.3V`, `GND`, `GPIO41` SDA, `GPIO42` SCL, `GPIO10` RST with pull-up), verify Phase 1 baseline on `ESP32-S3-N16R8`, read `0xE0C2` Coprocessor UID + probe `0xE200` AES-256 capability, and lock **Path A (V3)** or **Path B (V1/V3 ECDH)**.
- [ ] **Step 2 (Trust M PAL & Bus):** Add `components/verikey_trustm/` (`optiga-trust-m` C host library PAL over `esp_driver_i2c` `I2C_NUM_1` + `esp_driver_gpio` `GPIO10` active-low `RST`), enable Shielded Connection (`0xE140`) with dual-slot NVS binding-secret rotation (`trustm_bs_pending` -> `trustm_bs_active`), and mix `optiga_crypt_random()` into `random_buffer()`.
- [ ] **Step 3 (Strict KEK Cutover & Anti-Rollback):** Implement `components/verikey_crypto/verikey_crypto_trustm.c` for the locked KEK path under `CONFIG_VERIKEY_TRUSTM_STRICT=y` (zero plaintext KEKs in NVS), update `lfs_port.c` and `verikey_crypto_psa.c`, and bind PIN failure counters / FIDO2 `signCount` to Monotonic Counters (`0xE120–0xE123`).
- [ ] **Step 4 (Power-On KATs & Fail-Closed OTA Guard):** Implement `components/verikey_crypto/self_test.c` running bounded PSA + Trust M KATs on boot; on failure, blink fault LED, log `"CRYPTO FAULT"`, refuse crypto operations, and withhold `esp_ota_mark_app_valid_cancel_rollback()`.
- [ ] **Step 5 (Spare-Board Platform Hardening):** Validate `sdkconfig.security_dev` (`RSA-3072 PSS` Secure Boot v2, Flash Encryption, NVS Encryption, `KEY0..KEY4` avoiding `BLOCK9`, `DIS_USB_JTAG`, `DIS_PAD_JTAG`, ROM Secure Download Mode) on a dedicated demo board while keeping at least one un-fused dev board.
