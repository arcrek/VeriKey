# UX/AX Audit & DONE Contract: VeriKey Web Manager — 2026-11-23

## Verdict

The Material 3 design system in `docs/design/verikey-web-manager-m3-spec.md` establishes a cohesive, hardware-trustworthy visual foundation across all four destinations (`Passkeys`, `2FA`, `PIN & Reset`, `Firmware`). This `$ak-enhance-ux-ax` pre-implementation audit identified **10 concrete UX, accessibility, hardware-edge-case, and AX findings** (8 Must, 2 Should) and reconciled every Must/Should architectural fix directly back into `verikey-web-manager-m3-spec.md`. Implementation is **NOT DONE** until all 12 mechanical checks in the Phase 4 DONE Contract below pass with evidence.

## Scope & Environment

- **Mode:** Pre-implementation design audit (`$ak-enhance-ux-ax` default report mode, Phase 1 hard gate).
- **Artifact Audited:** `docs/design/verikey-web-manager-m3-spec.md` cross-checked against `plans/261123-1038-verikey-web-manager/plan.md` and Phases 2–4.
- **Checks That Could Not Run Yet (Pre-Code Phase 1):** Live dev server screenshots (`1440×900`, `768×1024`, `375×812`) and `scripts/check-discovery-surfaces.mjs` against a running build cannot run until Phase 4 builds `web/`. Both are bound as mandatory pass gates in the Phase 4 DONE Contract below (missing evidence is never reported as a pass).

## Baseline Rubric Assessment (Pre-Reconciliation Spec Review)

| Area | Pre-Audit Score (0–3) | Post-Reconciliation Target | Key Evidence / Gap Closed |
|---|---:|---:|---|
| First impression | 2 | 3 | Added disconnected onboarding 3-step guide + non-Chromium degraded mode banner |
| Brand recall | 2 | 3 | Locked `#006874` Security Teal + Amber physical-touch semantic cue + tabular monospace telemetry |
| Content punch | 2 | 3 | Concrete hardware labels (`Reset FIDO2 (Clears PIN & Deletes All Passkeys)`, `NVS-Preserving Recovery`) |
| Clarity and hierarchy | 2 | 3 | Separated Danger Zone (`32px` gap + `errorContainer`) and collapsed destructive Merged `0x0` wipe |
| Storytelling | 2 | 2 | Clear physical-confirmation narrative (Connect → Touch Unlock → Manage) |
| Knowledge and trust | 1 | 3 | Added strict CSP font self-hosting rule, USB Troubleshooting Drawer, and `llms.txt` AX contract |
| Motion | 2 | 3 | Added `prefers-reduced-motion` stepped TOTP ring & static touch indicator rules |
| Responsive | 2 | 3 | Locked `900px` Rail↔Bar switch, `96px` mobile FAB/bottom-bar clearance, `>=16px` mobile inputs |
| Accessibility | 1 | 3 | Eliminated 1Hz TOTP `aria-live` spam, locked `TouchPromptDialog` `CANCEL (0x20)` Escape handling, verified AA contrast |
| Performance feel | 1 | 3 | Eliminated external Google Fonts network requests (CSP-safe self-hosted / system stack) |

---

## Ranked Proposals (All Reconciled Into `verikey-web-manager-m3-spec.md`)

### P1 — Ban External CDN Fonts Under Strict CSP (Must)
- **Evidence:** Phase 3 requires `default-src 'self'; connect-src 'self'; object-src 'none'` in `web/index.html`. Any Google Fonts `<link>` would be blocked by CSP and violate the zero-external-network guarantee.
- **Change:** Self-host variable WOFF2 fonts or use zero-byte system UI + monospace stack with `font-display: swap`. *(Reconciled in M3 Spec §1, §3.1)*
- **Files:** `web/index.html`, `web/src/main.tsx`, `web/src/theme/m3-theme.ts`
- **Acceptance:** `npm run build` produces zero external URLs in `web/dist/index.html` and CSS; browser console shows zero CSP violations.

### P2 — Prevent Screen-Reader Spam on 30s TOTP Countdown (Must)
- **Evidence:** Placing `aria-live` on a 1-second ticking TOTP ring or live code refresh floods NVDA/VoiceOver every second, making the 2FA view unusable for assistive tech.
- **Change:** Render the 30s countdown ring with `role="progressbar"` + `aria-valuenow` + `aria-valuemax={30}` **without** `aria-live`. Announce only user-initiated actions (Copy, Touch-to-Reveal, HOTP Next, Pause/Resume) via a single `aria-live="polite"` Snackbar region. *(Reconciled in M3 Spec §5.2)*
- **Files:** `web/src/views/OathView.tsx`
- **Acceptance:** Automated/DOM check confirms TOTP countdown elements carry no `aria-live` attribute; Copy/Pause snackbars use `aria-live="polite"`.

