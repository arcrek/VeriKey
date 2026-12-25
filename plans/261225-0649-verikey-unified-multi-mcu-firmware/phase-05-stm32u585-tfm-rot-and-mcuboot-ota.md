---
phase: 5
title: "Phase 5: STM32U585 TrustZone (TF-M /ns), Hardware RoT & MCUboot Dual-Bank OTA"
status: pending
priority: P1
effort: "3.5d"
dependencies: [3, 4]
---

# Phase 5: STM32U585 TrustZone (TF-M /ns), Hardware RoT & MCUboot Dual-Bank OTA

## Goal

Promote `ports/stm32u585/` from Non-TF-M bring-up to full **Zephyr + Trusted Firmware-M (`weact_stm32u585/stm32u585xx/ns`) + MCUboot BL2** with production BL2 signing keys and hardware anti-rollback inside `STM32U585`'s **2 MB internal dual-bank flash** (contiguous single-`SECWM1` Bank 1 layout, zero external OSPI dependency), keeping persistent master/wrapping keys non-exportable inside TF-M Secure World and enabling domain-separated signed WebUSB Dual-Bank OTA with safe rollback confirmation.

## Context & Verified Evidence

- **Contiguous Single-`SECWM1` Bank 1 Flash Geometry (Verified via Red-Team):** <!-- Red-Team Fix #3 -->
  - Upstream Zephyr `b_u585i_iot02a_ns` TF-M defaults secondary slots to an external 64 MB OSPI flash (`0x70000000`), which `WeAct STM32U585CIU6` lacks.
  - STM32U585 has only **one contiguous Secure Watermark register per bank** (`SECWM1_PSTRT..SECWM1_PEND` for Bank 1; `SECWM2` for Bank 2). Therefore, all Bank 1 Secure regions MUST be placed contiguously at the base of Bank 1 (`BL2` + `TF-M ITS/PS/OTP` + `TF-M S Slot0` under one `SECWM1`), followed by `NS Slot0` at the top of Bank 1!
- **Crypto Boundary Under `CONFIG_TFM_PROFILE_TYPE_MEDIUM=y` (Verified via Red-Team):** <!-- Red-Team Fix #3, #4 -->
  - `canokey-core` OpenPGP/PIV requires raw unpadded textbook CRT `rsa_private()` (`piv.c:2094-2106`, `verikey_crypto_psa.c:483-586`) plus curves `SECP256K1`/`SECP384R1`/`SECP521R1` (`verikey_crypto_psa.c:260-291`) and an AES-ECB-via-CBC-zero-IV shim (`:597-602`), while PSA Crypto 1.x / TF-M `PROFILE_MEDIUM` does NOT support raw textbook RSA or `SECP256K1`/`521R1`.
  - Therefore, Phase 5 splits crypto cleanly by capability <!-- Updated: Validation Session 1 - user confirmed TF-M PROFILE_MEDIUM + compact NS mbedTLS split -->:
    1. **TF-M Secure World (`psa_crypto` + `ITS` + HUK/SAES/HW PKA/TRNG):** Non-exportable persistent handles for `lfs_mk`, `env_mac_key`, `wrap_aes_key` (NEVER exported raw to Non-Secure SRAM!), P-256 hardware ECC, AES-GCM/CBC (including `vk_crypto_lfs_{encrypt,decrypt}()`), HMAC-SHA2, and NIST SP800-90B TRNG.
    2. **Non-Secure Core (`firmware/core/crypto/` + compact NS mbedTLS MPI/RSA+ECP):** `ed25519_standalone.c` (Ed25519/X25519) + compact NS mbedTLS MPI/RSA+ECP for raw CRT `rsa_private()` and `SECP256K1`/`384R1`/`521R1`, with stored private keys encrypted at rest via TF-M `vk_crypto_lfs_encrypt()` (eliminating cleartext `canokey_lfs` key storage) and zeroized immediately via `vk_zeroize()`. *(Future hardening option: custom TF-M PKA Secure Partition for raw RSA modexp.)*
- **Production BL2 Signing Keys & Anti-Rollback (Verified via Red-Team):** <!-- Red-Team Fix #5, #8 -->
  - Without overriding `SB_CONFIG_BOOT_SIGNATURE_KEY_FILE` / `CONFIG_TFM_KEY_FILE_S` / `CONFIG_TFM_KEY_FILE_NS`, Zephyr sysbuild embeds upstream's publicly committed `root-*.pem` keys into BL2, allowing NS → S privilege escalation! Production builds MUST supply offline/CI-secret BL2 keys and fail builds if default `root-*.pem` is detected.
  - Enable `MCUBOOT_HW_ROLLBACK_PROT` (`ih_security_counter`) in BL2, and require `verikey_usb_is_mounted()` (or explicit physical `BTN_OK` confirm on battery boot — NEVER `!vbus_present` alone) before calling `boot_write_img_confirmed()`.
