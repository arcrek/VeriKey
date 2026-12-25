---
title: Unified Multi-MCU Firmware Plan (ESP32-S3 + STM32U585 Zephyr/TF-M)
date: 2026-12-25
summary: Completed --hard plan with 4-persona red-team review (14 findings fixed) and validation gate for unifying VeriKey onto main.
---

# Unified Multi-MCU Firmware Plan (ESP32-S3 + STM32U585 Zephyr/TF-M)

## What happened
- Completed advisory reframing and `--hard` planning for retiring branches `v2` and `thesis` in favor of a single unified `main` architecture: pure-C `firmware/core/`, hybrid optional `firmware/modules/` (`OLED`, `Nav Buttons`, `NXP PN7160A1HN` I2C NFC, plus preserved `OPTIGA Trust M` seam for `ESP32-S3`), `firmware/ports/esp32s3/` (`ESP-IDF v6.1.1` + TinyUSB), `firmware/ports/stm32u585/` (`Zephyr RTOS` `usbd` + `TF-M` + `MCUboot BL2`), and synchronized `web/` + CI.
- Scaffolded and validated `plans/261225-0649-verikey-unified-multi-mcu-firmware/` (7 phases, 83 tasks, `ak plan validate` = valid).
- 4-persona adversarial Red-Team review caught and resolved 14 codebase-evidenced flaws (7 Critical, 5 High, 2 Medium), notably: `canokey-core` `is_nfc()` UP bypass + `!device_usb_ready()` battery NFC cancel, asymmetric transport lease & `shared_io_buffer` aliasing, impossible single-`SECWM1` split-secure Bank 1 layout + cleartext `canokey_lfs`, raw CRT RSA / non-P256 curve split under TF-M `PROFILE_MEDIUM`, missing production MCUboot BL2 keys & hardware anti-rollback, 64B `s_ota_info_buf` overflow, domain-less OTA signature substitution, ISR-unsafe unmount mutexes, and circular `vk_kv_*` boot dependency.

## Decisions locked in Validation Session 1
- NFC hardware: `NXP PN7160A1HN` I2C (`0x28`, dedicated `i2c2` isolated from OLED `i2c1`).
- STM32U585 WebDFU recovery: CI builds and signs `stm32u585-<preset>-recovery-nontfm.bin` (`TZEN=0`, badged as Non-TrustZone/Quick-Start) into `manifest.json` v2 alongside official TF-M `/ns` (`OTA .bin` + `SWD .hex`).
- STM32U585 TF-M crypto split: TF-M `PROFILE_MEDIUM` (HUK/ITS/P-256/AES/HMAC/TRNG, non-exportable handles) + compact NS mbedTLS (raw CRT RSA + `SECP256K1`/`384R1`/`521R1`, TF-M wrapped at rest, zeroized immediately).
- Branch cleanup: Phase 1 deletes both local and remote `v2` and `thesis` after reconciling and pushing `main`.

## Next steps
- Await user choice at Post-Plan Handoff (`/ak-cook plans/261225-0649-verikey-unified-multi-mcu-firmware/plan.md` when ready to implement).

> Historical work record — not durable authority. Prefer docs/specs/ADRs for current decisions.
