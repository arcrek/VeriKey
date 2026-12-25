---
title: "VeriKey Unified Multi-MCU Firmware (ESP32-S3 + STM32U585 Zephyr/TF-M) & Hybrid Optional Modules"
description: "Unify VeriKey onto main by extracting an SDK-agnostic pure-C core, hybrid optional hardware modules (OLED, Nav Buttons, PN7160 NFC, OPTIGA Trust M seam), native ports for ESP32-S3 (ESP-IDF) and STM32U585 (Zephyr + TF-M + MCUboot), and a capability-aware Web Manager."
status: in-progress
priority: P1
effort: "19d"
branch: "main"
tags: [firmware, refactor, multi-mcu, esp32-s3, stm32u585, zephyr, tf-m, nfc, webusb, web]
blockedBy: []
blocks: []
created: 2026-12-25
---

# VeriKey Unified Multi-MCU Firmware & Hybrid Optional Modules

## Overview

Unify VeriKey onto a single `main` branch (retiring `v2` and `thesis`) with a pure-C, SDK-agnostic `firmware/core/` (including shared USB protocol logic, domain-separated OTA verification, and consolidated Ed25519), hybrid optional `firmware/modules/` (`OLED`, `Nav Buttons`, `NXP PN7160` NFC, plus a preserved `OPTIGA Trust M` seam for `ESP32-S3`), native best-fit SDK ports (`firmware/ports/esp32s3/` on `ESP-IDF v6.1.1` + TinyUSB; `firmware/ports/stm32u585/` on `Zephyr RTOS` `usbd` + `TF-M` + `MCUboot BL2`), and a capability-aware multi-target Web Manager (`web/`).

## Goals

| # | Goal | Priority |
|---|---|---|
| 1 | Single source of truth on `main` across `ESP32-S3` and `STM32U585` (retire `v2` and `thesis` branches) | P1 |
| 2 | Zero-regression `ESP32-S3` baseline while prioritizing `STM32U585` (`WeAct STM32U585CIU6`) + OLED/Nav/PN7160 bring-up | P1 |
| 3 | Hybrid optional modules: compile-time minimal builds + boot-probe graceful fallback on default release presets | P1 |
| 4 | Hardware Root-of-Trust on `STM32U585` via Zephyr + `TF-M` (TrustZone, HUK/SAES, HW PKA, non-exportable ITS/PSA handles, MCUboot Dual-Bank with production BL2 keys) | P1 |
| 5 | Backward-compatible 76B `OTA_INFO (0x30)` v2 capability reporting, domain-separated on-device + browser OTA guard, and verified WebSerial + WebDFU recovery in `web/` | P1 |

## Architecture Summary

```mermaid
flowchart TB
    Web["Web Manager (web/)\nCapability UI + Verified OTA Guard + WebSerial & WebDFU"]
    Core["firmware/core/ (Pure C, vk_err_t)\ncanokey-core glue + usb/ protocol core + ed25519 + UI/UP SM + 6 HAL headers"]
    Mods["firmware/modules/ (Hybrid Compile + Boot Probe)\noled_ssd1306 • nav_buttons • nfc_pn7160 • [seam: se_trustm]"]
    ESP["firmware/ports/esp32s3/ (ESP-IDF v6.1.1)\nTinyUSB adapter • PSA-SW/NVS • esp_ota_ops • 16B LittleFS"]
    STM["firmware/ports/stm32u585/ (Zephyr + TF-M)\nusbd adapter • Stage 2a TZEN=0 -> Stage 2b /ns TF-M + MCUboot BL2"]

    Web <-->|"USB 0x20A0:0x42D4 + 76B OTA_INFO v2"| Core
    Core --> Mods
    Core --> ESP & STM
    Mods --> ESP & STM
```

## Phases

