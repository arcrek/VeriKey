---
phase: 3
title: "Phase 3: TI TRF7970A Multi-Card 13.56 MHz Emulator & NFC CTAP"
status: pending
priority: P1
effort: 20h
dependencies: [1, 2]
---

# Phase 3: TI TRF7970A Multi-Card 13.56 MHz Emulator & NFC CTAP

## Goal

Bring up the locked `TI TRF7970A` `13.56 MHz` SPI transceiver on a dedicated **`CPU0` (`PRO_CPU`)** IRAM-backed task (`esp_driver_spi`) to deliver (1) **Reader Mode** scanning of compatible `13.56 MHz` badges, (2) **Multi-Slot Entrance Card Emulation** (4-byte & 7-byte `ISO14443-3A` UID + Type-4 Tag profiles gated by `ZW111` touch), and (3) **ISO-DEP (`ISO14443-4`) CTAP2 / PIV SmartCard over NFC** with manual 127-byte FIFO polling, `FWI >= 10` negotiation, pre-flash-write `S(WTX)` extensions, mandatory `ZW111` UV consent, and full-session USB/NFC transport leasing.

## Pre-Execution Deep Scout Gate

Before executing Phase 3 during `/ak-cook`:
1. Scout Phase 1–2 `device_port.c` exclusive session lease, `lfs_port.c` flash-write hooks, and `biometric_gate.c` match latency.
2. Confirm `Needs from you #3` (`NFC TagInfo` scan of target building badges) and verify `TRF7970A` breakout 4-wire SPI strapping (`IO_0..IO_2`) + `100 kΩ` pull-down on `TRF_EN` (`GPIO16`).

## Key Insights & Hardware Boundaries

<!-- Red-Team Session 1: Applied Findings #7, #9, #10 -->
<!-- Updated: Validation Session 1 - Replaced button PIN gate on NFC Badge/Passkey menus with ZW111 biometric touch -->
- **Explicit ESP-IDF `v6.1.1` SPI & Cross-Core Flash-Freeze Mitigation:**
  - Link `components/verikey_nfc` explicitly against **`esp_driver_spi` and `esp_driver_gpio`** (never legacy `driver`, which stripped `spi_master` in `v6.1.1`).
  - Enable `CONFIG_FREERTOS_IN_IRAM=y`, `CONFIG_SPI_MASTER_IN_IRAM=y`, and `CONFIG_SPI_MASTER_ISR_IN_IRAM=y`, using `spi_device_polling_transmit()` for deterministic `FDT` responses and blocking `trf7970a_rf_task` on `GPIO15` (`TRF_IRQ`) task notifications between RF bursts so `IDLE0` feeds `CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0`.
  - **Solving `CPU1` LittleFS Flash-Erase Cache Freeze (`cache_utils.c`):** Whenever `CPU1` increments CTAP2 `signCount` or writes a resident credential in LittleFS (`30–90 ms` NOR sector erase), ESP-IDF suspends `CPU0` non-IRAM execution. To prevent `FWT` drops on mobile phones, `nfc_isodep.c` (1) negotiates **`FWI >= 10` (`FWT >= 309 ms`)** in `ATS` (`TB(1)`), and (2) `lfs_port.c` notifies `CPU0` *before* acquiring the flash write/erase lock so `CPU0` completes a proactive **`S(WTX)`** handshake (`WTXM` granting `>= 500 ms` margin) right before the flash erase begins!
- **Never Bypass User Presence on NFC & Enforce Full-Session Transport Lease:**
  - Upstream `canokey-core`'s `set_nfc_state(1)` skips `wait_for_user_presence()` (designed for batteryless tags). On battery-powered VeriKey, `device_port.c` **overrides `wait_for_user_presence()`** so NFC FIDO2/SmartCard operations still require a live `ZW111` finger match during the 30-second window, preventing silent pocket-skimming.
  - Hold the **exclusive transport session lease** across the entire NFC `ISO-DEP` activation (`RATS` through `S(DESELECT)` / RF field loss / 30s timeout), rejecting concurrent USB CCID/CTAPHID frames as busy and calling `applets_poweroff()` on release so authenticated PIN states never bleed between USB and NFC.
