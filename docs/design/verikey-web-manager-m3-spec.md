# VeriKey Web Manager — Material 3 (MD3) Design Specification

**Version:** 1.0 (Audit-Reconciled)
**Target Stack:** React 19 + TypeScript + Vite + MUI v7 (`createTheme({ cssVariables: true, colorSchemes: { light, dark } })`)
**Design Intelligence Basis:** `$ak-ui-ux-pro-max` + `$ak-enhance-ux-ax` (reconciled with `verikey-web-manager-ux-ax-audit.md`)
**Hardware Target:** VeriKey ESP32-S3 (`0x20A0:0x42D4`, `bcdUSB 0x0210`, `bcdDevice 0x0101`, WebUSB Interface 2 `0xFF` EP0-only + WebSerial ROM Bootloader)

---

## 1. Brand & Art Direction

- **Brand Essence:** Calm, precision hardware-security utility — trustworthy, zero-install, zero-telemetry, and transparent about every cryptographic and physical hardware action.
- **Visual Language:** Pure **Material 3 (MD3)** tonal surfaces, generous rounded geometry (`12–16dp` cards, `9999px` pill controls, `28dp` dialogs), and **zero MD2 drop shadows** (hierarchy via tonal surface steps + hairline `outlineVariant` borders).
- **Signature Cue:** Monospace tabular figures (`tnum`, `zero`) for cryptographic/hardware telemetry (TOTP codes, firmware versions, flash hex offsets `0x0`/`0x10000`/`0x18000`/`0x20000`, VID/PID) paired with a Deep Security Teal (`#006874`) tonal palette and warm Amber-Bronze (`#7C5800` / `#F6BE48`) reserved exclusively for **physical device touch / User Presence (UP)** cues.
- **Zero-Backend / Strict CSP Rule:** `web/index.html` enforces `default-src 'self'; connect-src 'self'; object-src 'none'`. **No external CDN fonts, icons, or analytics.** Fonts are self-hosted via `@fontsource` WOFF2 (bundled into `dist/assets/`) with instant system fallbacks (`font-display: swap`).

---

## 2. Material 3 Color System (Light & Dark Schemes)

Seed color: **`#006874`** (Security Teal). Every foreground/background pair is verified to meet or exceed **WCAG 2.2 AA** (`>= 4.5:1` normal text, `>= 3.0:1` large text and non-text UI boundaries).

### 2.1 Exact Tonal Color Tokens

