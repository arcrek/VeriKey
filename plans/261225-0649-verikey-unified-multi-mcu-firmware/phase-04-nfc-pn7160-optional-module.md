---
phase: 4
title: "Phase 4: Optional NFC Module (NXP PN7160 NCI 2.0) on Shared Bus HAL"
status: pending
priority: P1
effort: "3d"
dependencies: [3]
---

# Phase 4: Optional NFC Module (NXP PN7160 NCI 2.0) on Shared Bus HAL

## Goal

Implement the optional `NXP PN7160` NCI 2.0 NFC module (`firmware/modules/nfc_pn7160/`) purely on `vk_hal_bus.h` (portable across both MCUs, verified on `STM32U585` first), supporting ISO-DEP FIDO2/PIV/OpenPGP/OATH HCE with **non-bypassable** Fresh-Edge `BTN_OK` UP (both USB-powered and battery-powered), 13.56 MHz Reader UID scanning, Type-4 Tag / static UID emulation, and graceful boot-probe fallback when unattached.

## Context & Verified Evidence

- **Critical `canokey-core` NFC UP & Dispatch Contracts (Verified via Red-Team):** <!-- Red-Team Fix #1, #2 -->
  - Every upstream applet short-circuits on `is_nfc()` **before** calling `wait_for_user_presence()` (`external/canokey-core/applets/ctap/ctap.c:45-50`, `openpgp/openpgp.c:184-187`, `piv/piv.c:287-290`, `oath/oath.c:498-499`, `ctap/u2f.c:71,141`). Therefore, `-Wl,--wrap=wait_for_user_presence` alone is NEVER reached if `is_nfc()` returns `1`! VeriKey MUST **never call `set_nfc_state(1)`** (and additionally link `-Wl,--wrap=is_nfc` returning `0` when `VK_CFG_NFC_PN7160=1`), while dispatching NFC APDUs via the real `canokey-core` API `build_capdu()` + `process_apdu_from(&capdu, &rapdu, APDU_TRANSPORT_NFC)` (`external/canokey-core/src/apdu.c:712`, `include/apdu.h:170`), which preserves `APDU_TRANSPORT_NFC` routing (`FIDO_AID`, `openpgp_nfc`/`piv_nfc` policies) while forcing every applet (plus explicit Fresh-Edge `BTN_OK` for U2F touch) through physical UP confirmation!
  - `up_keepalive_poll_cb()` (`components/canokey_port/device_port.c:242-274`) previously aborted whenever `!device_usb_ready()` and fell through to `CCID_ServicePresencePoll()` — which immediately cancels battery-powered NFC prompts and lets background `pcscd` polls preempt in-flight NFC APDUs. Likewise `send_keepalive_during_processing()` (`external/canokey-core/src/device.c:161`) returns `LOOP_CANCEL` when `!device_usb_ready()`. Both MUST branch explicitly on `verikey_transport_current() == VERIKEY_TRANSPORT_NFC`, polling PN7160 RF-field liveness (`vk_nfc_rf_active()`) instead of USB readiness/CCID!
  - `nfc_hce_bridge.c` MUST execute APDU dispatch strictly inside `canokey_thread` (never from an ISR or separate NFC worker thread), acquire Phase 2's symmetric `s_busy_transport` (`VERIKEY_TRANSPORT_NFC`) AND coordinate `acquire_apdu_buffer()` so `shared_io_buffer` (`ccid.c:154`, `apdu.c:124`) is never clobbered concurrently by CCID or CTAPHID!