| # | Phase | Status | Effort | Dependencies |
|---|-------|--------|--------|--------------|
| 1 | [Branch Unification, Core HAL Contracts & Shared Build CMake](./phase-01-start.md) | Completed | 1.5d | — |
| 2 | [Pure-C Core Extraction, USB Protocol Split & ESP32-S3 Port Migration](./phase-02-core-extraction-and-esp32s3-port.md) | In Progress (awaiting Step 7 HW check) | 4d | Phase 1 |
| 3 | [STM32U585 Zephyr Non-TF-M Bring-Up (TZEN=0, usbd Composite & Hybrid OLED/Nav)](./phase-03-stm32u585-zephyr-non-tfm-bringup.md) | Pending | 3.5d | Phase 2 |
| 4 | [Optional NFC Module (NXP PN7160 NCI 2.0) on Shared Bus HAL](./phase-04-nfc-pn7160-optional-module.md) | Pending | 3d | Phase 3 |
| 5 | [STM32U585 TrustZone (TF-M /ns), Hardware RoT & MCUboot Dual-Bank OTA](./phase-05-stm32u585-tfm-rot-and-mcuboot-ota.md) | Pending | 3.5d | Phase 3, Phase 4 |
| 6 | [Multi-Target OTA Signing, WebUSB OTA_INFO v2 & Web Manager](./phase-06-webusb-ota-v2-and-web-manager.md) | Pending | 2d | Phase 2, Phase 5 |
| 7 | [Unified Multi-MCU CI, Release Packaging & End-to-End Verification](./phase-07-unified-ci-release-and-e2e-verification.md) | Pending | 1.5d | Phase 1–6 |

## Extension Trace (Next Credible Variant: Optional `OPTIGA Trust M` on `ESP32-S3`)

- **Stable Contract:** `firmware/core/include/vk_hal_crypto.h` (preserving `"VKSE050\0"` 32B Key-Reference Envelope, `rsa_key_t.p` rule, `vk_crypto_caps_t`, `vk_crypto_lfs_{encrypt,decrypt}()`), `firmware/core/include/vk_hal_bus.h` (`vk_i2c_*`), `firmware/core/usb/usb_proto_ota.c` (`OTA_INFO` bit `VK_FEAT_OPTIGA_TRUSTM`), and `web/` `OtaInfo.detectedFeatures` capability gating.
- **Pieces That Change When Trust M Lands Later:** Add `firmware/modules/se_trustm/` implementing `vk_hal_crypto.h` over `I2C_NUM_1` (`GPIO41/42`, `TRUSTM_RST` `GPIO10`), enable `VK_CFG_SE_TRUSTM=1` in `firmware/ports/esp32s3/`, and add `#sign`/`#security` views in `web/` gated on `detectedFeatures & VK_FEAT_OPTIGA_TRUSTM`.
- **Unchanged:** `firmware/core/`, `firmware/ports/stm32u585/`, `firmware/modules/{oled_ssd1306,input_buttons,nfc_pn7160}`, USB descriptors, and `manifest.json` v2 schema.
- **Proof in This Plan:** Phase 1 locks `vk_hal_crypto.h` + `vk_crypto_caps_t`; Phase 2 keeps all 6 `test_app/` invariants (including `VKSE050` envelope tests) green; Phase 6 reserves `VK_FEAT_OPTIGA_TRUSTM` in `OTA_INFO` + `web/src/usb/transport.ts`.

## Load-Bearing Assumptions

1. **Pure 2 MB Internal Dual-Bank Flash on `STM32U585` (`[UNVERIFIED]` until Phase 5 build):** Upstream Zephyr `b_u585i_iot02a` TF-M defaults secondary slots to external 64 MB OSPI flash (`0x70000000`). WeAct `STM32U585CIU6` lacks that OSPI flash, so our custom `flash_layout.h` must fit contiguous Bank 1 Secure (`BL2 + ITS/PS/OTP + TF-M S Slot0` under single `SECWM1`) + `NS Slot0` (including compact NS mbedTLS RSA/MPI+ECP) + Bank 2 Secondary + `canokey_lfs` inside 2 MB internal flash. *Break signal:* linker overflow or `srec_cat` overlap. *Pre-decided response:* switch TF-M profile to `SMALL` + selective partitions or MCUboot `SWAP_USING_MOVE` before replanning.
2. **Zephyr `usbd` (`USB_DEVICE_STACK_NEXT`) Supports VeriKey's 3-Interface Composite on STM32U5 OTG FS:** Specifically HID (`ITF 0`), custom `usbd_class_api` CCID `0x0B` (`ITF 1`), EP0-only WebUSB `0xFF` (`ITF 2`), and BOS WebUSB + MSOS20 (`usbd_add_descriptor`). *Break signal:* Linux `pcscd`/`libccid` or Windows WinUSB fails to bind during Phase 3 bench test. *Pre-decided response:* inspect USB descriptors via `lsusb -v` / Wireshark and patch Zephyr `usbd` descriptor alignment before touching Phase 4+.
3. **Bench Pinout & `PN7160` Bus Variant (`[UNVERIFIED]` until Validation Session):** Physical WeAct `STM32U585CIU6` wiring and whether the PN7160 module is `A1HN` (I²C) or `B1HN` (SPI) must be confirmed before flashing Phase 3/4. *Pre-decided response:* isolate pin assignments in `weact_stm32u585.dts` + `board_pins.h` and support both I²C and SPI in `pn7160_transport.c`.

