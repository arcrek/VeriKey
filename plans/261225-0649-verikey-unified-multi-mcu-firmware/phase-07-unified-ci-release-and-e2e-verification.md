---
phase: 7
title: "Phase 7: Unified Multi-MCU CI, Release Packaging & End-to-End Verification"
status: pending
priority: P1
effort: "1.5d"
dependencies: [1, 2, 3, 4, 5, 6]
---

# Phase 7: Unified Multi-MCU CI, Release Packaging & End-to-End Verification

## Goal

Finalize GitHub Actions CI/CD (`.github/workflows/firmware-build.yml` and `deploy-web-manager.yml`) to build, verify pubkey/BL2-key invariants, sign, and publish all 4 official presets (`esp32s3-headless`, `esp32s3-full`, `stm32u585-headless`, `stm32u585-full`) plus signed `TZEN=0` WebDFU quick-start/recovery binaries (`stm32u585-<preset>-recovery-nontfm.bin`) and SWD `.hex` TF-M images, update deployed `wiki/` docs, and run the complete hardware-in-the-loop E2E verification matrix <!-- Updated: Validation Session 1 - Option B TZEN=0 WebDFU release artifacts locked -->.

## Context & Verified Evidence

- `.github/workflows/firmware-build.yml` (updated in Phase 2 for `firmware/**` paths and `host-sim`) must now add the `build-stm32u585` Zephyr + TF-M `/ns` + MCUboot matrix, enforce production BL2 signing key secrets (rejecting upstream `root-*.pem`), assert `VERIKEY_OTA_RELEASE_PUBKEY_HEX` parity between `firmware/ports/esp32s3/sdkconfig.defaults` and `firmware/ports/stm32u585/prj.conf`, and sign each preset with domain-separated `scripts/sign_ota.py sign --format <esp-idf|mcuboot> --mcu <mcu> --preset <preset>` <!-- Red-Team Fix #5, #8, #12 -->.
- `.github/workflows/deploy-web-manager.yml:87-91` currently downloads ONLY `--pattern "*.bin" --pattern "*.sig"` — MUST add `--pattern "*.hex"` so `stm32u585-<preset>-merged-swd.hex` is packaged into `web/dist/firmware/` alongside `.bin`/`.sig` <!-- Red-Team Fix #12 -->.
- `.github/workflows/deploy-web-manager.yml:12` triggers on `workflow_run` for `"Firmware Build (ESP-IDF v6.1.1)"` — workflow `name:` MUST stay synchronized between both YAML files.
- Deployed VitePress `/docs/` wiki (`wiki/.vitepress/config.mts:63,137`, `wiki/guide/getting-started.md:3,17`, `wiki/guide/troubleshooting.md:10,35,44-57`, `wiki/guide/firmware-and-recovery.md`) is compiled into `web/dist/docs/` by `deploy-web-manager.yml:70-72` and must reflect both `ESP32-S3` and `STM32U585` <!-- Red-Team Fix #14 -->.

## Files to Create / Modify

- Modify:
  - `.github/workflows/firmware-build.yml` (add `build-stm32u585` matrix [`stm32u585-headless`, `stm32u585-full` using cached `west` + minimal ARM Zephyr SDK building BOTH official `weact_stm32u585/stm32u585xx/ns --sysbuild` TF-M + MCUboot with production BL2 signing secrets and anti-`root-*.pem` check, AND `weact_stm32u585` `TZEN=0` flat `stm32u585-<preset>-recovery-nontfm.bin` linked at `0x08000000` for one-click WebDFU]; add CI pubkey parity check comparing `firmware/ports/esp32s3/sdkconfig.defaults` vs `firmware/ports/stm32u585/prj.conf`; update `release` job to sign every preset OTA `.bin` and `recovery-nontfm.bin` with domain-separated `sign_ota.py` and publish deterministic per-preset assets) <!-- Red-Team Fix #5, #8, #12 --> <!-- Updated: Validation Session 1 - Option B TZEN=0 WebDFU builds included -->
  - `.github/workflows/deploy-web-manager.yml` (sync `workflow_run.workflows` trigger name with `firmware-build.yml`; add `--pattern "*.hex"` at L88-90; update inline manifest generator at L102-151 to emit `schemaVersion: 2` with per-preset `targets[]` entries containing `mcuId`, `boardPreset`, `otaFormat`, `app`, `signature`, SWD `mergedHex`, and signed `recoveryDfuBin` + `recoveryDfuSignature` tagged `nonTrustZone: true`) <!-- Red-Team Fix #12 --> <!-- Updated: Validation Session 1 -->
  - `docs/deployment-guide.md`, `wiki/.vitepress/config.mts`, `wiki/guide/getting-started.md`, `wiki/guide/firmware-and-recovery.md`, `wiki/guide/troubleshooting.md` (document multi-MCU local builds, `WebSerial`, `WebDFU` `0483:df11` udev/WinUSB rules, and `stm32u585_provision_swd.sh` initial TF-M provisioning) <!-- Red-Team Fix #14 -->

## Requirements

