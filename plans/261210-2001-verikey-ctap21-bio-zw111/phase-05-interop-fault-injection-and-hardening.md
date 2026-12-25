---
phase: 5
title: "Phase 5: Cross-OS Interop, Fault Injection & Threat-Model Verification"
status: pending
priority: P1
effort: "4h"
dependencies: [1, 2, 3, 4]
---

# Phase 5: Cross-OS Interop, Fault Injection & Threat-Model Verification

> **Pre-condition:** Phases 1–4 implemented and passing unit/build checks.

## Goal

Execute full hardware-in-the-loop cross-OS interoperability verification (`fido2-token`, Chrome, Windows 11 / macOS Settings, Web Manager) and negative fault-injection tests proving anti-swap pairing, persistent 5-strike UV lockout, `GPIO0 BOOT` isolation, and Active UART MITM containment across every sensitive surface.

## Context & Verified Tooling

- Existing host test script: `scripts/verify_phase1_host.py` (uses `python-fido2` + `pyscard`, currently references `"press BOOT (GPIO0)"` at `:166, 184`).
- Existing CI workflows: `.github/workflows/firmware-build.yml` (`espressif/idf:v6.1.1`, `build_devkit` + `build_full` + `scripts/test_*.py`) and `.github/workflows/deploy-web-manager.yml` (`web/` typecheck, Vitest, Vite build + `wiki/` build).
- Threat model alignment: Must update documentation (`docs/system-architecture.md`, `docs/parts-list.md`) only after hardware tests pass, recording exact Gate 0 Path A/B outcome and honest Active UART MITM boundaries.

## Requirements

<!-- Red-Team Session 1: Applied Findings #3, #10, #11 -->
- [ ] Extend `scripts/verify_phase1_host.py` with `--with-bio` automated suite testing:
  1. `GetInfo` canonical CBOR fields (`uv`, `bioEnroll`, `userVerificationMgmtPreview`, key **`0x12`** `uvModality=2`, zero key `0x13` integer collision) AND `getFingerprintSensorInfo (0x07)` returning key **`0x08`** `maxTemplateFriendlyName=32`.
  2. `CP_CMD 0x07` (`getUVRetries`) returns `5`.
  3. **Negative MITM permission test:** Call `CP_CMD 0x06` (`getPinUvAuthTokenUsingUvWithPermissions`) requesting `CM (0x04)`, `BE (0x08)`, `LBW (0x10)`, and `ACFG (0x20)` -> assert every call returns `CTAP2_ERR_UNAUTHORIZED_PERMISSION (0x40)` BEFORE touching sensor. Also test CTAP 2.0/2.1 direct `options: { uv: true }` on `MakeCredential` / `GetAssertion`.
  4. **Negative WebUSB unlock & duplicate-key CBOR test:** Send `SESSION_UNLOCK (0x03)` with `wLength=0`, invalid MAC, replayed nonce, spent/RP-scoped token, and UV-derived token MAC -> assert all rejected (`SESSION_LOCKED`); send duplicate-key CBOR `{2: 1, 2: 6}` pre-unlock -> assert rejected; confirm `CTAP_RESET (0x07)` works pre-unlock within 10 s with `GPIO1` button; confirm `SESSION_LOCK (0x05)` locks firmware & wipes PUAT.
  5. Interactive Passkey `MakeCredential` + `GetAssertion` (`uv=required`) 1-touch test verifying `FLAGS_UV=1` and latency `< 1000 ms`.
  6. Update prompt strings in `scripts/verify_phase1_host.py:166, 184` from `BOOT (GPIO0)` to `OK (GPIO1)`.
- [ ] Add CI static security guard in `.github/workflows/firmware-build.yml` checking:
  - Zero occurrences of `PS_UpChar` / `PS_UpImage` / `0x08.*UpChar` / `0x0A.*UpImage` in `components/` and `main/`.
  - `CONFIG_VERIKEY_ZW111_VERIFIED_E0_SPEC` remains disabled unless Path A was explicitly approved.
