---
phase: 2
title: "Phase 2: HLK-ZW111 Biometric User Verification & Pairing Gate"
status: pending
priority: P1
effort: 14h
dependencies: [1]
---

# Phase 2: HLK-ZW111 Biometric User Verification & Pairing Gate

## Goal

Integrate the locked `HLK-ZW111` capacitive fingerprint module (`UART1` at `57600 8N1`, `TOUCH_OUT` RTC input, `GPIO38` held high-side switch) into VeriKey's per-slot user-verification and OLED security pipeline, pairing live `1:N` biometric matching with standard host-side protocol PINs (`ClientPIN`, `PW1`/`PW3`, PIV `PIN`), honoring headless PIV `9A/9D` touch policies, and guaranteeing zero biometric template egress.

## Pre-Execution Deep Scout Gate

Before executing Phase 2 during `/ak-cook`:
1. Scout Phase 1's implemented `device_port.c` per-slot policy router, `session_power.c` 5-minute idle `applets_poweroff()` timer, and `board_pins.h` `GPIO17, 18, 21, 38` assignments.
2. Bench-probe `HLK-ZW111` via `PS_ReadSysPara` (`0x0F`) and `PS_ReadINFpage` (`0x16`) and check `Needs from you #2` (vendor `0xE0–0xE4` safety-opcode documentation). **Never write `Register 7 >= 2` (`PS_WriteReg`) without verified cipher test vectors** (`0x31H` module bricking hazard).

## Key Insights & Security Boundary

<!-- Red-Team Session 1: Applied Findings #5, #7, #10 -->
<!-- Updated: Validation Session 1 - Removed on-device Cold-Boot button PIN per user decision; rely on ZW111 + host protocol PINs -->
- **Path A (`0xE0–0xE4` Cryptographic Pairing, if vendor-documented):** Provision a per-device symmetric pairing secret in NVS Encryption (`nvs_keys`-backed) shared with `ZW111` encrypted mode so every `Match OK` carries a fresh challenge-response MAC over `UART1`.
- **Path B (Default Hardware-Honest Fallback Without On-Device Button PIN):** Keep `ZW111` at `Register 7 = 0` (`PS_SetPwd` handshake) with explicit threat-model scoping:
  1. **Touch & UV Gating:** Require a live `ZW111` `PS_HighSpeedSearch` match (score `>= 50`) for touch-mandated operations (`FIDO2`, `OpenPGP PSO:CDS` / `AUT` when UIF=enabled, `PIV 9C`) **and** to enter local OLED administrative submenus (`Finger Management`, `Factory Reset`) once at least one finger is enrolled.
  2. **5-Strike Biometric Cooldown & Protocol PIN Fallback:** After **5 consecutive failed finger scans**, lock `ZW111` biometric UV for a persistent NVS-backed exponential cooldown (`30 s -> 120 s -> ...`), requiring WebAuthn Relying Parties to fall back to host-side `ClientPIN` + physical `BTN_OK` UP (and GPG/PIV to rely on retry-counted `PW1`/`PIV PIN`).
  3. **Headless PIV `9A/9D` Compatibility:** Honor `PIV 9A/9D` cached/PIN-gated policies so headless macOS `CryptoTokenKit` and Windows SmartCard handshakes never stall on unexpected finger prompts after `VERIFY PIN`.
  4. **Explicit Threat-Model Trade-Off (Confirmed in Validation Session 1):** Because on-device Cold-Boot button PIN is intentionally omitted for wake-and-touch UX, physical disassembly + UART wire-injection on `GPIO18` (`ZW_RX`) under Path B can spoof `Match OK` for biometric-only (`ClientPIN`-less) actions; high-assurance GPG, PIV, and PIN+UV WebAuthn remain protected by host-entered protocol PINs verified inside `canokey-core` (with Phase 4 `OPTIGA Trust M` Monotonic Counter anti-rollback + ESP32-S3 Secure Boot/Flash Encryption).
- **Explicit ESP-IDF `v6.1.1` Driver Deps & Sleep Isolation:** Link `components/verikey_biometric` explicitly against `esp_driver_uart` and `esp_driver_gpio` (never legacy `driver`). Before cutting `GPIO38` (`ZW_PWR_EN`), drive `GPIO17/18` low/input to stop ESD diode back-powering, and engage `gpio_hold_en(GPIO_NUM_38)` + `gpio_deep_sleep_hold_en()` backed by an external `100 kΩ` pull-down.

## Requirements

- [ ] Implement `components/verikey_biometric/zw111_driver.c` (`REQUIRES esp_driver_uart esp_driver_gpio`, `UART_NUM_1` on `GPIO17/18`, `GPIO38` load switch, `GPIO21` `TOUCH_OUT`), completely omitting `PS_UpChar` (`0x08`) and `PS_UpImage` (`0x0A`).
- [ ] Add `0.92"` OLED Finger Management submenu (first enrollment open on virgin device; subsequent enrollments/deletions/factory-reset gated behind an existing enrolled `ZW111` finger match): `"Enroll Finger"`, `"Test Match"`, `"Delete Slot"`, and `"Factory Reset"`.
- [ ] Implement `biometric_gate.c` enforcing **5-strike NVS-persisted exponential cooldown** on failed finger scans and routing FIDO2 `uv` vs `up` and OpenPGP/PIV per-slot policies cleanly.
- [ ] Verify deep-sleep hold and leak prevention on `GPIO17, 18, 21, 38`.

