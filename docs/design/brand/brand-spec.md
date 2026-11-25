# VeriKey Brand Identity Specification — Keystone Monogram

**Version:** 1.0  
**Status:** Approved Project Brand  
**Interactive Board:** [`./brand-board.html`](./brand-board.html)  
**Token Sources:** [`./tokens/tokens.json`](./tokens/tokens.json) · [`./tokens/tokens.css`](./tokens/tokens.css) · [`../verikey-web-manager-m3-spec.md`](../verikey-web-manager-m3-spec.md) (executable source of truth: [`../../../web/src/theme/m3-theme.ts`](../../../web/src/theme/m3-theme.ts))

---

## 1. Logo System — Keystone Monogram

The **Keystone Monogram** pairs a `64×64` chamfered architectural enclosure (`45°`, `14×14` unit corner cuts at top-right and bottom-left) with an optically centered geometric **V** and an institutional top alignment bar.

### Asset Inventory

| Asset | File | Surface / Usage |
|---|---|---|
| Primary Light Mark | [`logos/verikey-mark-light.svg`](./logos/verikey-mark-light.svg) | Light canvases (`#006874` fill, `#FFFFFF` glyph) |
| Primary Dark Mark | [`logos/verikey-mark-dark.svg`](./logos/verikey-mark-dark.svg) | Dark canvases (`#82D3E0` fill, `#00363D` glyph) |
| Monochrome Print Mark | [`logos/verikey-mark-mono.svg`](./logos/verikey-mark-mono.svg) | Print, single-ink datasheets (`#171D1E` / `#FFFFFF`) |
| 1-bit OLED / Laser Mark | [`logos/verikey-mark-oled.svg`](./logos/verikey-mark-oled.svg) | `0.92"` `128×32` `SSD1306` OLED, laser-etched casing |
| Horizontal Lockups | [`logos/verikey-lockup-horizontal-light.svg`](./logos/verikey-lockup-horizontal-light.svg), [`logos/verikey-lockup-horizontal-dark.svg`](./logos/verikey-lockup-horizontal-dark.svg) | Docs headers, press kits, web hero |
| Telemetry Lockup | [`logos/verikey-lockup-telemetry-dark.svg`](./logos/verikey-lockup-telemetry-dark.svg) | Hardware spec sheets (`ESP32-S3 // 0x20A0:0x42D4`) |
| Stacked Lockup | [`logos/verikey-lockup-stacked-dark.svg`](./logos/verikey-lockup-stacked-dark.svg) | Square avatars, packaging, stickers |
| Construction Grid | [`logos/verikey-construction-grid.svg`](./logos/verikey-construction-grid.svg) | Clear-space & geometry reference |

### Usage Rules

- **Clear space:** Maintain `x = 0.25H` unobstructed margin around all four edges of the mark.
- **Minimum size:** `16×16px` (browser favicon), `28×28px` (Web Manager Top App Bar).
- **Do not:** Add drop shadows, gradients, rounded-pill distortions, or Amber-Bronze fills inside the monogram.

---

## 2. Color System & Semantic Guardrails

All roles inherit verbatim from [`../verikey-web-manager-m3-spec.md`](../verikey-web-manager-m3-spec.md) and meet **WCAG 2.2 AA (`≥ 4.5:1`)**:

| Role | Light | Dark | Rule |
|---|---|---|---|
| **Primary (Security Teal)** | `#006874` | `#82D3E0` | Brand mark, primary CTAs, connected/unlocked status, focus rings |
| **Secondary (Slate Teal)** | `#4A6267` | `#B1CBD0` | Secondary metadata, inactive icons, RP monograms |
| **Tertiary (Amber-Bronze)** | `#7C5800` | `#F6BE48` | **Reserved exclusively** for physical hardware touch / User Presence (`UP_NEEDED`) cues |
| **Error (Destructive)** | `#BA1A1A` | `#FFB4AB` | Factory reset, merged `0x0` wipe, PIN retries `≤ 3`, TOTP `≤ 5s` |
| **Surface Canvas** | `#F5FAFB` | `#0E1415` | Express elevation through tonal containers + `1px` `outlineVariant` borders (`0px` drop shadows) |

---

## 3. Typography

- **UI & Wordmark:** `'Inter Variable', 'Inter', 'Roboto', system-ui, -apple-system, sans-serif` (self-hosted, zero-CDN).
- **Hardware & Crypto Telemetry:** `'JetBrains Mono Variable', 'JetBrains Mono', ui-monospace, SFMono-Regular, Menlo, monospace` with `font-variant-numeric: tabular-nums` (`"tnum" 1, "zero" 1`) for TOTP codes, `VID:PID`, and flash hex offsets (`0x0`, `0x10000`, `0x18000`, `0x20000`).

---

## 4. Campaign Banners & Web Icons

- **GitHub OpenGraph (`1280×640`):** [`banners/banner-github-og-1280x640.svg`](./banners/banner-github-og-1280x640.svg) / [`.png`](./banners/banner-github-og-1280x640.png) (published at `web/public/og-image.png`)
- **README Headers (`1280×360`):** [`banners/banner-readme-dark-1280x360.svg`](./banners/banner-readme-dark-1280x360.svg) & [`banners/banner-readme-light-1280x360.svg`](./banners/banner-readme-light-1280x360.svg) (+ `.png` exports)
- **Launch Hero (`1920×1080`):** [`banners/banner-launch-hero-1920x1080.svg`](./banners/banner-launch-hero-1920x1080.svg) / [`.png`](./banners/banner-launch-hero-1920x1080.png)
- **Web App Icons & Manifest:** `web/public/favicon.svg` (adaptive light/dark), `web/public/apple-touch-icon.png` (`180×180`), `web/public/icon-192.png`, `web/public/icon-512.png`, and `web/public/manifest.webmanifest`.