### P3 — Enforce Non-Wedging `TouchPromptDialog` Abort (`CANCEL 0x20`) (Must)
- **Evidence:** Phase 2 firmware blocks in `verikey_ui_prompt_confirm()` until physical touch or `CANCEL (0x20)`. Allowing backdrop-click dismissal without sending `CANCEL` leaves the device wedged in `STAT_UP_NEEDED (0x02)`.
- **Change:** Disable backdrop click dismissal on `TouchPromptDialog`; bind both the `"Cancel"` button and `Escape` key to dispatch `CANCEL (0x20)` and wait for `STAT === IDLE` before closing. *(Reconciled in M3 Spec §6)*
- **Files:** `web/src/components/TouchPromptDialog.tsx`
- **Acceptance:** Vitest test verifies clicking Cancel or pressing Escape invokes `transport.cancelPending()` (`0x20`) and does not close on backdrop click.

### P4 — Surface 5-Minute Idle Auto-Lock & Visibility Pause Explicitly (Must)
- **Evidence:** Phase 2/3 pauses passive TOTP polling when `document.visibilityState === 'hidden'` or idle 5 min, and auto-locks unlocked WebUSB/PIN sessions. Without an explicit UI state, users mistake frozen codes for a broken key.
- **Change:** Add a `tertiaryContainer` pause banner (`"Live 2FA codes paused…"` + `"Resume"` CTA) in `OathView` and an `inverseSurface` Snackbar (`aria-live="polite"`) when the 5-min idle timer clears `pinToken`/OATH secrets. *(Reconciled in M3 Spec §5.2, §6)*
- **Files:** `web/src/components/AppShell.tsx`, `web/src/views/OathView.tsx`
- **Acceptance:** Unit test simulating 5-min idle or `visibilitychange` (`hidden`) verifies polling stops, secrets zeroize, and the pause/lock notice renders.

### P5 — Guard Destructive Merged `0x0` WebSerial Flash Behind Accordion + Typed Confirmation (Must)
- **Evidence:** Red-Team Finding 2: flashing a merged `0x0` binary overwrites `nvs`/`canokey_lfs`, destroying all Passkeys & 2FA accounts, whereas discrete segments (`0x0`, `0x10000`, `0x18000`, `0x20000`) preserve NVS.
- **Change:** Make discrete NVS-preserving recovery the default WebSerial option with explicit offset pills; place Merged `0x0` inside a collapsed `errorContainer` accordion requiring typed `WIPE` confirmation. *(Reconciled in M3 Spec §5.4)*
- **Files:** `web/src/views/FirmwareView.tsx`
- **Acceptance:** Unit/UI test verifies `"Factory Wipe & Flash"` button stays `disabled` until `WIPE` is entered; default recovery displays `0x0`, `0x10000`, `0x18000`, `0x20000` and NVS-preservation copy.

### P6 — Guide the 10-Second Boot Window in FIDO2 Factory Reset (Must)
- **Evidence:** CTAP2 `authenticatorReset (0x07)` fails with `CTAP2_ERR_NOT_ALLOWED` if invoked >10 seconds after USB power-up.
- **Change:** Implement a two-step M3 danger dialog: Step 1 guides unplug → replug → checkbox confirm within 10s; Step 2 dispatches `0x07` into `TouchPromptDialog`, with inline recovery guidance if `CTAP2_ERR_NOT_ALLOWED` returns. *(Reconciled in M3 Spec §5.3)*
- **Files:** `web/src/views/PinResetView.tsx`
- **Acceptance:** UI test verifies Step 1 checkbox gates Step 2, `Cancel` receives initial focus, and `CTAP2_ERR_NOT_ALLOWED` displays replug instructions.

### P7 — Non-Chromium Degraded Mode Preserving Docs & Firmware Downloads (Must)
- **Evidence:** Firefox and Safari do not support WebUSB or WebSerial; blocking the entire page hurts discoverability and prevents downloading release `.bin`/`.sig` files.
- **Change:** Render a top `tertiaryContainer` banner when `!('usb' in navigator) && !('serial' in navigator)` while keeping `FirmwareView` release catalog downloadable and troubleshooting readable. *(Reconciled in M3 Spec §5.4, §6)*
- **Files:** `web/src/components/AppShell.tsx`, `web/src/views/FirmwareView.tsx`
- **Acceptance:** Test with `navigator.usb = undefined` / `navigator.serial = undefined` verifies banner renders and release download links remain active.