## Deep Mode: File Inventory Table (Planned Outline)

| Action | File Path | Est. Size | Test Impact |
|---|---|---|---|
| Create | `components/verikey_biometric/CMakeLists.txt` | ~22 LOC | `REQUIRES esp_driver_uart esp_driver_gpio nvs_flash` |
| Create | `components/verikey_biometric/include/zw111.h` | ~75 LOC | Safe opcode set (`PS_UpChar`/`PS_UpImage` excluded) & UV gate API |
| Create | `components/verikey_biometric/zw111_driver.c` | ~290 LOC | `0xEF 0x01` codec, enrollment, `1:N` search, safe power-down sequence |
| Create | `components/verikey_biometric/biometric_gate.c` | ~175 LOC | 5-strike NVS cooldown, OLED admin gate, per-slot policy check |
| Modify | `components/canokey_port/device_port.c` | ~+50 LOC | Routes touch-required slots to `ZW111` while keeping `PIV 9A/9D` headless-compatible |
| Modify | `components/verikey_ui/oled_ssd1306.c` | ~+60 LOC | Multi-pass enrollment & cooldown countdown screens on `128x32` OLED |
| Modify | `test_app/main/test_verikey_phase1.c` | ~+100 LOC | 5-strike NVS cooldown persistence across reboot, packet fuzz, PIV `9A` policy test |

## Deep Mode: Test Scenario Matrix

| Priority | Scenario | Layer | Expected Observable Outcome |
|---|---|---|---|
| **Critical** | FIDO2 `uv=required` WebAuthn Login | `biometric_gate` + `ctap` | Enrolled finger completes assertion `< 800 ms`; unenrolled finger rejects and increments NVS strike counter |
| **Critical** | Headless PIV `Slot 9A/9D` Compatibility | `device_port` + `piv` | `pkcs11-tool` PIV `9A` login + back-to-back `GENERAL AUTHENTICATE` calls succeed after host PIN verify without blocking on `ZW111` touch |
| **High** | 5-Strike Persistent Cooldown Across Reboot | `biometric_gate` | 5 failed scans trigger 30 s biometric lockout persisted in NVS so power-cycling does not reset the strike counter |
| **High** | Enrolled-Finger Gate on OLED Admin Menus | `biometric_gate` + `ui` | Once Slot 0 is enrolled, attempting `"Enroll Finger"` or `"Factory Reset"` requires matching Slot 0 first |
| **High** | Static Audit Against Template Egress | `verikey_biometric` | Source audit confirms zero `PS_UpChar` (`0x08`) / `PS_UpImage` (`0x0A`) handlers |

## Deep Mode: Cross-Phase Dependency Map

- **Depends on Phase 1:** `device_port.c` per-slot UV router, `session_power.c` 5-min `applets_poweroff()`, `oled_ssd1306.c` UI.
- **Exports to Phase 3 (`trf7970a-nfc-badge-and-ctap`):** Non-blocking biometric wait on `CPU1` (enforced equally on NFC Passkey and Badge Emulation activation!) while `CPU0` emits ISO-DEP `S(WTX)`.
- **Exports to Phase 4 (`OPTIGA Trust M SLS32AIA010ML` cutover):** Live `ZW111` verification + host protocol PIN (`ClientPIN`/`PW1`/`PIV PIN`) hooks gated alongside Trust M KEK unlock & Monotonic Counter anti-rollback.

## Tasks & Steps (Outline — Refine After Pre-Phase Scout)

- [ ] **Step 1:** Scout Phase-1 code + run non-destructive `ZW111` `PS_ReadSysPara` bench probe; lock Path A vs. Path B.
- [ ] **Step 2:** Implement `zw111_driver.c` (`esp_driver_uart`), enrollment/delete flows, and leak-free `GPIO38` power gating + deep-sleep hold.
- [ ] **Step 3:** Implement `biometric_gate.c` (5-strike NVS cooldown + PIV `9A/9D` policy pass-through + OLED admin gate) and OLED Finger Management submenu.
- [ ] **Step 4:** Verify Unity tests + live USB FIDO2, GPG `ssh`, and headless PIV `9A/9D` operations.

## Verification

```bash
bash -c 'source /home/arcrek/esp/esp-idf/export.sh && idf.py build'
! grep -rnE "0x08.*UpChar|0x0A.*UpImage|PS_UpChar|PS_UpImage" components/ main/
python3 scripts/verify_phase1_host.py --with-biometric
```

## Risk Assessment & Security Considerations

- **Risk — Accidental `Register 7` Lockout (`0x31H`):** Hard-guard `reg_id == 0x07` in `zw111_driver.c` behind `#ifdef CONFIG_VERIKEY_ZW111_VERIFIED_E0_SPEC`.
- **Risk — Total Finger Injury / Sensor Failure Lockout:** Ensure `"Factory Reset"` allows fallback authorization via entering the host-set OpenPGP Admin PIN (`PW3`) / FIDO2 reset sequence within 10 seconds of power-on if the sensor is physically damaged.
