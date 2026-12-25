---
phase: 6
title: "Phase 6: Multi-Target OTA Signing, WebUSB OTA_INFO v2 & Web Manager"
status: pending
priority: P1
effort: "2d"
dependencies: [2, 5]
---

# Phase 6: Multi-Target OTA Signing, WebUSB OTA_INFO v2 & Web Manager

## Goal

Upgrade `web/` and `scripts/sign_ota.py` in lockstep with the 76-byte `OTA_INFO (0x30)` v2 protocol and domain-separated Ed25519 OTA signing so Web Manager identifies MCU + compiled/detected hardware modules, strictly fails closed on truncated/mismatched OTA targets before `OTA_BEGIN`, verifies SHA-256 + Ed25519 signatures before recovery flashing (`WebSerial` and `WebDFU`), and updates all user-facing onboarding/troubleshooting/`llms.txt` surfaces.

## Context & Verified Caller Inventory

All existing consumers in `web/src/` and `web/public/` were audited with exact `file:line`:
- **`OtaInfo` / `otaInfo()` (`web/src/usb/transport.ts:33-39,66`):**
  - 2 transport impls: `web/src/usb/webusb-transport.ts:10,64,324-337` (currently `controlIn(WEBUSB_REQ.OTA_INFO, 64)` at L326 and `'VeriKey ESP32-S3'` fallback at L64), `web/src/usb/mock-transport.ts:7,586-594`.
  - 4 runtime consumers: `web/src/protocols/ota-client.ts:2,122,128`; `web/src/state/DeviceContext.tsx:15,48,70,122,233,285-293,300,308,316,380,402`; `web/src/components/AppShell.tsx:172,393-396`; `web/src/views/FirmwareView.tsx:54,56,132,136,164-166,182,228-243,313-336`.
  - 2 test files: `web/src/usb/webusb-transport.test.ts:367,402`; `web/src/protocols/ota-and-flasher.test.ts:48,117`.
- **`validateAppImage()` (`web/src/protocols/ota-client.ts:39-56` — currently hardcodes `ESP_APP_DESC_MAGIC = 0xABCD5432` at `0x20`):**
  - 3 runtime files (5 call sites): `web/src/protocols/ota-client.ts:123`; `web/src/flasher/webserial-flasher.ts:3,36,72`; `web/src/views/FirmwareView.tsx:34,124,202`.
  - 1 test file (2 call sites): `web/src/protocols/ota-and-flasher.test.ts:15,31,36`.
- **`FirmwareManifest` / `fetchFirmwareManifest()` (`web/src/protocols/ota-client.ts:27-31,58-69`):**
  - 1 runtime consumer: `web/src/views/FirmwareView.tsx:32,35,62,111-119,351-425`.
  - 2 test files: `web/src/protocols/ota-and-flasher.test.ts:13,160,164`; `web/src/components/ui-safety-and-ax.test.tsx:128-161`.
- **`webserial-flasher` (`web/src/flasher/webserial-flasher.ts:1-188`):**
  - 1 runtime consumer: `web/src/views/FirmwareView.tsx:30,80-95,219-220,266`.
  - 1 test file: `web/src/protocols/ota-and-flasher.test.ts:3-8,61-89,169-174`.
- **Additional ESP32-S3-Hardcoded UX / AX Consumers (Verified via Red-Team):** <!-- Red-Team Fix #14 -->
  - `web/src/components/DisconnectedOnboarding.tsx:65` (`"Plug your VeriKey ESP32-S3 into USB."`)
  - `web/src/components/TroubleshootingDrawer.tsx:74,132` (`"Firmware → WebSerial Recovery"`, ESP32-S3-only udev section missing `0483:df11`)
  - `web/src/usb/error-messages.ts:192` (`WebSerial Recovery` hardcoded in `WEBUSB_INTERFACE_MISSING`)
  - `web/public/llms.txt:3,15,31,35,44-52` (ESP32-S3-only hardware, v1 `OTA_INFO`, `0xABCD5432`-only `OTA_COMMIT`, WebSerial-only offsets)
