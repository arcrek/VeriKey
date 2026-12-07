# Project Status: 2026-12-07 (`v2` Roadmap Split & `main`/`thesis` Sync)

Moved the 4-phase multifunction hardware roadmap (`0.92"` OLED, 4 buttons, LiPo, `HLK-ZW111` fingerprint, `TI TRF7970A` NFC, `OPTIGA Trust M`) onto dedicated branch `v2`, and synced `main` and `thesis` to a unified commit combining all shipped `origin/main` improvements (PRs `#10–#34`) with the focused headless USB-C + `OPTIGA Trust M` core baseline.

## Active Plans

| Plan | Progress | Priority | Status | Branch |
|---|---:|---|---|---|
| [`261206-0705-verikey-thesis-trustm-digital-sign`](../plan.md) | 0% (0/18 tasks; Phase 0 baseline inherited) | P1 | `pending` | `main` (synced with `thesis`) |
| [`261123-0212-verikey-multifunction-security-key`](../../261123-0212-verikey-multifunction-security-key/plan.md) | 34% (14/41 tasks; Phase 1 `14/14` shipped, Phases 2–4 `0/27` moved to `v2`) | P1 | `in-progress` | `v2` |
| [`261123-1038-verikey-web-manager`](../../261123-1038-verikey-web-manager/plan.md) | 100% (4/4 phases shipped; live HW checklist pending physical board) | P1 | `completed` | `main` |

## Completed This Session

- [x] Fast-forwarded local `main` from stale `8a30e5d` to `origin/main` (`6b2289a`, recovering 16 shipped commits including WDT fix, signed OTA CI, Cloudflare Pages deployment, Keystone Monogram branding, VitePress `/docs/` wiki, offline service icons, and expanded test suites).
- [x] Created branch `v2` from `6b2289a` and updated branch ownership in `plans/261123-0212-verikey-multifunction-security-key/plan.md`, `docs/project-roadmap.md`, and `README.md` (`603ea25`).
- [x] Merged `thesis` (`6abd9e1`) into `main` via standard merge commit (preserving all `origin/main` code, branding, wiki, and CI changes while adopting the minimal headless USB-C + `OPTIGA Trust M` core baseline).
- [x] Reconciled evergreen docs (`README.md`, `docs/README.md`, `docs/project-overview-pdr.md`, `docs/system-architecture.md`, `docs/parts-list.md`, `docs/project-roadmap.md`, `docs/design-guidelines.md`), VitePress DIY page (`wiki/diy/bom-and-wiring.md`), and plan frontmatter so `main` / `thesis` own the core baseline and `v2` owns the 4-phase multifunction expansion.
- [x] Fast-forwarded `thesis` to `main` so both branches point to the exact same synced commit without history rewrites.

## Documentation Impact Decision

- **Decision:** Updated evergreen docs (`docs/*`, root `README.md`) and `wiki/diy/bom-and-wiring.md` because branch authority, default hardware scope on `main`, and deferral pointers (`main` → `v2`) changed materially.
- **Preserved Contracts:** Retained `origin/main` Keystone Monogram brand assets/banners, standardized `Web Manager` copy, VitePress `/docs/` include paths, and strict separation between **Shipped Baseline** and **Intended Core Direction**.

## Blockers & Open Decisions

- [ ] **`OPTIGA Trust M` (`SLS32AIA010ML`) V1 vs V3 KEK Path (`PENDING — Chưa chốt`):** Remains open until Step 1 live bench probe on `I2C_NUM_1` (`0x30`) inspects OID `0xE0C2` / `0xE200` to lock Path A (V3 AES-256/HKDF) vs Path B (V1/V3 P-256 ECDH).
- [ ] **Physical Hardware Procurement & Verification:** Requires `ESP32-S3-N16R8` devkits (dev + eFuse-hardened demo board) and Adafruit PID 4351 (`OPTIGA Trust M`) to run Phase 1 host checks and begin Core Phase 1.

## Next Steps

1. Procure / connect `ESP32-S3-N16R8` + Adafruit 4351 (`OPTIGA Trust M`) and run Phase 1 baseline verification (`scripts/verify_phase1_host.py`) plus the Step 1 V1/V3 OID bench probe.
2. Execute Core Phase 1 (`OPTIGA Trust M` PAL + strict KEK cutover & ESP32-S3 hardening) directly on `main` / `thesis`.
3. Keep multifunction peripheral work (OLED, 4 buttons, LiPo, `HLK-ZW111` fingerprint, `TI TRF7970A` NFC) isolated on branch `v2`.
