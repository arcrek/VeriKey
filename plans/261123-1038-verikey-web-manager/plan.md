---
title: "VeriKey Web Manager: Material 3 Static Portal, WebUSB 0xFF & Dual-OTA"
description: "Design-first ($ak-ui-ux-pro-max + $ak-enhance-ux-ax Material 3) zero-install static web portal in web/ backed by an EP0-only WebUSB vendor interface (0xFF) on VeriKey ESP32-S3 for dual-path firmware flashing, FIDO2 Passkeys & PIN management, and OATH 2FA."
status: completed
priority: P1
effort: "34h"
tags: [feature, web, usb, firmware, material3, fido2, oath]
created: 2026-11-23
---

# VeriKey Web Manager

## Overview

Build a 100% static, zero-install Material 3 web management portal (`web/` using React 19 + TypeScript + Vite + MUI v7 M3 theme) backed by a new EP0-only WebUSB vendor interface (`0xFF`, 0 extra endpoints) on VeriKey ESP32-S3 (`0x20A0:0x42D4`). Before any implementation code is written, Phase 1 locks the Material 3 design system and UX/AX contract via `$ak-ui-ux-pro-max` and `$ak-enhance-ux-ax`.

## Architecture Map

```mermaid
flowchart LR
    subgraph Browser["Chrome / Edge — Static SPA (web/)"]
        UI["M3 Shell: Passkeys | 2FA OATH | PIN & Reset | Firmware"]
        WUSB["WebUSB Transport (EP0 Control Mutex + SESSION_UNLOCK + CANCEL)"]
        WSER["WebSerial Flasher (esptool-js@^0.6.0 + js-md5)"]
        REL["Same-Origin ./firmware/manifest.json + discrete .bin + .sig"]
        UI --> WUSB
        UI --> WSER
        REL -.-> UI
    end

    subgraph Device["VeriKey ESP32-S3 (0x20A0:0x42D4, bcdUSB 0x0210, bcdDevice 0x0101)"]
        ROM["ESP32-S3 ROM Bootloader (0x0 / 0x10000 / 0x18000 / 0x20000)"]
        ITF0["ITF 0: CTAPHID (0x03) — untouched"]
        ITF1["ITF 1: CCID (0x0B) — untouched"]
        ITF2["ITF 2: WebUSB (0xFF, 0 EPs) + BOS + MS OS 2.0 WinUSB"]
        CPU1["CPU1 Dispatch (device_usb_service): OATH + CTAP2 Mgmt + Signed Dual-OTA"]
        LFS["canokey_lfs (Preserved across OTA & Discrete WebSerial)"]

        WSER --> ROM
        WUSB --> ITF2
        ITF2 --> CPU1
        CPU1 --- LFS
    end
```

## Goals

| # | Goal | Priority |
|---|---|---|
| 1 | Lock an accessible Material 3 design system and UX/AX contract (`$ak-ui-ux-pro-max` + `$ak-enhance-ux-ax`) before any coding | P1 |
| 2 | Enable zero-install Chrome/Edge management on Windows/macOS/Linux via EP0-only WebUSB (`0xFF`) + MS OS 2.0 WinUSB without regressing CTAPHID/CCID or exceeding ESP32-S3's 5-IN-EP limit | P1 |
| 3 | Support dual-path prebuilt firmware flashing (NVS-preserving discrete WebSerial recovery + signed WebUSB Dual-OTA preserving `canokey_lfs`) from a CORS-free same-origin manifest | P1 |
| 4 | Deliver physically session-gated FIDO2 Passkey list/delete, FIDO2 PIN set/change/factory-reset, and OATH 2FA live view/add/delete/password management with zero backend servers | P1 |

## Phases

| # | Phase | Status |
|---|---|---|
| 1 | [Phase 1: Material 3 Design System & UX/AX Gate](./phase-01-start.md) | Completed |
| 2 | [Phase 2: Firmware WebUSB 0xFF & Dual-OTA](./phase-02-firmware-webusb-and-dual-ota.md) | Completed |
| 3 | [Phase 3: Web Transport, Protocol Clients & Flasher](./phase-03-web-transport-and-flasher.md) | Completed |
| 4 | [Phase 4: Material 3 UI, Pages CI & Bench Verification](./phase-04-web-material3-ui-and-pages-ci.md) | Completed |

## Extension Trace (v2 Credible Variant: OpenPGP & PIV Management)

- **Stable contract:** Firmware Interface 2 (`0xFF`) exposes a single `transmitApdu(aid, apdu)` EP0 control channel alongside CTAP2-management and OTA channels; MS OS 2.0 WinUSB binding, BOS descriptors, EP0 async mutex, and the M3 Navigation Rail shell remain unchanged.
- **Pieces that change in v2:** Firmware widens the WebUSB APDU AID allowlist to include OpenPGP (`D27600012401`) and PIV (`A000000308000010000100`); `web/` adds two rail destinations and concrete OpenPGP/PIV APDU clients.
- **Proof in plan:** Phase 2 enforces an explicit AID allowlist table (initially `{ OATH_AID }`, keeping `ENABLE_IFACE_WEBUSB=0` and `applets/admin` rejected `0x6A82`); Phase 3 defines `WebUsbTransport.transmitApdu(bytes)` concretely without speculative plugin registries.

## Constraints & Non-Goals