| M3 Color Role | CSS Variable (`--md-sys-color-*`) | Light Scheme | Dark Scheme | Primary Usage |
|---|---|---:|---:|---|
| `primary` | `--md-sys-color-primary` | `#006874` | `#82D3E0` | Primary filled buttons, active progress, focus rings |
| `onPrimary` | `--md-sys-color-on-primary` | `#FFFFFF` | `#00363D` | Text/icons on `primary` |
| `primaryContainer` | `--md-sys-color-primary-container` | `#9EEFFD` | `#004F58` | Active nav pill indicator, `+ Add Account` FAB, connected badge |
| `onPrimaryContainer` | `--md-sys-color-on-primary-container` | `#001F24` | `#9EEFFD` | Text/icons inside `primaryContainer` |
| `secondary` | `--md-sys-color-secondary` | `#4A6267` | `#B1CBD0` | Secondary icons, inactive nav labels, metadata |
| `onSecondary` | `--md-sys-color-on-secondary` | `#FFFFFF` | `#1C3438` | Text/icons on `secondary` |
| `secondaryContainer` | `--md-sys-color-secondary-container` | `#CDE7EC` | `#334B4F` | Tonal buttons, SegmentedButton selected segment, RP monograms |
| `onSecondaryContainer` | `--md-sys-color-on-secondary-container` | `#051F23` | `#CDE7EC` | Text/icons inside `secondaryContainer` |
| `tertiary` | `--md-sys-color-tertiary` | `#7C5800` | `#F6BE48` | Physical touch / UP pulse ring, idle-paused indicator accent |
| `onTertiary` | `--md-sys-color-on-tertiary` | `#FFFFFF` | `#412D00` | Text/icons on `tertiary` |
| `tertiaryContainer` | `--md-sys-color-tertiary-container` | `#FFDEA6` | `#5E4200` | Physical touch banner, non-Chromium notice, session-locked badge |
| `onTertiaryContainer` | `--md-sys-color-on-tertiary-container` | `#271900` | `#FFDEA6` | Text/icons inside `tertiaryContainer` |
| `error` | `--md-sys-color-error` | `#BA1A1A` | `#FFB4AB` | Destructive CTA fill (Reset FIDO2, Factory Wipe), validation errors |
| `onError` | `--md-sys-color-on-error` | `#FFFFFF` | `#690005` | Text/icons on `error` |
| `errorContainer` | `--md-sys-color-error-container` | `#FFDAD6` | `#93000A` | Danger zone card, destructive dialog header banner, low-retries alert |
| `onErrorContainer` | `--md-sys-color-on-error-container` | `#410002` | `#FFDAD6` | Text/icons inside `errorContainer` |
| `surface` | `--md-sys-color-surface` | `#F5FAFB` | `#0E1415` | Page canvas background |
| `surfaceContainerLowest` | `--md-sys-color-surface-container-lowest` | `#FFFFFF` | `#090F10` | Input fields, code wells, dropzone inner surface |
| `surfaceContainerLow` | `--md-sys-color-surface-container-low` | `#EFF5F6` | `#171D1E` | Elevated tonal cards (Passkey RP groups, OATH cards, Firmware cards) |
| `surfaceContainerDefault` | `--md-sys-color-surface-container` | `#E9EFF0` | `#1B2122` | Navigation Rail, Navigation Bar, Top App Bar scrolled state |
| `surfaceContainerHigh` | `--md-sys-color-surface-container-high` | `#E3E9EA` | `#252B2C` | Dialogs (`28dp`), menus, bottom sheets, troubleshooting drawer |
| `surfaceContainerHighest` | `--md-sys-color-surface-container-highest` | `#DEE3E5` | `#303637` | Filled chips, progress bar tracks, hover-tinted list tiles |
| `onSurface` | `--md-sys-color-on-surface` | `#171D1E` | `#DEE3E5` | Primary body copy, headings, TOTP numerals |
| `onSurfaceVariant` | `--md-sys-color-on-surface-variant` | `#3F484A` | `#BFC8CA` | Secondary copy, helper text, timestamps, subtle icons |
| `outline` | `--md-sys-color-outline` | `#6F797A` | `#899294` | Outlined buttons, text field borders, SegmentedButton borders |
| `outlineVariant` | `--md-sys-color-outline-variant` | `#BFC8CA` | `#3F484A` | Hairline dividers (`1px`), subtle card borders |
| `inverseSurface` | `--md-sys-color-inverse-surface` | `#2B3133` | `#DEE3E5` | Snackbars (copy confirmation, session auto-lock) |
| `inverseOnSurface` | `--md-sys-color-inverse-on-surface` | `#ECF2F3` | `#2B3133` | Snackbar text |
| `inversePrimary` | `--md-sys-color-inverse-primary` | `#82D3E0` | `#006874` | Snackbar action button |

### 2.2 MUI v7 `createTheme` Integration Contract (`web/src/theme/m3-theme.ts`)

- Use `createTheme({ cssVariables: { colorSchemeSelector: 'data-color-scheme' }, colorSchemes: { light: { ... }, dark: { ... } } })`.
- Extend MUI `Palette` via module augmentation (`declare module '@mui/material/styles'`) with `palette.m3` holding all 28 tonal tokens above so zero raw hex codes appear inside components.
- Override `shadows: Array(25).fill('none') as Shadows` to enforce **zero MD2 drop shadows** globally; use `surfaceContainer*` tokens + `1px solid var(--mui-palette-m3-outlineVariant)` for separation.
- State layers via CSS `color-mix(in srgb, currentColor 8%, transparent)` (hover), `12%` (focus/pressed), and `38%` opacity for disabled content.