- **Pre-Mount Storage Split:** Keep 32-byte secrets in TF-M `ITS` as non-exportable PSA keys, while keeping mutable 512-byte `plat_cfg` in a dedicated Non-Secure flash page outside `canokey_lfs` (avoiding `ITS_MAX_ASSET_SIZE` truncation and circular mount wipes) <!-- Red-Team Fix #10 -->.
- **TrustZone (`TZEN=1`) & ROM USB DFU:** Once `TZEN=1` + `SECWM1` are set, initial provisioning uses **SWD/ST-Link** (`stm32u585_provision_swd.sh`), daily updates use **WebUSB Dual-OTA → MCUboot BL2**, and WebDFU is scoped to `TZEN=0`/non-locked recovery.
- `[UNVERIFIED]` Exact flash sizes of `BL2`, `TF-M S`, `Zephyr NS` (including compact NS mbedTLS RSA/MPI+ECP), and secondary slots inside 2 MB internal flash must be confirmed with `arm-none-eabi-size` on the first `/ns` build.

## Files to Create / Modify

- Create / Modify in `firmware/ports/stm32u585/`:
  - `boards/weact/weact_stm32u585/weact_stm32u585_stm32u585xx_ns.dts` (pure 2 MB internal dual-bank flash map synchronized byte-for-byte with TF-M `flash_layout.h`, allocating USB OTG FS, I²C OLED, NFC bus, buttons, `plat_cfg` NS page, and `canokey_lfs` to Non-Secure while keeping SAES, PKA, HASH, RNG, TAMP, and ITS/PS/OTP in Secure World)
  - `tfm/platform/weact_stm32u585/flash_layout.h` & `region_defs.h` (pure 2 MB internal flash, zero `0x70000000` OSPI, 8 KB page aligned, **strictly contiguous Bank 1 Secure range for single `SECWM1`** `[UNVERIFIED]` target budget: Bank 1 = `BL2 96 KB (S)` + `TF-M ITS/PS/OTP/NV-Counters 96 KB (S)` + `TF-M S Slot0 224 KB (S)` [`SECWM1` = `0x08000000..0x08067FFF`, 416 KB] + `NS Slot0 608 KB (NS)` [`0x08068000..0x080FFFFF`] = `1024 KB`; Bank 2 = `S+NS Secondary Upgrade 832 KB` + `plat_cfg NS 16 KB` + `canokey_lfs 176 KB` = `1024 KB`) <!-- Red-Team Fix #3, #10 -->
  - `sysbuild.conf` & `conf/tfm_ns.conf` (`CONFIG_BUILD_WITH_TFM=y`, `CONFIG_BOOTLOADER_MCUBOOT=y`, `CONFIG_TFM_PROFILE_TYPE_MEDIUM=y`, `CONFIG_PSA_CRYPTO_CLIENT=y`, `CONFIG_TFM_ITS=y`, `CONFIG_IMG_MANAGER=y`, `CONFIG_MCUBOOT_IMG_MANAGER=y`, `SB_CONFIG_BOOT_SIGNATURE_KEY_FILE` / `CONFIG_TFM_KEY_FILE_{S,NS}` pointing to production/local key path — CI rejects upstream `root-*.pem`, `MCUBOOT_HW_ROLLBACK_PROT=y`, compact NS mbedTLS RSA/MPI+ECP config) <!-- Red-Team Fix #4, #5 -->
  - `src/hal_crypto_tfm.c` (replaces `hal_crypto_nontfm.c` when `CONFIG_BUILD_WITH_TFM=y`: creates/loads **non-exportable** `PSA_KEY_LIFETIME_PERSISTENT` handles in TF-M for `lfs_mk`, `env_mac_key`, `wrap_aes_key`; implements `vk_crypto_lfs_{encrypt,decrypt}()` via TF-M PSA AEAD so raw `lfs_mk` NEVER enters NS SRAM; routes P-256/AES-GCM/CBC/HMAC/TRNG through TF-M `psa_crypto` + preserves AES-ECB-via-CBC-zero-IV shim; runs raw CRT `rsa_private()` and `SECP256K1`/`384R1`/`521R1` via compact NS mbedTLS with keys wrapped at rest by TF-M and zeroized after use; gates `ensure_fido_dev_attestation()` off in production; exposes `VK_FEAT_STM32_TFM_ROT` in `vk_crypto_get_caps()` and `OTA_INFO` `detected_features`; fails closed on persistent storage/KAT error) <!-- Red-Team Fix #3, #4 -->
  - `src/hal_ota_mcuboot.c` (replaces `hal_ota_stub.c`: implements `vk_hal_ota.h` over Zephyr `flash_img_init`/`flash_img_buffered_write` into MCUboot secondary slot, verifies domain-separated Ed25519 signature at `OTA_BEGIN`, verifies MCUboot header magic `0x96F3B83D` at offset `0x00` + `ih_ver`/`ih_security_counter` anti-downgrade at `OTA_COMMIT`, calls `boot_request_upgrade(BOOT_UPGRADE_TEST)`, schedules reboot, and calls `boot_write_img_confirmed()` ONLY after 10 healthy `canokey_thread` passes AND `verikey_usb_is_mounted()` or explicit physical `BTN_OK` confirm on battery boot) <!-- Red-Team Fix #5, #8 -->
  - `src/hal_tamper.c` (configures STM32 `TAMP` / Backup SRAM zeroization on shutdown/tamper; **never** burns `RDP Level 2` automatically)
  - `firmware/core/canokey/vk_lfs_core.c` (wire `vk_crypto_lfs_{encrypt,decrypt}()` into sensitive applet key/credential storage paths so `canokey_lfs` files in Non-Secure Bank 2 are not stored as cleartext private keys) <!-- Red-Team Fix #3 -->
  - `scripts/stm32u585_provision_swd.sh` (interactive, operator-confirmed STM32CubeProgrammer CLI script computing contiguous `SECWM1_PSTRT=0..SECWM1_PEND` matching `flash_layout.h`, setting `TZEN=1`, flashing merged `BL2 + TF-M S + Zephyr NS` via ST-Link; separate opt-in `--lock-rdp2` flag requiring typed confirmation)

