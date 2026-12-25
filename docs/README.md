# VeriKey Documentation Index

This directory uses the `ak-docs` **classic preset (`--preset classic`)** route. Code and manifests own *what* and *how*; these documents record *why* (decisions, constraints, rejected alternatives, domain rules) and *where* (navigation to executable owners and operational routes).

## Evergreen Route (`--preset classic`)

| Document | Authority Role | Primary Executable Owners |
|---|---|---|
| [`project-overview-pdr.md`](./project-overview-pdr.md) | Product intent, non-goals, domain terminology, and multi-MCU hardware/security constraints | [`../firmware/core/include/vk_config.h`](../firmware/core/include/vk_config.h), [`../main/Kconfig.projbuild`](../main/Kconfig.projbuild), [`../main/board_pins.h`](../main/board_pins.h), [`../sdkconfig.defaults`](../sdkconfig.defaults) |
| [`code-standards.md`](./code-standards.md) | Engineering choices, secret hygiene, compile-time guards, and risk-scoped testing policy | [`../test_app/main/test_verikey_phase1.c`](../test_app/main/test_verikey_phase1.c), [`../web/package.json`](../web/package.json), [`../scripts/verify_phase1_host.py`](../scripts/verify_phase1_host.py) |
| [`codebase-summary.md`](./codebase-summary.md) | Pointer-first navigation to entry points, module boundaries, and manifests | [`../CMakeLists.txt`](../CMakeLists.txt), [`../main/main.c`](../main/main.c), [`../firmware/core/include/`](../firmware/core/include/), [`../web/vite.config.ts`](../web/vite.config.ts) |
| [`design-guidelines.md`](./design-guidelines.md) | Hybrid hardware UI (headless `BTN_OK` + optional `0.92"` OLED / Nav Buttons), Web Manager design system, and brand identity contract | [`./design/verikey-web-manager-m3-spec.md`](./design/verikey-web-manager-m3-spec.md), [`./design/brand/brand-spec.md`](./design/brand/brand-spec.md), [`../web/src/theme/m3-theme.ts`](../web/src/theme/m3-theme.ts), [`../components/verikey_ui/include/verikey_ui.h`](../components/verikey_ui/include/verikey_ui.h) |
| [`deployment-guide.md`](./deployment-guide.md) | Build profiles, dual-path flashing boundaries, and CI/Cloudflare Pages operational lookup routes | [`../.github/workflows/firmware-build.yml`](../.github/workflows/firmware-build.yml), [`../.github/workflows/deploy-web-manager.yml`](../.github/workflows/deploy-web-manager.yml), [`../partitions.csv`](../partitions.csv) |
| [`system-architecture.md`](./system-architecture.md) | Multi-MCU trust and bus boundaries, hybrid module invariants, variation seams, and architectural decision ledger | [`../firmware/core/include/vk_hal_crypto.h`](../firmware/core/include/vk_hal_crypto.h), [`../firmware/core/include/vk_hal_ota.h`](../firmware/core/include/vk_hal_ota.h), [`../components/verikey_crypto/include/verikey_crypto_hal.h`](../components/verikey_crypto/include/verikey_crypto_hal.h), [`../components/canokey_port/include/verikey_canokey_port.h`](../components/canokey_port/include/verikey_canokey_port.h) |
| [`project-roadmap.md`](./project-roadmap.md) | Shipped `ESP32-S3` baseline versus unified multi-MCU (`STM32U585` + `PN7160` + optional `OPTIGA Trust M`) roadmap | [`../plans/`](../plans/) |

All seven classic preset documents are active; none were skipped because both the firmware (`firmware/core/`, `main/`, `components/`, `test_app/`) and the static Web Manager (`web/`, `.github/workflows/`) exist in the repository.

## Specialized Specifications & Machine Surfaces

- **Hardware Parts List (BOM):** [`./parts-list.md`](./parts-list.md) lists the multi-MCU hardware BOM across `ESP32-S3-N16R8` (headless, full-hardware, and optional `OPTIGA Trust M`), `WeAct STM32U585CIU6`, hybrid optional modules (`0.92"` OLED, Nav Buttons, `NXP PN7160A1HN` I²C NFC), required passives, and excluded/superseded parts.
- **Material 3 Design Specification (Evergreen UI Reference):** [`./design/verikey-web-manager-m3-spec.md`](./design/verikey-web-manager-m3-spec.md) owns the complete 28-token tonal palette, typography scale, and destination component contract implemented in [`../web/src/theme/m3-theme.ts`](../web/src/theme/m3-theme.ts).
- **Brand Identity Specification (Keystone Monogram v2.0):** [`./design/brand/brand-spec.md`](./design/brand/brand-spec.md) owns the **Keystone Monogram v2.0** logo system, modular target/capability/advisory badge kit ([`./design/brand/badges/`](./design/brand/badges/)), usage guardrails, updated interactive board ([`./design/brand/brand-board.html`](./design/brand/brand-board.html)), brand tokens ([`./design/brand/tokens/`](./design/brand/tokens/)), and multi-MCU campaign banners ([`./design/brand/banners/`](./design/brand/banners/)).
- **AI / Agent Discovery Surface (`llmstxt.org`):** [`../web/public/llms.txt`](../web/public/llms.txt) owns the deployed static portal's machine-readable wire protocol and recovery offset summary.

## Stateful Records (Outside Evergreen Authority)

The following paths hold point-in-time planning, research, and audit evidence rather than evergreen authority:

- **UX/AX Audit Snapshot:** [`./design/verikey-web-manager-ux-ax-audit.md`](./design/verikey-web-manager-ux-ax-audit.md)
- **Unified Multi-MCU Firmware Plan (Active):** [`../plans/261225-0649-verikey-unified-multi-mcu-firmware/plan.md`](../plans/261225-0649-verikey-unified-multi-mcu-firmware/plan.md)
- **Optional `OPTIGA Trust M` & On-Chip Digital Sign Plan (`ESP32-S3` Seam):** [`../plans/261206-0705-verikey-thesis-trustm-digital-sign/plan.md`](../plans/261206-0705-verikey-thesis-trustm-digital-sign/plan.md)
- **Historical 4-Phase Multifunction Expansion Plan (Superseded by Unified Plan):** [`../plans/261123-0212-verikey-multifunction-security-key/plan.md`](../plans/261123-0212-verikey-multifunction-security-key/plan.md)
- **Completed Web Manager v1 Plan:** [`../plans/261123-1038-verikey-web-manager/plan.md`](../plans/261123-1038-verikey-web-manager/plan.md)
