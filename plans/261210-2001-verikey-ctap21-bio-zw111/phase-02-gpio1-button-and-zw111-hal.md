---
phase: 2
title: "Phase 2: Dedicated GPIO1 Button, verikey_bio_hal Seam & HLK-ZW111 Anti-Swap Driver"
status: pending
priority: P1
effort: "10h"
dependencies: [1]
---

# Phase 2: Dedicated GPIO1 Button, `verikey_bio_hal` Seam & `HLK-ZW111` Anti-Swap Driver

> **Pre-condition:** Phase 1 (Gate 0 Bench-Probe) completed and Path A / Path B explicitly approved by user.

## Goal

Decouple User Presence confirmation from `GPIO0 BOOT` onto a dedicated active-low tactile switch on `GPIO1`, introduce the narrow capability-aware `verikey_bio_hal.h` boundary, and implement `components/verikey_biometric` (`zw111_driver.c` + `biometric_gate.c`) with anti-swap module pairing, persistent 5-strike UV lockout, leak-free `GPIO38` power control, and zero template egress.

## Context & Verified Codebase Surfaces

- **All `VERIKEY_PIN_BTN_OK` / `GPIO0` / `GPIO1` sites verified:**
  - `main/board_pins.h:22-27, 78-89` (currently maps `BTN_OK` to `GPIO_NUM_0` when `CONFIG_VERIKEY_HEADLESS_DEVKIT=y` and `GPIO_NUM_1` when `n`).
  - `components/verikey_ui/input_buttons.c:35-42, 76-83, 122-130, 156, 177-186` (only `s_btns[0]` enabled in headless mode; prompt string prints `"Press BOOT (GPIO0)"`).
  - `components/verikey_ui/session_power.c:53-67, 211-222` (drives `GPIO38` LOW at boot via `init_peripheral_enable_pins()` even when `CONFIG_VERIKEY_HEADLESS_DEVKIT=y`!).
  - `scripts/verify_phase1_host.py:166, 184` (prompt text references `"press BOOT (GPIO0)"`).
- **All `verikey_ui_prompt_confirm` callers verified (3 total):**
  1. `components/canokey_port/device_port.c:237` — `verikey_uv_request()`
  2. `components/verikey_usb/usb_webusb_driver.c:377` — `webusb_handle_session_unlock()`
  3. `components/verikey_usb/verikey_ota.c:649` — `verikey_ota_webusb_begin()`
- **All `verikey_uv_request` callers verified (2 total):**
  1. `components/canokey_port/device_port.c:292` — `__wrap_wait_for_user_presence()`
  2. `components/canokey_port/device_port.c:329` — `strong_user_presence_test()`
- **NVS / Flash Encryption context:** `partitions.csv` already reserves `nvs` + `nvs_keys` (encrypted NVS activates with Flash Encryption in Thesis hardening). Bio persistent state uses dedicated NVS namespace `"vk_bio"` (not colliding with `"vk_lfs"` or Trust M `"trustm_*"`).

## Requirements

<!-- Red-Team Session 1: Applied Findings #1, #4, #7, #10, #12, #13, #14 -->
### Dedicated `GPIO1` Button (Zero `GPIO0 BOOT` UP)
- [ ] Add `CONFIG_VERIKEY_DEDICATED_BTN_OK` (default `y` in `sdkconfig.defaults` and `sdkconfig.devkit`, mapping `VERIKEY_PIN_BTN_OK` to `GPIO_NUM_1` even when `CONFIG_VERIKEY_HEADLESS_DEVKIT=y`) and tighten `_Static_assert` in `main/board_pins.h` so `VERIKEY_PIN_BTN_OK != GPIO_NUM_0` whenever `CONFIG_VERIKEY_DEDICATED_BTN_OK=y`.
- [ ] Update `components/verikey_ui/input_buttons.c` log/prompt strings (`"Press OK (GPIO1)"` instead of `BOOT (GPIO0)`) while preserving fresh-edge 40 ms debounce (holding button before prompt opens never auto-confirms).
- [ ] Extend `verikey_uv_policy_t` in `components/canokey_port/include/verikey_canokey_port.h:24-28` to define `VERIKEY_UV_POLICY_BUTTON_ONLY` (dedicated `GPIO1` button strictly — used for **all** `__wrap_wait_for_user_presence()` callers including `CTAP_RESET 0x07`, PIV `9C`, OpenPGP `PSO:CDS`, touch-OATH, post-PIN FIDO2 UP, WebUSB `SESSION_UNLOCK`, and `verikey_ota_webusb_begin()` [`verikey_ota.c:649`]). Keep `VERIKEY_UV_POLICY_BIOMETRIC` exclusively for `device_bio_verify_uv()`. Also acquire `VERIKEY_TRANSPORT_USB_WEBUSB` in `verikey_ota_webusb_begin()` and wire `ctap_wait_for_long_reset_touch()` to `GPIO1` long-press (or disable `CONFIG_CMD_ENABLE_LONG_TOUCH_FOR_RESET`).