- `NXP PN7160` handles ISO 14443-3/4, FDT timing, chaining, and `S(WTX)` on its internal Cortex-M0 over NCI 2.0. **Locked variant:** `PN7160A1HN` (**I²C** `0x28`, dedicated `i2c2` bus isolated from exterior OLED `i2c1` + `IRQ` + `VEN`); `pn7160_transport.c` keeps transport framing modular so SPI (`B1HN`) stays easy to add later <!-- Updated: Validation Session 1 - locked PN7160A1HN I2C variant -->. Runs actively powered off USB/LiPo (no passive RF energy harvesting, no MIFARE Classic Crypto-1).
- `[UNVERIFIED]` Exact GPIO pin numbers for `i2c2` (`SDA`/`SCL`), `NFC_IRQ`, and `NFC_VEN` on the user's bench `WeAct STM32U585CIU6` wiring will be finalized in `weact_stm32u585.dts` before bench flashing.

## Files to Create / Modify

- Create in `firmware/modules/nfc_pn7160/`:
  - `include/vk_mod_nfc.h` (public API: `vk_nfc_init()`, `vk_nfc_is_present()`, `vk_nfc_rf_active()`, `vk_nfc_poll_step()`, `vk_nfc_set_mode(HCE | READER | TAG_EMU | OFF)`, `vk_nfc_power_down()`)
  - `pn7160_transport.c` (NCI packet framing over `vk_hal_bus.h` supporting compile-selectable `VK_CFG_NFC_BUS_I2C` (`0x28`) and `VK_CFG_NFC_BUS_SPI`, `VEN` hard reset pulse, `IRQ` rising-edge EXTI / poll wait with bounded timeout)
  - `nci_core.c` (NCI 2.0 `CORE_RESET_CMD`/`RSP`, `CORE_INIT_CMD`/`RSP`, `CORE_SET_CONFIG` for `LA_NFCID1`/`LA_SEL_INFO`, `RF_DISCOVER_MAP`, `RF_DISCOVER_CMD`, `RF_INTF_ACTIVATED_NTF`, `RF_DEACTIVATE_NTF`)
  - `nfc_hce_bridge.c` (executes strictly inside `canokey_thread`; acquires symmetric `VERIKEY_TRANSPORT_NFC` busy lease + `acquire_apdu_buffer()`; routes ISO-DEP `ISO14443-4` Data Packets via `build_capdu()` + `process_apdu_from(&capdu, &rapdu, APDU_TRANSPORT_NFC)`; enforces mandatory Fresh-Edge `BTN_OK` UP including U2F; rejects `applets/admin` `0x6A82`; releases lease on `RF_DEACTIVATE_NTF` or transaction end) <!-- Red-Team Fix #1, #2 -->
  - `nfc_reader_and_tag.c` (13.56 MHz Reader mode `ATQA`/`SAK`/4B–7B UID capture into encrypted LittleFS badge slots via `vk_crypto_lfs_encrypt()` + OLED/Nav menu selection + Type-4 Tag / static UID `LA_NFCID1` emulation)
- Modify:
  - `firmware/core/cmake/canokey_codegen.cmake` (set `ENABLE_NFC=1` and `-Wl,--wrap=is_nfc` when `VK_CFG_NFC_PN7160=1`) <!-- Red-Team Fix #1 -->
  - `firmware/core/canokey/vk_device_port.c` (implement `__wrap_is_nfc()` returning `0`, add explicit `VERIKEY_TRANSPORT_NFC` branch in `up_keepalive_poll_cb()` polling `vk_nfc_rf_active()` instead of `device_usb_ready()`/`CCID_ServicePresencePoll()`, decouple `send_keepalive_during_processing()` and NFC session acquire from `device_usb_ready()`, and enforce symmetric `s_busy_transport` + `acquire_apdu_buffer()` across USB ↔ NFC) <!-- Red-Team Fix #1, #2 -->
  - `firmware/core/ui/vk_ui_manager.c` (add NFC mode status / Reader UID display when `VK_FEAT_OLED` and `VK_FEAT_NFC_PN7160` are both detected)
  - `firmware/ports/stm32u585/boards/weact/weact_stm32u585/weact_stm32u585.dts` & `src/board_pins.h` (bind dedicated NFC bus — isolated from OLED I²C — plus `NFC_IRQ` and `NFC_VEN` pins)
  - `firmware/host_sim/test_core_and_modules.c` (add mock NCI 2.0 unit tests: boot-probe timeout fallback, `process_apdu_from(..., APDU_TRANSPORT_NFC)` dispatch, `is_nfc()==0` mandatory UP enforcement for FIDO2/U2F/OpenPGP/PIV/OATH, battery-mode `!device_usb_ready()` NFC UP completion without cancel, and simultaneous USB CCID/WebUSB ↔ NFC lease contention proving zero `shared_io_buffer` clobber) <!-- Red-Team Fix #1, #2 -->