## Success Criteria

- [x] `v2` and `thesis` branches retired; `main` holds unified docs, code, and native SDK presets.
- [ ] `grep -rn "esp_err\.h\|freertos/\|zephyr/\|stm32u5xx\|psa/crypto\.h" firmware/core/ firmware/modules/` returns 0 matches.
- [ ] `host-sim`, `esp32s3-headless`, `esp32s3-full`, `stm32u585-headless`, `stm32u585-full` (Zephyr + TF-M `/ns` + MCUboot with production BL2 keys), `scripts/test_sign_ota.py`, and `web/` (`tsc`, `npm test`, `npm run build`) all pass in CI.
- [ ] `ESP32-S3` passes `test_app/` (6 Unity tests) and `scripts/verify_phase1_host.py --test-fido2 --check-ota-info` with zero regression.
- [ ] `STM32U585` (`weact_stm32u585/stm32u585xx/ns`) enumerates `0x20A0:0x42D4`, passes hybrid OLED/PN7160 boot-probe fallback tests, runs NFC HCE/Reader/Tag with mandatory Fresh-Edge `BTN_OK` UP, and completes domain-separated signed WebUSB Dual-OTA + automatic MCUboot rollback.
- [ ] Both on-device `OTA_BEGIN` and Web Manager reject 100% of cross-MCU and cross-preset OTA mismatches, and recovery flashers verify SHA-256 + Ed25519 signatures before flashing.

## Red Team Review

### Session — 2026-12-25
**Findings:** 14 (14 accepted, 0 rejected)
**Severity breakdown:** 7 Critical, 5 High, 2 Medium

| # | Finding | Severity | Disposition | Applied To |
|---|---------|----------|-------------|------------|
| 1 | `is_nfc()` bypasses `-Wl,--wrap=wait_for_user_presence`, `!device_usb_ready()` cancels battery NFC, non-existent `device_recv_apdu()` | Critical | Accept | Phase 4 |
| 2 | Asymmetric transport lease (`s_webusb_busy_lease` only), `shared_io_buffer` aliasing, stale `s_oath_selected`, missing `acquire` in `OTA_BEGIN` | Critical | Accept | Phase 2, Phase 4 |
| 3 | Impossible Bank 1 `SECWM1` split-secure layout + cleartext `canokey_lfs` + NS RAM key export + `dev_priv_key` test attestation | Critical | Accept | Phase 2, Phase 5 |
| 4 | Raw RSA CRT (`rsa_private()`) + `SECP256K1`/`384R1`/`521R1` + AES-ECB shim unsupported by TF-M `PROFILE_MEDIUM` `psa_crypto` | Critical | Accept | Phase 5 |
| 5 | Missing production MCUboot BL2 signing keys (`root-*.pem` NS→S escalation) + missing BL2/ESP32-S3 hardware anti-rollback | Critical | Accept | Phase 2, Phase 5, Phase 7 |
| 6 | 76B `OTA_INFO` overflows `s_ota_info_buf[64]`, unsafe v1 fallback on `<76B`, missing Phase 2/3 verifier, wrong line citation | Critical | Accept | Phase 1, Phase 2, Phase 3, Phase 6 |
| 7 | Relocating `main/`, removing `components/` & `CONFIG_VERIKEY_HEADLESS_DEVKIT` breaks `test_app/`, `board_pins.h`, `session_power.c`, and CI | Critical | Accept | Phase 2 |
| 8 | Domain-less shared OTA signature allows cross-preset bricking + premature `!vbus_present` 50ms rollback cancellation | High | Accept | Phase 2, Phase 5, Phase 6, Phase 7 |
| 9 | Cross-core unmount data race (`s_webusb_busy`) & ISR-blocking mutex in `*_on_unmount()` | High | Accept | Phase 2, Phase 3 |
| 10 | Circular boot dependency if `vk_kv_*` is backed by `canokey_lfs` (ephemeral fallback + auto-format wipe) | High | Accept | Phase 1, Phase 3, Phase 5 |
| 11 | `vk_hal_crypto.h` missing managed AES-256-GCM AEAD + `vk_zeroize()`, plus `#ifdef` unsigned-OTA trap with `0`/`1` macros | High | Accept | Phase 1, Phase 2 |
| 12 | Missing `TZEN=0` WebDFU binary + `deploy-web-manager.yml` drops `*.hex`, unverified recovery flashers, missing STM32 OTA pubkey Kconfig/CI parity | High | Accept | Phase 3, Phase 5, Phase 6, Phase 7 |
| 13 | Unconsumed `firmware/presets/*.preset` layer duplicates native SDK overlays | Medium | Accept | Phase 1 |
| 14 | Missing consumer updates across `docs/codebase-summary.md`, `docs/code-standards.md`, `web/public/llms.txt`, `DisconnectedOnboarding.tsx`, `TroubleshootingDrawer.tsx`, `webusb-transport.ts:64`, `error-messages.ts:192`, and `wiki/` | Medium | Accept | Phase 2, Phase 6, Phase 7 |