- **Constraints:** Mandatory `$ak-ui-ux-pro-max` + `$ak-enhance-ux-ax` Material 3 design sign-off before coding; 100% static SPA in `web/` (React 19 + TypeScript + Vite + MUI v7 M3 theme); ESP32-S3 `<= 4 IN / 3 OUT` endpoints; never expose raw CTAP2 `MakeCredential`/`GetAssertion` over WebUSB; keep `applets/admin` excluded (`0x6A82`) and `ENABLE_IFACE_WEBUSB=0`; require physical `SESSION_UNLOCK` on WebUSB Interface 2 and signed Dual-OTA by default.
- **Non-Goals:** OpenPGP/PIV UI in v1; native desktop app/extension/local daemon; Firefox/Safari direct USB; backend servers, cloud sync, or telemetry.

## Success Criteria

- [x] Phase 1 Material 3 design spec & UX/AX DONE contract approved before any implementation code is written.
- [x] Firmware builds cleanly on ESP-IDF `v6.1.1` CI (`Build (headless-devkit)` & `Build (full-hardware)` PASS) with Interface 2 (`0xFF`, 0 EPs) + BOS + MS OS 2.0 WinUSB (`bcdUSB=0x0210`, `bcdDevice=0x0101`), `<= 4 IN / 3 OUT` endpoints, deferred OTA rollback cancellation (`scripts/verify_phase1_host.py` hardware run waived for container).
- [x] `web/` builds (`npm run build`) and passes Vitest protocol/UI tests (`16/16` `npm test`) with strict CSP, zero backend calls, and `public/llms.txt` present.
- [ ] Live Chrome/Edge bench verification passes NVS-preserving discrete WebSerial recovery, signed WebUSB Dual-OTA preserving `canokey_lfs`, `SESSION_UNLOCK` + `CANCEL (0x20)`, FIDO2 Passkey/PIN/Reset, OATH 2FA/password, and Windows driverless WinUSB binding *(waived for automated container run — post-merge hardware checklist)*.

## Red Team Review

### Session — 2026-11-23
**Findings:** 13 deduplicated from 3 parallel reviewers (13 accepted, 0 rejected)
**Severity breakdown:** 7 Critical, 4 High, 2 Medium

| # | Finding | Severity | Disposition | Applied To |
|---:|---|---|---|---|
| 1 | Unwired `verikey_transport_acquire()` across CCID/CTAPHID & missing `VERIKEY_TRANSPORT_USB_WEBUSB` | Critical | Accept | Phase 2 |
| 2 | WebSerial `0x0` merged `.bin` wipes `nvs`/`canokey_lfs`; custom `0x20000` omits `otadata` (`0x18000`) | Critical | Accept | Phase 3, 4 |
| 3 | `up_keepalive_poll_cb()`/`strong_user_presence_test()` hardcode CTAPHID & lack WebUSB `CANCEL` | Critical | Accept | Phase 2, 4 |
| 4 | Circular CMake dependency (`canokey_port` ↔ `verikey_usb`) in CPU1 WebUSB dispatch | Critical | Accept | Phase 2 |
| 5 | Unconditional `esp_ota_mark_app_valid_cancel_rollback()` in `main/main.c` defeats rollback | Critical | Accept | Phase 2 |
| 6 | Unsigned WebUSB Dual-OTA reverses fail-closed `verikey_ota.c` policy (`0x69`) | Critical | Accept | Phase 2, 3, 4 |
| 7 | Missing physical `SESSION_UNLOCK` gate on WebUSB Interface 2 | Critical | Accept | Phase 2, 4 |
| 8 | Missing OTA `ABORT` (`0x35`), 30s idle watchdog, unmount cleanup & chunk sequence numbers | High | Accept | Phase 2, 3 |
| 9 | TinyUSB `CONTROL_STAGE_SETUP` vs `DATA` atomic busy/buffer race | High | Accept | Phase 2 |
| 10 | Underspecified Phase 2 ↔ Phase 3 wire protocol & 4096 B EP0 `PAGE_SIZE` cap (`<= 2048 B`) | High | Accept | Phase 2, 3 |
| 11 | 30s background TOTP polling defeats 5-minute idle PIN auto-clear | High | Accept | Phase 2, 3, 4 |
| 12 | Keep `ENABLE_IFACE_WEBUSB=0`, sync `CANOKEY_USB_BCD_DEVICE=0x0101`, split DEVICE vs INTERFACE callbacks | Medium | Accept | Phase 2 |
| 13 | Browser secret hygiene (`Uint8Array` `.fill(0)`, CSP, `import.meta.env.DEV`-gated `?mock=1`, 5-min idle lock) | Medium | Accept | Phase 3, 4 |

### Whole-Plan Consistency Sweep
- Files reread: `plan.md`, `phase-01-start.md`, `phase-02-firmware-webusb-and-dual-ota.md`, `phase-03-web-transport-and-flasher.md`, `phase-04-web-material3-ui-and-pages-ci.md`
- Decision deltas checked: 13
- Reconciled stale references: 13
- Unresolved contradictions: 0

## Validation Log

### Session 1 — 2026-11-23
**Trigger:** Post-Red-Team `/ak-plan --hard` validation gate
- **Verification Results:** `Failed: 0` | `Unverified: 2` (`external/canokey-core` submodule uninitialized — `CTAP_CREDENTIAL_MANAGEMENT` `0x0A`/`0x41` enum & `espressif/esp_tinyusb ^3.0.0` `tud_descriptor_bos_cb` weak linkage gated in Phase 2 Step 1)
- **Status:** Eligible for implementation (`ak plan validate` exit `0`)

<!-- slug: verikey-web-manager -->