---

## 3. Typography, Shape, Spacing & Motion

### 3.1 Font Families (CSP-Safe Self-Hosted)

- **UI Sans:** `'Inter Variable', 'Roboto', system-ui, -apple-system, sans-serif` (bundled via `@fontsource-variable/inter` or system fallback; `font-display: swap`).
- **Hardware / Crypto Monospace:** `'JetBrains Mono Variable', ui-monospace, SFMono-Regular, Menlo, monospace` with `font-variant-numeric: tabular-nums; font-feature-settings: "tnum" 1, "zero" 1;`.

### 3.2 Type Scale (M3 Roles)

| Role | Font | Size / Line-Height | Weight | Tracking | Usage |
|---|---|---|---:|---:|---|
| `displaySmall` | UI Sans | `36px / 44px` | 600 | `-0.01em` | Hero disconnected onboarding title (desktop) |
| `headlineMedium` | UI Sans | `28px / 36px` | 600 | `0` | Destination view header (`Passkeys`, `2FA`, `PIN & Reset`, `Firmware`) |
| `headlineSmall` | UI Sans | `24px / 32px` | 600 | `0` | Dialog titles (`TouchPromptDialog`, `Reset FIDO2`) |
| `titleLarge` | UI Sans | `22px / 28px` | 500 | `0` | Top App Bar wordmark, section card titles |
| `titleMedium` | UI Sans | `16px / 24px` | 600 | `+0.01em` | Card headers, RP domain titles, OATH issuer names |
| `titleSmall` | UI Sans | `14px / 20px` | 600 | `+0.007em` | Subheaders, SegmentedButton labels, table column headers |
| `bodyLarge` | UI Sans | `16px / 24px` | 400 | `+0.01em` | Primary descriptions, mobile form inputs (`>=16px` avoids iOS zoom) |
| `bodyMedium` | UI Sans | `14px / 20px` | 400 | `+0.015em` | Credential usernames, helper text, banner copy |
| `labelLarge` | UI Sans | `14px / 20px` | 500 | `+0.007em` | Buttons, chips, nav labels |
| `labelMedium` | UI Sans | `12px / 16px` | 500 | `+0.03em` | Capacity captions, firmware slot badges, retry counters |
| `monoCode` | Monospace | `30px / 36px` | 600 | `+0.08em` | Live TOTP/HOTP codes (`482 910` grouped 3+3) |
| `monoMeta` | Monospace | `13px / 18px` | 500 | `0` | Firmware versions (`v1.2.0`), hex offsets (`0x20000`), VID/PID (`0x20A0:0x42D4`), SHA-256 prefix |

### 3.3 Shape & Spacing Tokens

- **Spacing grid:** Strict `4px` base (`8, 12, 16, 20, 24, 32px`). Content container `max-width: 960px` centered with `16px` (mobile) / `24px` (tablet/desktop) horizontal padding.
- **Shape radii:**
  - `xs` (`4px`): inline code badges, progress bar inner track
  - `sm` (`8px`): text fields (M3 Outlined), small status tags
  - `md` (`12px`): list tiles, inner alert banners, dropzone
  - `lg` (`16px`): primary cards (RP groups, OATH cards, Firmware panels), FAB (`56×56dp`, `16px` squircle)
  - `xl` (`28px`): M3 dialogs (`TouchPromptDialog`, `AddAccountDialog`, `ResetFido2Dialog`), bottom sheets
  - `full` (`9999px`): all buttons (Filled, Tonal, Outlined, Text), SegmentedButtons, chips, nav active pill (`56×32dp` rail / `64×32dp` bar)

