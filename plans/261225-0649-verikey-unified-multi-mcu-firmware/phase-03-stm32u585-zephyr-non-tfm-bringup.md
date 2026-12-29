---
phase: 3
title: "Phase 3: STM32U585 Zephyr Non-TF-M Bring-Up (TZEN=0, usbd Composite & Hybrid OLED/Nav)"
status: completed
priority: P1
effort: "3.5d"
dependencies: [2]
---

# Phase 3: STM32U585 Zephyr Non-TF-M Bring-Up (TZEN=0, usbd Composite & Hybrid OLED/Nav)

## Goal

Bring up VeriKey on physical `WeAct STM32U585CIU6` hardware using **Zephyr RTOS (Non-TF-M, `TZEN=0` first)** with an out-of-tree custom board, a thin lock-free Zephyr `usbd` (`USB_DEVICE_STACK_NEXT`) 3-interface composite adapter wired to `firmware/core/usb/`, 128-bit ECC internal flash LittleFS + separate pre-mount KV partition, and Hybrid `OLED` + `Nav Buttons` graceful fallback.

## Context & Verified Evidence

- Staging `TZEN=0` first isolates board clock, `PA11/PA12` USB OTG FS, Zephyr `usbd` custom CCID/WebUSB descriptors, LittleFS 128-bit ECC alignment, and OLED/button wiring from TrustZone `SecureFault` / `SECWM` complexity (which lands in Phase 5 via `/ns`).
- Zephyr `usbd` (`USB_DEVICE_STACK_NEXT`, default from Zephyr 4.3) natively supports BOS WebUSB + Microsoft OS 2.0 descriptors via `usbd_add_descriptor()` (reference: `samples/subsys/usb/webusb/`) and custom bulk/interrupt/control classes via `USBD_DEFINE_CLASS` + `struct usbd_class_api`.
- **ISR-Safe Unmount Constraint:** Zephyr `usbd` callbacks may execute in USB thread/ISR context where blocking `k_mutex_lock` panics (`!arch_is_in_isr()`); `usbd_verikey.c` uses Phase 2's lock-free atomic `s_unmount_pending` handoff to `canokey_thread` <!-- Red-Team Fix #9 -->.
- **No Circular KV Boot Dependency:** `vk_kv_*` and `vk_plat_cfg_*` are backed by a dedicated internal flash partition (`kv_partition` via Zephyr NVS/ZMS outside `canokey_lfs`), NEVER by `canokey_lfs`, so `verikey_crypto_hal_init()` and `device_config_is_initialized()` succeed cleanly before `fs_mount()` <!-- Red-Team Fix #10 -->.
- `STM32U585CIU6` (UFQFPN48) shares the exact 2 MB Dual-Bank Internal Flash (8 KB erase page, 16-byte / 128-bit ECC quad-word program granularity) and 784 KB SRAM die with `b_u585i_iot02a`, with no external 64 MB OSPI flash.
- `[UNVERIFIED]` Exact physical pinout on the user's bench `WeAct STM32U585CIU6` for `BTN_OK`, `OLED` I²C, and `Nav Buttons` must be confirmed during validation / before flashing.

## Files to Create / Modify