### Whole-Plan Consistency Sweep (Red Team)
- Files reread: `plan.md`, `phase-01-start.md` through `phase-07-unified-ci-release-and-e2e-verification.md`
- Decision deltas checked: 14
- Reconciled stale references: 14 (removed `firmware/presets/*.preset`, updated Bank 1 `SECWM1` contiguous layout, fixed `verikey_ota.c:558-595` citation, synchronized `OTA_INFO` 76B buffer & `process_apdu_from` + domain-separated OTA v2 across all phases)
- Unresolved contradictions: 0 (open user bench choices carried cleanly into Validation Gate)

## Validation Log

### Session 1 — 2026-12-25
**Trigger:** `--hard` post-red-team validation gate
**Questions asked:** 4

### Verification Results
- **Tier:** Full (7 phases; 4 adversarial verification roles executed in Red Team + remaining `[UNVERIFIED]` tags audited)
- **Claims checked:** 42
- **Verified:** 39 | **Failed:** 0 | **Unverified:** 3 (remaining `[UNVERIFIED]` items are physical hardware/runtime measurements settled during bench bring-up: exact `WeAct STM32U585CIU6` board pinout, exact 2 MB TF-M `/ns` flash sizes from `arm-none-eabi-size`, and Windows WinUSB/Zadig driver UX for ST ROM DFU `0483:df11`)

#### Questions & Answers

1. **[Assumptions]** Module NFC NXP PN7160 bạn đang có (hoặc dự định dùng) là biến thể giao tiếp nào?
   - Options: PN7160A1HN (I2C — tiết kiệm chân trên WeAct STM32U585CIU6, tách bus I2C riêng với OLED) (Recommended) | PN7160B1HN (SPI) | Chưa chốt / chưa mua module PN7160 — cứ giữ code hỗ trợ chọn I2C mặc định qua Kconfig và tách transport để đổi sang SPI dễ dàng
   - **Answer:** PN7160A1HN (I2C — tiết kiệm chân trên WeAct STM32U585CIU6, tách bus I2C riêng với OLED)
   - **Rationale:** Locks Phase 4 primary hardware bus to I²C (`0x28`, dedicated `i2c2` separate from OLED `i2c1`) while keeping `pn7160_transport.c` modular.

2. **[Tradeoffs]** Chọn phương án xuất artifact cho WebDFU recovery trên STM32U585:
   - Options: Phương án A: CI chỉ build bản /ns TF-M + MCUboot chính thức (OTA .bin + SWD .hex); WebDFU chỉ nhận file .bin TZEN=0 local khi dev/test (không đưa bản non-TrustZone lên manifest chính thức) (Recommended) | Phương án B: CI build thêm stm32u585-<preset>-recovery-nontfm.bin (TZEN=0) lên manifest.json (gắn nhãn rõ Non-TrustZone/Quick-Start) để hỗ trợ one-click WebDFU cho người không có ST-Link
   - **Answer:** Phương án B: CI build thêm stm32u585-<preset>-recovery-nontfm.bin (TZEN=0) lên manifest.json (gắn nhãn rõ Non-TrustZone/Quick-Start) để hỗ trợ one-click WebDFU cho người không có ST-Link
   - **Rationale:** Enables zero-ST-Link WebDFU quick-start/recovery on fresh `TZEN=0` boards via official signed release assets, clearly badged as Non-TrustZone / Quick-Start (no HUK/TF-M) alongside official TF-M `/ns` (`OTA .bin` + `SWD .hex`).