- **Recovery & Signature Integrity (Verified via Red-Team):** <!-- Red-Team Fix #6, #8, #12 -->
  - `FirmwareView.tsx:164-166` currently substitutes `new Uint8Array(64)` when `.sig` is missing, and `:228-243` flashes downloaded recovery binaries without verifying `manifest.json` SHA-256 or Ed25519 `.sig`! Both MUST fail closed.
  - `webusb-transport.ts` MUST allow legacy ESP32-S3 fallback **strictly** when `buf.byteLength === 40` and fail closed (`mcuId: 'unknown'`, blocking OTA) for any truncated length `< 76` or unknown `ext_version`.

## Files to Create / Modify

- Modify:
  - `scripts/sign_ota.py` & `scripts/test_sign_ota.py` (add `--format esp-idf|mcuboot` header magic pre-check `0xABCD5432 @ 0x20` vs `0x96F3B83D @ 0x00` AND `--mcu esp32s3|stm32u585 --preset <board_preset>` domain-separated Ed25519 signing over `SHA256("VeriKey-OTA-v2" || mcu_id || ota_format || board_preset || SHA256(bin))` + unit tests) <!-- Red-Team Fix #8 -->
  - `web/src/usb/transport.ts` (extend `OtaInfo` with `mcuId: 'esp32s3' | 'stm32u585' | 'unknown'`, `otaFormat: 'esp-idf' | 'mcuboot' | 'unknown'`, `compiledFeatures: number`, `detectedFeatures: number`, `boardPreset: string`, plus feature bitmask constants matching `firmware/core/include/vk_config.h`: `OLED`, `NAV_BUTTONS`, `NFC_PN7160`, `OPTIGA_TRUSTM`, `STM32_TFM_ROT`)
  - `web/src/usb/webusb-transport.ts` (update fallback label at L64 to `'VeriKey Security Key'`; bump `controlIn(WEBUSB_REQ.OTA_INFO, 76)` at L326; parse bytes `40..75` when `len >= 76 && buf[40] === 2`; allow legacy ESP32-S3 fallback **strictly** when `buf.byteLength === 40`; fail closed `mcuId: 'unknown', otaFormat: 'unknown'` for any truncated response `< 76` or unknown `ext_version`) <!-- Red-Team Fix #6, #14 -->
  - `web/src/usb/mock-transport.ts` (configurable mock `mcuId`/`otaFormat`/`compiledFeatures`/`detectedFeatures`/`boardPreset`)
  - `web/src/usb/error-messages.ts` (add `OTA_TARGET_MISMATCH`, `OTA_MISSING_SIGNATURE`, `RECOVERY_INTEGRITY_FAILED`, `WEBDFU_*`; generalize `WEBUSB_INTERFACE_MISSING` at L192 from WebSerial-only to MCU-appropriate Recovery) <!-- Red-Team Fix #12, #14 -->
  - `web/src/protocols/ota-client.ts` (support `FirmwareManifest` `schemaVersion: 2` with per-target `targets: FirmwareTargetAsset[]` keyed by `mcuId`, `boardPreset`, `otaFormat`, preserving `schemaVersion: 1` compat; update `validateAppImage(bytes, expectedFormat)` for `ESP-IDF` `0xABCD5432 @ 0x20` AND `MCUboot` `0x96F3B83D @ 0x00` + `ih_ver` at `0x14..0x1B`; add `verifyReleaseIntegrity(bytes, expectedSha256, sigBytes, domain)` using WebCrypto/Ed25519 before WebSerial/WebDFU flashing; pass target metadata into `performOtaUpdate()` and reject missing `.sig` or any `mcuId`/`otaFormat`/`boardPreset` mismatch **before** `OTA_BEGIN`) <!-- Red-Team Fix #8, #12 -->
  - `web/src/views/FirmwareView.tsx` (render MCU badge, `boardPreset`, `compiled` vs `detected` module chips; filter official releases to matching `mcuId`/`boardPreset`; remove `new Uint8Array(64)` silent zero-sig fallback at L164-166; verify SHA-256 + Ed25519 signature before both `flashViaWebSerial()` and `flashViaWebDfu()`; add MCU-aware Recovery selector: **WebSerial (`esptool-js`)** for `ESP32-S3`, **one-click WebDFU** for `STM32U585` using the official signed `stm32u585-<preset>-recovery-nontfm.bin` (`TZEN=0`) from `manifest.json` v2 with a prominent **"Non-TrustZone / Quick-Start (no HUK/TF-M)"** badge plus custom `.bin` support, alongside **SWD `.hex`** download & `stm32u585_provision_swd.sh` instructions for full TrustZone `TZEN=1` TF-M provisioning) <!-- Red-Team Fix #12 --> <!-- Updated: Validation Session 1 - Option B one-click TZEN=0 WebDFU asset in manifest.json -->
  - `web/src/components/AppShell.tsx`, `web/src/components/DisconnectedOnboarding.tsx`, `web/src/components/TroubleshootingDrawer.tsx` (update ESP32-S3-only copy, add `0483:df11` STM32 DFU udev rule & Zadig/WinUSB note, display MCU + preset in connected menu) <!-- Red-Team Fix #14 -->
  - `web/public/firmware/manifest.json` (`schemaVersion: 2` template) and `web/public/llms.txt` (update hardware, 76B `OTA_INFO` v2, MCUboot/ESP-IDF formats, and WebSerial/WebDFU/SWD recovery docs) <!-- Red-Team Fix #14 -->
