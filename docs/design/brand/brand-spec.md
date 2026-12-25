# VeriKey Brand Identity Specification — Keystone Monogram v2.0

**Version:** 2.0 (Unified Multi-MCU & Modular Hardware Platform)  
**Status:** Approved Project Brand  
**Concept:** *"One Cryptographic Keystone, Two Silicon Foundations, Modular Hardware Capabilities."*  
**Interactive Board:** [`./brand-board.html`](./brand-board.html)  
**Token Sources:** [`./tokens/tokens.json`](./tokens/tokens.json) · [`./tokens/tokens.css`](./tokens/tokens.css) · [`../verikey-web-manager-m3-spec.md`](../verikey-web-manager-m3-spec.md) (executable source of truth: [`../../../web/src/theme/m3-theme.ts`](../../../web/src/theme/m3-theme.ts))

---

## 1. Logo System — Keystone Monogram v2.0

The **Keystone Monogram v2.0** evolves the `64×64` chamfered silicon-keystone silhouette (`45°`, `14×14` corner cuts at top-right and bottom-left) for VeriKey's unified multi-MCU architecture:

- **Dual-Silicon / TrustZone Split Datum Bar:** Two precision-calibrated micro bars (`2×(10×3)` units separated by a `4`-unit centerline isolation gap at `x = 32`, scaling cleanly to an exact `1px` gap at `16×16px`) representing both **Dual-MCU unity** (`STM32U585` + `ESP32-S3` sharing one pure-C cryptographic core) and **Secure / Non-Secure hardware isolation** (Arm TrustZone `S`/`NS` boundary & Hardware Root-of-Trust).
- **Keystone Geometric V:** Optically centered, bold geometric **V** anchored below the split datum bar, maintaining crisp silhouettes down to `16×16px` browser favicons and `1-bit` monochrome `128×32` `SSD1306/SH1106` OLED boot splashes.

### Logo & Lockup Inventory

| Asset | File | Surface / Usage |
|---|---|---|
| Primary Light Mark | [`logos/verikey-mark-light.svg`](./logos/verikey-mark-light.svg) | Light canvases (`#006874` fill, `#FFFFFF` glyph) |
| Primary Dark Mark | [`logos/verikey-mark-dark.svg`](./logos/verikey-mark-dark.svg) | Dark canvases (`#82D3E0` fill, `#00363D` glyph) |
| Monochrome Print Mark | [`logos/verikey-mark-mono.svg`](./logos/verikey-mark-mono.svg) | Print, single-ink datasheets (`#171D1E` / `#FFFFFF`) |
| 1-bit OLED / Laser Mark | [`logos/verikey-mark-oled.svg`](./logos/verikey-mark-oled.svg) | Optional `0.92"` `128×32` OLED, laser-etched casing |
| Horizontal Lockups | [`logos/verikey-lockup-horizontal-light.svg`](./logos/verikey-lockup-horizontal-light.svg), [`logos/verikey-lockup-horizontal-dark.svg`](./logos/verikey-lockup-horizontal-dark.svg) | Docs headers, press kits, web hero |
| Multi-MCU Telemetry Lockups | [`logos/verikey-lockup-telemetry-dark.svg`](./logos/verikey-lockup-telemetry-dark.svg), [`logos/verikey-lockup-telemetry-light.svg`](./logos/verikey-lockup-telemetry-light.svg) | Hardware spec sheets (`MULTI-MCU // 0x20A0:0x42D4`) |
| Stacked Lockup | [`logos/verikey-lockup-stacked-dark.svg`](./logos/verikey-lockup-stacked-dark.svg) | Square avatars, packaging, stickers (`MULTI-MCU SECURITY KEY`) |
| Construction Grid | [`logos/verikey-construction-grid.svg`](./logos/verikey-construction-grid.svg) | Clear-space, split datum & chamfer geometry reference |

### Usage Rules

- **Clear space:** Maintain `x = 0.25H` unobstructed margin around all four edges of the mark.
- **Minimum size:** `16×16px` (browser favicon), `28×28px` (Web Manager Top App Bar).
- **Do not:** Add drop shadows, gradients, rounded-pill distortions, single-MCU text lock-in inside the primary mark, or Amber-Bronze fills inside the monogram.

---

## 2. Modular Target & Capability Badge System

Because VeriKey spans two silicon families (`STM32U585` + `ESP32-S3`) and hybrid compile-time / boot-probed optional hardware modules, platform capabilities are communicated via a standardized tonal badge family in [`badges/`](./badges/):

| Badge | File | Semantic Role |
|---|---|---|
| `STM32U585 · TF-M HW RoT` | [`badges/badge-target-stm32u585-tfm.svg`](./badges/badge-target-stm32u585-tfm.svg) | Primary Security Teal container — flagship Hardware Root-of-Trust target (`Zephyr` + `TF-M` + `MCUboot BL2`) |
| `ESP32-S3 · ESP-IDF 6.1` | [`badges/badge-target-esp32s3.svg`](./badges/badge-target-esp32s3.svg) | Neutral tonal surface — shipped `ESP-IDF v6.1.1` + TinyUSB baseline |
| `NFC · PN7160 NCI 2.0` | [`badges/badge-module-nfc-pn7160.svg`](./badges/badge-module-nfc-pn7160.svg) | Security Teal outline + RF arc motif — optional `PN7160A1HN` I²C contactless module |
| `OLED 128×32 + NAV` | [`badges/badge-module-oled-nav.svg`](./badges/badge-module-oled-nav.svg) | Tonal surface + bezel glyph — boot-probed optional `0.92"` OLED & OLED-coupled navigation keypad |
| `SE SEAM · OPTIGA TRUST M` | [`badges/badge-module-trustm-seam.svg`](./badges/badge-module-trustm-seam.svg) | Dashed outline — preserved optional Secure Element seam on `ESP32-S3` (`VKSE050` envelope) |
| `FRESH-EDGE BTN_OK UP` | [`badges/badge-up-fresh-edge.svg`](./badges/badge-up-fresh-edge.svg) | Reserved Amber-Bronze — mandatory physical User Presence across headless & full profiles |
| `WEBDFU · NON-TRUSTZONE QUICK-START` | [`badges/badge-recovery-nontfm-quickstart.svg`](./badges/badge-recovery-nontfm-quickstart.svg) | Reserved Amber-Bronze advisory — required badge whenever exposing `TZEN=0` WebDFU recovery binaries |