### 3.4 Tonal Elevation & Motion

- **Elevation:** 0px drop shadows everywhere. Step up surface luminance/tone: Canvas `surface` → Cards `surfaceContainerLow` → Nav/AppBar `surfaceContainerDefault` → Dialogs/Menus `surfaceContainerHigh` → Chips/Tracks `surfaceContainerHighest`.
- **Motion:**
  - Enter: `220ms cubic-bezier(0.05, 0.7, 0.1, 1.0)` (M3 Emphasized Decelerate)
  - Exit: `150ms cubic-bezier(0.3, 0.0, 0.8, 0.15)` (M3 Emphasized Accelerate)
  - Only animate `transform` and `opacity` (and SVG `stroke-dashoffset` on the 30s TOTP ring).
  - `@media (prefers-reduced-motion: reduce)`: disable pulse rings, crossfades, and smooth ring sweeps (step ring discretely per second).

---

## 4. Responsive App Shell & Navigation (`AppShell.tsx`)

### 4.1 Breakpoints & Adaptive Chrome

| Viewport | Navigation Chrome | Content Layout |
|---|---|---|
| Desktop (`>= 900px`) | Fixed left **M3 Navigation Rail** (`88px` width, `surfaceContainerDefault`, `1px` right `outlineVariant`) | Top App Bar (`64px`) + centered `<main>` (`max-width: 960px`, `24px` padding) |
| Narrow (`< 900px`, tested at `768px`, `375px`, `320px`) | Fixed bottom **M3 Navigation Bar** (`80px` height + `env(safe-area-inset-bottom)`, `surfaceContainerDefault`, `1px` top `outlineVariant`) | Top App Bar (`56px`) + `<main>` (`16px` padding, `padding-bottom: 96px` clearance) |

- **Skip Link:** Visually hidden `<a href="#main-content">Skip to main content</a>` as the first focusable element in `<body>`, becoming a high-contrast pill button on `:focus-visible`.
- **Top App Bar:**
  - Left: VeriKey monogram SVG + `VeriKey` (`titleLarge`).
  - Right:
    1. **Connection / Session Status Chip** (pill, `>= 44px` touch height):
       - Disconnected (`surfaceContainerHighest` + USB icon): `"Connect VeriKey"` (triggers `navigator.usb.requestDevice`)
       - Connected & Session Locked (`tertiaryContainer` + Lock icon): `"Tap to Unlock"` (triggers `SESSION_UNLOCK 0x03`)
       - Connected & Unlocked (`primaryContainer` + Verified icon): `"VeriKey · Unlocked"` (opens quick popover with Firmware version, Lock Session now, Disconnect)
       - Dev-only `?mock=1` (`import.meta.env.DEV` strictly): `"Mock Device (DEV)"` badge — completely stripped from production bundles.
    2. **Theme Toggle IconButton** (`48×48dp`, `aria-label="Switch to dark theme"` / `"Switch to light theme"`).
    3. **Help / USB Troubleshooting IconButton** (`48×48dp`, opens Troubleshooting Drawer).

### 4.2 Four Primary Destinations

| # | Label | Route Hash / Tab | Icon (Outlined / Filled active) | Hardware Requirement |
|---:|---|---|---|---|
| 1 | **Passkeys** | `#passkeys` | `KeyOutlined` / `Key` | WebUSB + `SESSION_UNLOCK` + FIDO2 PIN |
| 2 | **2FA** | `#oath` | `PinOutlined` / `Pin` | WebUSB + `SESSION_UNLOCK` (+ optional OATH password) |
| 3 | **PIN & Reset** | `#pin-reset` | `ShieldOutlined` / `Shield` | WebUSB + `SESSION_UNLOCK` |
| 4 | **Firmware** | `#firmware` | `SystemUpdateAlt` / `SystemUpdateAlt` | WebUSB (Dual-OTA) OR WebSerial (Recovery) — release catalog readable even when disconnected/non-Chromium |