## Requirements

- [ ] `firmware/modules/nfc_pn7160/` has zero direct Zephyr, STM32, or ESP-IDF includes (100% pure C over `vk_hal_bus.h` and `vk_hal_platform.h`).
- [ ] **Hybrid Boot-Probe Fallback:** If `PN7160` fails `VEN` reset + `CORE_RESET_RSP` within 150 ms at boot, firmware drives `VEN=0`, atomically clears `VK_FEAT_NFC_PN7160` in `detected_features` (keeping `compiled_features` bit set), and continues booting USB Composite + OLED cleanly.
- [ ] **Non-Bypassable Physical UP on NFC (USB & Battery):** `__wrap_is_nfc()` returns `0` so FIDO2 CTAP2, U2F, OpenPGP, PIV, and touch-gated OATH over NFC ALWAYS require Fresh-Edge `BTN_OK` confirmation; `up_keepalive_poll_cb()` polls `vk_nfc_rf_active()` (NOT `device_usb_ready()` or `CCID_ServicePresencePoll()`) so battery-powered NFC prompts succeed cleanly.
- [ ] **Symmetric Exclusive Transport Lease & Buffer Ownership:** All NFC APDU dispatches run on `canokey_thread` under symmetric `s_busy_transport` + `acquire_apdu_buffer()`, rejecting competing USB/NFC callers with busy errors during active transactions and calling `device_applet_context_reset()` (including clearing `s_oath_selected`) on idle cross-transport switch.
- [ ] **Bus Isolation & Low-Power Safe Shutdown:** `PN7160` bus pins are statically asserted disjoint from exterior `OLED` I²C pins in `board_pins.h`; `vk_nfc_power_down()` pulls `VEN=0` (Hard Power Down) on idle/sleep/shutdown.

## Implementation Steps

1. Implement `pn7160_transport.c` on `vk_hal_bus.h` with `VEN` reset pulse (`LOW >= 10 ms`, `HIGH >= 10 ms`), `IRQ` wait helper, and compile-time `I2C` (`A1HN`) / `SPI` (`B1HN`) framing.
2. Implement `nci_core.c` state machine (`RESET` → `INIT` → `DISCOVER_MAP` → `DISCOVER` listen/poll modes, `vk_nfc_rf_active()` state tracking `RF_INTF_ACTIVATED_NTF`/`RF_DEACTIVATE_NTF`) with explicit 150 ms timeout fallback (`VEN=0`).
3. Update `vk_device_port.c` with `__wrap_is_nfc()` returning `0`, explicit `VERIKEY_TRANSPORT_NFC` branch in `up_keepalive_poll_cb()` and keepalive/session paths (decoupled from `device_usb_ready()`), and symmetric `s_busy_transport` + `acquire_apdu_buffer()` locking.
4. Implement `nfc_hce_bridge.c` running on `canokey_thread`, dispatching ISO-DEP frames through `build_capdu()` + `process_apdu_from(&capdu, &rapdu, APDU_TRANSPORT_NFC)` with mandatory Fresh-Edge `BTN_OK` UP (including U2F).
5. Implement `nfc_reader_and_tag.c` for 13.56 MHz UID scan, encrypted LittleFS badge slot storage (via `vk_crypto_lfs_encrypt()`), and static UID (`LA_NFCID1`) / Type-4 Tag emulation controlled via OLED + Nav Buttons (default HCE mode when headless).
6. Add `host-sim` tests covering missing-PN7160 fallback, battery-mode (`!device_usb_ready()`) NFC UP pass, mandatory UP across FIDO2/U2F/OpenPGP/PIV/OATH, and USB ↔ NFC contention.
7. Bench-test on `WeAct STM32U585CIU6`: (a) PN7160 detached → verify USB + `OTA_INFO` `detected_features` bit 2 = 0; (b) PN7160 attached (both USB-connected with `pcscd` running AND battery/power-only USB) → verify phone NFC FIDO2 WebAuthn tap (requires fresh `BTN_OK` press), PIV/OATH NFC APDU, Reader UID scan, and Type-4 Tag emulation.

