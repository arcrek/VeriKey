---
phase: 3
title: "Phase 3: Web Transport, Protocol Clients & Flasher"
status: pending
priority: P1
effort: "10h"
dependencies: [1, 2]
---

# Phase 3: Web Transport, Protocol Clients & Flasher

## Overview

Scaffold `web/` as a 100% static **React 19 + TypeScript + Vite** SPA with the Phase 1 **MUI v7 Material 3 theme**, and implement the decoupled, thoroughly unit-tested client-side USB/protocol layer: serialized `WebUsbTransport`, `Ctap2Client` (CBOR + PIN protocol v1/v2 + unpadded AES-256-CBC), `OathClient` (YKOATH APDU + `0x61` chaining + PBKDF2), `OtaClient`, `WebSerialFlasher` (`esptool-js@^0.6.0` + `js-md5` with NVS-preserving discrete segment flashing), and `MockTransport`.

## Files to Create / Modify

- Create: `web/package.json`, `web/tsconfig.json`, `web/vite.config.ts` (`base: './'`), `web/index.html` (with strict CSP meta tag: `default-src 'self'; connect-src 'self'; object-src 'none'`) <!-- Red-Team: Finding 13 -->
- Create: `web/src/theme/m3-theme.ts` (MUI v7 `createTheme({ cssVariables: true, colorSchemes: { light, dark } })` implementing Phase 1 M3 tokens)
- Create: `web/src/usb/transport.ts` (narrow `VeriKeyTransport` interface: `unlockSession`, `cancelPending`, `transmitApdu`, `transmitCtapMgmt`, `otaInfo/Begin/Data/Commit/Abort`, connection lifecycle) <!-- Red-Team: Findings 3, 7, 8, 10 -->
- Create: `web/src/usb/webusb-transport.ts` (`navigator.usb` implementation aligned to Phase 2's canonical wire-protocol table, async mutex queue, `STAT`/`STAT_UP_NEEDED` polling, `CANCEL`/`ABORT`, stall recovery)
- Create: `web/src/usb/mock-transport.ts` (in-memory mock device for Vitest & `import.meta.env.DEV`-only preview) <!-- Red-Team: Finding 13 -->
- Create: `web/src/protocols/ctap2-crypto.ts` (Web Crypto ECDH P-256, PIN v1 SHA-256 & PIN v2 HKDF-SHA-256, unpadded AES-256-CBC encrypt/decrypt workaround, HMAC-SHA-256, mandatory `.fill(0)` `finally` zeroization of all secret `Uint8Array`s) <!-- Red-Team: Finding 13 -->
- Create: `web/src/protocols/ctap2-client.ts` (`cbor2` deterministic Map encoding: `getInfo`, `getPinRetries`, `setPin`, `changePin`, `getPinToken`, `enumerateRPs`, `enumerateCredentials`, `deleteCredential`, `reset`)
- Create: `web/src/protocols/oath-client.ts` (`SELECT A0000005272101`, `0x61 XX` `SEND REMAINING` chaining, `LIST`, `CALCULATE ALL`, `CALCULATE`, `PUT`, `DELETE`, `SET CODE`, `VALIDATE` via PBKDF2-HMAC-SHA1, `otpauth://` URI parser with secret buffer zeroization)
- Create: `web/src/protocols/ota-client.ts` (manifest fetch + SHA-256 + Ed25519 signature verification against pinned release pubkey, `<= 2048 B` chunked `DATA` with monotonic `chunk_idx`, `OTA_ABORT` on cancel/error, post-`COMMIT` reboot/reconnect detection) <!-- Red-Team: Findings 6, 8, 10 -->
- Create: `web/src/flasher/webserial-flasher.ts` (`esptool-js@^0.6.0` + `js-md5`, NVS-preserving discrete segment flashing `0x0` bootloader + `0x10000` partition-table + `0x18000` `ota_data_initial` + `0x20000` app, `esp_app_desc_t` `0xABCD5432` magic validation at offset `0x20`, destructive-wipe guard for merged `0x0`, `finally` port cleanup) <!-- Red-Team: Finding 2 -->
- Create: `web/src/**/*.test.ts` (Vitest unit tests for CTAP2 crypto/CBOR, OATH APDU TLV/chaining, OTA chunk/abort framing, and flasher segment/magic validation)

## Requirements

- [ ] **Pinned Dependencies & Strict CSP:** `react@^19`, `typescript`, `vite`, `@mui/material@^7`, `@emotion/react`, `@emotion/styled`, `@mui/icons-material`, `esptool-js@^0.6.0`, `js-md5`, `cbor2`, `@types/w3c-web-usb`, `@types/w3c-web-serial`, `vitest`. Include a strict CSP `<meta>` in `web/index.html` and zeroize all PIN/key/OATH-secret `Uint8Array` buffers in `finally` blocks.
- [ ] **EP0 Concurrency & Wire-Protocol Parity:** `WebUsbTransport` implements Phase 2's exact `bRequest` table (`0x00..0x35`), serializes commands through an async mutex, caps OTA chunks at `<= 2048 B` with monotonic `wValue = chunk_idx`, sends `CANCEL (0x20)` / `OTA_ABORT (0x35)` on user cancel, and pauses passive TOTP polling when `document.visibilityState === 'hidden'` or after 5-min UI inactivity. <!-- Red-Team: Findings 8, 10, 11 -->
- [ ] **CTAP2 Crypto Correctness:** Use JS `Map<number, unknown>` for all CBOR maps; support PIN Protocol v2 (preferred) and v1 fallback; implement pure Web Crypto unpadded AES-256-CBC encrypt/decrypt helpers with KAT unit tests.
- [ ] **OATH APDU Completeness:** Handle `SW1 = 0x61` chaining (`00 A5 00 00`), TOTP 8-byte big-endian time-step challenge, `0x7C` touch-required, `0x77` HOTP, and `PBKDF2-HMAC-SHA1(password, salt=deviceId, 1000, 16B)`.
- [ ] **NVS-Safe ESP32-S3 WebSerial Flashing:** Validate chip family `"ESP32-S3"` and distinguish app `.bin` (`esp_app_desc_t` magic `0xABCD5432` at offset `0x20`) from merged `.bin`. Default recovery flashes discrete segments (`0x0` bootloader, `0x10000` partition table, `0x18000` `ota_data_initial`, `0x20000` app) skipping `0x11000..0x17FFF` (`nvs`/`nvs_keys`) so `canokey_lfs` is preserved. Custom app `.bin` at `0x20000` also resets `otadata` (`0x18000`) so `ota_0` boots. Merged `0x0` flashing requires explicit destructive-wipe opt-in. Always close port in `finally`. <!-- Red-Team: Finding 2 -->

## Implementation Steps

1. Initialize `web/` with Vite + React 19 + TypeScript + Vitest, add strict CSP in `web/index.html`, and install pinned dependencies.
2. Implement `web/src/theme/m3-theme.ts` strictly matching `docs/design/verikey-web-manager-m3-spec.md` from Phase 1.
3. Implement `VeriKeyTransport`, `WebUsbTransport` (mutex-serialized Phase 2 wire protocol + `SESSION_UNLOCK` + `CANCEL` + `ABORT`), and `MockTransport`.
4. Implement `ctap2-crypto.ts` (with `.fill(0)` zeroization) and `ctap2-client.ts` aligned with Phase 2's verified `canokey-core` enums, plus KAT unit tests.
5. Implement `oath-client.ts` (`0x61` chaining, TLV parser, `otpauth://` parser) and `ota-client.ts` (`<= 2048 B` chunks, `chunk_idx`, Ed25519 signature payload, `OTA_ABORT`, post-reboot reconnect) with unit tests against `MockTransport`.
6. Implement `webserial-flasher.ts` (`esptool-js@^0.6.0` + `js-md5`) with discrete NVS-preserving segments (`0x0`, `0x10000`, `0x18000`, `0x20000`), `0xABCD5432` app-magic validation, and `finally` cleanup.

## Todo

- [ ] Scaffold `web/` (Vite + React 19 + TypeScript + MUI v7 + Vitest + strict CSP) and `m3-theme.ts`
- [ ] Implement `WebUsbTransport` (Phase 2 wire protocol, mutex, `SESSION_UNLOCK`, `CANCEL`, `ABORT`) and `MockTransport`
- [ ] Implement `ctap2-crypto.ts` + `ctap2-client.ts` with PIN v1/v2, unpadded AES-256-CBC & zeroization unit tests
- [ ] Implement `oath-client.ts` (`0x61` chaining, PBKDF2, `otpauth://`) and `ota-client.ts` (`<= 2048 B` chunks, signature, abort) with unit tests
- [ ] Implement `webserial-flasher.ts` (discrete NVS-preserving segments + `otadata` `0x18000` reset + `0xABCD5432` magic check)

## Verification

- `cd web && npm test` exits `0` (CTAP2 crypto KATs, CBOR canonical encoding, OATH TLV/chaining, OTA chunk/abort framing, and WebSerial segment/magic validation tests pass).
- `cd web && npx tsc --noEmit` exits `0` with zero type errors.