---

## 5. Destination Specifications

### 5.1 Passkeys (FIDO2) — `PasskeysView.tsx`

- **Locked / PIN Entry State (when FIDO2 PIN is set and `pinToken` not yet held):**
  - Centered M3 tonal card (`surfaceContainerLow`, `16px` radius, `max-width: 480px`).
  - Heading: `"Unlock Passkeys"`, body explaining PIN is held only in volatile memory and cleared after 5 minutes of inactivity.
  - Outlined password input (`type="password"`, `autoComplete="off"`, `spellCheck={false}`, show/hide eye toggle `48×48dp`), helper text showing remaining PIN retries (`"8 attempts remaining"` — switches to `error` color + warning icon at `<= 3` retries).
  - Primary pill CTA `"Unlock Passkeys"` (disabled while submitting, shows inline progress spinner).
  - If no FIDO2 PIN is set on the device: show an empty/info card guiding the user to **PIN & Reset** to set a PIN before managing discoverable credentials.
- **Unlocked State:**
  - **Capacity Bar Card (`surfaceContainerLow`):** Label `"Passkey Storage"` + tabular count (`12 / 64 slots used` or `remainingResidentCredentials`), M3 `LinearProgressIndicator` (`8px` height, `full` radius, `surfaceContainerHighest` track, `primary` fill; switches to `tertiary` >= 80%, `error` >= 95%).
  - **Search / Filter Input:** Outlined pill search bar filtering by RP ID (`github.com`) or username.
  - **RP-Grouped Credential List:** One `surfaceContainerLow` card (`16px` radius) per Relying Party (`rp.id`):
    - Group header: `40×40dp` circular monogram (`secondaryContainer`, first 2 letters of RP) + `rp.id` (`titleMedium`) + credential count badge (`labelMedium`).
    - Credential rows (`min-height: 56dp`, `1px` `outlineVariant` divider between rows): `user.displayName` (`bodyLarge`), `user.name` (`bodyMedium`, `onSurfaceVariant`), optional truncated `credentialId` (`monoMeta`), and trailing `DeleteOutline` IconButton (`48×48dp`, `aria-label="Delete passkey for <user> on <rp>"`).
  - **Empty State:** Key illustration SVG + `"No discoverable passkeys stored yet"` + concise explanation.
- **Delete Passkey Confirmation Dialog (`28px` radius, `surfaceContainerHigh`):**
  - Title: `"Delete passkey?"`
  - Body: Explicitly names `rp.id` and `user.name`, warns `"You will no longer be able to sign in to <rp.id> with this passkey unless you register a new one."`
  - Actions: Text button `"Cancel"` (initial focus) + Filled Error button (`error` / `onError`) `"Delete passkey"`.

### 5.2 2FA (OATH) — `OathView.tsx`

- **Top Status Strip:**
  - Shows OATH password lock status chip (`"Password protected"` / `"No OATH password"`) with quick link to **PIN & Reset**.
  - **Visibility / Idle Pause Banner (`tertiaryContainer`):** Shown whenever polling is paused due to tab hidden (`document.visibilityState === 'hidden'`) or 5-minute idle timeout: `"Live 2FA codes paused to protect your session."` + pill button `"Resume"`.
- **OATH Password Gate (if device requires `VALIDATE`):**
  - Inline M3 card (`autoComplete="off"`, show/hide toggle) prompting for OATH password before `CALCULATE ALL`.
