# VeriKey

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./docs/design/brand/banners/banner-readme-dark-1280x360.svg" />
  <source media="(prefers-color-scheme: light)" srcset="./docs/design/brand/banners/banner-readme-light-1280x360.svg" />
  <img alt="VeriKey — Unified Multi-MCU Hardware Security Key & Zero-Install Web Manager" src="./docs/design/brand/banners/banner-readme-dark-1280x360.png" width="100%" />
</picture>

<p>
  <img src="./docs/design/brand/badges/badge-target-stm32u585-tfm.svg" height="28" alt="STM32U585 · TF-M HW RoT" />
  <img src="./docs/design/brand/badges/badge-target-esp32s3.svg" height="28" alt="ESP32-S3 · ESP-IDF 6.1" />
  <img src="./docs/design/brand/badges/badge-module-nfc-pn7160.svg" height="28" alt="NFC · PN7160 NCI 2.0" />
  <img src="./docs/design/brand/badges/badge-module-oled-nav.svg" height="28" alt="OLED 128×32 + NAV" />
  <img src="./docs/design/brand/badges/badge-up-fresh-edge.svg" height="28" alt="FRESH-EDGE BTN_OK UP" />
</p>

**VeriKey** is a FIPS 140-3-informed, unified multi-MCU hardware security key paired with a zero-install, zero-backend Web Manager (`web/`). It adapts `canokey-core` (**FIDO2 CTAP2 / WebAuthn**, **OpenPGP v3.4**, **PIV**, and **OATH 2FA**) behind a USB Composite device (`0x20A0:0x42D4`, `bcdUSB 0x0210`, `bcdDevice 0x0101`: Interface 0 CTAPHID, Interface 1 CCID, Interface 2 EP0-only WebUSB `0xFF` + Microsoft OS 2.0 WinUSB) and a hardware-isolatable pure-C HAL (`firmware/core/include/`).

> **Unified `main` Architecture:** `main` is the single source of truth across both MCU targets and hybrid optional hardware modules (prior `v2` and `thesis` branches have been unified onto `main`):
> - **`ESP32-S3-N16R8` (`ESP-IDF v6.1.1` + TinyUSB):** Shipped baseline (headless USB-C and full-hardware profiles) with a preserved optional **`Infineon OPTIGA™ Trust M` (`SLS32AIA010ML`)** Secure Element & on-chip digital-sign seam ([`plans/261206-0705-verikey-thesis-trustm-digital-sign/plan.md`](./plans/261206-0705-verikey-thesis-trustm-digital-sign/plan.md)).
> - **`STM32U585` (`WeAct STM32U585CIU6`, `Zephyr RTOS` `usbd` + `TF-M` + `MCUboot BL2`):** Planned primary multifunction target featuring native TrustZone/HUK/SAES/HW PKA Hardware Root-of-Trust, 2 MB Dual-Bank Internal Flash, 784 KB SRAM, and optional **`NXP PN7160` (`PN7160A1HN` I²C)** NCI 2.0 NFC, **`0.92"` OLED**, and **Nav Buttons** ([`plans/261225-0649-verikey-unified-multi-mcu-firmware/plan.md`](./plans/261225-0649-verikey-unified-multi-mcu-firmware/plan.md)).

## Documentation (`docs/`)

- **Product Intent & Constraints:** [`docs/project-overview-pdr.md`](./docs/project-overview-pdr.md)
- **System Architecture & Decision Ledger:** [`docs/system-architecture.md`](./docs/system-architecture.md)
- **Codebase Navigation Map:** [`docs/codebase-summary.md`](./docs/codebase-summary.md)
- **Engineering Standards & Testing Policy:** [`docs/code-standards.md`](./docs/code-standards.md)
- **Hardware UI & Web Manager Design Guidelines:** [`docs/design-guidelines.md`](./docs/design-guidelines.md) (full token specification in [`docs/design/verikey-web-manager-m3-spec.md`](./docs/design/verikey-web-manager-m3-spec.md); Keystone Monogram v2.0 brand identity, modular badges & assets in [`docs/design/brand/brand-spec.md`](./docs/design/brand/brand-spec.md))
- **Build, Flashing & CI Deployment Guide:** [`docs/deployment-guide.md`](./docs/deployment-guide.md)
- **Hardware Parts List (BOM):** [`docs/parts-list.md`](./docs/parts-list.md)
- **Shipped Baseline & Unified Roadmap:** [`docs/project-roadmap.md`](./docs/project-roadmap.md)

## Quick Start Points

- **Firmware Build Profiles:** See [`docs/deployment-guide.md`](./docs/deployment-guide.md) and [`.github/workflows/firmware-build.yml`](./.github/workflows/firmware-build.yml) — shipped `ESP32-S3` builds (`ESP-IDF v6.1.1`) support both `headless-devkit` (`sdkconfig.defaults;sdkconfig.devkit`) and `full-hardware` (`sdkconfig.defaults`); unified pure-C HAL contracts live in [`firmware/core/include/`](./firmware/core/include/) ahead of the `ESP32-S3` port refactor and `STM32U585` (`Zephyr + TF-M`) port.
- **Web Manager (`React 19` + `TypeScript` + `MUI v7`):** See [`web/package.json`](./web/package.json) (`npm --prefix web test`, `npm --prefix web run build`) and [`web/public/llms.txt`](./web/public/llms.txt).
- **Verification Suites:** On-target firmware invariant tests live in [`test_app/main/test_verikey_phase1.c`](./test_app/main/test_verikey_phase1.c); physical USB Composite host checks live in [`scripts/verify_phase1_host.py`](./scripts/verify_phase1_host.py).
