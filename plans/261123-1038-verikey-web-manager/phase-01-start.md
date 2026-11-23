---
phase: 1
title: "Phase 1: Material 3 Design System & UX/AX Gate"
status: pending
priority: P1
effort: "4h"
dependencies: []
---

# Phase 1: Material 3 Design System & UX/AX Gate

## Overview

Establish and get explicit user approval on the complete **Material 3 (MD3)** visual design system, UX interaction flows, accessibility rules, and AI-experience (AX) surfaces using `$ak-ui-ux-pro-max` and `$ak-enhance-ux-ax` **before any firmware or web implementation code is written**.

## Hard Gate Rule

No files under `web/src/` or `components/verikey_usb/` may be created or edited until the Material 3 design spec and `$ak-enhance-ux-ax` DONE contract produced in this phase are reviewed and approved by the user.

## Files to Create / Modify

- Create: `docs/design/verikey-web-manager-m3-spec.md` (Material 3 tokens, color roles, typography, component specs, responsive layouts, hardware state flows)
- Create: `docs/design/verikey-web-manager-ux-ax-audit.md` (UX/AX review findings, error recovery matrix, accessibility checklist, `llms.txt` content contract, DONE contract)

## Requirements

- [ ] Run `$ak-ui-ux-pro-max` targeting **React 19 + TypeScript + MUI v7 (`cssVariables: true`, M3 tonal elevation)** for both **Light and Dark** M3 color schemes (`surface`, `surfaceContainerLow/Default/High`, `primaryContainer`, `onPrimaryContainer`, `errorContainer`, `outlineVariant`, 12–16dp card radii, pill buttons/chips, zero MD2 drop shadows).
- [ ] Specify exact M3 layouts for desktop (**Navigation Rail**) and narrow viewports (**Navigation Bar**) across all 4 destinations:
  1. **Passkeys (FIDO2):** PIN unlock card, capacity progress bar (`LinearProgressIndicator`), RP-grouped credential list with leading monograms and delete confirmation dialog.
  2. **2FA (OATH):** Live TOTP cards with circular 30s countdown indicator, one-click copy snackbar, touch-to-reveal state (`0x7C`), HOTP next-code button, `+ Add Account` FAB (QR scan/paste, `otpauth://` URI, or manual secret), delete dialog, and OATH password status/controls.
  3. **PIN & Reset:** FIDO2 PIN status + retries remaining, Set/Change PIN modal, two-step destructive **Reset FIDO2 (Clears PIN & Deletes All Passkeys)** M3 danger dialog with 10-second boot-window and physical touch instructions, plus OATH password Set/Change/Clear controls.
  4. **Firmware:** M3 `SegmentedButton` switching **In-App Update (WebUSB Dual-OTA)** vs **Initial / Recovery Flash (WebSerial `esptool-js`)**, running version/slot badge, release selector from `./firmware/manifest.json`, custom `.bin` dropzone with offset/magic-byte check, and linear progress + reboot/reconnect state.
- [ ] Run `$ak-enhance-ux-ax` against the draft M3 spec to sharpen:
  - Hardware-state UX: disconnected onboarding, WebUSB permission picker guidance, non-Chromium browser fallback banner (Firefox/Safari), Windows/Linux permission troubleshooting drawer, and persistent "Touch VeriKey now" modal during physical UP/UV waits.
  - Accessibility: WCAG AA contrast on M3 tonal surfaces, keyboard navigation, ARIA live regions for TOTP refresh / flash progress / touch prompts, focus management on destructive dialogs.
  - AX & Discoverability: `web/public/llms.txt` structure (citing firmware flashing offsets, WebUSB protocol summary, troubleshooting), semantic HTML landmarks, and meta tags.
- [ ] Present both specs to the user and capture explicit approval before unlocking Phases 2–4.

## Implementation Steps

1. Invoke `$ak-ui-ux-pro-max` with the VeriKey Web Manager brief (M3 + MUI v7 `cssVariables: true`, 4 destinations, hardware states) and write `docs/design/verikey-web-manager-m3-spec.md`.
2. Invoke `$ak-enhance-ux-ax` to review `docs/design/verikey-web-manager-m3-spec.md`, close UX/accessibility/AX gaps, and write `docs/design/verikey-web-manager-ux-ax-audit.md` including the verifiable DONE contract.
3. Reconcile any audit recommendations back into `docs/design/verikey-web-manager-m3-spec.md` so Phase 3 & Phase 4 have a single source of truth.
4. Present the finalized M3 design spec and UX/AX DONE contract to the user for explicit sign-off.

## Todo

- [ ] Generate Material 3 design system & component spec via `$ak-ui-ux-pro-max`
- [ ] Run `$ak-enhance-ux-ax` UX, hardware-state, accessibility & AX (`llms.txt`) audit
- [ ] Fold accepted UX/AX refinements into `docs/design/verikey-web-manager-m3-spec.md`
- [ ] Obtain user sign-off on design spec before starting Phase 2/3 code

## Verification

- Both `docs/design/verikey-web-manager-m3-spec.md` and `docs/design/verikey-web-manager-ux-ax-audit.md` exist, define concrete M3 palette/typography/component tokens for light & dark themes, cover all 4 destinations + hardware error/touch states, and have user approval recorded.