- Create:
  - `web/src/flasher/webdfu-flasher.ts` (lazy-loaded zero-backend WebUSB DFU 1.1 / DfuSe client for `STM32U585` ROM bootloader `0x0483:0xDF11`: `DFU_DNLOAD`, `DFU_GETSTATUS`, `SET_ADDRESS_POINTER`, 8 KB page erase, progress callback, strict address-range guard preserving `canokey_lfs` in non-wipe mode, verified against SHA-256 + Ed25519 before flashing)
- Update tests:
  - `web/src/usb/webusb-transport.test.ts` (40B v1 exact-length legacy, 64B truncated fail-closed `unknown`, 76B v2 ESP32-S3 & STM32U585 parsing tests)
  - `web/src/protocols/ota-and-flasher.test.ts` (MCUboot header validation, cross-MCU/preset mismatch rejection before `OTA_BEGIN`, missing `.sig` rejection, recovery SHA-256/Ed25519 tamper rejection, `schemaVersion: 2` + `1` manifest parsing, WebDFU DfuSe state machine unit tests)
  - `web/src/components/ui-safety-and-ax.test.tsx` (verify strict CSP preserved, MCU/capability chips, `llms.txt` v2 assertions, and target-mismatch guard UI)

## Requirements

- [ ] Strict CSP (`default-src 'self'; connect-src 'self'; object-src 'none'` in `web/index.html`) remains 100% intact.
- [ ] Legacy 40-byte `OTA_INFO (0x30)` responses from v1 `ESP32-S3` hardware work ONLY when `byteLength === 40`; any truncated length `< 76` or unknown `ext_version` fails closed (`mcuId: 'unknown'`, OTA blocked).
- [ ] `performOtaUpdate()` rejects missing `.sig`, invalid format header, or any `mcuId`/`otaFormat`/`boardPreset` mismatch **before** calling `transport.otaBegin()`.
- [ ] Both `WebSerial` and `WebDFU` official recovery paths verify SHA-256 against `manifest.json` AND Ed25519 `.sig` against the pinned release public key in browser JS before erasing/flashing.
- [ ] Every existing call site in `web/src/` and `web/public/llms.txt` is updated cleanly with zero TypeScript errors (`tsc --noEmit`), and `webdfu-flasher.ts` is lazy-loaded.