- **Responsive Code Grid:** 1 column (`< 600px`), 2 columns (`600–899px`), 2–3 columns (`>= 900px`), `16px` gap.
- **TOTP / HOTP Account Card (`surfaceContainerLow`, `16px` radius):**
  - Header row: Issuer (`titleMedium`) + Account name (`bodyMedium`, `onSurfaceVariant`) + trailing `DeleteOutline` IconButton (`48×48dp`).
  - Code row:
    - **Standard TOTP:** `monoCode` grouped `3+3` (`482 910`) or `4+4` for 8-digit codes + **Circular 30s Countdown Ring** (`32×32dp`, `role="progressbar"` without `aria-live` to prevent screen-reader spam; shifts from `primary` to `error` at `<= 5s` remaining with subtle icon cue). Clicking the code or dedicated Copy button (`48×48dp`) copies digits to clipboard and triggers an `inverseSurface` Snackbar (`aria-live="polite"`, 3s auto-dismiss): `"Copied 2FA code for <issuer>"`.
    - **Touch-to-Reveal (`0x7C`):** Code displays `••• •••` + Tonal Pill Button (`tertiaryContainer`) `"Touch to reveal"` → dispatches `CALCULATE` and opens `TouchPromptDialog`.
    - **HOTP (`0x77`):** Displays last generated code (or `••• •••`) + Tonal Pill Button `"Next code"` (increments counter; opens `TouchPromptDialog` if touch-protected).
- **Floating Action Button (`+ Add Account`):**
  - Extended M3 FAB (`primaryContainer` / `onPrimaryContainer`, `16px` radius, `56dp` height) positioned bottom-right (`24px` inset desktop; `96px` bottom inset mobile to clear Navigation Bar).
- **Add Account Dialog (`28px` radius, `surfaceContainerHigh`):**
  - M3 `SegmentedButton` with 3 input modes: **URI (`otpauth://`)**, **QR Image/Camera**, **Manual**.
  - Fields (`autoComplete="off"` on Secret): Issuer, Account, Base32 Secret, Type (TOTP/HOTP), Algorithm (SHA1/SHA256/SHA512), Digits (6/8), Period (30s), `"Require physical touch"` M3 Switch.
  - Zeroizes parsed secret `Uint8Array` in `finally` immediately after APDU `PUT`.
- **Delete OATH Account Dialog:** Same M3 destructive pattern as Passkeys (`Cancel` default focus, `Delete account` in `error` fill).

### 5.3 PIN & Reset — `PinResetView.tsx`

Structured as two calm tonal cards (`FIDO2 PIN`, `OATH Password`) separated spatially (`32px` gap) from a clearly demarcated **Danger Zone** card (`errorContainer` header strip + `1px` `error` outline).

1. **FIDO2 PIN Card (`surfaceContainerLow`):**
   - Status row: `"PIN Set"` / `"PIN Not Set"` chip + tabular retry counter (`"8 of 8 retries left"`).
   - Actions: `"Set PIN"` (when unset) or `"Change PIN"` (when set) → opens M3 modal (`28px` radius) with `autoComplete="off"`, min 4 / max 63 UTF-8 bytes validation on blur, and inline error feedback.
2. **OATH Password Card (`surfaceContainerLow`):**
   - Status row: `"Protected"` / `"Unprotected"`.
   - Actions: `"Set Password"` / `"Change Password"` / `"Remove Password"` (confirm dialog).
3. **Danger Zone Card — Reset FIDO2:**
   - Explicit label: **"Reset FIDO2 (Clears PIN & Deletes All Passkeys)"**.
   - Body: Clearly states that OATH 2FA accounts are NOT affected by FIDO2 Reset, while all FIDO2 passkeys and the FIDO2 PIN are permanently erased.
   - **Two-Step Destructive Dialog (`28px` radius, `surfaceContainerHigh`, `errorContainer` top banner):**
     - **Step 1 (10-Second Boot Window Preparation):**
       - Numbered physical instructions: `1. Unplug VeriKey from USB.` → `2. Replug VeriKey now.` → `3. Within 10 seconds of plugging in, check the box below and click Continue.`
       - Checkbox: `"I understand this permanently deletes all FIDO2 passkeys and clears my FIDO2 PIN."`
       - Actions: `"Cancel"` (initial focus) + `"Continue to Touch Confirm"` (enabled only when checked).
     - **Step 2 (Dispatch `authenticatorReset 0x07`):**
       - Immediately transitions into `TouchPromptDialog` instructing `"Press and hold the VeriKey button now to confirm FIDO2 Factory Reset"`, with active `CANCEL (0x20)` button.
       - If the 10-second boot window expired (`CTAP2_ERR_NOT_ALLOWED`), display inline recovery message guiding the user to replug and retry Step 1.

