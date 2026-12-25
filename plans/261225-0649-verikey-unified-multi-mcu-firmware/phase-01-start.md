---
phase: 1
title: "Phase 1: Branch Unification, Core HAL Contracts & Shared Build CMake"
status: completed
priority: P1
effort: "1.5d"
dependencies: []
---

# Phase 1: Branch Unification, Core HAL Contracts & Shared Build CMake

## Goal

Consolidate `main`, `v2`, and `thesis` onto a single `main` branch (preserving both STM32U585/PN7160 specs and `OPTIGA Trust M` optional-module specs), and lock the pure-C HAL contracts, configuration macros, and shared `canokey-core` CMake codegen used by all downstream ports.

## Context & Verified Evidence

- `refs/heads/main` (`ec5e375`) is behind `origin/main` (`0a265bd`, PR `#35` npm security updates in `web/package*.json` and `wiki/package*.json`).
- `refs/heads/thesis` (`ec5e375`) has **0 unique files** relative to `main`; all 7 `plans/261206-0705-verikey-thesis-trustm-digital-sign/*` files already exist on `main`.
- `refs/heads/v2` (`1598136`) has 19 files changed vs `main` (`+306/-588`): 12 docs/plans locking `WeAct STM32U585CIU6` + `NXP PN7160` + dropped `HLK-ZW111`, and 7 deleted thesis plan files. **Never blind-merge `v2` into `main`.**
- Current `components/canokey_port/CMakeLists.txt:3-49` generates TinyCBOR 7.0 shims, `ctap_get_info_cbor.inc` (`gen_ctap_get_info.py --restrict-algorithms 0 --credential-id-size 70`), and `canokey-core-git-rev.h` (`gen_git_rev_header.cmake`), and sets `-Wl,--wrap=wait_for_user_presence` (`:138`).
- Existing `OTA_INFO (0x30)` 40-byte v1 layout lives at `components/verikey_usb/verikey_ota.c:558-595` <!-- Red-Team Fix #6 -->.

## Files to Create / Modify

- Modify (on `main` after fast-forward to `origin/main`):
  - `README.md`
  - `docs/README.md`
  - `docs/project-overview-pdr.md`
  - `docs/project-roadmap.md`
  - `docs/system-architecture.md`
  - `docs/parts-list.md`
  - `docs/design-guidelines.md`
  - `wiki/diy/bom-and-wiring.md`
- Create:
  - `firmware/core/include/vk_err.h`
  - `firmware/core/include/vk_config.h`
  - `firmware/core/include/vk_hal_platform.h`
  - `firmware/core/include/vk_hal_storage.h`
  - `firmware/core/include/vk_hal_crypto.h`
  - `firmware/core/include/vk_hal_ota.h`
  - `firmware/core/include/vk_hal_bus.h`
  - `firmware/core/cmake/canokey_codegen.cmake`
  - *(Note: `firmware/presets/*.preset` removed — native SDK overlays `firmware/ports/esp32s3/sdkconfig.*` and `firmware/ports/stm32u585/conf/preset_*.conf` are the single source of truth)* <!-- Red-Team Fix #13 -->

## Requirements

- [x] Fast-forward local `main` to `origin/main` (`0a265bd`) so PR `#35` npm updates are preserved.
- [x] Selectively reconcile STM32U585 (`Zephyr + TF-M + MCUboot`) and `NXP PN7160` specs from `v2` into the 8 evergreen docs on `main` while keeping `OPTIGA Trust M` documented as an optional `ESP32-S3` module and keeping `plans/261206-0705-verikey-thesis-trustm-digital-sign/` intact.
- [x] Retire both local and remote `v2` and `thesis` branches (`git branch -D v2 thesis` + `git push origin --delete v2 thesis`) after reconciling docs on `main`, verifying `main`, and pushing `main` <!-- Updated: Validation Session 1 - authorized local + remote branch deletion -->.
- [x] Define pure-C HAL headers (`vk_err.h` + 5 HAL headers) with zero `esp_err.h`, FreeRTOS, Zephyr, STM32CubeHAL, or `psa/crypto.h` includes <!-- Red-Team Fix #11 -->.
- [x] Enforce compile-time module & OTA-safety constraints in `vk_config.h`:
  - `VK_CFG_NAV_BUTTONS` requires `VK_CFG_OLED == 1` (`#error` otherwise).
  - `VK_CFG_SE_TRUSTM` is valid only when `VK_TARGET_MCU == VK_MCU_ESP32S3` (`#error` on `STM32U585`).
  - `BTN_OK` is unconditionally mandatory.
  - Define `VK_OTA_RELEASE_PUBKEY_HEX` and `VK_CFG_ALLOW_UNSIGNED_OTA` (`0` default) and mandate `#if defined(VK_CFG_ALLOW_UNSIGNED_OTA) && (VK_CFG_ALLOW_UNSIGNED_OTA == 1)` (never `#ifdef`) across all core files <!-- Red-Team Fix #11, #12 -->.