3. **[Architecture]** Vì PSA Crypto 1.x / TF-M PROFILE_MEDIUM không có raw unpadded CRT rsa_private() cho OpenPGP/PIV và thiếu SECP256K1/521R1, bạn chọn phương án nào cho Phase 5?
   - Options: TF-M PROFILE_MEDIUM lo P-256, AES-GCM/CBC, HMAC, SHA-2, TRNG và HUK/ITS (khóa không bao giờ export ra NS RAM); raw CRT RSA và SECP256K1/384R1/521R1 chạy qua mbedTLS gọn nhẹ ở NS (khóa mã hóa khi lưu trong flash bằng TF-M và zeroize ngay sau khi dùng) (Recommended) | Viết thêm một custom TF-M Secure Partition riêng để chạy raw RSA modular exponentiation trực tiếp trên HW PKA trong Secure World (bảo mật tối đa nhưng tăng mạnh độ phức tạp và thời gian Phase 5)
   - **Answer:** TF-M PROFILE_MEDIUM lo P-256, AES-GCM/CBC, HMAC, SHA-2, TRNG và HUK/ITS (khóa không bao giờ export ra NS RAM); raw CRT RSA và SECP256K1/384R1/521R1 chạy qua mbedTLS gọn nhẹ ở NS (khóa mã hóa khi lưu trong flash bằng TF-M và zeroize ngay sau khi dùng)
   - **Rationale:** Confirms Phase 5 crypto boundary and avoids multi-week custom TF-M Secure Partition risk while keeping HUK/ITS/P-256/AES/TRNG isolated in Secure World and encrypting stored keys at rest.

4. **[Scope]** Về việc dọn nhánh git v2 và thesis ở Phase 1, bạn muốn phạm vi xóa đến đâu?
   - Options: Phase 1 chỉ xóa nhánh local (v2, thesis) sau khi gộp xong docs vào main; để bạn tự xác nhận hoặc xóa remote origin/v2 và origin/thesis thủ công trên GitHub (Recommended) | Cho phép Phase 1 xóa luôn cả nhánh local lẫn remote origin/v2 và origin/thesis sau khi xác nhận main đã đủ tài liệu và push thành công
   - **Answer:** Cho phép Phase 1 xóa luôn cả nhánh local lẫn remote origin/v2 và origin/thesis sau khi xác nhận main đã đủ tài liệu và push thành công
   - **Rationale:** Authorizes complete local + remote cleanup of `v2` and `thesis` in Phase 1 once `main` is verified and pushed.

#### Confirmed Decisions
- **PN7160 bus:** `PN7160A1HN` I²C (`0x28`, dedicated bus isolated from OLED I²C).
- **STM32U585 WebDFU artifact:** CI builds and signs `stm32u585-<preset>-recovery-nontfm.bin` (`TZEN=0`, `0x08000000`) into `manifest.json` v2 with explicit *"Non-TrustZone / Quick-Start (no HUK/TF-M)"* UI badge, in addition to official TF-M `/ns` (`OTA .bin` + `SWD .hex`).
- **STM32U585 TF-M crypto split:** TF-M `PROFILE_MEDIUM` (HUK/ITS/P-256/AES/HMAC/TRNG) + compact NS mbedTLS (raw CRT RSA + `SECP256K1`/`384R1`/`521R1`, TF-M wrapped at rest, zeroized immediately).
- **Branch retirement:** Delete both local and remote `v2` and `thesis` after `main` reconciliation & push verification.

#### Impact on Phases
- Phase 1: Authorize local + remote deletion of `v2` and `thesis` after pushing reconciled `main`.
- Phase 4: Lock `PN7160A1HN` I²C (`0x28`, `VK_CFG_NFC_BUS_I2C=1`, separate I²C bus from OLED) as primary bench configuration.
- Phase 5: Confirm TF-M `PROFILE_MEDIUM` + compact NS mbedTLS RSA/ECP crypto split.
- Phase 6: Wire official signed `stm32u585-<preset>-recovery-nontfm.bin` (`TZEN=0`) into `FirmwareView.tsx` one-click WebDFU recovery with clear *"Non-TrustZone / Quick-Start (no HUK/TF-M)"* badge alongside SWD `.hex` TF-M provisioning.
- Phase 7: Add `weact_stm32u585` (`TZEN=0`) recovery build (`stm32u585-<preset>-recovery-nontfm.bin` + `.sig`) to `build-stm32u585`, `release`, and `deploy-web-manager.yml` `manifest.json` v2 generator.

### Whole-Plan Consistency Sweep (Validation Session 1)
- Files reread: `plan.md`, `phase-01-start.md` through `phase-07-unified-ci-release-and-e2e-verification.md`
- Decision deltas checked: 4
- Reconciled stale references: 4 (locked `PN7160A1HN` I²C, locked `TZEN=0` WebDFU CI artifact + badge across Phases 6–7, confirmed Phase 5 crypto split, authorized local+remote branch cleanup in Phase 1)
- Unresolved contradictions: 0

<!-- slug: verikey-unified-multi-mcu-firmware -->
