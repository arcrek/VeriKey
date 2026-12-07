# Project Status: 2026-12-06 (`thesis` Branch Initialization)

Created dedicated branch `thesis` from `main` (leaving `main` untouched) and aligned project plans and evergreen documentation to the focused graduation-thesis scope: minimal headless USB-C `ESP32-S3-N16R8 + OPTIGA Trust M`, On-Chip Hardware Digital Sign (`PIV 9C` + `#sign`), Hardware Key Attestation (`0xE0E0`), Tamper-Evident Audit Log (`0xE120`), Security Posture & Live Benchmark (`#security`), and PKI CSR/CRL lifecycle.

## Active Plans

| Plan | Progress | Priority | Status | Branch |
|---|---:|---|---|---|
| [`261206-0705-verikey-thesis-trustm-digital-sign`](../plan.md) | 0% (0/18 thesis tasks; Phase 0 baseline inherited) | P1 | `pending` | `thesis` |
| [`261123-0212-verikey-multifunction-security-key`](../../261123-0212-verikey-multifunction-security-key/plan.md) | 25% (Phase 1 shipped; Phases 2–3 deferred on `thesis`, Phase 4 folded into thesis plan) | P1 | `in-progress` | `main` |
| [`261123-1038-verikey-web-manager`](../../261123-1038-verikey-web-manager/plan.md) | 100% (4/4 phases shipped; live HW checklist pending physical board) | P1 | `completed` | `main` |

## Completed This Session

- [x] Created isolated branch `thesis` off `main` (`8a30e5d`); zero commits or edits on `main`.
- [x] Authored thesis master plan and 4 executable phase files under [`plans/261206-0705-verikey-thesis-trustm-digital-sign/`](../plan.md).
- [x] Updated evergreen docs on `thesis` ([`README.md`](../../../README.md), [`docs/README.md`](../../../docs/README.md), [`docs/project-overview-pdr.md`](../../../docs/project-overview-pdr.md), [`docs/system-architecture.md`](../../../docs/system-architecture.md), [`docs/parts-list.md`](../../../docs/parts-list.md), [`docs/project-roadmap.md`](../../../docs/project-roadmap.md), [`docs/design-guidelines.md`](../../../docs/design-guidelines.md)) and resolved stale `NXP SE050` architecture references.
- [x] Documented explicit deferrals/rejections (exterior OLED, 4 external buttons, LiPo battery/deep sleep, BLE, `HLK-ZW111` fingerprint, `TI TRF7970A` NFC, BIP-39 wallet, HID keyboard).

## Documentation Impact Decision

- **Decision:** Updated evergreen docs on `thesis` because product scope, hardware BOM, trust boundaries, architectural decision ledger, and planned WebUSB/PKI contracts changed materially from `main`.
- **Authority Preserved:** Shipped Baseline (Phase 1 Firmware + Web Manager v1) remains strictly separated from Planned Thesis Direction; no unshipped capability is claimed as implemented.

## Blockers & Open Decisions

- [ ] **`OPTIGA Trust M` (`SLS32AIA010ML`) V1 vs V3 KEK Path (`PENDING — Chưa chốt`):** Must stay open until Step 1 live bench probe on `I2C_NUM_1` (`0x30`) reads OID `0xE0C2` and probes `0xE200` to lock Path A (V3 AES-256/HKDF) vs Path B (V1/V3 P-256 ECDH).
- [ ] **Local Firmware Toolchain:** Current workspace has `node`/`npm` but no local `ESP-IDF v6.1.1` (`idf.py`); firmware compilation relies on `.github/workflows/firmware-build.yml` (`espressif/idf:v6.1.1`) or a local ESP-IDF workstation.
- [ ] **Physical Hardware Procurement:** Requires 2–3× `ESP32-S3-N16R8` devkits (separate dev vs eFuse-hardened demo board) and 1–2× Adafruit PID 4351 (`OPTIGA Trust M`).

## Next Steps

1. Review the diff on `thesis` and commit the plan + docs baseline to `thesis` (never `main`).
2. Procure `ESP32-S3-N16R8` + Adafruit 4351 (`OPTIGA Trust M`) and run Phase 1 bench verification (`scripts/verify_phase1_host.py`) plus the Step 1 V1/V3 OID probe.
3. Begin Thesis Phase 1 (`OPTIGA Trust M` PAL + strict KEK cutover) followed by Phase 2 (On-Chip Digital Sign `#sign` + PKI/CRL) and Phase 3 (Attestation `0xE0E0`, Audit Log `0xE120`, Posture & Live Benchmark `#security`).
