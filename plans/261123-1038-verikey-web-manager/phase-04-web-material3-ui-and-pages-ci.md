---
phase: 4
title: "Phase 4: Material 3 UI, Pages CI & Bench Verification"
status: pending
priority: P1
effort: "8h"
dependencies: [1, 2, 3]
---

# Phase 4: Material 3 UI, Pages CI & Bench Verification

## Overview

Implement all four Material 3 views (`Passkeys`, `2FA OATH`, `PIN & Reset`, `Firmware`) and hardware-state dialogs in `web/` per the approved Phase 1 M3 & UX/AX specs, add `web/public/llms.txt` and same-origin CORS-free firmware release publishing in GitHub Actions, and run full cross-OS Chrome/Edge bench verification.

## Files to Create / Modify

- Create: `web/src/components/AppShell.tsx` (M3 Top App Bar, connection/session-lock status chip, light/dark toggle, responsive Navigation Rail / Navigation Bar, non-Chromium browser banner, 5-minute idle session auto-clear, `import.meta.env.DEV`-gated `?mock=1`) <!-- Red-Team: Findings 7, 11, 13 -->
- Create: `web/src/components/TouchPromptDialog.tsx` (M3 modal driven by `STAT_UP_NEEDED` with active `CANCEL (0x20)` dispatch to abort device UP wait cleanly) <!-- Red-Team: Finding 3 -->
- Create: `web/src/views/PasskeysView.tsx` (PIN unlock card with `autoComplete="off"`, capacity bar, RP-grouped discoverable credentials list, delete confirmation dialog) <!-- Red-Team: Finding 13 -->
- Create: `web/src/views/OathView.tsx` (live 30s TOTP countdown cards pausing when tab is hidden or idle 5 min, copy snackbar, touch-to-reveal, HOTP trigger, `+ Add Account` FAB with `otpauth://` URI / QR / manual entry, delete dialog) <!-- Red-Team: Finding 11 -->
- Create: `web/src/views/PinResetView.tsx` (FIDO2 PIN status/retries, Set/Change PIN modal with `autoComplete="off"`, two-step **Reset FIDO2 (Clears PIN & Deletes All Passkeys)** M3 danger dialog with 10s boot-window guide, OATH password Set/Change/Clear)
- Create: `web/src/views/FirmwareView.tsx` (M3 `SegmentedButton` for WebUSB Dual-OTA vs WebSerial Recovery, running version/slot badge, `./firmware/manifest.json` release picker showing discrete NVS-preserving recovery vs explicit destructive "Factory Wipe & Flash" for merged `0x0`, custom `.bin` dropzone with `0xABCD5432` check, progress bar + `OTA_ABORT` cancel + post-reboot verification) <!-- Red-Team: Findings 2, 6, 8 -->
- Create: `web/public/llms.txt` (llmstxt.org-compliant AX surface with firmware offsets `0x0`/`0x10000`/`0x18000`/`0x20000`, flashing guide, WebUSB interface summary, and troubleshooting)
- Create: `.github/workflows/deploy-web-manager.yml` (builds `web/`, downloads latest tagged release discrete `.bin` assets + detached release Ed25519 `.sig` files via `gh release download` into `web/dist/firmware/` with `manifest.json`, deploys static site to GitHub Pages) <!-- Red-Team: Findings 2, 6 -->

## Requirements

