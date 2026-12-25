# Design Guidelines (Hardware UI & Web Manager)

VeriKey spans two user interfaces across both supported MCU targets (`ESP32-S3` and `STM32U585`): a hybrid on-device hardware interface (mandatory physical `BTN_OK` Fresh-Edge UP + optional `0.92"` monochrome OLED and 3 navigation buttons) and a capability-aware browser Web Manager.

## 1. Hardware Interface (Hybrid Headless `BTN_OK` & Optional `0.92"` OLED / Nav Buttons)

Executable owners: [`../firmware/core/include/vk_config.h`](../firmware/core/include/vk_config.h), [`../components/verikey_ui/include/verikey_ui.h`](../components/verikey_ui/include/verikey_ui.h), [`../components/verikey_ui/oled_ssd1306.c`](../components/verikey_ui/oled_ssd1306.c), [`../components/verikey_ui/input_buttons.c`](../components/verikey_ui/input_buttons.c), and [`../main/Kconfig.projbuild`](../main/Kconfig.projbuild).

### Physical & Electrical Constraints

- **Headless / Minimal Mode (`VK_CFG_OLED=0` or `CONFIG_VERIKEY_HEADLESS_DEVKIT=y`):** Runs without an exterior OLED or navigation keypad (`UP/DOWN/BACK`). Uses the onboard `BOOT` / `KEY` button exclusively as `BTN_OK` for Fresh-Edge User Presence, optional status LED to signal `UP_NEEDED` / `"CRYPTO FAULT"`, and logs prompt state to UART.
- **Isolated Exterior OLED Bus & Boot-Probe Graceful Fallback (`VK_CFG_OLED=1`):** The `0.92"` `128x32` SSD1306/SH1106 OLED (`0x3C`, `400 kHz` on dedicated `I2C_NUM_0` `GPIO8/9` for `ESP32-S3`, or dedicated `i2c1` for `STM32U585` separate from `PN7160` `i2c2`) uses bounded `50 ms` I²C transaction timeouts. If the ribbon cable is disconnected or NACKs at boot, firmware atomically clears `VK_FEAT_OLED` in `detected_features` and degrades gracefully to UART logs without blocking cryptographic signing, USB, NFC, or Secure Element buses.
- **Navigation Keypad Coupling:** `VK_CFG_NAV_BUTTONS=1` (`BTN_UP`, `BTN_DOWN`, `BTN_BACK`) strictly requires `VK_CFG_OLED=1` (enforced at compile time via `#error`) so headless builds never expose blind menu navigation.
- **Three-Line High-Contrast Layout (`128x32`):** Because vertical height defaults to 32 pixels (`CONFIG_VERIKEY_OLED_HEIGHT=32`, configurable to `64` or `CONFIG_VERIKEY_OLED_X_OFFSET=2` for SH1106 panels), on-device prompts are strictly constrained to three concise lines via `verikey_oled_show_3lines()`:
  1. **Line 0 (Header / Status):** Active transport or battery/USB state (`"USB Connected"`, `"Ready"`, `"NFC Active"`, or action title).
  2. **Line 1 (Operation Context):** Specific applet/RP or action detail (`"FIDO2 Confirm"`, `"WebUSB Unlock"`, `"NFC Confirm"`, `"OTA Update"`).
  3. **Line 2 (Explicit Physical Instruction):** Actionable button affordance (`"Press OK / BOOT"` or `"OK:Yes  BACK:No"`).
- **Fresh-Edge User Presence (Anti-Tape/Pre-Hold Invariant):** `verikey_ui_prompt_confirm()` ignores any button held down *before* the prompt opened. It waits for a clean release followed by a new debounced press edge (`30–50 ms`) within `CONFIG_VERIKEY_UP_TIMEOUT_MS` (`25000 ms` default), while continuously polling the caller's keepalive/cancel callback (`CTAPHID_KEEPALIVE` / `CTAPHID_CANCEL`, WebUSB `CANCEL 0x20`, or NFC `S(WTX)` / RF field loss).

## 2. Web Manager Design System (Material 3 / MD3) & Brand Identity

Executable owners: [`./design/verikey-web-manager-m3-spec.md`](./design/verikey-web-manager-m3-spec.md) (complete Material 3 design specification), [`./design/brand/brand-spec.md`](./design/brand/brand-spec.md) (Keystone Monogram v2.0 brand identity, modular target/capability/advisory badges in [`./design/brand/badges/`](./design/brand/badges/), lockups, banners, and [`./design/brand/brand-board.html`](./design/brand/brand-board.html)), and [`../web/src/theme/m3-theme.ts`](../web/src/theme/m3-theme.ts) (MUI v7 CSS-variable theme implementation).

### Core Design Decisions & Rationale

