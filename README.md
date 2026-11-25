<picture>
  <source media="(prefers-color-scheme: dark)" srcset="./docs/design/brand/banners/banner-readme-dark-1280x360.svg" />
  <source media="(prefers-color-scheme: light)" srcset="./docs/design/brand/banners/banner-readme-light-1280x360.svg" />
  <img alt="VeriKey — ESP32-S3 Hardware Security Key & Zero-Install Material 3 Web Manager" src="./docs/design/brand/banners/banner-readme-dark-1280x360.png" width="100%" />
</picture>

# VeriKey

**VeriKey** is a FIPS 140-3-informed multifunction hardware security key built on `ESP32-S3-N16R8` (`ESP-IDF v6.1.1`) paired with a zero-install, zero-backend Material 3 Web Manager (`web/`). It adapts `canokey-core` (**FIDO2 CTAP2 / WebAuthn**, **OpenPGP v3.4**, **PIV**, and **OATH 2FA**) behind a USB Composite device (`0x20A0:0x42D4`, `bcdUSB 0x0210`, `bcdDevice 0x0101`: Interface 0 CTAPHID, Interface 1 CCID, Interface 2 EP0-only WebUSB `0xFF` + Microsoft OS 2.0 WinUSB) and a hardware-isolatable Key-Reference Envelope (`verikey_crypto_hal`).

## Documentation (`docs/`)

Project documentation follows the `ak-docs --preset classic` route indexed in [`docs/README.md`](./docs/README.md):

- **Product Intent & Constraints:** [`docs/project-overview-pdr.md`](./docs/project-overview-pdr.md)
- **System Architecture & Decision Ledger:** [`docs/system-architecture.md`](./docs/system-architecture.md)
- **Codebase Navigation Map:** [`docs/codebase-summary.md`](./docs/codebase-summary.md)
- **Engineering Standards & Testing Policy:** [`docs/code-standards.md`](./docs/code-standards.md)
- **Hardware UI & Material 3 Design Guidelines:** [`docs/design-guidelines.md`](./docs/design-guidelines.md) (full token specification in [`docs/design/verikey-web-manager-m3-spec.md`](./docs/design/verikey-web-manager-m3-spec.md); brand identity & assets in [`docs/design/brand/brand-spec.md`](./docs/design/brand/brand-spec.md))
- **Build, Flashing & CI Deployment Guide:** [`docs/deployment-guide.md`](./docs/deployment-guide.md)
- **Hardware Parts List (BOM):** [`docs/parts-list.md`](./docs/parts-list.md)
- **Shipped Baseline & Multi-Phase Roadmap:** [`docs/project-roadmap.md`](./docs/project-roadmap.md)

## Quick Start Points

- **Firmware Build Profiles (`ESP-IDF v6.1.1`):** See [`docs/deployment-guide.md`](./docs/deployment-guide.md) and [`.github/workflows/firmware-build.yml`](./.github/workflows/firmware-build.yml) for `headless-devkit` (`sdkconfig.defaults;sdkconfig.devkit`) and `full-hardware` (`sdkconfig.defaults`) builds.
- **Web Manager (`React 19` + `TypeScript` + `MUI v7`):** See [`web/package.json`](./web/package.json) (`npm --prefix web test`, `npm --prefix web run build`) and [`web/public/llms.txt`](./web/public/llms.txt).
- **Verification Suites:** On-target firmware invariant tests live in [`test_app/main/test_verikey_phase1.c`](./test_app/main/test_verikey_phase1.c); physical USB Composite host checks live in [`scripts/verify_phase1_host.py`](./scripts/verify_phase1_host.py).