## Requirements

- [ ] `west build -b weact_stm32u585/stm32u585xx/ns --sysbuild` succeeds cleanly for both `stm32u585-headless` and `stm32u585-full` with **zero external OSPI flash references**, **strictly contiguous Bank 1 Secure partitions under single `SECWM1`**, and **zero overlapping flash segments**.
- [ ] Production BL2/TF-M signing keys are wired via `SB_CONFIG_BOOT_SIGNATURE_KEY_FILE` / `CONFIG_TFM_KEY_FILE_{S,NS}` with a CMake/CI guard failing on upstream default `root-*.pem`, and `MCUBOOT_HW_ROLLBACK_PROT` enforces monotonic `ih_security_counter`.
- [ ] `lfs_mk`, `env_mac_key`, and `wrap_aes_key` exist strictly as non-exportable `PSA_KEY_LIFETIME_PERSISTENT` handles in TF-M Secure World (zero raw key bytes in NS SRAM); sensitive applet keys written to NS `canokey_lfs` are encrypted at rest via `vk_crypto_lfs_encrypt()`; `ensure_fido_dev_attestation()` (`dev_priv_key`) is disabled in production builds.
- [ ] Full `canokey-core` crypto parity verified under `/ns`: P-256 (TF-M HW PKA), Ed25519/X25519 (`ed25519_standalone.c`), raw CRT RSA 2048/3072/4096 + `SECP256K1`/`384R1`/`521R1` (compact NS mbedTLS + TF-M wrapped at rest), AES-ECB shim, HMAC, and bounded Power-On KATs (fail-closed on mismatch).
- [ ] `OTA_INFO (0x30)` returns `mcu_id=0x02`, `ota_format=0x02`, and `VK_FEAT_STM32_TFM_ROT` set in `compiled_features` and `detected_features`.
- [ ] WebUSB Dual-OTA writes a signed MCUboot image into Bank 2 secondary slot, verifies domain-separated Ed25519 at `OTA_BEGIN` + SHA-256 + `0x96F3B83D` magic + anti-downgrade at `OTA_COMMIT`, reboots via `BOOT_UPGRADE_TEST`, and calls `boot_write_img_confirmed()` ONLY when USB mounts (or explicit physical `BTN_OK` confirm on battery), automatically rolling back unconfirmed images.
- [ ] **No Automatic Irreversible Lock-Out:** Neither build targets nor CI ever burn `TZEN=1`, `SECWM`, or `RDP Level 2`.

## Implementation Steps