- [ ] Execute physical hardware fault-injection matrix (recording pass/fail evidence):
  1. **`GPIO0 BOOT` isolation:** Hold/press `GPIO0 BOOT` during active FIDO2/WebUSB prompt -> 0% confirmation; press `GPIO1` -> confirms.
  2. **5-strike lockout persistence:** Scan an unenrolled finger 3 times, unplug & replug USB, scan 2 more times -> 5th failure returns `CTAP2_ERR_UV_BLOCKED (0x3C)` and persists across another USB power cycle; verify FIDO2 PIN login + `GPIO1` button recovers UV retries back to `5`.
  3. **Anti-swap sensor test:** Swap in a second `HLK-ZW111` (or corrupt NVS `zw_pair` token via test hook) -> device enters `SWAP_DETECTED` fail-closed, rejects UV, and still allows PIN + `GPIO1` recovery / Factory Reset.
  4. **PIV Slot `9C`, OpenPGP & CCID OATH boundary:** Verify signing still requires host PIN + `GPIO1` (`VERIKEY_UV_POLICY_BUTTON_ONLY`, never ZW111), headless PIV `9A`/`9D` does not stall, touch-OATH requires `GPIO1`, and document honestly in `docs/system-architecture.md` that CCID OATH relies on the OATH applet password and Path B plaintext `PS_VfyPwd` cannot stop a physical attacker who passively sniffs UART1 once from re-enrolling on the original `HLK-ZW111`.
  5. **Cross-OS BioEnrollment matrix (`[UNVERIFIED]` until live host run):** Verify enroll, rename, delete, and 1-touch Passkey login on:
     - Linux (`fido2-token` + Chrome)
     - Windows 11 (Settings -> Accounts -> Sign-in options -> Security Key + Edge/Chrome)
     - macOS (Chrome Security Keys Settings + WebAuthn)
     - VeriKey Web Manager (`#bio`, `#passkeys`, `#oath`, `#pin-reset`).
  6. **FIDO2 Factory Reset (`0x07`):** Trigger reset within 10 s boot window via `GPIO1` button -> verify `GetInfo` returns `uv: false`, `bioEnroll: false`, `clientPin: false`, and previously enrolled finger no longer matches.

## Files to Create / Modify

- Create: `plans/261210-2001-verikey-ctap21-bio-zw111/reports/phase-5-verification-matrix.md` (recorded HIL + cross-OS + fault-injection results)
- Modify: `scripts/verify_phase1_host.py` (add `--with-bio` suite, update `GPIO1` prompt copy)
- Modify: `.github/workflows/firmware-build.yml` (add static `PS_UpChar`/`PS_UpImage` CI check)
- Modify: `docs/system-architecture.md`, `docs/parts-list.md` (document finalized `HLK-ZW111` + `GPIO1` wiring, Path A/B result, and explicit Active UART MITM Threat Model section)

## Tasks & Steps

1. Extend `scripts/verify_phase1_host.py` with `--with-bio` automated negative + positive CTAP 2.1 Bio & WebUSB PIN-unlock checks.
2. Add static template-egress CI guard to `.github/workflows/firmware-build.yml`.
3. Run full hardware-in-the-loop fault-injection and cross-OS interop matrix on physical board (`ESP32-S3-N16R8` + `HLK-ZW111` + `GPIO1` button); capture latencies and pass/fail logs in `reports/phase-5-verification-matrix.md`.
4. Update `docs/system-architecture.md` and `docs/parts-list.md` with verified wiring, Gate 0 outcome, and honest Threat Model boundaries.

## Todo

- [ ] Add `--with-bio` automated positive + negative checks to `scripts/verify_phase1_host.py`
- [ ] Add static zero-template-egress check to `.github/workflows/firmware-build.yml`
- [ ] Run hardware fault-injection suite (`GPIO0` isolation, 5-strike reboot persistence, sensor swap, MITM permission denials, Factory Reset)
- [ ] Run cross-OS interop tests (`fido2-token`, Chrome, Windows 11 / macOS Settings, Web Manager `#bio`)
- [ ] Record results in `reports/phase-5-verification-matrix.md` and update architecture docs

## Verification

```bash
# Full firmware & web CI checks
idf.py -B build_devkit -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.devkit" build
idf.py -B build_full -DSDKCONFIG_DEFAULTS="sdkconfig.defaults" build
python3 -m unittest discover -s scripts -p 'test_*.py' -v
cd web && npm run typecheck && npm test && npm run build
# Hardware-in-the-loop automated + interactive suite
python3 scripts/verify_phase1_host.py --with-bio --test-fido2
```

## Success Criteria

- 100% pass across firmware builds (`build_devkit`, `build_full`), Python script tests, Web Manager CI (`typecheck`, `test`, `build`), static zero-egress audit, and hardware fault-injection matrix.
- Cross-OS interop matrix confirms 1-touch Passkey login (`FLAGS_UV=1`, `< 1000 ms`) and PIN-gated BioEnrollment (`0x09`/`0x40`) on `fido2-token`, Chrome, Web Manager `#bio`, and OS Settings.
- Threat Model documentation explicitly records Gate 0 Path A/B evidence and Active UART MITM containment proof.

## Risk Assessment

- **Windows 11 CTAP 2.1 Preview vs Final Opcode Quirks:** Windows 11 versions differ on using `0x09` vs `0x40` and `userVerificationMgmtPreview` vs `bioEnroll`. Mitigated by supporting both `0x09` and `0x40` on the same handler and verifying directly against Windows 11 Security Key Settings in this phase.
- **Unverified USB-C Mobile OTG Power Draw:** ESP32-S3 + `HLK-ZW111` (~40–60 mA peak during scan) + `OPTIGA Trust M` stays well within USB-C 500 mA budget, but power gating via `GPIO38` keeps idle current minimal.