### Narrow `verikey_bio_hal.h` Boundary (Reversible Seam for `FPC2534`)
- [ ] Define `components/verikey_biometric/include/verikey_bio_hal.h` with capability struct (`has_encrypted_channel`, `max_templates`, `samples_required`, `sensor_type`) and narrow operations:
  - `verikey_bio_init()`, `verikey_bio_get_caps()`, `verikey_bio_is_ready()`
  - `verikey_bio_verify_pairing()` (anti-swap gate)
  - `verikey_bio_enroll_begin()`, `verikey_bio_enroll_capture_step()`, `verikey_bio_enroll_cancel()`
  - `verikey_bio_match_1n(uint16_t *matched_slot, uint32_t timeout_ms, verikey_up_poll_cb_t poll_cb, void *poll_ctx)`
  - `verikey_bio_delete_slot(uint16_t slot)`, `verikey_bio_wipe_all()`
  - `verikey_bio_power_down()` (safe leak-free shutdown sequence)
- [ ] No runtime plugin registry or dynamic factory; concrete driver (`zw111_driver.c`) links statically behind `verikey_bio_hal.h`.

### `HLK-ZW111` Driver & Anti-Swap Pairing (`zw111_driver.c`)
- [ ] Link `components/verikey_biometric/CMakeLists.txt` strictly against `esp_driver_uart esp_driver_gpio nvs_flash verikey_ui verikey_crypto` (never legacy `driver`). To prevent a circular CMake dependency (`verikey_ui <-> verikey_biometric`), register `verikey_bio_power_down()` via a callback `verikey_power_register_sleep_cb()` in `components/verikey_ui/session_power.c` (mirroring `s_idle_poweroff_cb`).
- [ ] Implement `EF 01` UART codec (`UART_NUM_1`, `GPIO17/18`, `57600 8N1`), power-up coordination with `session_power.c` (`CONFIG_VERIKEY_ZW111_USE_PWR_EN` toggling `GPIO38` HIGH before UART init, driving `GPIO17/18` input/low before cutting `GPIO38` LOW).
- [ ] Implement **Crash-Safe & Erase-Safe Anti-Swap Pairing** on first provision (and verify on every boot + before every UV match):
  1. Read `PS_GetChipSN (0x34)` (32B die serial).
<!-- Updated: Validation Session 1 - Locked always-on deterministic hardware-bound PS_SetPwd (no dev 0x00000000 bypass flag) -->
  2. **Erase-Safe Deterministic `PS_SetPwd (0x12)` (Always Active):** Derive the 4B handshake password deterministically via HMAC-SHA256 from an ESP32-S3 hardware-immutable identity (eFuse base MAC + chip-unique secret / Trust M root key once integrated, domain `"VK_ZW111_PWD_V1"`), so `idf.py erase-flash`, `main.c:115-118` NVS auto-erase, or Thesis Phase 4 NVS Encryption activation on the **same** ESP32-S3 recovers the sensor password cleanly without bricking `HLK-ZW111` (while a different board cannot derive it). Factory default `0x00000000` is tried ONLY during virgin first-time pairing (`pairing_state != PAIRED`), never after `pairing_state == PAIRED`.
  3. Generate random 32B pairing token via **`random_buffer()`** (respecting `s_sar_adc_rng_mutex`, never raw `esp_fill_random()`), write to `PS_WriteNotepad (0x18)` page 0, read back via `PS_ReadNotepad (0x19)` to verify, persist in NVS `"vk_bio"/"zw_pair"` + `"zw_chip_sn"`, and only then commit `pairing_state = PAIRED`.
  4. On subsequent boots/matches: verify `PS_VfyPwd (0x13)`, `PS_GetChipSN (0x34)`, and `PS_ReadNotepad (0x19)` page 0 match NVS records, AND reconcile `PS_ReadIndexTable (0x1F)` against active `"ctap_bio"` slots (wiping orphaned ZW111 slots if LittleFS reformatted cleanly, or entering `VERIKEY_BIO_STATE_SWAP_DETECTED` fail-closed on unexpected/mismatched sensor state). Validate `matched_slot` against an `active` `"ctap_bio"` record on every 1:N match.
  5. **Hardware `TOUCH_IRQ` (`GPIO21`) edge correlation:** Require a fresh finger-touch transition on `GPIO21` after the prompt opens (using polarity verified in Gate 0) before accepting `PS_HighSpeedSearch (0x1B)` / `PS_Search (0x04)` (`score >= CONFIG_VERIKEY_ZW111_MIN_SCORE`, default `50`).
  6. **Path A branch (only if Gate 0 approved Path A):** Guard `0xE0–0xE4` encrypted session handling behind `#ifdef CONFIG_VERIKEY_ZW111_VERIFIED_E0_SPEC` (default `n`), never writing `Register 7` when disabled.