- [ ] **Strict Phase 1 M3 & UX/AX Compliance:** Every screen, token, elevation, and hardware-state prompt matches `docs/design/verikey-web-manager-m3-spec.md` and satisfies every item in the `docs/design/verikey-web-manager-ux-ax-audit.md` DONE contract.
- [ ] **Zero Backend / Zero CORS / Secret Hygiene:** All firmware assets resolve relative to `./firmware/manifest.json` on the same Pages origin (including discrete segment `.bin`s + detached Ed25519 `.sig` files). Zero credential/PIN persistence in `localStorage`/`sessionStorage`; `autoComplete="off"` on all PIN/secret inputs; 5-min idle timeout clears unlocked SPA state; `?mock=1` compiled out of production builds (`import.meta.env.DEV`). <!-- Red-Team: Findings 6, 11, 13 -->
- [ ] **Graceful Degradation:** Non-Chromium browsers (Firefox/Safari) render a clear, helpful M3 banner explaining WebUSB/WebSerial support while still allowing users to inspect documentation and download `.bin` files.
- [ ] **End-to-End Hardware Bench Verification:** Verify on real ESP32-S3 hardware in Chrome/Edge across Linux/macOS/Windows:
  - WebSerial discrete recovery (`0x0`, `0x10000`, `0x18000`, `0x20000`) flashes firmware while preserving `nvs` + `canokey_lfs`, and custom app `.bin` at `0x20000` resets `otadata` (`0x18000`) and boots `ota_0`.
  - WebUSB Dual-OTA updates `ota_0` ↔ `ota_1` with signature verification + physical touch, preserves 100% of saved FIDO2 Passkeys and OATH accounts in `canokey_lfs`, and supports clean `OTA_ABORT` recovery.
  - WebUSB `SESSION_UNLOCK` physical prompt gates management; `TouchPromptDialog` Cancel immediately aborts device wait via `CANCEL (0x20)`.
  - FIDO2 Passkey list/delete, PIN set/change, and FIDO2 Factory Reset (within 10s boot window + touch) all succeed.
  - OATH 2FA live TOTP codes (pausing when hidden/idle), add/delete account, and OATH password set/change/clear all succeed.
  - Clean Windows 10/11 host auto-binds `WinUSB` to Interface 2 with zero Zadig steps while CTAPHID + CCID remain active.

## Implementation Steps

1. Build `AppShell.tsx` (with `SESSION_UNLOCK` flow, 5-min idle lock, `import.meta.env.DEV`-only `?mock=1`) and `TouchPromptDialog.tsx` (wired to `STAT_UP_NEEDED` and `CANCEL 0x20`).
2. Implement `PasskeysView.tsx`, `OathView.tsx` (tab-visibility & idle-aware TOTP polling), `PinResetView.tsx`, and `FirmwareView.tsx` (discrete NVS-preserving WebSerial recovery, destructive-wipe confirmation for merged `0x0`, signed WebUSB Dual-OTA with `OTA_ABORT`).
3. Author `web/public/llms.txt` per the Phase 1 AX contract and verify it copies cleanly to `web/dist/llms.txt`.
4. Add `.github/workflows/deploy-web-manager.yml` to build `web/`, bake same-origin `./firmware/manifest.json`, discrete segment `.bin`s, and detached `.sig` files into `dist/firmware/`, and deploy to GitHub Pages.
5. Run automated `npm run build` + `npm test`, verify all Phase 1 `$ak-enhance-ux-ax` DONE contract checks, and execute the live Chrome/Edge + Windows WinUSB bench checklist.

## Todo

- [ ] Build M3 `AppShell`, `TouchPromptDialog` (`CANCEL 0x20`), 5-min idle lock, and non-Chromium fallback banner
- [ ] Implement `PasskeysView`, `OathView` (visibility/idle-aware polling), `PinResetView`, and `FirmwareView` (discrete WebSerial + signed Dual-OTA)
- [ ] Add `web/public/llms.txt` and verify `$ak-enhance-ux-ax` DONE contract
- [ ] Add `.github/workflows/deploy-web-manager.yml` with same-origin `manifest.json`, discrete `.bin`s, and detached `.sig` files
- [ ] Run `npm run build`, `npm test`, and complete live Chrome/Edge + Windows WinUSB bench verification

## Verification

- `cd web && npm run build && npm test` exits `0`; `web/dist/llms.txt` exists; production bundle contains no `?mock=1` bypass; zero network calls to non-origin backends.
- Live Chrome/Edge bench checklist passes: discrete WebSerial recovery preserving `canokey_lfs`, signed WebUSB Dual-OTA + `OTA_ABORT`, `SESSION_UNLOCK` + `CANCEL (0x20)`, Passkeys list/delete, PIN set/change/reset, OATH view/add/delete/password, and Windows auto-WinUSB binding.
