---
title: Phase 3 STM32U585 Zephyr Non-TF-M Bring-Up
date: 2026-12-29
summary: "Implemented and bench-verified out-of-tree WeAct STM32U585CIU6 Zephyr v4.3.2 port, HALs, and lock-free usbd composite; both presets build and physical hardware checks pass."
---

# Phase 3 STM32U585 Zephyr Non-TF-M Bring-Up

## What happened
- Installed Zephyr SDK 0.17.4 (`arm-zephyr-eabi`) and initialized a pinned Zephyr `v4.3.2` workspace (`firmware/ports/stm32u585/west.yml`).
- Verified WeAct Studio `STM32U585CIU6` Core Board hardware directly from `WeActStudio.STM32U585Cx_CoreBoard`: `25 MHz` HSE crystal (`PLLM=5, PLLN=64, PLLR=2` -> `160 MHz` SYSCLK with auto EPOD booster), `32.768 kHz` LSE, LDO-only UFQFPN48, onboard `KEY` on `PA0` (active-low pull-up), onboard `LED` on `PC13`, and USB OTG FS on `PA11/PA12` (`HSI48`).
- Authored out-of-tree board `weact_stm32u585` (`board.yml`, `Kconfig.weact_stm32u585`, `weact_stm32u585.dts`, `weact_stm32u585_defconfig`) with pure 2 MB internal flash partitions (`slot0_partition` 1664 KB @ `0x08000000` with `CONFIG_USE_DT_CODE_PARTITION=y`, independent `kv_partition` 64 KB @ `0x1A0000`, `canokey_lfs_partition` 320 KB @ `0x1B0000`), isolated `i2c1` OLED (`PB6/PB7`) vs Phase 4 `i2c2` PN7160 (`PB10/PB14`), and `_Static_assert` pin guards (`src/board_pins.h`).
- Implemented STM32U585 HALs (`hal_platform.c`, `hal_bus.c`, `hal_storage.c` with 128-bit ECC LittleFS + pre-mount ZMS KV store, `hal_crypto_nontfm.c` with PSA Crypto + HW TRNG + RSA CRT + AES-ECB shim, `hal_ota_stub.c`) and lock-free Zephyr `usbd` 3-interface composite (`usb/usbd_verikey.c`: `hid_0` CTAPHID, custom `vk_ccid` `0x0B`, custom EP0-only `vk_webusb` `0xFF` with 76B `s_ota_info_buf`, plus BOS WebUSB `0x21` and MS OS 2.0 `0x22`).
- Resolved 3 real-world cross-MCU portability bugs caught during compilation:
  1. Switched idle activity timestamps in `firmware/core/ui/vk_ui_manager.c` and `firmware/core/usb/usb_proto_webusb.c` from 64-bit `__atomic_*_8` to wrap-safe 32-bit ms atomics (`vk_atomic_{load,store}_u32`) for 32-bit Cortex-M33 without `libatomic`.
  2. Added 4 minimal header shims under `firmware/ports/stm32u585/include_shim/mbedtls/private/` so `canokey-crypto` compiles cleanly against Zephyr v4.3.2's mbedTLS 3.6.7 without patching `external/canokey-core/`.
  3. Mapped `VK_ERR_STATE`/`VK_ERR_NOT_SUPPORTED` from `vk_ota_begin()` to `VK_OTA_ERR_BAD_STATE` in `firmware/core/usb/usb_proto_ota.c` for `hal_ota_stub.c` compliance.
- Verified: `stm32u585-full` (~272 KB flash, ~172 KB RAM), `stm32u585-headless` (~270 KB flash, ~172 KB RAM), `esp32s3-full` (0 regression), `host-sim` CTest (100% pass), `scripts/test_sign_ota.py` (4/4 pass), OTA release pubkey parity, and 0 SDK headers in `firmware/core/` + `firmware/modules/`.

## Hardware Bench Verification Update
- Flashed `stm32u585-full` via ST ROM USB DFU at `0x08000000` onto a physical bare `WeAct STM32U585CIU6` board (no external OLED/Nav buttons attached).
- Confirmed Windows PnP zero-driver auto-binding across all 3 interfaces (`HidUsb` MI_00 CTAPHID, `WUDFRd` MI_01 CCID, `WINUSB` MI_02 WebUSB GUID `{7D4F9A21-...}`), WinSCard CCID OpenPGP/PIV/OATH `9000` + both admin AIDs `6A82`, full USB/BOS/MSOS20/WebUSB descriptor audit (`bcdUSB=0x0210`, `bcdDev=0x0101`, 57B BOS, 178B MSOS20, unsigned `OTA_BEGIN` -> `0x69`).
- Passed `python3 scripts/verify_phase1_host.py --vid 0x20A0 --pid 0x42D4 --test-fido2 --check-ota-info` (ECDH P-256, ES256 & EdDSA MakeCredential/GetAssertion with Fresh-Edge `PA0` KEY, 76B `OTA_INFO` v2 with `mcu_id=0x02`, `ota_format=0x02`, `compiled=0x03`, `detected=0x02` confirming OLED unplugged fallback).
- Passed cold USB power-cycle discoverable (`rk=True`) FIDO2 resident credential persistence test on 128-bit ECC LittleFS + pre-mount ZMS `kv_partition` (`cred_id` matched, assertion signature verified, monotonic sign counter `5 -> 6`).

## Decision
- Marked Phase 3 `Completed` in plan files after bare-board hardware bring-up and cold-power-cycle persistence passed. Physical plugged-in OLED + Nav-button wiring check remains a follow-up once external display/buttons are wired on the bench (OLED-present code path verified in `host-sim`).

## Next steps
- Proceed to Phase 4 (`firmware/modules/nfc_pn7160/`) and run the physical OLED/Nav + RSA CRT/OATH bench spot-checks once external peripherals are wired.

> Historical work record — not durable authority. Prefer docs/specs/ADRs for current decisions.