- **Brand Identity v2.0 (Keystone Monogram v2.0):** Pairs the `64×64` chamfered keystone mark and its **Dual-Silicon / TrustZone Split Datum Bar** (representing `STM32U585` + `ESP32-S3` unity and Arm TrustZone `S`/`NS` hardware isolation) with the modular SVG badge kit in [`./design/brand/badges/`](./design/brand/badges/) (`STM32U585 · TF-M HW RoT`, `ESP32-S3 · ESP-IDF 6.1`, `NFC · PN7160 NCI 2.0`, `OLED 128×32 + NAV`, `SE SEAM · OPTIGA TRUST M`, `FRESH-EDGE BTN_OK UP`, and `WEBDFU · NON-TRUSTZONE QUICK-START`).
- **Tonal Surface Hierarchy Over Drop Shadows:** Enforces `shadows: Array(25).fill('none')` globally. Visual elevation is expressed exclusively through the five Material 3 surface container steps (`surfaceContainerLowest` through `surfaceContainerHighest`) paired with `1px` `outlineVariant` borders, avoiding visual clutter in dense security telemetry views.
- **Semantic Color Reservation:**
  - **Primary (`#006874` light / `#82D3E0` dark — Security Teal):** Normal navigation, `STM32U585` TF-M Hardware RoT badges, NFC capability accents, connected/unlocked badges, and non-destructive primary actions.
  - **Tertiary (`#7C5800` light / `#F6BE48` dark — Amber-Bronze):** Reserved exclusively for **physical hardware attention** (`SESSION_UNLOCK` `0x03`, `TouchPromptDialog` `STAT === 0x02 UP_NEEDED`, Touch-to-Reveal OATH `0x7C`, `FRESH-EDGE BTN_OK UP`, idle-paused session banners) and **"Non-TrustZone / Quick-Start (no HUK/TF-M)"** WebDFU advisories. Never use `tertiary` for decorative accents.
  - **Error (`#BA1A1A` light / `#FFB4AB` dark):** Destructive actions (Passkey/OATH deletion, two-step FIDO2 Factory Reset, WebSerial merged `0x0` Factory Wipe), cross-MCU / cross-preset OTA mismatch rejections, low PIN retries `<= 3`, and TOTP countdown `<= 5s`.
- **Tabular Monospace Telemetry:** All cryptographic and hardware identifiers — 6/8-digit TOTP codes (`monoCode`), firmware versions, flash hex offsets (`0x0`, `0x10000`, `0x18000`, `0x20000`, `0x08000000`), `VID:PID` (`0x20A0:0x42D4`), and SHA-256 digests (`monoMeta`) — enforce `font-variant-numeric: tabular-nums` (`"tnum" 1, "zero" 1`) so countdown ticks and transfer progress never shift horizontal layout.
- **Self-Hosted Zero-CDN Typography:** Under `default-src 'self'; connect-src 'self'`, external font or icon CDNs are forbidden. All fonts and SVG icons are bundled locally or resolve immediately to system UI/monospace stacks (`font-display: swap`).

### Hardware-State UX & Accessibility Invariants

- **Non-Dismissible Physical Touch Modal ([`../web/src/components/TouchPromptDialog.tsx`](../web/src/components/TouchPromptDialog.tsx)):** When the device enters `UP_NEEDED` (`0x02`), backdrop clicks are disabled so users cannot accidentally hide an active hardware wait while firmware is blocked. Pressing `Escape` or clicking `"Cancel"` explicitly dispatches WebUSB `CANCEL (0x20)` and waits for `STAT === IDLE` before closing.
- **Capability-Driven UI & Verified Dual-Target Recovery ([`../web/src/views/FirmwareView.tsx`](../web/src/views/FirmwareView.tsx)):**
  - **FIDO2 Factory Reset ([`../web/src/views/PinResetView.tsx`](../web/src/views/PinResetView.tsx)):** Guides the user through the mandatory 10-second USB boot window (unplug, replug, acknowledgment checkbox) before dispatching `authenticatorReset (0x07)` and clearly states that OATH 2FA accounts are unaffected.
  - **Multi-MCU OTA & Recovery Guard:** Filters release artifacts by `mcu_id` and `board_preset` from 76-byte `OTA_INFO (0x30)` v2, verifies SHA-256 + Ed25519 signatures before flashing, defaults `ESP32-S3` WebSerial recovery to NVS-preserving discrete 4-segment flashing (`0x0`, `0x10000`, `0x18000`, `0x20000`) with merged `0x0` factory wipe isolated behind a typed `WIPE` confirmation, and provides `STM32U585` one-click **WebDFU** recovery (`TZEN=0`, explicitly badged *"Non-TrustZone / Quick-Start (no HUK/TF-M)"*) alongside SWD `.hex` TF-M provisioning instructions.
- **WCAG 2.2 AA & Reduced Motion:** All token pairs in [`./design/verikey-web-manager-m3-spec.md`](./design/verikey-web-manager-m3-spec.md) meet `>= 4.5:1` text contrast, interactive touch targets meet `>= 48x48dp` (`>= 44px` status chip), the circular 30-second TOTP countdown ring omits `aria-live` to prevent screen-reader spam, and `@media (prefers-reduced-motion: reduce)` disables pulsing touch rings.
