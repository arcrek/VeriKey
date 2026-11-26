# Code Standards & Testing Policy

## Engineering Conventions & Constraints

### Firmware (`ESP-IDF v6.1.1`, C17)

- **Explicit ESP-IDF v6.1.1 Component Dependencies:** Every component [`CMakeLists.txt`](../components/) must declare explicit modular driver dependencies (`esp_driver_gpio`, `esp_driver_i2c`, `esp_driver_spi`, `esp_driver_uart`, `nvs_flash`, `mbedtls`, `esp_partition`, `app_update`) rather than relying on the deprecated umbrella `driver` component.
- **Pin Guard Enforcement:** All hardware pin assignments belong exclusively in [`../main/board_pins.h`](../main/board_pins.h) and must pass `VERIKEY_ASSERT_PERIPH_PIN` compile-time `_Static_assert` checks. Never hardcode GPIO numbers inside component drivers.
- **Cryptographic & Secret Hygiene:**
  - Zeroize transient private scalars, unwrapped keys, PIN buffers, and APDU payloads immediately after use via `mbedtls_platform_zeroize()`, and register DRAM session cleanup via `verikey_zeroize_session_ram()` ([`../main/main.c`](../main/main.c)).
  - Serialize all `ADC1_CH4` (`VBAT_ADC`) reads behind `verikey_rng_lock_for_adc()` / `verikey_rng_unlock_after_adc()` ([`../components/verikey_crypto/include/verikey_crypto_hal.h`](../components/verikey_crypto/include/verikey_crypto_hal.h)) so SAR ADC sampling never starves or corrupts the ESP32-S3 hardware RNG.
  - Persist filesystem records through the 16-byte-aligned `canokey_lfs` wrapper and `verikey_lfs_encrypt_record()` / `verikey_lfs_decrypt_record()` (`AES-256-GCM` keyed from NVS with the record path as AAD) in [`../components/canokey_port/lfs_port.c`](../components/canokey_port/lfs_port.c).
- **Dual-Core Thread Safety:**
  - `CPU0` runs `usb_task` (TinyUSB stack and EP0 setup staging).
  - `CPU1` runs `canokey_task` (all `canokey-core` applet execution, CTAP2 CBOR management, LittleFS I/O, and WebUSB Dual-OTA flash writes).
  - Never invoke `canokey-core` state machines or flash writes directly from a TinyUSB ISR/callback on `CPU0`; hand off via atomic staging to `verikey_webusb_service()` / `device_usb_service()` on `CPU1` ([`../components/verikey_usb/usb_webusb_driver.c`](../components/verikey_usb/usb_webusb_driver.c)).
- **Deferred OTA Rollback Cancellation:** Never call `esp_ota_mark_app_valid_cancel_rollback()` unconditionally at the start of `app_main()`. Rollback cancellation is deferred inside `canokey_task` until the core loop runs cleanly and USB mounts when `VBUS` is present ([`../main/main.c`](../main/main.c)).

### Web Manager (`React 19`, `TypeScript 5.7`, `Vite 6`, `MUI v7`)

- **Strict Token Usage (Zero Raw Hex in Components):** Components in [`../web/src/components/`](../web/src/components/) and [`../web/src/views/`](../web/src/views/) must consume the 28 Material 3 tonal tokens from `theme.palette.m3` ([`../web/src/theme/m3-theme.ts`](../web/src/theme/m3-theme.ts)) with zero MD2 drop shadows (`shadows: none`).
- **Browser Secret & Memory Hygiene:**
  - Zeroize sensitive `Uint8Array` buffers (FIDO2 `pinToken`, ECDH shared secrets, raw PIN UTF-8 bytes, OATH Base32 secrets, and PBKDF2 keys) with `.fill(0)` inside `finally` blocks ([`../web/src/protocols/ctap2-crypto.ts`](../web/src/protocols/ctap2-crypto.ts), [`../web/src/protocols/oath-client.ts`](../web/src/protocols/oath-client.ts)).
  - Enforce the 5-minute inactivity auto-lock and pause live 30-second TOTP polling whenever `document.visibilityState === 'hidden'` so background tabs do not defeat the firmware's 5-minute `CONFIG_VERIKEY_IDLE_PIN_CLEAR_SEC` timer ([`../web/src/state/DeviceContext.tsx`](../web/src/state/DeviceContext.tsx)).
  - Gate the `?mock=1` development transport strictly behind `import.meta.env.DEV` so mock code paths cannot activate in production builds.
- **EP0 Control Mutex & Chunk Cap:** Serialize all WebUSB EP0 requests behind a single async mutex and cap `OTA_DATA` chunks to `<= 2048` bytes (below Linux/macOS/Windows `4096 B` `PAGE_SIZE` control transfer limits).

## Practical Testing Policy

Testing follows a risk-scoped, lowest-reliable-layer strategy: verify system-owned invariants and boundary contracts rather than retesting third-party framework internals.

### 1. Firmware Target Invariant Suite (`test_app/`)