## Implementation Steps

1. Update `scripts/sign_ota.py` and `scripts/test_sign_ota.py` with `--format esp-idf|mcuboot` header magic verification and `--mcu`/`--preset` domain-separated Ed25519 signing.
2. Extend `OtaInfo` + feature bitmask constants in `web/src/usb/transport.ts`, implement strict 40B-exact / 76B-v2 parser in `webusb-transport.ts`, and update `mock-transport.ts` + `error-messages.ts`.
3. Update `web/src/protocols/ota-client.ts` for `schemaVersion: 2` multi-target manifest (with v1 fallback), dual-format `validateAppImage(bytes, format)`, pre-`OTA_BEGIN` target-mismatch guard, and `verifyReleaseIntegrity()` for recovery flashers.
4. Implement lazy-loaded `web/src/flasher/webdfu-flasher.ts` (STM32 DfuSe over WebUSB `0x0483:0xDF11`).
5. Update `FirmwareView.tsx`, `AppShell.tsx`, `DeviceContext.tsx`, `DisconnectedOnboarding.tsx`, `TroubleshootingDrawer.tsx`, `web/public/firmware/manifest.json`, and `web/public/llms.txt`.
6. Expand unit tests (`webusb-transport.test.ts`, `ota-and-flasher.test.ts`, `ui-safety-and-ax.test.tsx`) and run `tsc --noEmit`, `npm test`, and `npm run build`.

## Todo

- [ ] Add `--format` magic check & `--mcu`/`--preset` domain-separated signing to `scripts/sign_ota.py` + tests
- [ ] Update `transport.ts`, `webusb-transport.ts` (strict 40B/76B fail-closed), `mock-transport.ts`, `error-messages.ts`
- [ ] Update `ota-client.ts` (`schemaVersion: 2`, MCUboot header check, pre-`OTA_BEGIN` mismatch guard, recovery SHA-256/Ed25519 verification)
- [ ] Implement lazy-loaded `web/src/flasher/webdfu-flasher.ts`
- [ ] Update `FirmwareView.tsx`, `AppShell.tsx`, `DeviceContext.tsx`, `DisconnectedOnboarding.tsx`, `TroubleshootingDrawer.tsx`, `manifest.json`, and `web/public/llms.txt`
- [ ] Pass all `web/` unit tests, typecheck, and production build

## Verification & Success Criteria

- `python3 -m unittest discover -s scripts -p 'test_*.py' -v` passes 100%.
- `npm --prefix web exec tsc -- --noEmit && npm --prefix web test && npm --prefix web run build` exits `0`.
- Unit tests prove: (a) exact 40B legacy `OTA_INFO` parses as `esp32s3`/`esp-idf`; (b) truncated 64B `OTA_INFO` fails closed as `unknown` and blocks OTA; (c) 76B `OTA_INFO` parses `stm32u585`/`mcuboot` + `compiledFeatures`/`detectedFeatures`/`boardPreset`; (d) cross-MCU/cross-preset OTA throws `OTA_TARGET_MISMATCH` with `otaBegin` called 0 times; (e) tampered recovery binary fails SHA-256/Ed25519 verification before flashing.

## Risk Assessment

- **Windows WinUSB Binding for STM32 ROM DFU (`0x0483:0xDF11`) (`[UNVERIFIED]`):** ST's factory ROM DFU bootloader lacks MS OS 2.0 WinUSB descriptors; surface explicit Windows WinUSB/Zadig and Linux `0483:df11` udev instructions in `TroubleshootingDrawer.tsx`, `FirmwareView.tsx`, and `wiki/guide/firmware-and-recovery.md`.
- **Backward Compatibility Break on Existing `manifest.json`:** Mitigated by keeping `fetchFirmwareManifest()` compatible with both `schemaVersion: 1` and `schemaVersion: 2`.
