# Design Guidelines (Hardware UI & Web Manager)

On `main` (synced with `thesis`), VeriKey uses a **minimal headless USB-C hardware interface** (onboard `GPIO0` `BOOT` Fresh-Edge UP button + onboard status LED, no exterior OLED or 4-button keypad) paired with the browser-based Web Manager. Inherited `0.92"` OLED rules are preserved below for `full-hardware` profile compatibility and the `v2` multifunction roadmap.

## 1. Hardware Interface (Headless USB-C & Inherited `0.92"` OLED Baseline)

Executable owners: [`../components/verikey_ui/include/verikey_ui.h`](../components/verikey_ui/include/verikey_ui.h), [`../components/verikey_ui/oled_ssd1306.c`](../components/verikey_ui/oled_ssd1306.c), [`../components/verikey_ui/input_buttons.c`](../components/verikey_ui/input_buttons.c), and [`../main/Kconfig.projbuild`](../main/Kconfig.projbuild).

### Physical & Electrical Constraints

- **Primary Baseline Mode (`CONFIG_VERIKEY_HEADLESS_DEVKIT=y`):** Runs without an exterior OLED or 4 external tactile buttons. Uses onboard `BOOT` (`GPIO0`) exclusively as `BTN_OK` for Fresh-Edge User Presence, optional onboard LED (`CONFIG_VERIKEY_HEADLESS_LED_GPIO`) to signal `UP_NEEDED` / `"CRYPTO FAULT"`, and logs prompt state to `UART0`.
- **Inherited Isolated Exterior Bus (`I2C_NUM_0`, `full-hardware` / `v2` only):** When `CONFIG_VERIKEY_HEADLESS_DEVKIT=n`, the `0.92"` `128x32` SSD1306 OLED (`0x3C`, `400 kHz` on `GPIO8/9`) runs on a dedicated I2C controller with bounded `50 ms` transaction timeouts and degrades gracefully to `UART0` logs without blocking cryptographic signing or `I2C_NUM_1`.
- **Three-Line High-Contrast Layout (`128x32`):** Because vertical height defaults to 32 pixels (`CONFIG_VERIKEY_OLED_HEIGHT=32`, configurable to `64` or `CONFIG_VERIKEY_OLED_X_OFFSET=2` for SH1106 panels), on-device prompts are strictly constrained to three concise lines via `verikey_oled_show_3lines()`:
  1. **Line 0 (Header / Status):** Active transport or battery/USB state (`"USB Connected"`, `"Ready"`, or action title).
  2. **Line 1 (Operation Context):** Specific applet/RP or action detail (`"FIDO2 Confirm"`, `"WebUSB Unlock"`, `"OTA Update"`).
  3. **Line 2 (Explicit Physical Instruction):** Actionable button affordance (`"Press OK / BOOT"` or `"OK:Yes  BACK:No"`).
- **Fresh-Edge User Presence (Anti-Tape/Pre-Hold Invariant):** `verikey_ui_prompt_confirm()` ignores any button held down *before* the prompt opened. It waits for a clean release followed by a new debounced press edge (`30–50 ms`) within `CONFIG_VERIKEY_UP_TIMEOUT_MS` (`25000 ms` default), while continuously polling the caller's keepalive/cancel callback (`CTAPHID_KEEPALIVE` / `CTAPHID_CANCEL` or WebUSB `CANCEL 0x20`).

## 2. Web Manager Design System (Material 3 / MD3) & Brand Identity

Executable owners: [`./design/verikey-web-manager-m3-spec.md`](./design/verikey-web-manager-m3-spec.md) (complete Material 3 design specification), [`./design/brand/brand-spec.md`](./design/brand/brand-spec.md) (Keystone Monogram brand identity, lockups, banners, and [`./design/brand/brand-board.html`](./design/brand/brand-board.html)), and [`../web/src/theme/m3-theme.ts`](../web/src/theme/m3-theme.ts) (MUI v7 CSS-variable theme implementation).