- [x] Lock `OTA_INFO (0x30)` v2 binary layout constants in `firmware/core/include/vk_hal_ota.h` (`VK_OTA_INFO_V1_LEN = 40`, `VK_OTA_INFO_V2_LEN = 76`: bytes `0..39` identical to v1 `verikey_ota.c:558-595`; byte `40` `ext_version=0x02`; byte `41` `mcu_id` `0x01=ESP32-S3, 0x02=STM32U585`; byte `42` `ota_format` `0x01=ESP_IDF, 0x02=MCUBOOT`; byte `43` `flags=0`; bytes `44..47` LE `u32 compiled_features`; bytes `48..51` LE `u32 detected_features`; bytes `52..75` `char[24]` NUL-padded `board_preset`) + `_Static_assert(sizeof(vk_ota_info_v2_t) == 76)` <!-- Red-Team Fix #6 -->.
- [x] Lock `vk_crypto_caps_t`, `"VKSE050\0"` 32B envelope + `rsa_key_t.p` invariants, `vk_zeroize()`, and managed AEAD `vk_crypto_lfs_{encrypt,decrypt}()` inside `vk_hal_crypto.h` / `vk_hal_platform.h` so `firmware/core/` never includes `psa/crypto.h` or exports raw `lfs_mk` bytes to Non-Secure RAM <!-- Red-Team Fix #3, #11 -->.
- [x] Explicitly prohibit backing `vk_kv_{get,set}` with `canokey_lfs` in `vk_hal_storage.h` contract comments & invariants (must live in an independent pre-mount store such as ESP-IDF NVS, Zephyr NVS/ZMS partition, or TF-M ITS + dedicated NS `plat_cfg` page) <!-- Red-Team Fix #10 -->.

## Implementation Steps

1. Switch to `main`, run `git merge --ff-only origin/main`, and verify `git status` is clean.
2. Extract STM32U585 + NXP PN7160 specifications from `v2` (`git show v2:docs/...`) and update the 8 evergreen docs (`README.md`, `docs/*.md`, `wiki/diy/bom-and-wiring.md`) to reflect the unified single-branch multi-MCU (`ESP32-S3` ESP-IDF + `STM32U585` Zephyr/TF-M) and hybrid optional-module architecture.
3. Commit reconciled docs on `main`, verify `git status` and push `main` to `origin`, then delete both local and remote `v2` and `thesis` branches (`git branch -D v2 thesis && git push origin --delete v2 thesis`) <!-- Updated: Validation Session 1 - authorized local + remote branch deletion -->.
4. Create `firmware/core/include/vk_err.h` (`VK_OK = 0`, `VK_ERR_INVALID_ARG`, `VK_ERR_NO_MEM`, `VK_ERR_TIMEOUT`, `VK_ERR_BUSY`, `VK_ERR_IO`, `VK_ERR_NOT_FOUND`, `VK_ERR_NOT_SUPPORTED`, `VK_ERR_AUTH`, `VK_ERR_CRYPTO`, `VK_ERR_FLASH`, `VK_ERR_STATE`) and `vk_config.h` with feature bitmask macros (`VK_FEAT_OLED = 1u<<0`, `VK_FEAT_NAV_BUTTONS = 1u<<1`, `VK_FEAT_NFC_PN7160 = 1u<<2`, `VK_FEAT_OPTIGA_TRUSTM = 1u<<3`, `VK_FEAT_STM32_TFM_ROT = 1u<<4`), `VK_OTA_RELEASE_PUBKEY_HEX`, `VK_CFG_ALLOW_UNSIGNED_OTA`, and `#error` capability guards.
5. Create the 5 HAL headers (`vk_hal_platform.h`, `vk_hal_storage.h`, `vk_hal_crypto.h`, `vk_hal_ota.h`, `vk_hal_bus.h`):
   - `vk_hal_platform.h`: `vk_time_us()`, `vk_delay_ms()`, `vk_zeroize()`, mutex (`vk_mutex_t`), atomic helpers, `vk_log_*`, `vk_reboot()`, `vk_get_device_uid()`, `vk_register_shutdown_cb()`, `vk_power_*` (VBUS/VBAT/idle sleep hooks).
   - `vk_hal_storage.h`: `vk_flash_cfg_t` (`read_size`, `prog_size`, `block_size`, `block_count`), `vk_flash_{read,prog,erase}`, `vk_plat_cfg_{read,write}` (512B `PLATFORM_CONFIG_PAGE_SIZE`, explicitly independent of `canokey_lfs` and TF-M ITS size limits), and `vk_kv_{get,set}` (pre-mount persistent store, never backed by `canokey_lfs`, fail-closed on I/O error) <!-- Red-Team Fix #10 -->.
   - `vk_hal_crypto.h`: port of `components/verikey_crypto/include/verikey_crypto_hal.h` replacing `esp_err_t` with `vk_err_t`, adding `vk_crypto_get_caps(vk_crypto_caps_t *)`, `vk_rng_fill()`, and managed `vk_crypto_lfs_{encrypt,decrypt}(record_id, ...)` using a persistent HAL-owned key handle (never exporting raw `lfs_mk` into core/NS RAM) <!-- Red-Team Fix #3, #11 -->.
   - `vk_hal_ota.h`: `vk_ota_backend_info_t`, `vk_ota_begin/write/verify_header/commit/abort`, `vk_ota_confirm_boot_health()`, `VK_OTA_INFO_V1_LEN=40`, `VK_OTA_INFO_V2_LEN=76`, `vk_ota_info_v2_t`, and domain-separated OTA digest helper constants (`"VeriKey-OTA-v2"`) <!-- Red-Team Fix #6, #8 -->.
   - `vk_hal_bus.h`: `vk_i2c_probe/write/read/write_read(bus_id, addr, ..., timeout_ms)`, `vk_spi_xfer(bus_id, ...)`, `vk_gpio_config/read/write/irq_register(pin_id, ...)`.