- [ ] **Zero Template Egress:** Completely omit `PS_UpChar (0x08)` and `PS_UpImage (0x0A)` from headers and source.

### Biometric Gate & Persistent 5-Strike Lockout (`biometric_gate.c`)
- [ ] Persist `uv_retries` (default `5`, max `5`) in NVS `"vk_bio"/"uv_retries"` (with hook for `OPTIGA Trust M` monotonic counter binding once Thesis Phase 1 lands; note devkit NVS is plaintext until Thesis Phase 4 enables Flash/NVS Encryption).
- [ ] **Anti-Power-Cut Decrement Order:** Decrement and commit `uv_retries` in NVS **before** executing `PS_Search`, then restore to `5` only upon confirmed match + valid anti-swap + active-slot check. Power-cycling mid-scan cannot grant infinite attempts.
- [ ] When `uv_retries == 0`, return `VERIKEY_BIO_ERR_LOCKED` (`CTAP2_ERR_UV_BLOCKED`); only reset `uv_retries = 5` after a successful FIDO2 PIN verification or Factory Reset (matching YubiKey Bio recovery semantics).
- [ ] Provide `verikey_bio_factory_reset()` wiping ZW111 flash (`PS_Empty 0x0D`), resetting `uv_retries = 5`, clearing `"ctap_bio"`, AND clearing `"zw_pair"`/`"zw_chip_sn"`/`pairing_state` so legitimate hardware sensor replacement can re-pair cleanly after an explicit Factory Reset (or PIN+`GPIO1` re-pair).
- [ ] Keep `verikey_uv_request()` routing strictly separated: `VERIKEY_UV_POLICY_BUTTON_ONLY` and `VERIKEY_UV_POLICY_TOUCH` (used by `__wrap_wait_for_user_presence()` for `CTAP_RESET`, PIV `9C`, OpenPGP, OATH, post-PIN FIDO2 UP, WebUSB `SESSION_UNLOCK`, and `verikey_ota_webusb_begin()`) ALWAYS route to dedicated `GPIO1` button; `VERIKEY_UV_POLICY_BIOMETRIC` routes exclusively to ZW111 1:N match via `device_bio_verify_uv()`. Honor `poll_cb` every <= 20 ms so CTAPHID 100 ms keepalives and WebUSB `CANCEL (0x20)` stay responsive.

## Files to Create / Modify

- Create: `components/verikey_biometric/CMakeLists.txt`
- Create: `components/verikey_biometric/include/verikey_bio_hal.h`
- Create: `components/verikey_biometric/zw111_driver.c`
- Create: `components/verikey_biometric/biometric_gate.c`
- Modify: `main/Kconfig.projbuild` (add `VERIKEY_DEDICATED_BTN_OK`, `VERIKEY_BIOMETRIC_ENABLE`, `VERIKEY_ZW111_USE_PWR_EN`, `VERIKEY_ZW111_MIN_SCORE`, `VERIKEY_ZW111_VERIFIED_E0_SPEC`)
- Modify: `main/board_pins.h` (use `GPIO_NUM_1` for `VERIKEY_PIN_BTN_OK` when `CONFIG_VERIKEY_DEDICATED_BTN_OK=y`; forbid `GPIO_NUM_0`)
- Modify: `main/main.c` (initialize `verikey_bio_init()` after `verikey_power_init()` and before `verikey_canokey_init()`)
- Modify: `sdkconfig.defaults`, `sdkconfig.devkit` (enable `CONFIG_VERIKEY_DEDICATED_BTN_OK=y`)
- Modify: `components/verikey_ui/input_buttons.c` (update prompt text & headless init logs for `GPIO1`)
- Modify: `components/verikey_ui/session_power.c` (add `verikey_power_register_sleep_cb()` callback so `verikey_bio_power_down()` runs before deep sleep with zero circular CMake dependency; coordinate `GPIO38` without touching `GPIO10`)
- Modify: `components/canokey_port/include/verikey_canokey_port.h` (add `VERIKEY_UV_POLICY_BUTTON_ONLY` and public `verikey_canokey_verify_webusb_unlock_proof(...)` wrapper)
- Modify: `components/canokey_port/device_port.c` (route `__wrap_wait_for_user_presence()` and `strong_user_presence_test()` strictly to `VERIKEY_UV_POLICY_BUTTON_ONLY`; route `VERIKEY_UV_POLICY_BIOMETRIC` exclusively to `biometric_gate`; hook `verikey_bio_factory_reset()` in `verikey_factory_reset()`)
- Modify: `components/verikey_usb/verikey_ota.c` (route `verikey_ota_webusb_begin()` at `:649` through `verikey_uv_request(VERIKEY_UV_POLICY_BUTTON_ONLY, ...)` and acquire `VERIKEY_TRANSPORT_USB_WEBUSB` before OTA starts)
- Modify: `test_app/main/test_verikey_phase1.c` (add Unity tests for `GPIO1` fresh-edge debounce, `EF 01` codec fuzz, anti-swap mismatch fail-closed, and 5-strike NVS persistence across simulated reboot)

