---
phase: 1
title: "Phase 1: Gate 0 — Non-Destructive HLK-ZW111 Hardware Bench-Probe & Approval"
status: pending
priority: P1
effort: "4h"
dependencies: []
---

# Phase 1: Gate 0 — Non-Destructive HLK-ZW111 Hardware Bench-Probe & Approval

> **HARD APPROVAL GATE:** Phases 2–5 MUST NOT start until this phase executes on physical `HLK-ZW111` hardware, records raw protocol logs, and receives explicit user sign-off choosing **Path A** (verified encrypted channel) or **Path B** (plaintext UART + anti-swap pairing + strict PIN-mandatory boundaries).

## Goal

Run a strictly non-destructive bench probe against the physical `HLK-ZW111` module over `UART_NUM_1` (`GPIO17/18`, `57600 8N1`), verify `TOUCH_IRQ` (`GPIO21`) and `ZW_PWR_EN` (`GPIO38`) electrical behavior alongside a dedicated `GPIO1` tactile button, and produce a factual Gate 0 decision report without risking `Register 7` (`0x31H`) module bricking.

## Context & Verified Findings

- Pin allocation is already pre-reserved in `main/board_pins.h:53-57`: `VERIKEY_PIN_ZW_TX = GPIO_NUM_17`, `VERIKEY_PIN_ZW_RX = GPIO_NUM_18`, `VERIKEY_PIN_ZW_TOUCH_IRQ = GPIO_NUM_21`, `VERIKEY_PIN_ZW_PWR_EN = GPIO_NUM_38`.
- **Boot-time power trap verified in code:** `components/verikey_ui/session_power.c:55,67` (`init_peripheral_enable_pins()`) runs unconditionally BEFORE `#if CONFIG_VERIKEY_HEADLESS_DEVKIT` and drives `GPIO38` (`ZW_PWR_EN`) LOW at boot. Any probe running inside VeriKey firmware must either drive `GPIO38` HIGH after `verikey_power_init()` or run as a standalone probe test target.
- **GPIO10 warning:** `main/board_pins.h:41` and `plans/261206-0705-verikey-thesis-trustm-digital-sign/plan.md:36,67` reserve `GPIO10` for `OPTIGA Trust M` active-low `TRUSTM_RST` (must stay HIGH). Never wire any probe or button signal to `GPIO10`.
- **Bricking hazard (`[UNVERIFIED]` on user's batch):** Public `HLK-ZW111` / `EF 01` reports indicate commercial retail modules commonly disable `0xE0–0xE4` safety opcodes, and writing `Register 7 >= 2` via `PS_WriteReg (0x0E)` without vendor cipher test vectors can permanently lock the module (`0x31H`).

## Requirements

- [ ] Build a standalone, read-only bench-probe test command/app (under `test_app/` or `scripts/`) that connects to `HLK-ZW111` at `57600 8N1` (`UART_NUM_1` `GPIO17/18`) with configurable `ZW_PWR_EN` (`GPIO38`) control.
- [ ] Query and log raw hex responses for:
  1. `PS_VfyPwd (0x13)` with default `0x00000000`
  2. `PS_ReadSysPara (0x0F)` (status, system ID, library size, security level, device address, packet size, baud)
  3. `PS_ReadINFpage (0x16)` (512-byte flash info page — inspect firmware version, security/encryption flags)
  4. `PS_GetChipSN (0x34)` (verify 32-byte unique chip serial is supported and non-zero)
  5. `PS_ReadNotepad (0x19)` page `0` (verify non-volatile notepad read works)
  6. Read-only capability check of extended safety opcodes (`0xE0–0xE4` query only, strictly **ZERO** `PS_WriteReg 0x0E` writes to `Register 7`!).
- [ ] Verify electrical behavior of `TOUCH_IRQ (GPIO21)` (idle level, active polarity on finger touch, release latency) and dedicated tactile switch on `GPIO1` (active-low to `GND` with internal pull-up, 40 ms debounce).
- [ ] Measure baseline `PS_GetImage (0x01)` -> `PS_GenChar (0x02)` -> `PS_Search (0x04)` / `PS_HighSpeedSearch (0x1B)` round-trip latency (target `< 800 ms`).
- [ ] Record the Gate 0 report at `plans/261210-2001-verikey-ctap21-bio-zw111/reports/gate-0-zw111-probe.md` and pause for explicit user approval locking **Path A** or **Path B** (plus confirmation on `external/canokey-core` fork vs patch strategy).

## Files to Create / Modify

- Create: `test_app/main/test_zw111_gate0_probe.c` (opt-in read-only bench-probe harness, strictly zero `PS_WriteReg` / `PS_UpChar` / `PS_UpImage`)
- Create: `plans/261210-2001-verikey-ctap21-bio-zw111/reports/gate-0-zw111-probe.md` (captured hardware log + Path A/B sign-off record)

## Tasks & Steps

1. Wire `HLK-ZW111` to `ESP32-S3-N16R8`: `TX->GPIO18`, `RX->GPIO17`, `TOUCH_OUT->GPIO21`, `3.3V` (via `GPIO38` load switch or direct 3.3V during bench test), `GND->GND`; wire dedicated active-low tactile switch between `GPIO1` and `GND` (leaving `GPIO0` unused and `GPIO10` untouched).
2. Implement `test_app/main/test_zw111_gate0_probe.c` using ESP-IDF v6.1.1 `esp_driver_uart` and `esp_driver_gpio` (`REQUIRES esp_driver_uart esp_driver_gpio`, never legacy `driver`). Include compile-time `_Static_assert` / guard prohibiting `0x0E` (`PS_WriteReg`), `0x08` (`PS_UpChar`), and `0x0A` (`PS_UpImage`).
3. Flash and run the probe on the physical devkit; capture full UART0 console log showing `PS_ReadSysPara`, `PS_ReadINFpage`, `PS_GetChipSN`, `PS_ReadNotepad`, read-only `0xE0–0xE4` response code, `TOUCH_IRQ` polarity, `GPIO1` edge detection, and 1:N match timing.
4. Write `reports/gate-0-zw111-probe.md` summarizing verified hardware facts:
   - **Path A Eligible** iff `0xE0–0xE4` responds with valid protocol status AND user provides verified vendor cipher spec + test vectors.
   - **Path B (Default)** if `0xE0–0xE4` returns unsupported/error or vendor vectors are absent -> proceed with anti-swap pairing (`ChipSN` + `SetPwd` + `Notepad` + `TOUCH_IRQ`) + strict PIN-mandatory boundaries.
5. Present Gate 0 report to user and obtain explicit approval before transitioning Phase 2 to `in-progress`.

## Todo

- [ ] Implement read-only `test_zw111_gate0_probe.c` (no `PS_WriteReg`, no `PS_UpChar`/`PS_UpImage`)
- [ ] Run probe on physical `ESP32-S3-N16R8` + `HLK-ZW111` + `GPIO1` button
- [ ] Document raw responses, `TOUCH_IRQ` polarity, and match latency in `reports/gate-0-zw111-probe.md`
- [ ] Obtain user sign-off locking Path A vs Path B and `canokey-core` fork/patch policy

## Verification

```bash
# Confirm probe harness contains zero dangerous opcodes
! grep -rnE "0x0E|PS_WriteReg|0x08.*UpChar|0x0A.*UpImage|PS_UpChar|PS_UpImage" test_app/main/test_zw111_gate0_probe.c
# Build test_app with ESP-IDF v6.1.1
cd test_app && idf.py build
```

## Success Criteria

- `reports/gate-0-zw111-probe.md` exists with captured responses for `0x13`, `0x0F`, `0x16`, `0x34`, `0x19`, read-only `0xE0–0xE4` status, `TOUCH_IRQ` polarity, and `GPIO1` button verification.
- `HLK-ZW111` remains unbricked and responsive after probe (`PS_ReadSysPara` succeeds at end of run).
- User has explicitly approved Path A or Path B to unlock Phases 2–5.

## Risk Assessment

- **Module Bricking (`0x31H`):** Mitigated by banning `PS_WriteReg (0x0E)` completely in Phase 1.
- **ESD Back-Powering via UART TX/RX when `GPIO38` is LOW:** Probe must configure `GPIO17/18` only after `GPIO38` is HIGH (or direct 3.3V is confirmed) and drive `GPIO17/18` input/low before cutting power.