### Core Design Decisions & Rationale

- **Tonal Surface Hierarchy Over Drop Shadows:** Enforces `shadows: Array(25).fill('none')` globally. Visual elevation is expressed exclusively through the five Material 3 surface container steps (`surfaceContainerLowest` through `surfaceContainerHighest`) paired with `1px` `outlineVariant` borders, avoiding visual clutter in dense security telemetry views.
- **Semantic Color Reservation:**
  - **Primary (`#006874` light / `#82D3E0` dark — Security Teal):** Normal navigation, connected/unlocked badges, and non-destructive primary actions.
  - **Tertiary (`#7C5800` light / `#F6BE48` dark — Amber-Bronze):** Reserved exclusively for **physical hardware attention** — `SESSION_UNLOCK` (`0x03`), `TouchPromptDialog` (`STAT === 0x02 UP_NEEDED`), Touch-to-Reveal OATH (`0x7C`), and idle-paused session banners. Never use `tertiary` for decorative accents.
  - **Error (`#BA1A1A` light / `#FFB4AB` dark):** Destructive actions (Passkey/OATH deletion, two-step FIDO2 Factory Reset, WebSerial merged `0x0` Factory Wipe, low PIN retries `<= 3`, and TOTP countdown `<= 5s`).
- **Tabular Monospace Telemetry:** All cryptographic and hardware identifiers — 6/8-digit TOTP codes (`monoCode`), firmware versions, flash hex offsets (`0x0`, `0x10000`, `0x18000`, `0x20000`), `VID:PID` (`0x20A0:0x42D4`), and SHA-256 digests (`monoMeta`) — enforce `font-variant-numeric: tabular-nums` (`"tnum" 1, "zero" 1`) so countdown ticks and transfer progress never shift horizontal layout.
- **Self-Hosted Zero-CDN Typography:** Under `default-src 'self'; connect-src 'self'`, external font or icon CDNs are forbidden. All fonts and SVG icons are bundled locally or resolve immediately to system UI/monospace stacks (`font-display: swap`).

### Hardware-State UX & Accessibility Invariants

- **Non-Dismissible Physical Touch Modal ([`../web/src/components/TouchPromptDialog.tsx`](../web/src/components/TouchPromptDialog.tsx)):** When the device enters `UP_NEEDED` (`0x02`), backdrop clicks are disabled so users cannot accidentally hide an active hardware wait while `CPU1` is blocked. Pressing `Escape` or clicking `"Cancel"` explicitly dispatches WebUSB `CANCEL (0x20)` and waits for `STAT === IDLE` before closing.
- **Two-Tier Destructive Guards:**
  - **FIDO2 Factory Reset ([`../web/src/views/PinResetView.tsx`](../web/src/views/PinResetView.tsx)):** Guides the user through the mandatory 10-second USB boot window (unplug, replug, acknowledgment checkbox) before dispatching `authenticatorReset (0x07)` and clearly states that OATH 2FA accounts are unaffected.
  - **WebSerial Flash Recovery ([`../web/src/views/FirmwareView.tsx`](../web/src/views/FirmwareView.tsx)):** Defaults to NVS-preserving discrete 4-segment flashing (`0x0`, `0x10000`, `0x18000`, `0x20000`). The destructive merged `0x0` factory-wipe image is isolated inside a Recovery card dialog requiring typed `WIPE` confirmation.
- **WCAG 2.2 AA & Reduced Motion:** All token pairs in [`./design/verikey-web-manager-m3-spec.md`](./design/verikey-web-manager-m3-spec.md) meet `>= 4.5:1` text contrast, interactive touch targets meet `>= 48x48dp` (`>= 44px` status chip), the circular 30-second TOTP countdown ring omits `aria-live` to prevent screen-reader spam, and `@media (prefers-reduced-motion: reduce)` disables pulsing touch rings.