- **Explicit Silicon Non-Goals:** `13.56 MHz` only; no `125 kHz` LF and no `MIFARE Classic Crypto-1` sector authentication. Cards with `SAK = 0x08`/`0x18` display `"UID Saved (No Crypto1)"` on the `0.92"` OLED.

## Requirements

- [ ] Implement `components/verikey_nfc/trf7970a_hal.c` (`REQUIRES esp_driver_spi esp_driver_gpio`, `SPI2_HOST` on `GPIO11..14`, `IRQ` `GPIO15`, `EN` `GPIO16` with `rtc_gpio_hold_en` in sleep), using `spi_device_polling_transmit()` and manual `0x1C` 127-byte FIFO polling.
- [ ] Implement **Reader Mode (`nfc_scanner.c`, gated by `ZW111` match when enrolled)**: scan `ATQA`, `SAK`, and `4B/7B UID` (CL1 `0x93` + CL2 `0x95`) into up to **8 NVS-encrypted badge slots**, flagging `Crypto-1` cards clearly on the OLED.
- [ ] Implement **Badge Emulation Mode (`nfc_badge_emu.c`)** on `CPU0` (gated behind a single `ZW111` finger match at window start when enrolled): 30-second countdown replaying 4B/7B UID anticollision and optional Type-4 tag reads, yielding via `GPIO15` IRQ between reader polls.
- [ ] Implement **ISO-DEP SmartCard Transport (`nfc_isodep.c`)** on `CPU0`: `RATS` -> `ATS` (`FWI >= 10`), chained I-blocks up to `2048 B`, `R(ACK)`/`R(NAK)`, `S(DESELECT)`, timer + pre-flash-write **`S(WTX)`**, full-session transport lease, and mandatory `ZW111` UV consent.

## Deep Mode: File Inventory Table (Planned Outline)

| Action | File Path | Est. Size | Test Impact |
|---|---|---|---|
| Create | `components/verikey_nfc/CMakeLists.txt` | ~25 LOC | `REQUIRES esp_driver_spi esp_driver_gpio nvs_flash` |
| Create | `components/verikey_nfc/include/verikey_nfc.h` | ~95 LOC | Badge struct, pre-flash `S(WTX)` barrier hook, RF session API |
| Create | `components/verikey_nfc/trf7970a_hal.c` | ~320 LOC | IRAM polling SPI driver, 127B FIFO water-level reload, `GPIO15` IRQ wait |
| Create | `components/verikey_nfc/nfc_scanner.c` | ~225 LOC | CL1/CL2 UID reader + NVS-encrypted badge store |
| Create | `components/verikey_nfc/nfc_badge_emu.c` | ~265 LOC | `CPU0` 4B/7B UID & Type-4 tag emulation (30s timeout) |
| Create | `components/verikey_nfc/nfc_isodep.c` | ~410 LOC | `ATS` (`FWI>=10`), APDU chaining, timer + pre-flash `S(WTX)`, lease acquire |
| Modify | `sdkconfig.defaults` | ~+10 LOC | Enables `FREERTOS_IN_IRAM`, `SPI_MASTER_IN_IRAM`, `SPI_MASTER_ISR_IN_IRAM` |
| Modify | `components/canokey_port/lfs_port.c` | ~+25 LOC | Calls `verikey_nfc_pre_flash_wtx_barrier()` before flash write/erase |
| Modify | `components/canokey_port/device_port.c` | ~+65 LOC | Full-session NFC/USB lease + `applets_poweroff()` + mandatory NFC UV |
| Modify | `components/verikey_ui/oled_ssd1306.c` | ~+80 LOC | `"NFC Passkey (30s)"`, `"Badge 1..8"`, and `"Scan 13.56 Card"` screens |
| Modify | `test_app/main/test_verikey_phase1.c` | ~+145 LOC | ISO-DEP chaining, pre-flash `S(WTX)` barrier, NFC UP enforcement & session lease tests |

