# Code Standards & Testing Policy

## Engineering Conventions & Constraints

### Unified Pure-C Core & Modules (`firmware/core/`, `firmware/modules/`, C11/C17)

- **Zero Vendor SDK Includes:** Files under [`../firmware/core/`](../firmware/core/) and [`../firmware/modules/`](../firmware/modules/) must NEVER include `esp_err.h`, `freertos/`, `zephyr/`, `stm32u5xx`, or `psa/crypto.h`. All platform interactions route through [`../firmware/core/include/`](../firmware/core/include/) using `vk_err_t`.
- **Numeric `0`/`1` Configuration Macros:** Always check feature and security toggles with `#if defined(VK_CFG_...) && (VK_CFG_... == 1)` (especially `VK_CFG_ALLOW_UNSIGNED_OTA`) — never `#ifdef`.
- **Fail-Closed Persistent Storage:** Pre-mount KV stores (`vk_kv_*`, `vk_plat_cfg_*`) must live outside `canokey_lfs` and fail closed on flash/NVS errors with zero silent ephemeral RAM key fallback.
- **Lock-Free USB Unmount & Symmetric Lease:** USB callbacks/ISRs must never take mutexes or reset `canokey-core` state directly; they queue atomic unmount flags drained on the core task thread, which enforces symmetric transport leases across all 4 transports (`CTAPHID`, `CCID`, `WebUSB`, `NFC`) and expires stalled `0x61xx` chains after 5 seconds.

### `ESP32-S3` Port (`firmware/ports/esp32s3/`, `ESP-IDF v6.1.1`)

- **Explicit ESP-IDF v6.1.1 Component Dependencies:** [`../firmware/ports/esp32s3/components/verikey_fw/CMakeLists.txt`](../firmware/ports/esp32s3/components/verikey_fw/CMakeLists.txt) declares explicit modular driver dependencies (`esp_driver_gpio`, `esp_driver_i2c`, `esp_adc`, `nvs_flash`, `mbedtls`, `esp_partition`, `app_update`) rather than relying on the deprecated umbrella `driver` component.
- **Pin Guard Enforcement:** All hardware pin assignments belong exclusively in [`../firmware/ports/esp32s3/main/board_pins.h`](../firmware/ports/esp32s3/main/board_pins.h) and must pass `VERIKEY_ASSERT_PERIPH_PIN` compile-time `_Static_assert` checks. Never hardcode GPIO numbers inside HAL drivers.
- **Cryptographic & Secret Hygiene:**
  - Zeroize transient private scalars, unwrapped keys, PIN buffers, and APDU payloads immediately after use via `vk_zeroize()`, and register DRAM session cleanup via `vk_zeroize_session_ram()` ([`../firmware/ports/esp32s3/main/main.c`](../firmware/ports/esp32s3/main/main.c)).
  - Serialize all `ADC1_CH4` (`VBAT_ADC`) reads behind `vk_rng_lock_for_adc()` / `vk_rng_unlock_after_adc()` ([`../firmware/ports/esp32s3/hal/esp_crypto_psa.c`](../firmware/ports/esp32s3/hal/esp_crypto_psa.c)) so SAR ADC sampling never starves or corrupts the ESP32-S3 hardware RNG.
  - Delegate LittleFS record encryption to managed `vk_crypto_lfs_encrypt()` / `vk_crypto_lfs_decrypt()` (`AES-256-GCM` with record path AAD) so raw master key bytes never cross into `firmware/core/` ([`../firmware/core/canokey/vk_lfs_core.c`](../firmware/core/canokey/vk_lfs_core.c)).
- **Deferred OTA Rollback Cancellation:** Never call `vk_ota_confirm_boot_health()` unconditionally at boot or solely on `!vbus_present`. Confirmation is deferred inside `canokey_task` until the core loop runs cleanly and either USB mounts or the user explicitly confirms via physical `BTN_OK` on battery boot ([`../firmware/ports/esp32s3/main/main.c`](../firmware/ports/esp32s3/main/main.c)).

### Web Manager (`React 19`, `TypeScript 5.7`, `Vite 6`, `MUI v7`)

- **Strict Token Usage (Zero Raw Hex in Components):** Components in [`../web/src/components/`](../web/src/components/) and [`../web/src/views/`](../web/src/views/) must consume the 28 Material 3 tonal tokens from `theme.palette.m3` ([`../web/src/theme/m3-theme.ts`](../web/src/theme/m3-theme.ts)) with zero MD2 drop shadows (`shadows: none`).
- **Browser Secret & Memory Hygiene:**
  - Zeroize sensitive `Uint8Array` buffers (`pinToken`, ECDH shared secrets, raw PIN UTF-8 bytes, OATH Base32 secrets, PBKDF2 keys) with `.fill(0)` inside `finally` blocks ([`../web/src/protocols/ctap2-crypto.ts`](../web/src/protocols/ctap2-crypto.ts), [`../web/src/protocols/oath-client.ts`](../web/src/protocols/oath-client.ts)).
  - Enforce the 5-minute inactivity auto-lock and pause live 30-second TOTP polling whenever `document.visibilityState === 'hidden'` ([`../web/src/state/DeviceContext.tsx`](../web/src/state/DeviceContext.tsx)).
  - Gate the `?mock=1` development transport strictly behind `import.meta.env.DEV`.