### P8 — Publish AX / GEO / SEO Discovery Surfaces (`web/public/llms.txt` + Static HTML Metadata) (Must)
- **Evidence:** Static Vite SPAs ship near-empty HTML shells unless static metadata, `<noscript>` summary, and `llms.txt` are authored upfront.
- **Change:** Add semantic metadata, `SoftwareApplication` JSON-LD (no FAQ/HowTo rich-result markup), `<noscript>` product overview, and `web/public/llms.txt` per §AX Contract below.
- **Files:** `web/index.html`, `web/public/llms.txt`
- **Acceptance:** `web/dist/llms.txt` exists post-build with all required sections/offsets; `web/dist/index.html` contains `<title>`, `<meta name="description">`, `<link rel="alternate" type="text/plain" href="./llms.txt">`, and valid JSON-LD.

### P9 — Add USB Troubleshooting Drawer (Windows WinUSB, Linux `udev`, `pcscd`) (Should)
- **Evidence:** First-time Linux users hit `SecurityError` without `udev` rules, and users upgrading pre-WebUSB firmware (`bcdDevice < 0x0101`) need one-time WebSerial Recovery.
- **Change:** Add an M3 Modal Drawer accessible from Top App Bar Help icon, Disconnected Onboarding, and USB error toasts with copyable `udev` rule and BOOT+RESET instructions. *(Reconciled in M3 Spec §4.1, §6)*
- **Files:** `web/src/components/TroubleshootingDrawer.tsx`, `web/src/components/AppShell.tsx`
- **Acceptance:** Clicking Help opens drawer with keyboard focus trap, copyable `udev` rule, and Escape close.

### P10 — Error Recovery Matrix Mapping Raw Protocol Codes to Actions (Should)
- **Evidence:** Raw hex status words (`0x6982`, `CTAP2_ERR_PIN_INVALID`, `BUSY`) are opaque to users.
- **Change:** Map every expected firmware/WebUSB/WebSerial error to plain-English cause + one-click recovery CTA (Retry, Unlock Session, Open Troubleshooting, Replug). *(Reconciled in M3 Spec §6)*
- **Files:** `web/src/usb/error-messages.ts`
- **Acceptance:** Unit tests verify human-readable mappings for `CTAP2_ERR_PIN_INVALID`, `CTAP2_ERR_PIN_BLOCKED`, `CTAP2_ERR_NOT_ALLOWED`, `0x6982`, `SESSION_LOCKED`, `BUSY`, `AUTH_REQUIRED`, and `NotFoundError`.

---

## Accessibility Checklist (WCAG 2.2 AA)

- **Color Contrast:** All Light & Dark tonal pairs in `verikey-web-manager-m3-spec.md` §2.1 exceed `4.5:1` for normal text (all primary/container text pairs are `>= 6.1:1`) and `>= 3.0:1` for UI borders (`outline` is `3.8:1` light, `5.3:1` dark). Zero color-only status indicators (every state pairs color with icon + text).
- **Focus & Keyboard:**
  - Skip-to-main link (`<a href="#main-content">`) is first tabbable element.
  - Visible `2px solid var(--mui-palette-m3-primary)` `outline-offset: 2px` on `:focus-visible` across all buttons, nav items, inputs, and cards.
  - Focus trap on all M3 dialogs (`TouchPromptDialog`, `AddAccountDialog`, `DeleteConfirmDialog`, `ResetFido2Dialog`, `TroubleshootingDrawer`); destructive dialogs focus `"Cancel"` initially and restore focus to the triggering element on close.
  - Drag-and-drop `.bin` dropzone provides a full keyboard-activatable `<input type="file">` button alternative.
- **Touch Targets & Reflow:** All interactive targets `>= 48×48dp` (Material 3) with `>= 8dp` gap; `>= 16px` input font size on mobile; zero horizontal scroll at `320px`, `375px`, `768px`, and `1440px`.
- **ARIA Live Regions:**
  - `TouchPromptDialog`: `aria-live="assertive"` on physical touch instruction text.
  - Snackbars (copy confirmation, idle auto-lock, error recovery): `aria-live="polite"`.
  - TOTP 30s countdown ring & OTA byte progress: `role="progressbar"` with `aria-valuenow`/`aria-valuemax` (NO `aria-live` on 1Hz ticks; announce milestone completion/error via `aria-live="polite"`).
- **Reduced Motion:** `@media (prefers-reduced-motion: reduce)` disables pulsing touch rings, crossfade transitions, and smooth SVG stroke animations.

---

## AX / GEO / SEO Surface Contract