## Deep Mode: Test Scenario Matrix

| Priority | Scenario | Layer | Expected Observable Outcome |
|---|---|---|---|
| **Critical** | 20-Tap Mobile NFC WebAuthn Across Flash Erase | `nfc_isodep` + `lfs_port` | `MakeCredential` & `GetAssertion` (`signCount` sector erase + `ZW111` scan) emit pre-flash `S(WTX)` and pass `20/20` taps with `0` `FWT` drops or `IDLE0` WDT resets |
| **Critical** | NFC Pocket-Skim / Silent UP Bypass Test | `device_port` + `biometric_gate` | Tapping an NFC reader during `"NFC Passkey (30s)"` **without** touching `ZW111` times out cleanly without signing (proving `set_nfc_state` never skips UV) |
| **Critical** | Cross-Transport Session Hijack Prevention | `device_port` | Running `VERIFY PIN` over USB CCID then tapping an NFC reader triggers `applets_poweroff()` / busy rejection—zero authenticated state carry-over |
| **High** | 127-Byte FIFO Chained APDU Stress | `trf7970a_hal` + `nfc_isodep` | `> 250 B` C-APDU and `> 350 B` R-APDU cross multiple I-blocks cleanly |
| **High** | 4-Byte & 7-Byte Badge Scan + `ZW111`-Gated Replay | `nfc_scanner` + `nfc_badge_emu` | Requires `ZW111` match to start 30s badge window, then replays 4B/7B UIDs within `< 150 ms` |

## Deep Mode: Cross-Phase Dependency Map

- **Depends on Phase 1 & 2:** Exclusive transport lease, `lfs_port.c` hook, `biometric_gate` UV, `0.92"` OLED menu.
- **Exports to Phase 4 (`nxp-se050-cutover-and-hardening`):** `FWI >= 10` + pre-operation `S(WTX)` pipeline absorbing `SE050` `I2C1` `SCP03` latency over NFC.

## Tasks & Steps (Outline — Refine After Pre-Phase Scout)

- [ ] **Step 1:** Scout Phase 1–2 code, enable IRAM SPI Kconfigs, and verify `TRF7970A` SPI register read/write + `GPIO15` IRQ wake on `CPU0`.
- [ ] **Step 2:** Implement `nfc_scanner.c` + NVS-encrypted badge slots + OLED `"Scan 13.56 Card"` (`Crypto-1` warning).
- [ ] **Step 3:** Implement `nfc_badge_emu.c` (`ZW111`-gated 30s window, 4B CL1 + 7B CL1/CL2 UID anticollision, `GPIO16` sleep hold).
- [ ] **Step 4:** Implement `nfc_isodep.c` (`ATS FWI>=10`, chained I-blocks, pre-flash `S(WTX)` barrier in `lfs_port.c`, full-session lease, mandatory `ZW111` UV) and run 20-tap mobile WebAuthn stress tests.

## Verification

```bash
bash -c 'source /home/arcrek/esp/esp-idf/export.sh && idf.py build'
# Bench checks:
# 1. Verify 0 IDLE0 TWDT triggers during 30s continuous Badge Emulation & Scan modes
# 2. Verify 20/20 mobile NFC WebAuthn taps pass with mandatory ZW111 finger touch
```

## Risk Assessment & Security Considerations

- **Risk — `TRF7970A` 7-Byte CL2 `FDT` Jitter:** Using `spi_device_polling_transmit()` with `CONFIG_SPI_MASTER_IN_IRAM=y` eliminates FreeRTOS queue jitter (~2–4 µs turnaround vs ~40 µs queued).
- **Security — Lost-Device Badge Protection:** Starting `"Badge Emulation"` or `"Scan Card"` requires a live `ZW111` fingerprint match once fingerprints are enrolled.
