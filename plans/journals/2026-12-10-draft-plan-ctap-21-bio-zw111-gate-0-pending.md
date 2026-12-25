---
title: Draft plan CTAP 2.1 Bio ZW111 (Gate 0 pending)
date: 2026-12-10
summary: "Advised and drafted 5-phase CTAP 2.1 Bio + dedicated GPIO1 + PIN-gated WebUSB plan, hardened via 3-lens Red Team (14 findings) and Validation Session 1; Phases 2-5 gated on Phase 1 HLK-ZW111 bench-probe."
---

# Draft plan CTAP 2.1 Bio ZW111 (Gate 0 pending)

# Draft Plan: VeriKey CTAP 2.1 Bio (`HLK-ZW111` + Dedicated `GPIO1` Button)

## Plan Directory
- `plans/261210-2001-verikey-ctap21-bio-zw111/plan.md` (status: `pending`, **DRAFT — Phases 2–5 gated on Phase 1 Gate 0 hardware bench-probe approval**)

## Key Decisions Locked
1. **CTAP 2.1 Full YubiKey Bio on Headless USB-C (`main`/`thesis`):** Dynamic `GetInfo` (`0x12 uvModality`, `uv`, `bioEnroll`, `userVerificationMgmtPreview`), `CP_CMD 0x06` (strictly scoped to `mc | ga`), `CP_CMD 0x07`, inline `options.uv=true`, and `authenticatorBioEnrollment` (`0x09` + `0x40` alias, `MAX_TEMPLATES = 10`, `maxTemplateFriendlyName = 32` B at `getFingerprintSensorInfo` key `0x08`).
2. **Dedicated `GPIO1` Button & Anti-Swap Pairing:** `VERIKEY_PIN_BTN_OK = GPIO_NUM_1` (removing `GPIO0 BOOT` UP); deterministic hardware-bound `PS_SetPwd (0x12)` + `ChipSN` + `Notepad` + `PS_ReadIndexTable` + `TOUCH_IRQ` behind narrow `verikey_bio_hal.h` seam (reversible to `FPC2534` AEAD).
3. **PIN-Mandatory Containment Against Active UART MITM:** `VERIKEY_UV_POLICY_BUTTON_ONLY` (`GPIO1`) strictly for `CTAP_RESET`, PIV `9C`, OpenPGP, touch-OATH, `OTA begin`, and WebUSB `SESSION_UNLOCK (0x03)` (PIN-derived MAC over CPU1 `UNLOCK_CHALLENGE 0x04` + `GPIO1` button); `SESSION_LOCK (0x05)` + `ctap_poweroff()` PUAT zeroization; pre-unlock `CTAP_RESET (0x07)` preserved for 10s recovery; virgin keys must set FIDO2 PIN before Web Manager unlock.
4. **`external/canokey-core` Management:** Dedicated fork on user's GitHub referenced via `.gitmodules`.

## Quality Gates Completed
- **Red Team Session 1 (3 hostile lenses):** 14 deduplicated codebase-evidenced findings (7 Critical, 6 High, 1 Medium) — all 14 accepted, applied, and swept to 0 contradictions.
- **Validation Session 1:** 4 critical implementation questions resolved and propagated across Phases 2–4; `ak plan validate` exited `0`.

> Historical work record — not durable authority. Prefer docs/specs/ADRs for current decisions.