### 5.4 Firmware — `FirmwareView.tsx`

- **Top Running Firmware Card (`surfaceContainerLow`):**
  - Displays connected device info from `OTA_INFO (0x30)`: Running Version (`monoMeta`, e.g., `v1.2.0`), Active Slot badge (`ota_0` or `ota_1`), Partition Size, and Signature Policy badge (`"Ed25519 Signed OTA Required"`).
  - When disconnected, shows `"Connect VeriKey to inspect running firmware, or use Recovery Flash below."`
- **Mode Switcher (M3 `SegmentedButton`, `full` pill, `48dp` height):**
  1. **In-App Update (WebUSB Dual-OTA)** — default when connected over WebUSB. Preserves `canokey_lfs` (all Passkeys & 2FA accounts) across `ota_0 ↔ ota_1`.
  2. **Initial / Recovery Flash (WebSerial `esptool-js`)** — for blank boards, bootloop recovery, or upgrading pre-WebUSB firmware (`bcdDevice < 0x0101`).
- **Release Picker (Same-Origin `./firmware/manifest.json`):**
  - Lists official releases with version (`monoMeta`), date, SHA-256 prefix, and release notes link.
  - Even on non-Chromium browsers, provides direct download links for `.bin` and `.sig` files.
- **Path A — WebUSB Dual-OTA Panel:**
  - Release selector OR **Custom `.bin` + `.sig` Dropzone** (`12px` radius, dashed `outline` border, keyboard-accessible `<input type="file">`). Validates `esp_app_desc_t` magic `0xABCD5432` at offset `0x20` and size `<= part_size` before enabling `"Install Update"`.
  - Clicking `"Install Update"` sends `OTA_BEGIN (0x31)` → triggers `TouchPromptDialog` (`"Touch VeriKey to authorize firmware update"`).
  - **Active Transfer State:** M3 `LinearProgressIndicator` (determinate `%`, `role="progressbar"`), tabular bytes transferred & chunk index (`chunk 42 / 310`), and Outlined Error button `"Abort Update"` (dispatches `OTA_ABORT 0x35`).
  - **Post-Commit Reboot State:** Indeterminate progress + `"VeriKey is rebooting into new slot… waiting for USB reconnect (up to 15s)"` → verifies new version/slot via `OTA_INFO` and shows success card.
- **Path B — WebSerial Recovery Flash Panel (`esptool-js`):**
  - **Default Mode (NVS-Preserving Discrete Recovery — Recommended):**
    - Clearly lists the 4 discrete segments in a `monoMeta` pill row: `0x0 bootloader` · `0x10000 partition-table` · `0x18000 ota_data_initial` · `0x20000 app`, with green/teal note: `"Skips 0x11000–0x17FFF (nvs / canokey_lfs) — preserves saved Passkeys & 2FA accounts."`
    - Also supports **Custom App `.bin` (`0x20000` + `0x18000` `otadata` reset)** with `0xABCD5432` magic check.
    - Stepper instructions for entering ESP32-S3 ROM Bootloader (Hold BOOT, tap RESET, release BOOT) + `"Connect Serial Port & Flash"` primary pill CTA.
  - **Advanced Danger Dialog — "Factory Wipe & Flash (Merged `0x0`)" (`errorContainer` top banner):**
    - Triggered via a compact `"Advanced: Factory Wipe & Flash (Merged 0x0)"` button inside the Recovery card action row (matching the FIDO2 Reset dialog pattern).
    - Explicitly warns: `"Flashing a merged 0x0 image overwrites nvs and canokey_lfs, permanently erasing all Passkeys, PINs, and 2FA accounts."`
    - Requires typing `WIPE` in a confirmation input before unlocking `"Factory Wipe & Flash"`, with `"Cancel"` receiving initial focus.
  - **Flash Progress & Cleanup:** Live progress bar + collapsible monospace log drawer; guarantees `port.close()` in `finally` on completion, error, or cancel.