### 1. Semantic Landmarks & Static HTML (`web/index.html`)

- `<html lang="en">`, `<meta name="viewport" content="width=device-width, initial-scale=1">` (never `user-scalable=no`).
- Unique `<title>`: `VeriKey Web Manager — Manage Passkeys, 2FA & Firmware via WebUSB`
- `<meta name="description">`: `Zero-install Material 3 web portal for VeriKey ESP32-S3 hardware security keys. Manage FIDO2 passkeys, OATH 2FA codes, PINs, and signed Dual-OTA or WebSerial firmware updates directly in Chrome or Edge.`
- Open Graph & Twitter meta tags (`og:title`, `og:description`, `og:type="website"`, `twitter:card="summary"`).
- Discovery link: `<link rel="alternate" type="text/plain" href="./llms.txt" title="VeriKey Web Manager LLM Documentation">`
- Parseable `SoftwareApplication` JSON-LD (`applicationCategory: "SecurityApplication"`, `operatingSystem: "Web (Chrome, Edge)"`, `offers: { price: "0", priceCurrency: "USD" }`). Do **not** include FAQ or HowTo rich-result markup.
- Meaningful `<noscript>` block summarizing capabilities, browser requirements, and ESP32-S3 flash offsets so non-JS crawlers never see an empty shell.
- Landmarks in `AppShell`: `<header>` (Top App Bar), `<nav aria-label="Primary navigation">` (Rail/Bar), `<main id="main-content" tabIndex={-1}>`, and `role="dialog"` with `aria-modal="true"` on all modals.

### 2. Exact `web/public/llms.txt` Contract (`llmstxt.org` Compliant)

`web/public/llms.txt` MUST follow `llmstxt.org` format and cite USB VID/PID `0x20A0:0x42D4`, Interface 2 (`0xFF`, EP0-only, MS OS 2.0 WinUSB), `SESSION_UNLOCK (0x03)`, `CANCEL (0x20)`, `OTA_ABORT (0x35)`, discrete WebSerial offsets (`0x0`, `0x10000`, `0x18000`, `0x20000`), Passkeys/OATH/PIN capabilities, and Windows/Linux troubleshooting.

---

## Phase 4 Verifiable DONE Contract

1. **Zero Raw Hex & Zero MD2 Shadows:** `web/src/theme/m3-theme.ts` defines `createTheme({ cssVariables: true, colorSchemes: { light, dark } })` with all 28 M3 tonal tokens and `shadows` all `'none'`; zero hardcoded hex colors or `box-shadow` elevations in `web/src/views/` and `web/src/components/`.
2. **Strict CSP & Zero External Calls:** `web/dist/index.html` includes strict CSP (`default-src 'self'; connect-src 'self'; object-src 'none'`) and zero external font/CDN URLs.
3. **Production Mock Stripping:** `?mock=1` is gated strictly behind `import.meta.env.DEV`.
4. **Secret Hygiene & Idle Auto-Lock:** All PIN/OATH-secret inputs carry `autoComplete="off"`; zero `localStorage`/`sessionStorage` secret persistence; Vitest verifies `.fill(0)` zeroization and 5-minute idle auto-lock + `visibilitychange` TOTP polling pause.
5. **Non-Wedging Touch & Cancel:** Vitest confirms `TouchPromptDialog` ignores backdrop click and dispatches `CANCEL (0x20)` on Cancel button or Escape key.
6. **Destructive Safety Guards:** Vitest confirms FIDO2 Reset requires Step 1 checkbox + 10s boot-window instructions, Merged `0x0` Factory Wipe stays disabled until `WIPE` is typed, and default WebSerial recovery flashes discrete `0x0`/`0x10000`/`0x18000`/`0x20000`.
7. **Non-Chromium Degraded Mode:** Vitest confirms non-Chromium banner renders and release downloads stay usable.
8. **Accessibility (WCAG 2.2 AA):** Skip link, `:focus-visible`, TOTP ring has `role="progressbar"` without `aria-live`, destructive dialogs trap focus with `"Cancel"` first, `prefers-reduced-motion` honored.
9. **AX / Discovery Surfaces:** `web/dist/llms.txt` exists and matches contract; `web/dist/index.html` contains `<title>`, `<meta name="description">`, `<noscript>`, `<link rel="alternate" type="text/plain" href="./llms.txt">`, and valid `SoftwareApplication` JSON-LD.
10. **Build, Typecheck & Tests:** `cd web && npx tsc --noEmit && npm test && npm run build` exits `0`.
11. **Hardware Bench Sign-Off:** Waived for container automated run; post-merge hardware bench checklist delivered in PR/final report.