6. Extract `firmware/core/cmake/canokey_codegen.cmake` from `components/canokey_port/CMakeLists.txt:3-49` so ESP-IDF, Zephyr, and `host-sim` share identical `ctap_get_info_cbor.inc`, TinyCBOR 7.0 shim generation, `canokey-core-git-rev.h`, `-Wl,--wrap=wait_for_user_presence`, `-Wl,--wrap=is_nfc` (when `VK_CFG_NFC_PN7160=1`), and `ENABLE_NFC` toggle logic <!-- Red-Team Fix #1 -->.

## Todo

- [x] Fast-forward `main` to `origin/main` (`0a265bd`)
- [x] Reconcile 8 evergreen docs on `main` from `v2` without losing `OPTIGA Trust M` specs
- [x] Retire local and remote `v2` and `thesis` branches after pushing reconciled `main` <!-- Updated: Validation Session 1 -->
- [x] Author `vk_err.h`, `vk_config.h`, and 5 `vk_hal_*.h` headers with `_Static_assert` guards, `vk_zeroize()`, `vk_crypto_lfs_{encrypt,decrypt}()`, and 76B `OTA_INFO` v2 contract
- [x] Extract `firmware/core/cmake/canokey_codegen.cmake`

## Verification & Success Criteria

- `git branch --list` shows `main` as the unified development branch (`v2` and `thesis` removed locally).
- `grep -rn "esp_err\.h\|freertos/\|zephyr/\|stm32u5xx\|psa/crypto\.h" firmware/core/include/` returns 0 matches.
- Syntax-check all `firmware/core/include/*.h` headers with host `gcc -std=gnu11 -fsyntax-only -Wall -Wextra -Werror` across both `ESP32-S3` and `STM32U585` macro combinations (including negative compile tests verifying `#error` triggers for `VK_CFG_NAV_BUTTONS=1, VK_CFG_OLED=0` and `VK_TARGET_MCU=VK_MCU_STM32U585, VK_CFG_SE_TRUSTM=1`).

## Risk Assessment

- **Accidental deletion of `plans/261206-0705-verikey-thesis-trustm-digital-sign/`:** Avoided by never running `git merge v2`; only extracting targeted doc sections via `git show`.
- **Over-broad HAL headers causing churn in Phase 3/5:** Mitigated by deriving every function signature directly from verified call sites in `components/` and keeping `vk_crypto_caps_t` capability-aware.