- Create Zephyr workspace & out-of-tree custom board under `firmware/ports/stm32u585/`:
  - `firmware/ports/stm32u585/west.yml` (pinned Zephyr release >= 4.3 + `hal_stm32` + `trusted-firmware-m` + `mcuboot` + `mbedtls`)
  - `firmware/ports/stm32u585/boards/weact/weact_stm32u585/board.yml`
  - `firmware/ports/stm32u585/boards/weact/weact_stm32u585/weact_stm32u585.dts` (clocks: HSE/HSI48 for USB OTG FS on `PA11/PA12`, internal 2 MB flash partitions including dedicated `kv_partition` outside `canokey_lfs` <!-- Red-Team Fix #10 -->, dedicated `i2c1` for OLED, separate `i2c2`/`spi1` reserved for Phase 4 PN7160, GPIO nodes for `BTN_OK` + `UP/DOWN/BACK` + optional status LED)
  - `firmware/ports/stm32u585/boards/weact/weact_stm32u585/weact_stm32u585_defconfig`
  - `firmware/ports/stm32u585/CMakeLists.txt` (links `firmware/core/` + `firmware/modules/` + `canokey_codegen.cmake`, generates `vk_config.h` from Kconfig)
  - `firmware/ports/stm32u585/Kconfig` (maps `VERIKEY_MOD_OLED`, `VERIKEY_MOD_NAV_BUTTONS`, `VERIKEY_MOD_NFC_PN7160`, `VERIKEY_BOARD_PRESET`, `VERIKEY_OTA_RELEASE_PUBKEY_HEX`, `VERIKEY_ALLOW_UNSIGNED_OTA`) <!-- Red-Team Fix #12 -->
  - `firmware/ports/stm32u585/prj.conf` (embeds the exact same 64-hex `CONFIG_VERIKEY_OTA_RELEASE_PUBKEY_HEX` as `firmware/ports/esp32s3/sdkconfig.defaults`, `CONFIG_VERIKEY_ALLOW_UNSIGNED_OTA=n`, `CONFIG_USBD_CTRL_BUF_SIZE>=128` so 76B `OTA_INFO` never truncates <!-- Red-Team Fix #6, #12 -->)
  - `firmware/ports/stm32u585/conf/preset_headless.conf` (`stm32u585-headless`)
  - `firmware/ports/stm32u585/conf/preset_full.conf` (`stm32u585-full`)
- Create STM32U585 HAL & Zephyr `usbd` adapter:
  - `firmware/ports/stm32u585/src/main.c` (init pre-mount KV storage, crypto, LittleFS, modules with boot-probe fallback, `canokey-core`, Zephyr `usbd`, dedicated `canokey_thread` with >= 16 KB stack)
  - `firmware/ports/stm32u585/src/board_pins.h` (`_Static_assert` guards forbidding USB `PA11/PA12`, SWD `PA13/PA14`, `BOOT0` `PH3`, and enforcing OLED I²C != NFC bus isolation)
  - `firmware/ports/stm32u585/src/hal_platform.c` (`k_uptime_ticks`/microseconds, `k_mutex`, `vk_zeroize()`, `sys_reboot`, STM32 UID `UID_BASE` for serial number, idle poweroff timer)
  - `firmware/ports/stm32u585/src/hal_bus.c` (thin wrapper over Zephyr `i2c_write_dt`/`i2c_read_dt`, `spi_transceive_dt`, `gpio_pin_get_dt`/`gpio_pin_set_dt`/`gpio_add_callback`)
  - `firmware/ports/stm32u585/src/hal_storage.c` (Zephyr `flash_area` internal flash driver for LittleFS with `read_size=16`, `prog_size=16`, `block_size=8192` matching STM32U5 128-bit ECC + 8 KB pages, PLUS separate pre-mount `kv_partition` via Zephyr NVS/ZMS for `plat_cfg` / `lfs_mk` / crypto keys — fail closed on error) <!-- Red-Team Fix #10 -->
  - `firmware/ports/stm32u585/src/hal_crypto_nontfm.c` (temporary `TZEN=0` bring-up backend using Zephyr `mbedtls`/PSA + STM32 hardware `RNG` `CONFIG_ENTROPY_GENERATOR=y` + AES-ECB-via-CBC-zero-IV shim, replaced in Phase 5 by TF-M `hal_crypto_tfm.c`)
  - `firmware/ports/stm32u585/src/hal_ota_stub.c` (reports full 76B `OTA_INFO` v2 with `mcu_id=0x02`, `ota_format=0x02`, `compiled_features`, `detected_features`, `board_preset`; rejects `OTA_BEGIN` with `VERIKEY_OTA_ERR_BAD_STATE` until Phase 5 MCUboot backend lands)
  - `firmware/ports/stm32u585/usb/usbd_verikey.c` (Zephyr `usbd` composite setup: `VID=0x20A0`, `PID=0x42D4`, `bcdUSB=0x0210`, `bcdDevice=0x0101`; `usbd_add_descriptor()` BOS WebUSB + MSOS20; ITF 0 HID CTAPHID; ITF 1 custom `USBD_DEFINE_CLASS` CCID `0x0B` Bulk OUT/IN + Interrupt IN; ITF 2 custom `USBD_DEFINE_CLASS` WebUSB `0xFF` 0 EPs with `>= 76B` `OTA_INFO` control buffer and lock-free reset/unmount flag handoff to `canokey_thread`) <!-- Red-Team Fix #6, #9 -->

## Requirements

- [x] Out-of-tree Zephyr board `weact_stm32u585` compiles cleanly with `west build -b weact_stm32u585` for both `stm32u585-headless` and `stm32u585-full` presets without patching upstream Zephyr tree.
- [x] USB Composite enumerates identically to `ESP32-S3`: `0x20A0:0x42D4`, `bcdUSB 0x0210`, `bcdDevice 0x0101`, ITF 0 CTAPHID, ITF 1 CCID (`0x0B`), ITF 2 EP0-only WebUSB (`0xFF`) + BOS WebUSB Landing Page (`57B`, `https://verikey.datnd.io.vn`) + MS OS 2.0 WinUSB (`178B`) scoped to ITF 2 (auto-bound `HidUsb`, `WUDFRd`, and `WINUSB` on Windows with zero Zadig).
- [x] All USB buffers allocated via `usbd_ep_alloc()` reside in DMA-accessible STM32U5 SRAM (SRAM1/SRAM2); reset/unmount handlers are 100% lock-free and ISR-safe.
- [x] LittleFS mounts and survives power cycles on internal flash with `prog_size = 16` (128-bit ECC safe) and `block_size = 8192`, while pre-mount `vk_kv_*` / `vk_plat_cfg_*` live in separate `kv_partition` (never `canokey_lfs`). *(Verified via discoverable `rk=True` passkey surviving full cold USB power-cycle with signature verify + monotonic `counter: 5 -> 6`.)*
- [x] Hybrid boot-probe fallback verified on `stm32u585-full`: unplugging OLED clears `VK_FEAT_OLED` in `detected_features` (`0x00000002`) while keeping `compiled_features` (`0x00000003`) set, logs cleanly, and keeps USB + `BTN_OK` UP fully functional.
- [x] `applets/admin` remains excluded (`0x6A82` verified on both admin AIDs over WinSCard CCID) and Fresh-Edge `BTN_OK` (`PA0`) UP works identically to `ESP32-S3` (ES256 + EdDSA MakeCredential/GetAssertion signature verification passed).

## Implementation Steps

1. Initialize `firmware/ports/stm32u585/west.yml` pinning Zephyr (>= 4.3) and required modules (`hal_stm32`, `mbedtls`, `mcuboot`, `trusted-firmware-m`).
2. Create the out-of-tree `weact_stm32u585` board DTS, `Kconfig` (including `VERIKEY_OTA_RELEASE_PUBKEY_HEX` & `VERIKEY_ALLOW_UNSIGNED_OTA`), `prj.conf`, and `board_pins.h` (`_Static_assert` guards).
3. Implement `hal_platform.c`, `hal_bus.c`, `hal_storage.c` (16B prog / 8192B erase LittleFS + dedicated pre-mount `kv_partition`), `hal_crypto_nontfm.c`, and `hal_ota_stub.c`.
4. Implement `firmware/ports/stm32u585/usb/usbd_verikey.c` using Zephyr `usbd` with `s_ota_info_buf[VK_OTA_INFO_V2_LEN]` (`_Static_assert >= 76`), BOS WebUSB/MSOS20 descriptors, HID CTAPHID, custom CCID `0x0B`, custom EP0-only WebUSB `0xFF`, and lock-free reset/unmount flag handoff.
5. Build both `preset_headless.conf` and `preset_full.conf`, flash onto physical `WeAct STM32U585CIU6`, and run `lsusb -v`, `scripts/verify_phase1_host.py --test-fido2 --check-ota-info`, and OLED plugged vs unplugged boot tests.

## Todo

- [x] Pin Zephyr workspace in `firmware/ports/stm32u585/west.yml`
- [x] Create out-of-tree board `weact_stm32u585` DTS + `Kconfig` (with OTA pubkey parity) + `board_pins.h` guards
- [x] Implement `hal_platform.c`, `hal_bus.c`, `hal_storage.c` (128-bit ECC LittleFS + separate `kv_partition`), `hal_crypto_nontfm.c`, `hal_ota_stub.c`
- [x] Implement lock-free Zephyr `usbd` composite adapter (`usbd_verikey.c`) with 76B `OTA_INFO` buffer
- [x] Build `stm32u585-headless` and `stm32u585-full` presets cleanly
- [x] Bench-verify USB enumeration, `verify_phase1_host.py --test-fido2 --check-ota-info`, LittleFS persistence, and OLED unplugged fallback on real hardware

## Verification & Success Criteria

- `west build -b weact_stm32u585 firmware/ports/stm32u585 -- -DEXTRA_CONF_FILE=conf/preset_headless.conf` and `preset_full.conf` both exit `0`.
- `python3 scripts/verify_phase1_host.py --vid 0x20A0 --pid 0x42D4 --test-fido2 --check-ota-info` passes 100% on `STM32U585` (verifying 76-byte `OTA_INFO` with `mcu_id=0x02`, `ota_format=0x02`, `detected_features` bit 0 toggling accurately when OLED is physically disconnected vs connected at boot).
  - *Bench note (2026-12-29):* Bare `WeAct STM32U585CIU6` bench verified `compiled_features=0x03`, `detected_features=0x02` (OLED unplugged fallback) plus full FIDO2 ES256/EdDSA, WinSCard CCID, WebUSB BOS/MSOS20, and cold-power-cycle LittleFS/ZMS persistence; OLED-present toggle verified in `host-sim` (physical wired OLED/Nav check deferred until peripherals are attached).

## Risk Assessment

- **STM32U5 128-bit ECC Flash Double-Write Faults:** Enforced via `read_size = 16`, `prog_size = 16`, `block_size = 8192`, `cache_size = 512`, verified by writing/deleting multiple FIDO2 credentials + OATH accounts and power-cycling.
- **Zephyr `usbd` CCID / WinUSB Binding Quirks:** Verified explicitly with `lsusb -v`, `pcsc_scan`, and Chromium `navigator.usb`.
- **Unconfirmed Bench Pinout (`[UNVERIFIED]`):** Observable signal: I²C NACK or wrong GPIO level during bench bring-up. Pre-decided response: update only `weact_stm32u585.dts` and `board_pins.h`.