---

## 3. Color System & Semantic Guardrails

All roles inherit verbatim from [`../verikey-web-manager-m3-spec.md`](../verikey-web-manager-m3-spec.md) (`0px` drop shadows, tonal surface hierarchy) and meet **WCAG 2.2 AA (`≥ 4.5:1`)**:

| Role | Light | Dark | Rule |
|---|---|---|---|
| **Primary (Security Teal)** | `#006874` | `#82D3E0` | Brand mark, primary CTAs, `STM32U585` TF-M Hardware RoT badges, NFC capability accents, connected/unlocked states, focus rings |
| **Secondary (Slate Teal)** | `#4A6267` | `#B1CBD0` | Secondary metadata, `ESP32-S3` baseline chips, inactive nav icons, RP monograms |
| **Tertiary (Amber-Bronze)** | `#7C5800` | `#F6BE48` | **Reserved exclusively** for physical hardware attention (`BTN_OK` Fresh-Edge UP, `UP_NEEDED`, Touch-to-Reveal OATH) and *"Non-TrustZone / Quick-Start (no HUK/TF-M)"* WebDFU advisories |
| **Error (Destructive)** | `#BA1A1A` | `#FFB4AB` | Factory reset, merged `0x0` wipe, cross-MCU / cross-preset OTA mismatch rejections, PIN retries `≤ 3`, TOTP `≤ 5s` |
| **Surface Canvas** | `#F5FAFB` | `#0E1415` | Express elevation solely via the 5 tonal surface containers + `1px` `outlineVariant` borders |

---

## 4. Typography & Hardware Telemetry

- **UI & Wordmark:** `'Inter Variable', 'Inter', 'Roboto', system-ui, -apple-system, sans-serif` (self-hosted, zero-CDN under `default-src 'self'`).
- **Hardware & Crypto Telemetry:** `'JetBrains Mono Variable', 'JetBrains Mono', ui-monospace, SFMono-Regular, Menlo, monospace` with `font-variant-numeric: tabular-nums` (`"tnum" 1, "zero" 1`) for TOTP codes, USB `VID:PID` (`0x20A0:0x42D4`), 76-byte `OTA_INFO` v2 feature masks, `ESP32-S3` flash offsets (`0x0`, `0x10000`, `0x18000`, `0x20000`), and `STM32U585` flash addresses (`0x08000000`).

---

## 5. Voice, Naming & Multi-MCU Messaging Rules

- **Product Framing:** Refer to VeriKey as a **Unified Multi-MCU Hardware Security Key** (not an ESP32-only device) paired with a **zero-install Web Manager**.
- **Target Clarity:** Always distinguish **STM32U585 (`Zephyr + TF-M` Hardware RoT)** and **ESP32-S3 (`ESP-IDF v6.1.1`)** explicitly in firmware, recovery, and hardware tables; never imply TrustZone/HUK exists on `ESP32-S3` or `TZEN=0` recovery builds.
- **Hybrid Modules:** Describe OLED, Nav Buttons, PN7160 NFC, and OPTIGA Trust M accurately as **hybrid optional modules** while emphasizing that physical `BTN_OK` Fresh-Edge User Presence is always mandatory (including headless builds).
- **WebDFU Security Disclosure:** Whenever referencing `stm32u585-<preset>-recovery-nontfm.bin`, include the explicit badge copy: **"Non-TrustZone / Quick-Start (no HUK/TF-M)"**.

---

## 6. Campaign Banners & Web/Wiki Assets

- **GitHub OpenGraph (`1280×640`):** [`banners/banner-github-og-1280x640.svg`](./banners/banner-github-og-1280x640.svg) / [`.png`](./banners/banner-github-og-1280x640.png) (synced to `web/public/og-image.png`)
- **README Headers (`1280×360`):** [`banners/banner-readme-dark-1280x360.svg`](./banners/banner-readme-dark-1280x360.svg) & [`banners/banner-readme-light-1280x360.svg`](./banners/banner-readme-light-1280x360.svg) (+ `.png` exports)
- **Launch Hero (`1920×1080`):** [`banners/banner-launch-hero-1920x1080.svg`](./banners/banner-launch-hero-1920x1080.svg) / [`.png`](./banners/banner-launch-hero-1920x1080.png)
- **Web App Icons & Metadata:** `web/public/favicon.svg` (adaptive light/dark), `web/public/apple-touch-icon.png` (`180×180`), `web/public/icon-192.png`, `web/public/icon-512.png`, `web/public/manifest.webmanifest`, `web/index.html`, and `wiki/.vitepress/config.mts`.