## Todo

- [ ] Implement `pn7160_transport.c` (I²C + SPI over `vk_hal_bus.h`, `VEN`/`IRQ`)
- [ ] Implement `nci_core.c` NCI 2.0 state machine + `vk_nfc_rf_active()` + boot-probe graceful fallback
- [ ] Update `vk_device_port.c` (`__wrap_is_nfc()`, NFC branch in `up_keepalive_poll_cb()`, decouple NFC from `device_usb_ready()`, symmetric lease + `acquire_apdu_buffer()`)
- [ ] Implement `nfc_hce_bridge.c` (`process_apdu_from(..., APDU_TRANSPORT_NFC)` on `canokey_thread` + mandatory Fresh-Edge `BTN_OK` UP including U2F)
- [ ] Implement `nfc_reader_and_tag.c` (Reader UID scan + encrypted LittleFS slots + Type-4 Tag / `LA_NFCID1`)
- [ ] Pass `host-sim` mock NCI 2.0, battery-NFC UP, USB↔NFC contention, and fallback unit tests
- [ ] Bench-verify on `STM32U585` (attached USB-powered + power-only HCE/Reader/Tag and detached fallback)

## Verification & Success Criteria

- `grep -rn "esp_err\.h\|freertos/\|zephyr/\|stm32u5xx\|psa/crypto\.h" firmware/modules/nfc_pn7160/` returns 0 matches.
- `ctest --test-dir build_host --output-on-failure` passes all NCI 2.0, `is_nfc()==0` UP enforcement, battery `!device_usb_ready()` NFC UP, USB↔NFC lease contention, and missing-PN7160 fallback tests.
- On physical `STM32U585` (`stm32u585-full`):
  - Detached PN7160: boots in < 1s, `verify_phase1_host.py --check-ota-info` reports `compiled_features` bit 2 = 1 and `detected_features` bit 2 = 0.
  - Attached PN7160: mobile NFC FIDO2 WebAuthn authenticates ONLY after fresh `BTN_OK` press (both when plugged into a host running `pcscd` and when powered via USB power bank with no USB host); Reader mode scans a 13.56 MHz tag UID and saves it encrypted in LittleFS.

## Risk Assessment

- **ISO-DEP `FWT` / `S(WTX)` Timeout During Long User Presence Wait (up to 25s):** Phone NFC stacks may drop RF fields on long pauses; verify `PN7160` RF `WTX` behavior on Android/iOS during bench testing and record measured timeout limits in `docs/system-architecture.md`.
- **I²C Bus Contention / Pinout Adjustment (`[UNVERIFIED]`):** `PN7160A1HN` I²C (`0x28`) is locked on dedicated `i2c2` (separate from OLED `i2c1`). Observable signal: `CORE_RESET_RSP` timeout on bench. Pre-decided response: adjust only `i2c2`/`IRQ`/`VEN` pins in `weact_stm32u585.dts` and `board_pins.h` without modifying `nci_core.c` or `nfc_hce_bridge.c` <!-- Updated: Validation Session 1 - locked PN7160A1HN I2C -->.