- [ ] CI runs on every push/PR to `main` touching `firmware/**`, `web/**`, `wiki/**`, `scripts/**`, or workflows and verifies: `host-sim`, zero-SDK-include grep gate (`esp_err.h|freertos/|zephyr/|stm32u5xx|psa/crypto.h`), `esp32s3-headless`, `esp32s3-full`, `stm32u585-headless`, `stm32u585-full` (Zephyr + TF-M `/ns` + MCUboot), OTA pubkey parity check, anti-default-BL2-key check, `scripts/test_sign_ota.py`, `web/`, and `wiki/`.
- [ ] `deploy-web-manager.yml:12` `workflow_run` trigger name matches `firmware-build.yml`'s `name:` verbatim, downloads `*.bin`, `*.sig`, and `*.hex`, and emits valid `schemaVersion: 2` `manifest.json`.
- [ ] Release assets use deterministic naming (`verikey-<preset>.bin`, `verikey-<preset>.bin.sig`, `esp32s3-<preset>-{bootloader,partition-table,ota_data_initial}.bin`, `stm32u585-<preset>-merged-swd.hex`, `stm32u585-<preset>-recovery-nontfm.bin`, `stm32u585-<preset>-recovery-nontfm.bin.sig`) and every `.bin` passes `sign_ota.py verify` before upload <!-- Updated: Validation Session 1 - Option B -->.
- [ ] Full hardware-in-the-loop E2E matrix passes on both `ESP32-S3` and `STM32U585` + Chromium Web Manager.

## Implementation Steps

1. Update `.github/workflows/firmware-build.yml`:
   - Add `build-stm32u585` job with `actions/cache` for ARM-only Zephyr SDK + `west` modules keyed on `hashFiles('firmware/ports/stm32u585/west.yml')`, building `weact_stm32u585/stm32u585xx/ns --sysbuild` (with production BL2 keys from GitHub Secrets and explicit grep gate rejecting `root-*.pem` and `0x70000000`/OSPI).
   - Add OTA pubkey parity step asserting `firmware/ports/esp32s3/sdkconfig.defaults` and `firmware/ports/stm32u585/prj.conf` embed the exact same 64-hex `VERIKEY_OTA_RELEASE_PUBKEY_HEX` and `ALLOW_UNSIGNED_OTA=n`.
   - Update `release` job to sign each preset `.bin` with domain-separated `sign_ota.py` and verify before `gh release create/upload`.
2. Update `.github/workflows/deploy-web-manager.yml` to synchronize the workflow trigger name, add `--pattern "*.hex"` at L88-90, and generate `schemaVersion: 2` `manifest.json`; verify via a dry-run test against mock multi-preset assets.
3. Update `docs/deployment-guide.md` and `wiki/` (`config.mts`, `getting-started.md`, `firmware-and-recovery.md`, `troubleshooting.md`) and verify `npm --prefix wiki run build`.
4. Execute and record full End-to-End Verification Matrix:
   - `host-sim` unit tests + zero-SDK-include grep check.
   - `ESP32-S3`: `test_app/` (6 Unity tests) + `scripts/verify_phase1_host.py --test-fido2 --check-ota-info` + signed WebUSB OTA + verified WebSerial recovery.
   - `STM32U585` (TF-M `/ns` + MCUboot): `scripts/verify_phase1_host.py --test-fido2 --check-ota-info` + OLED detached/attached fallback + PN7160 detached/attached fallback + USB-powered & battery-powered NFC HCE/Reader/Tag (fresh `BTN_OK` UP) + signed WebUSB Dual-OTA + unconfirmed-image rollback + on-device & browser cross-MCU/cross-preset OTA rejection test.

## Todo

- [ ] Upgrade `.github/workflows/firmware-build.yml` (`build-stm32u585` Zephyr/TF-M + production BL2 keys + pubkey parity check + domain-separated multi-target release signing)
- [ ] Upgrade `.github/workflows/deploy-web-manager.yml` (sync trigger name + `--pattern "*.hex"` + `schemaVersion: 2` `manifest.json`)
- [ ] Update `docs/deployment-guide.md` and `wiki/` (`config.mts`, `getting-started.md`, `firmware-and-recovery.md`, `troubleshooting.md`) and pass `npm --prefix wiki run build`
- [ ] Execute and record full E2E verification matrix on `host-sim`, `ESP32-S3`, `STM32U585`, and `web/`

## Verification & Success Criteria

- `grep -rn "esp_err\.h\|freertos/\|zephyr/\|stm32u5xx\|psa/crypto\.h" firmware/core/ firmware/modules/` returns 0 matches (CI-enforced).
- All CI jobs in `.github/workflows/firmware-build.yml` and `.github/workflows/deploy-web-manager.yml` pass green, and `npm --prefix wiki run build` exits `0`.
- Dry-run manifest generator produces valid `schemaVersion: 2` JSON parsed cleanly by `fetchFirmwareManifest()` in `web/src/protocols/ota-client.ts`.
- Full E2E matrix passes: zero `ESP32-S3` regressions, `STM32U585` TF-M `/ns` + Hybrid OLED/Nav/PN7160 + WebUSB Dual-OTA + rollback verified on hardware, and 100% cross-MCU & cross-preset OTA substitution attempts rejected both in browser and on device.

## Risk Assessment

- **Zephyr SDK + `west` CI Build Time / Cache Miss:** Mitigate by pinning exact revisions in `west.yml`, installing ARM-only Zephyr SDK (`arm-zephyr-eabi`), and caching `.west`/modules keyed on `hashFiles('firmware/ports/stm32u585/west.yml')`.
- **Silent Broken Auto-Deploy Trigger:** Keep `firmware-build.yml` `name:` and `deploy-web-manager.yml:12` synchronized in the same commit with a CI check.