- **EP0 Control Mutex & Chunk Cap:** Serialize all WebUSB EP0 requests behind a single async mutex and cap `OTA_DATA` chunks to `<= 2048` bytes.

## Practical Testing Policy

Testing follows a risk-scoped, lowest-reliable-layer strategy: verify system-owned invariants and boundary contracts rather than retesting third-party framework internals.

### 1. Linux Host-Sim Core & Module Suite (`firmware/host_sim/`)

- **Executable Owner:** [`../firmware/host_sim/test_core_and_modules.c`](../firmware/host_sim/test_core_and_modules.c)
- **Scope & Invariants Proven:**
  - Consolidated RFC 8032 `Ed25519` sign + verify (including canonical-S and tamper rejection).
  - `"VKSE050\0"` 32-byte Key-Reference Envelope and RSA `rsa_key_t.p` zeroization / tamper rejection.
  - 76-byte `OTA_INFO (0x30)` v2 layout and atomic `detected_features` updates.
  - Domain-separated `"VeriKey-OTA-v2"` Ed25519 acceptance, cross-preset rejection, and fail-closed `0x69` rejection of all-zero unsigned OTA when `VK_CFG_ALLOW_UNSIGNED_OTA == 0`.
  - WebUSB `admin` rejection (`0x6A82`), OATH AID allowlist, transport reset clearing `s_oath_selected`, and 5-second `0x61xx` chain expiry.
  - Fresh-Edge `BTN_OK` pre-held rejection and hybrid OLED boot-probe NACK fallback clearing `VK_FEAT_OLED`.

### 2. Firmware Target Invariant Suite (`test_app/`)

- **Executable Owner:** [`../test_app/main/test_verikey_phase1.c`](../test_app/main/test_verikey_phase1.c)
- **Scope & Invariants Proven:**
  - `"VKSE050\0"` 32-byte Key-Reference Envelope encoding in `rsa_key_t.p`, zeroization of `q/dp/dq/qinv`, cross-applet AAD rejection, and single-bit MAC tamper detection.
  - Deterministic concurrency contention between 1,000 `random_buffer()` calls and `vk_rng_lock_for_adc()` / `vk_rng_unlock_after_adc()`.
  - `applets/admin` APDU rejection returning `0x6A82` (`SW_FILE_NOT_FOUND`).
  - 16-byte-aligned LittleFS mount and managed `AES-256-GCM` record encryption/decryption with record-ID AAD mismatch and ciphertext tamper rejection.
  - PSA `P-256` keygen/sign/ECDH, PSA `AES-256-CBC` round-trip, and RFC 8032 `Ed25519` sign + verify test vectors.
  - Fail-closed rejection (`0x69`) of unsigned vendor OTA requests.

### 3. Web Manager Deterministic Unit & UI Safety Suite (`web/`)

- **Executable Owners:** [`../web/package.json`](../web/package.json) (`npm test` / `npx tsc --noEmit`) and `web/src/**/*.test.ts(x)`.
- **Scope & Execution Rules:** Runs sequentially without physical USB devices via [`../web/src/usb/mock-transport.ts`](../web/src/usb/mock-transport.ts).

### 4. Host Signing CLI Unit Suite & Hardware-in-the-Loop Bench Verification (`scripts/`)

- **OTA Signing CLI Unit Owner:** [`../scripts/test_sign_ota.py`](../scripts/test_sign_ota.py) — runs in CI via `test-signing-tool` in [`../.github/workflows/firmware-build.yml`](../.github/workflows/firmware-build.yml).
- **Hardware-in-the-Loop Host Owner:** [`../scripts/verify_phase1_host.py`](../scripts/verify_phase1_host.py)
- **HIL Verification Gates:** Confirms `0x20A0:0x42D4` composite enumeration, CTAP2 `GetInfo` (`ES256 -7` and `EdDSA -8`), PC/SC CCID `SELECT` (`0x9000`) for OpenPGP/PIV/OATH, `0x6A82` rejection for both Admin AIDs, `--check-ota-info` 76-byte WebUSB `OTA_INFO` v2 validation, and interactive `--test-fido2` signature verification.

## Definition of Done

Before committing or opening a pull request:

1. **Web changes (`web/**`):** Run `npm --prefix web run typecheck`, `npm --prefix web test`, and `npm --prefix web run build`; verify zero raw hex literals in components and intact `web/public/llms.txt`.
2. **Firmware & OTA signing changes (`firmware/**`, `test_app/**`, `scripts/sign_ota.py`, `scripts/test_sign_ota.py`):** Verify SDK-include hygiene (`grep` 0 matches), Linux `host-sim` CTest suite, both `ESP32-S3` matrix profiles (`esp32s3-headless` and `esp32s3-full`) in [`../.github/workflows/firmware-build.yml`](../.github/workflows/firmware-build.yml), and `test-signing-tool`.