- **Executable Owner:** [`../test_app/main/test_verikey_phase1.c`](../test_app/main/test_verikey_phase1.c)
- **Scope & Invariants Proven:**
  - `"VKSE050\0"` 32-byte Key-Reference Envelope encoding in `rsa_key_t.p`, zeroization of `q/dp/dq/qinv`, cross-applet AAD rejection, and single-bit MAC tamper detection.
  - Deterministic concurrency contention between 1,000 `random_buffer()` calls and `verikey_rng_lock_for_adc()` / `verikey_rng_unlock_after_adc()`.
  - `applets/admin` APDU rejection returning `0x6A82` (`SW_FILE_NOT_FOUND`).
  - 16-byte-aligned LittleFS mount and `AES-256-GCM` record encryption/decryption with record-ID AAD mismatch and ciphertext tamper rejection.
  - PSA `P-256` keygen/sign/ECDH, PSA `AES-256-CBC` round-trip, and RFC 8032 `Ed25519` test vectors.
  - Fail-closed rejection (`0x69`) of unsigned vendor OTA requests.

### 2. Web Manager Deterministic Unit & UI Safety Suite (`web/`)

- **Executable Owners:** [`../web/package.json`](../web/package.json) (`npm test` / `npx tsc --noEmit`), [`../web/src/protocols/ctap2-crypto.test.ts`](../web/src/protocols/ctap2-crypto.test.ts), [`../web/src/protocols/ctap2-client.test.ts`](../web/src/protocols/ctap2-client.test.ts), [`../web/src/protocols/oath-client.test.ts`](../web/src/protocols/oath-client.test.ts), [`../web/src/protocols/ota-and-flasher.test.ts`](../web/src/protocols/ota-and-flasher.test.ts), [`../web/src/state/DeviceContext.test.tsx`](../web/src/state/DeviceContext.test.tsx), [`../web/src/components/ui-safety-and-ax.test.tsx`](../web/src/components/ui-safety-and-ax.test.tsx)
- **Scope & Execution Rules:**
  - Run sequentially and deterministically without physical USB devices by driving [`../web/src/usb/mock-transport.ts`](../web/src/usb/mock-transport.ts).
  - Verify CTAP2 `PinProtocolV1`/`V2` ECDH/AES-256-CBC/HMAC-SHA-256 framing and `Ctap2Client` command/cache/error contracts, `DeviceContext` `pinToken` zeroization and error-recovery routing, OATH TLV/challenge-response/URI parsing, Ed25519-signed Dual-OTA state transitions (`0xABCD5432` magic check, `<= 2048 B` chunking, `OTA_ABORT`), NVS-preserving discrete WebSerial segment offsets (`0x0`, `0x10000`, `0x18000`, `0x20000` skipping `0x11000–0x17FFF`), and Material 3 destructive confirmation dialogs (`TouchPromptDialog`, two-step 10s FIDO2 reset, typed `WIPE` guard).

### 3. Host Signing CLI Unit Suite & Hardware-in-the-Loop Bench Verification (`scripts/`)

- **OTA Signing CLI Unit Owner:** [`../scripts/test_sign_ota.py`](../scripts/test_sign_ota.py) — runs in CI via the `test-signing-tool` job in [`../.github/workflows/firmware-build.yml`](../.github/workflows/firmware-build.yml) (`python3 -m unittest discover -s scripts -p 'test_*.py' -v`, gating the `release` job) to verify `0600` keygen permissions, `--key`/`--key-env` handling, SHA-256 digest Ed25519 signing/verification, and fail-closed rejection of tampered or malformed inputs.
- **Hardware-in-the-Loop Host Owner:** [`../scripts/verify_phase1_host.py`](../scripts/verify_phase1_host.py)
- **When to Run HIL:** Run purposefully on a host machine with a physical `ESP32-S3` connected over native USB OTG (`GPIO19/20`) whenever USB descriptors, TinyUSB endpoints, CCID/CTAPHID bridges, or applet routing change.
- **HIL Verification Gates:** Confirms `0x20A0:0x42D4` composite enumeration, CTAP2 `GetInfo` (`ES256 -7` and `EdDSA -8`), PC/SC CCID `SELECT` (`0x9000`) for OpenPGP/PIV/OATH, `0x6A82` rejection for both Admin AIDs (`F000000000`, `A00000084700000001`), and interactive `--test-fido2` `ClientPIN` + `MakeCredential` + `GetAssertion` signature verification.

## Definition of Done

Before committing or opening a pull request:

1. **Web changes (`web/**`):** Run `npm --prefix web run typecheck`, `npm --prefix web test`, and `npm --prefix web run build`; verify zero raw hex literals in components and intact `web/public/llms.txt`.
2. **Firmware & OTA signing changes (`main/**`, `components/**`, `CMakeLists.txt`, `sdkconfig.*`, `partitions.csv`, `scripts/sign_ota.py`, `scripts/test_sign_ota.py`):** Verify both matrix profiles defined in [`../.github/workflows/firmware-build.yml`](../.github/workflows/firmware-build.yml) (`headless-devkit` and `full-hardware`) compile cleanly on ESP-IDF `v6.1.1` with zero `_Static_assert` pin violations, and ensure the `test-signing-tool` suite (`python3 -m unittest discover -s scripts -p 'test_*.py' -v`) passes.
