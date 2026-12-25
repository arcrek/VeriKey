---
phase: 3
title: "Phase 3: CTAP 2.1 Built-in UV (CP 0x06/0x07), Dynamic GetInfo & BioEnrollment (0x09/0x40)"
status: pending
priority: P1
effort: "12h"
dependencies: [1, 2]
---

# Phase 3: CTAP 2.1 Built-in UV (`CP 0x06/0x07`), Dynamic `GetInfo` & `BioEnrollment` (`0x09/0x40`)

> **Pre-condition:** Phase 1 (Gate 0 approved + `canokey-core` fork/patch policy confirmed) and Phase 2 (`verikey_bio_hal.h` + `biometric_gate.c` green).

## Goal

Patch `external/canokey-core` (via user's forked submodule) to implement full CTAP 2.1 YubiKey Bio semantics: dynamic `GetInfo` (`uv`, `bioEnroll`, `userVerificationMgmtPreview`, `uvModality`, `maxTemplateFriendlyName`), `ClientPIN` `0x06` (`getPinUvAuthTokenUsingUvWithPermissions`, strictly scoped to `mc | ga` only!) and `0x07` (`getUVRetries`), `authenticatorBioEnrollment` (`0x09` + preview alias `0x40`, strictly gated on PIN-derived `be` permission), and Factory Reset biometric wipe.

## Context & Verified Codebase Findings (Exact Lines)

<!-- Red-Team Session 1: Applied Findings #1, #3, #5, #6, #7, #8, #10, #13, #14 -->
- **`GetInfo` static CBOR generator (`components/canokey_port/CMakeLists.txt:20-36`, `external/canokey-core/scripts/gen_ctap_get_info.py:107-260`, `external/canokey-core/applets/ctap/ctap.c:2508-2571`):**
  - Top-level map header is currently hardcoded to 21 entries (22 with `forcePINChange`); `options` map header is hardcoded to 9 entries. Note: CBOR map header switches from 1 byte (`<= 23`) to 2 bytes (`0xB8, N` for `>= 24`) — `ctap.c:2522-2524` must emit the top-level map header dynamically via `cbor_put_map_header_inline()` instead of reusing `sizeof(cbor_gi_prefix_before_versions)`.
  - **Critical buffer limit verified (`ctap.c:146-160`):** `CTAP_CONST_STREAM_MAX_SEGMENTS = 24` is ALREADY saturated at **24 / 24 segments** when `CTAP_RESTRICT_ALGORITHMS=0` and `cfg.force_pin_change != 0`! To stay `<= 544 B` (`APPLET_SHARED_BUFFER_LENGTH`) on **BOTH 32-bit ESP32-S3 AND 64-bit host tests** (`external/canokey-core/test/`), either coalesce segments to `<= 27` (`27*16 + 40 + 64 = 536 B <= 544 B`) or pack segment `len` as `uint16_t` / index into static table.
- **`ClientPIN` & PUAT internals (`ctap-internal.h:159-182`, `ctap-parser.c:1250-1424`, `ctap.c:87, 1051-1058, 1421-1442, 2573-2779`, `secret.c:16-88`):**
  - `ctap-parser.c:1267-1297` overwrites duplicate CBOR map keys; `ctap-parser.c:1363-1366` explicitly rejects `CP_PERMISSION_BE (0x08)` with `CTAP2_ERR_UNAUTHORIZED_PERMISSION`.
  - `ctap_client_pin()` switch (`ctap.c:2587-2776`) currently has **no `default:` case** and only handles `0x01–0x05` and `0x09`.
  - `ctap_poweroff()` (`ctap.c:1051-1058`) does NOT currently call `cp_reset_pin_uv_auth_token()` — must be fixed so PUAT never leaks across idle clear, detach, or transport handoffs.
  - `secret.c:27` enforces **`PIN_UV_AUTH_TOKEN_TIMEOUT_MS = 30000` (30 s inactivity)**; blocking bio enrollment prompts must refresh `timeout_value` after sample capture completes so multi-sample enrollment does not abort mid-wizard.
  - `ctap_make_credential` (`ctap.c:1894-1901`) and `ctap_get_assertion` (`ctap.c:2157-2164`) currently reject `options.uv == OPTION_TRUE` with `CTAP2_ERR_INVALID_OPTION` — must be updated to CTAP 2.0/2.1 Step 11.2 / 6.2.
- **LittleFS & `applet_session_scratch.buffer` budget (`partitions.csv:8`, `applet-scratch.h:30`, `ctap.c:245, 1060-1117, 3588-3674`):**
  - Partition is 256 KiB (64 × 4 KiB blocks), 64 KiB reserve -> ~192 KiB usable. Raw `canokey_lfs` is unencrypted, so `"ctap_bio"` **MUST** use `verikey_lfs_encrypt_record()` / `verikey_lfs_decrypt_record()` (AES-256-GCM).
  - `applet_session_scratch.buffer` is fixed at **544 B** (`ctap.c:3665` shifts `memmove(encode_buf + 1, encode_buf, cbor_len)` -> max `543 B` CBOR payload). Unpaginated `enumerateEnrollments (0x04)` MUST either stream via `CTAPHID_TxSource` OR enforce `VERIKEY_BIO_MAX_TEMPLATES = 10` with `maxTemplateFriendlyName = 32` (`10 * 41 + 3 = 413 B <= 543 B`, checked by `_Static_assert`), and `cbor_encoder_init` must pass `encode_buf_size - 1`.
  - `ctap_install()` (`ctap.c:1060-1117`) runs during `verikey_lfs_init()` (`main.c:126`, BEFORE `verikey_bio_init()`). `device_bio_reset()` inside `ctap_install()` MUST be guarded strictly by `if (reset)`.

## Requirements

### Platform Hook Seam Inside `canokey-core`
- [ ] Add weak biometric platform hooks in `external/canokey-core/include/device.h` (implemented strongly in `components/canokey_port/bio_port.c` delegating to `verikey_bio_hal.h` + `biometric_gate.c`):
  - `device_bio_is_supported()`, `device_bio_get_enrolled_count()`, `device_bio_get_uv_retries()`, `device_bio_get_sensor_info(...)`
  - `device_bio_verify_uv(uint8_t entry)` (invokes `biometric_gate` 1:N match with 100 ms `CTAPHID_KEEPALIVE(UPNEEDED)` & `CTAPHID_CANCEL` handling)
  - `device_bio_enroll_begin(...)`, `device_bio_enroll_next(...)`, `device_bio_enroll_cancel()`
  - `device_bio_delete_slot(uint16_t slot)`, `device_bio_reset()`, `device_bio_on_pin_verified()` (resets `uv_retries = 5` after successful PIN verification, matching YubiKey Bio!)

### Dynamic `GetInfo` (`0x04`)
- [ ] Update `external/canokey-core/scripts/gen_ctap_get_info.py` and `ctap_prepare_get_info_stream()` (`ctap.c:2510-2571`):
  - Keep `sizeof(CTAP_const_stream_state) <= APPLET_SHARED_BUFFER_LENGTH` (544 B) on **both 32-bit ESP32-S3 and 64-bit host tests** (by keeping coalesced `CTAP_CONST_STREAM_MAX_SEGMENTS <= 27` or packing `uint16_t` lengths).
  - Emit the top-level CBOR map header dynamically via `cbor_put_map_header_inline(state, top_level_count)` followed by key `0x01` (fixing the 24-entry 2-byte CBOR header truncation bug when `forcePINChange=1`).
  - Include dynamic `options` entries (sorted canonically by UTF-8 byte length then lexicographically) when `device_bio_is_supported()`:
    - `"uv"`: `true` if `enrolled_count > 0 && sensor_healthy`, else `false`.
    - `"bioEnroll"`: `true` if `enrolled_count > 0`, else `false`.
    - `"userVerificationMgmtPreview"`: matches `"bioEnroll"`.
    - Omit `"uvBioEnroll"` and `"uvAcfg"` (explicitly signaling PIN is mandatory for bio enrollment & config!).
  - Include top-level key **`0x12` (`uvModality = 0x00000002` fingerprint internal)** per CTAP 2.1 §6.4. **Do NOT put `uvModality` at `0x11`** (`0x11` is `preferredPlatformUvAttempts`, optional) and **do NOT put `maxTemplateFriendlyName` at `0x13`** (`0x13` is `certifications` Map; `maxTemplateFriendlyName` belongs at key **`0x08`** of `getFingerprintSensorInfo 0x07`).

### `ClientPIN` (`0x06`) Built-in UV, Direct `options.uv=true`, & Strict Permission Scoping
- [ ] In `secret.c` / `secret.h`: add `bool token_from_pin` state alongside `pin_token[32]`, cleared & zeroized on `cp_reset_pin_uv_auth_token()`, exposed via `cp_is_token_from_pin()`, and add `cp_refresh_pin_uv_auth_token_timeout()` for post-prompt timer rollover during blocking operations.
- [ ] Call `cp_reset_pin_uv_auth_token()` inside **`ctap_poweroff()`** (`ctap.c:1051-1058`) so PUAT state (`pin_token`, `in_use`, `token_from_pin`, `permissions`) is always zeroized on 5-minute idle clear, USB unmount, shutdown, and transport handoffs.
- [ ] Update `ctap-parser.c:1267-1297, 1363-1366`: reject duplicate CBOR map keys in `parse_client_pin_impl()`, allow `CP_PERMISSION_BE (0x08)` in `ClientPIN` parser, and parse required params for subcommands `0x06` and `0x07`.
- [ ] Enforce WebUSB pre-unlock `ClientPIN` subcommand restrictions **inside `ctap_client_pin()` after full CBOR parsing** (when `device_is_webusb_locked()` is true, allow ONLY `0x01`, `0x02`, `0x03`, `0x05`, `0x09` — blocking duplicate-key CBOR bypasses of `0x04`/`0x06`/`0x07`).
- [ ] In `ctap_client_pin()` (`ctap.c:2587-2776`):
  - Add `default: return CTAP2_ERR_INVALID_SUBCOMMAND;`.
  - On `0x05` / `0x09` (PIN auth): after valid PIN verification, mark `token_from_pin = true` and call `device_bio_on_pin_verified()` (restores `uv_retries = 5` so PIN recovers a 5-strike UV lockout!).
  - Add `CP_CMD_GET_UV_RETRIES (0x07)`: return `{5: device_bio_get_uv_retries()}`.
  - Add `CP_CMD_GET_PIN_UV_AUTH_TOKEN_USING_UV_WITH_PERMISSIONS (0x06)`:
    1. **Strict Anti-MITM Permission Guard:** If `cp.permissions == 0` or `(cp.permissions & ~(CP_PERMISSION_MC | CP_PERMISSION_GA)) != 0` -> immediately return `CTAP2_ERR_UNAUTHORIZED_PERMISSION (0x40)`! Never issue UV tokens for `CM`, `BE`, `LBW`, or `ACFG`.
    2. Require `device_bio_get_enrolled_count() > 0` (else `CTAP2_ERR_OPERATION_DENIED`).
    3. Require `device_bio_get_uv_retries() > 0` (else `CTAP2_ERR_UV_BLOCKED (0x3C)`).
    4. Run `device_bio_verify_uv(WAIT_ENTRY_CTAPHID)` (pre-decrements `uv_retries`, checks anti-swap + `TOUCH_IRQ` + 1:N match + active `"ctap_bio"` slot, streams keepalive, honors cancel -> `CTAP2_ERR_KEEPALIVE_CANCEL (0x2D)` or timeout -> `CTAP2_ERR_USER_ACTION_TIMEOUT (0x2F)`).
    5. On mismatch -> return `CTAP2_ERR_UV_BLOCKED (0x3C)` if retries hit 0, else `CTAP2_ERR_UV_INVALID (0x3F)`.
    6. On match -> `cp_reset_pin_uv_auth_token()`, `cp_begin_using_uv_auth_token(true)` (`user_present = true` for 1-touch!), set `token_from_pin = false`, set `permissions` + `rpId`, return `{2: encrypted_token}`.
- [ ] Implement CTAP 2.0/2.1 inline built-in UV in **`ctap_make_credential` (`ctap.c:1894-1963`, Step 5.c / 11.2)** and **`ctap_get_assertion` (`ctap.c:2157-2186`, Step 4.c / 6.2)**: when `options.uv == OPTION_TRUE` and `pinUvAuthParam` is absent and `device_bio_get_enrolled_count() > 0`, invoke `device_bio_verify_uv()`, set `uv = true` and `up = true`, skip redundant `WAIT()`, and satisfy `alwaysUv` (otherwise return `CTAP2_ERR_INVALID_OPTION` when 0 templates enrolled).
- [ ] In `ctap_credential_management` (`ctap.c:2942`), `ctap_config` (`ctap.c:3324`), `ctap_large_blobs` (`ctap.c:3525`), and `ctap_bio_enrollment`: assert `cp_is_token_from_pin() == true` in addition to `cp_verify_pin_token()` and `cp_has_permission()` (defense-in-depth double guard!).
- [ ] In `verify_pin_uv_auth_token()` (`ctap.c:1423`): gate `!consecutive_pin_counter` check with `if (cp_is_token_from_pin() && !consecutive_pin_counter) return CTAP2_ERR_PIN_AUTH_BLOCKED;`.
- [ ] Guard `send_keepalive_during_processing()` (or add `CTAP_SRC_WEBUSB`) so `KEEPALIVE()` never emits HID packets onto EP `0x81` when `verikey_transport_current() == VERIKEY_TRANSPORT_USB_WEBUSB`.

### `authenticatorBioEnrollment` (`0x09` + Preview Alias `0x40`)
- [ ] Define `CTAP_BIO_ENROLLMENT (0x09)` and `CTAP_BIO_ENROLLMENT_PRE (0x40)` in `ctap-internal.h` and dispatch both in `ctap_process_cbor()` (`ctap.c:3605-3657`) to `ctap_bio_enrollment()`. Initialize `CborEncoder` with `encode_buf_size - 1` (`543 B`) so `memmove(encode_buf + 1, ...)` never overruns `applet_session_scratch.buffer`.
- [ ] Implement CBOR parser in `ctap-parser.c` for keys `0x01` (`modality`), `0x02` (`subCommand`), `0x03` (`subCommandParams`: `0x01 templateId`, `0x02 templateFriendlyName`, `0x03 timeoutMilliseconds`), `0x04` (`pinUvAuthProtocol`), `0x05` (`pinUvAuthParam`), `0x06` (`getModality`).
- [ ] Implement all 7 CTAP 2.1 subcommands:
  - `getModality=true` -> `{1: 0x01}` (unauthenticated).
  - `0x07` `getFingerprintSensorInfo` -> `{1: 0x01, 2: 0x01, 3: maxSamplesForEnroll, 8: 32 (maxTemplateFriendlyName)}` (unauthenticated; `0x08` per CTAP 2.1 §6.7.2).
  - `0x03` `cancelCurrentEnrollment` -> abort active enrollment cleanly (unauthenticated per CTAP 2.1).
  - `0x01` `enrollBegin`, `0x02` `enrollCaptureNextSample`, `0x04` `enumerateEnrollments`, `0x05` `setFriendlyName`, `0x06` `removeEnrollment`: **ALL** require valid `pinUvAuthParam` verified via `cp_is_token_from_pin() == true && cp_has_permission(CP_PERMISSION_BE)` over canonical `modality || subCommand || raw_subCommandParams_cbor`. Refresh PUAT timeout via `cp_refresh_pin_uv_auth_token_timeout()` immediately after each blocking sample capture finishes.
<!-- Updated: Validation Session 1 - Locked user fork of canokey-core & 32B maxTemplateFriendlyName (no CBOR streamer) -->
  - Enforce `MAX_TEMPLATES = 10` (`CTAP2_ERR_FP_DATABASE_FULL 0x17` when full) and **`maxTemplateFriendlyName = 32` B UTF-8** (worst-case `enumerateEnrollments` = `413 B <= 543 B`, strictly enforced by `_Static_assert` — no custom CBOR streamer needed), store `"ctap_bio"` **exclusively via `verikey_lfs_encrypt_record()`**, and stream keepalives during capture.
- [ ] Hook `device_bio_enroll_cancel()` into `ctap_deselect()`, `ctap_poweroff()`, and `verikey_webusb_on_unmount()` so mid-enrollment teardown never strands `ZW111`.
- [ ] Hook `if (reset) device_bio_reset();` inside `ctap_install(uint8_t reset)` (`ctap.c:1060-1117`, strictly guarded by `if (reset)` so `verikey_lfs_init()` boot-time `ctap_install(0)` never touches uninitialized `UART_NUM_1`), and wire `ctap_wait_for_long_reset_touch()` to `GPIO1` long-press (or disable `longTouchForReset`).

## Files to Create / Modify

- Create: `components/canokey_port/bio_port.c` (implements strong `device_bio_*` hooks bridging `canokey-core` to `verikey_bio_hal.h`, `biometric_gate.c`, and `ctap_bio` metadata storage)
- Modify: `components/canokey_port/CMakeLists.txt` (add `bio_port.c`, add `REQUIRES verikey_biometric`)
- Modify (in forked `external/canokey-core`):
  - `include/device.h` (weak `device_bio_*` prototypes)
  - `scripts/gen_ctap_get_info.py` (dynamic bio/UV split markers + map headers)
  - `applets/ctap/ctap-internal.h` (`0x09`/`0x40`, `CP_CMD 0x06/0x07`, bio param/response constants, `BIO_META_FILE`)
  - `applets/ctap/ctap-parser.c` (allow `CP_PERMISSION_BE`, parse `CP 0x06/0x07` and `BioEnrollment 0x09/0x40`)
  - `applets/ctap/secret.h`, `applets/ctap/secret.c` (`token_from_pin` tracking + `cp_is_token_from_pin()` + `cp_verify_pin_token_pin_only()`)
  - `applets/ctap/ctap.c` (32/64-bit-safe `CTAP_const_stream_state` `<= 544 B`, dynamic `GetInfo` map header + `0x12` `uvModality`, `CP 0x06/0x07`, inline `options.uv=true`, `ctap_bio_enrollment()` with `encode_buf_size - 1`, `ctap_poweroff()` PUAT wipe, `if (reset) device_bio_reset()`, defense-in-depth `cp_is_token_from_pin()` checks on `CM`/`Config`/`LB`/`BE`)

## Tasks & Steps

1. Fork `canokeys/canokey-core` to the user's GitHub repository (`verikey-ctap21-bio` branch) and update `.gitmodules` to point directly to the fork.
2. Implement `device_bio_*` weak hooks in `canokey-core/include/device.h` and strong implementations in `components/canokey_port/bio_port.c` (including mandatory `verikey_lfs_encrypt_record()` `"ctap_bio"` metadata CRUD).
3. Update `gen_ctap_get_info.py` + `ctap.c` (keeping `sizeof(CTAP_const_stream_state) <= 544 B` on both 32-bit and 64-bit, dynamic top-level map header, `0x12` `uvModality`) and verify `ctap_prepare_get_info_stream` encodes valid canonical CBOR across all 4 states (`{pin=0,bio=0}`, `{pin=1,bio=0}`, `{pin=1,bio=1}`, `{alwaysUv=1,forcePinChange=1}`).
4. Implement `CP_CMD 0x06` (strict `{mc, ga}` mask + `user_present=true` + `token_from_pin=false`), `CP_CMD 0x07` (`uvRetries`), `options.uv == OPTION_TRUE` inline UV in `MakeCredential`/`GetAssertion`, and `ctap_poweroff()` PUAT zeroization; verify 1-touch WebAuthn Passkey login (`FLAGS_UV=1`) with zero PIN prompt.
5. Implement `authenticatorBioEnrollment (0x09/0x40)` parser + 7 subcommands (`maxTemplateFriendlyName=32` at key `0x08`, `encode_buf_size - 1` guard) + `if (reset) device_bio_reset()` + teardown `device_bio_enroll_cancel()`; verify with `fido2-token -S -e`, `-L`, `-D` over CTAPHID.

## Todo

- [ ] Configure `canokey-core` fork/submodule and implement `components/canokey_port/bio_port.c`
- [ ] Update `CTAP_const_stream_state` (`<= 544 B` on 32/64-bit) & dynamic `GetInfo` (`0x12` `uvModality`, dynamic map header)
- [ ] Implement `CP_CMD 0x06` (strict `{mc,ga}` mask), `0x07`, inline `options.uv=true`, `token_from_pin`, & `ctap_poweroff()` wipe
- [ ] Implement `authenticatorBioEnrollment` (`0x09` + `0x40`, `maxTemplateFriendlyName=32` at `0x08`) and AEAD `"ctap_bio"` persistence
- [ ] Hook `if (reset) device_bio_reset()` + teardown `device_bio_enroll_cancel()` and verify via `fido2-token`

## Verification

```bash
# Firmware build (both profiles) checking _Static_assert(sizeof(CTAP_const_stream_state) <= APPLET_SHARED_BUFFER_LENGTH)
idf.py -B build_devkit -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.devkit" build
idf.py -B build_full -DSDKCONFIG_DEFAULTS="sdkconfig.defaults" build
# Host CTAP 2.1 Bio verification via libfido2
fido2-token -I /dev/hidrawX    # verify options: uv, bioEnroll, userVerificationMgmtPreview; uvModality=2
fido2-token -S -e /dev/hidrawX # enroll finger (requires PIN)
fido2-token -L -e /dev/hidrawX # list enrolled templates
```

## Success Criteria

- `GetInfo` returns valid canonical CBOR with dynamic `uv`/`bioEnroll` flipping `false -> true` upon first enrollment and back to `false` when last template is deleted or reset.
- `CP_CMD 0x06` issues 1-touch `MC`/`GA` tokens (`FLAGS_UV=1`, no second touch prompt) and strictly returns `0x40` (`UNAUTHORIZED_PERMISSION`) for any request containing `CM`, `BE`, `LBW`, or `ACFG`.
- `fido2-token` enroll/list/rename/delete flows succeed end-to-end; FIDO2 Reset wipes all ZW111 slots.

## Risk Assessment

- **CBOR Canonical Key Ordering in `GetInfo`:** CTAP 2.1 requires integer map keys sorted numerically and text option keys sorted by UTF-8 byte length then lexicographically (`uv` [len 2], `rk` [len 2] -> `"rk"` < `"uv"`; `"bioEnroll"` [len 9] between `"authnrCfg"` and `"clientPin"`). Must verify output with strict CBOR decoder (`python-fido2` + `cbor2` + `libfido2`).
- **Mid-Enrollment Timeout or Cancel (`CTAPHID_CANCEL` / WebUSB `0x20`):** Enrollment state must cleanly abort and free temporary buffers without stranding ZW111 in capture mode.