---

## 6. Hardware-State UX Components

| State / Component | Trigger | M3 Presentation & Behavior |
|---|---|---|
| **Non-Chromium Banner** | `!('usb' in navigator) && !('serial' in navigator)` | Persistent top `tertiaryContainer` banner (`role="status"`): `"VeriKey Web Manager requires WebUSB/WebSerial (Chrome, Edge, or Brave). You can still browse docs and download firmware below."` |
| **Disconnected Onboarding** | No paired/open WebUSB device on Passkeys / 2FA / PIN views | Clean centered M3 card (`surfaceContainerLow`): SVG device illustration, 3-step guide (Plug in → Click Connect → Confirm on VeriKey), primary `"Connect VeriKey"` pill CTA, secondary `"USB Troubleshooting"` button, and direct link to Firmware Recovery Flash. |
| **Session Locked (`SESSION_UNLOCK`)** | `STAT === 0x03 (SESSION_LOCKED)` | Inline `tertiaryContainer` card + Top Bar chip: `"Physical confirmation required to unlock management session"` + `"Unlock on VeriKey"` CTA → dispatches `SESSION_UNLOCK (0x03)` and opens `TouchPromptDialog`. |
| **`TouchPromptDialog.tsx`** | `STAT === 0x02 (UP_NEEDED)` | Modal (`28px` radius, `surfaceContainerHigh`, `disableEscapeKeyDown={false}` intercepted to send `CANCEL`, **backdrop click disabled**). Pulsing `tertiary` ring around VeriKey button SVG (static when `prefers-reduced-motion: reduce`), `aria-live="assertive"` prompt naming the exact operation (e.g., `"Touch VeriKey button to unlock session"` / `"Touch VeriKey button to authorize OTA v1.2.0"`), and Outlined `"Cancel"` button that dispatches `CANCEL (0x20)` and waits for `STAT === IDLE` before closing. |
| **5-Min Idle Auto-Lock** | 5 min without user interaction | Clears in-memory `pinToken` & OATH password, pauses TOTP polling, locks SPA session state, and displays `inverseSurface` Snackbar (`aria-live="polite"`): `"Session locked after 5 minutes of inactivity."` |
| **USB Troubleshooting Drawer** | Help button or USB error recovery link | Right-side M3 Modal Drawer (`surfaceContainerHigh`, `360px` max width): (1) Windows driverless WinUSB (`bcdDevice 0x0101` — if upgrading older firmware, use WebSerial Recovery once), (2) Linux `udev` rule copy snippet (`idVendor=20a0`, `idProduct=42d4`), (3) Close competing apps (`pcscd`, Yubico Authenticator, serial monitors), (4) ESP32-S3 BOOT+RESET bootloader entry. |
| **Hardware Error Recovery Matrix** | Any transport/protocol error | Never raw hex alone: maps `CTAP2_ERR_PIN_INVALID`, `CTAP2_ERR_PIN_BLOCKED`, `CTAP2_ERR_NOT_ALLOWED` (10s reset window), `0x6982` (OATH auth required), `BUSY` (transport lease held by HID/CCID), `AUTH_REQUIRED` (unsigned OTA rejected), and `NotFoundError`/`SecurityError` (WebUSB picker/udev) to plain-English cause + single-click recovery action. |