## Tasks & Steps

1. Update `Kconfig.projbuild`, `board_pins.h`, `sdkconfig.defaults`, `sdkconfig.devkit`, and `input_buttons.c` to switch `BTN_OK` cleanly to `GPIO1` and remove `GPIO0 BOOT` confirmation from headless builds.
2. Create `components/verikey_biometric/` with `verikey_bio_hal.h`, `zw111_driver.c`, and `biometric_gate.c`, implementing deterministic hardware-bound `PS_SetPwd` derivation, `ChipSN` + `Notepad` + `PS_ReadIndexTable` verification, `TOUCH_IRQ` edge correlation, `random_buffer()` pairing nonces, and pre-decrement 5-strike lockout.
3. Wire `verikey_bio_init()` into `main/main.c` and integrate `VERIKEY_UV_POLICY_BUTTON_ONLY` / `TOUCH` / `BIOMETRIC` routing into `device_port.c` and `session_power.c`.
4. Add mockable HAL unit tests in `test_app/` proving `biometric_gate.c` works identically across any `verikey_bio_hal.h` backend (validating the `FPC2534` extension seam) and testing anti-swap + 5-strike NVS persistence.

## Todo

- [ ] Switch `BTN_OK` to dedicated `GPIO1` and forbid `GPIO0` UP in `board_pins.h` + `input_buttons.c`
- [ ] Implement `verikey_bio_hal.h` capability-aware seam
- [ ] Implement `zw111_driver.c` (`EF 01`, crash-safe anti-swap pairing, `TOUCH_IRQ` correlation, leak-free `GPIO38`)
- [ ] Implement `biometric_gate.c` (pre-decrement 5-strike NVS lockout, fail-closed on swap, factory reset hook)
- [ ] Wire `main.c`, `device_port.c`, `session_power.c`, and add Unity tests in `test_app/`

## Verification

```bash
# Build both CI profiles cleanly
idf.py -B build_devkit -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.devkit" build
idf.py -B build_full -DSDKCONFIG_DEFAULTS="sdkconfig.defaults" build
# Zero template egress & Register 7 guard check
! grep -rnE "PS_UpChar|PS_UpImage|0x08.*UpChar|0x0A.*UpImage" components/ main/
# Verify GPIO0 is not mapped to BTN_OK when DEDICATED_BTN_OK=y
grep -n "VERIKEY_PIN_BTN_OK" main/board_pins.h
```

## Success Criteria

- Both `build_devkit` and `build_full` compile with zero warnings/errors.
- Pressing `GPIO0 BOOT` during an active UP prompt does not confirm; fresh edge on `GPIO1` confirms after 40 ms debounce.
- Unity tests pass for `EF 01` parser bounds, deterministic `PS_SetPwd` NVS-erase recovery, anti-swap fail-closed, and 5-strike persistent lockout.
- Static audit confirms zero `PS_UpChar`/`PS_UpImage` code paths.

## Risk Assessment

- **NVS Wipe / `idf.py erase-flash` / Flash Encryption `PS_SetPwd` Brick:** Mitigated by deriving the 4-byte `PS_SetPwd` deterministically via HMAC-SHA256 from ESP32-S3 hardware-immutable identity (eFuse base MAC + chip key / Trust M root key) instead of NVS-only random bytes, committing `pairing_state = PAIRED` only after `PS_WriteNotepad` readback verification succeeds, and gating factory `0x00000000` fallback strictly on `pairing_state != PAIRED`.
- **Passive UART1 Sniff -> Off-Board Re-Enrollment on Original Sensor (Path B):** Documented honestly in Threat Model — because `PS_VfyPwd` travels plaintext over UART1 in Path B, only Path A (`0xE0–0xE4`) or `FPC2534` AEAD closes off-board re-enrollment on the original sensor. Reconciling `PS_ReadIndexTable (0x1F)` and `matched_slot` against `"ctap_bio"` still catches unauthorized extra slots.
- **`GPIO38` Boot Conflict & Circular CMake Dependency:** Resolved by handing `GPIO38` control cleanly from `session_power.c` to `verikey_bio_init()` and invoking `verikey_bio_power_down()` via `verikey_power_register_sleep_cb()`.