1. Author contiguous-`SECWM1` `tfm/platform/weact_stm32u585/{flash_layout.h,region_defs.h}` and `weact_stm32u585_stm32u585xx_ns.dts` mapping all partitions strictly inside the 2 MB internal flash (8 KB aligned, separate `plat_cfg` NS page outside `canokey_lfs`), configure production BL2/TF-M signing key hooks + `MCUBOOT_HW_ROLLBACK_PROT` + anti-default-key CMake check, and verify exact segment sizes with `west build --sysbuild` + `arm-none-eabi-size`.
2. Implement `src/hal_crypto_tfm.c`: non-exportable persistent TF-M PSA handles (`lfs_mk`, `env_mac_key`, `wrap_aes_key`), `vk_crypto_lfs_{encrypt,decrypt}()`, P-256/AES/HMAC/TRNG via TF-M `psa_crypto`, AES-ECB-via-CBC-zero-IV shim, compact NS mbedTLS raw CRT `rsa_private()` + `SECP256K1`/`384R1`/`521R1`, bounded boot KATs, and production gate disabling `ensure_fido_dev_attestation()`.
3. Wire `vk_crypto_lfs_{encrypt,decrypt}()` into `vk_lfs_core.c` persistent key/credential paths so NS `canokey_lfs` holds encrypted blobs rather than plaintext private keys.
4. Implement `src/hal_ota_mcuboot.c` (`flash_img` + `0x96F3B83D` magic + `ih_security_counter` anti-downgrade + `BOOT_UPGRADE_TEST` + `boot_write_img_confirmed()` gated on `verikey_usb_is_mounted()` or battery `BTN_OK` confirm) and `src/hal_tamper.c`.
5. Write `scripts/stm32u585_provision_swd.sh` with interactive prompts for contiguous `SECWM1` + `TZEN=1` and merged hex flashing (plus separate gated `--lock-rdp2` warning).
6. Provision the physical `WeAct STM32U585CIU6` board via ST-Link, verify `verify_phase1_host.py --test-fido2 --check-ota-info` + OpenPGP/PIV RSA + NFC HCE/Reader/Tag under `/ns`, and verify both a successful signed WebUSB Dual-OTA upgrade and an intentional unconfirmed-image rollback!

## Todo

- [ ] Create contiguous-`SECWM1` pure-2MB-internal `flash_layout.h`, `region_defs.h`, and `weact_stm32u585_stm32u585xx_ns.dts`
- [ ] Configure production MCUboot/TF-M BL2 signing keys + CMake guard rejecting default `root-*.pem` + `MCUBOOT_HW_ROLLBACK_PROT`
- [ ] Verify `--sysbuild` merged image compiles with zero flash overlap and confirm footprint via `arm-none-eabi-size`
- [ ] Implement `hal_crypto_tfm.c` (non-exportable TF-M handles, `vk_crypto_lfs_*`, TF-M P-256/AES/HMAC/TRNG, AES-ECB shim, compact NS mbedTLS RSA/curves, boot KATs, disable dev attestation key in prod) + wire `vk_lfs_core.c` encryption
- [ ] Implement `hal_ota_mcuboot.c` (`flash_img`, `0x96F3B83D`, anti-downgrade, safe `boot_write_img_confirmed()` requiring USB mount or battery `BTN_OK`) + `hal_tamper.c`
- [ ] Write operator-confirmed `scripts/stm32u585_provision_swd.sh` and bench-verify TF-M `/ns` USB + RSA/ECC + NFC + Hybrid fallback + Dual-OTA + automatic MCUboot rollback

## Verification & Success Criteria

- `west build -b weact_stm32u585/stm32u585xx/ns --sysbuild firmware/ports/stm32u585 -- -DEXTRA_CONF_FILE=conf/preset_full.conf` exits `0`; `grep -rn "0x70000000\|OSPI\|root-rsa-\|root-ec-" firmware/ports/stm32u585/tfm/ firmware/ports/stm32u585/conf/` returns 0 default-key/OSPI matches.
- On physical `STM32U585` with `TZEN=1` + contiguous `SECWM1`:
  - `verify_phase1_host.py --test-fido2 --check-ota-info` passes (reporting `VK_FEAT_STM32_TFM_ROT` active), plus OpenPGP/PIV RSA-2048 signing passes.
  - Dumping raw NS Bank 2 `canokey_lfs` flash shows zero plaintext private key material.
  - Signed WebUSB OTA upgrades cleanly and persists after reboot; an unconfirmed test build automatically rolls back to the previous slot on reset.

## Risk Assessment

- **2 MB Internal Flash Overflow When Pairing TF-M + MCUboot + Compact NS RSA/MPI + Dual Slots + LittleFS (`[UNVERIFIED]`):** Observable signal: linker `FLASH overflow` or `srec_cat` overlap in Step 1. Pre-decided response: (a) switch TF-M profile to `SMALL` + selective `ITS/CRYPTO` partitions, or (b) switch MCUboot upgrade strategy to `SWAP_USING_MOVE` or single-image combined S+NS slot before considering replanning.
- **`SecureFault` on DMA / USB / I²C Peripheral Attribution:** Observable signal: hard fault on USB OTG FS, OLED I²C, or PN7160 init under `/ns`. Pre-decided response: inspect GTZC peripheral attribution in `region_defs.h` and verify `usbd` buffers stay in Non-Secure SRAM.
- **Bricking Dev Board During `TZEN=1` / `RDP` Testing:** Never pass `--lock-rdp2` on a development board; stay at `RDP Level 0` (or reversible `Level 0.5`) during dev so ST-Link mass-erase / regression always recovers the board.
