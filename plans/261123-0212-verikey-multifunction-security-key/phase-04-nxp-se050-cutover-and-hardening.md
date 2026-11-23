---
phase: 4
title: "Phase 4: Bare NXP SE050 SCP03 Cutover & ESP32-S3 Hardening"
status: pending
priority: P1
effort: 16h
dependencies: [1, 2, 3]
---

# Phase 4: Bare NXP SE050 SCP03 Cutover & ESP32-S3 Hardening

## Goal

Cut `verikey_crypto_hal` over to the bare **`NXP EdgeLock SE050`** (`0.4 mm` HX2QFN20 breakout on **dedicated internal `I2C_NUM_1` `GPIO41/42`** at `0x48` with rotated **SCP03** bus encryption, hardware-enforced protocol PIN authentication, Option-B Hybrid `rk=false` AES-wrapping, and `GPIO10` `ENA` sleep hold), enforce bounded power-on KATs + signed CTAPHID OTA rollback verification, execute a user-confirmed **Daily-Driver Hardening Gate** (`RSA-3072` Secure Boot v2, Flash & NVS Encryption, ROM Secure Download Mode), and provision live daily-driver accounts with zero lockout risk.

## Pre-Execution Deep Scout Gate

Before executing Phase 4 during `/ak-cook`:
1. Confirm `Needs from you #1` (exact bare `SE050` SKU—e.g. `SE050E`/`SE050F2`/`SE051C2`—explicitly checking `Ed25519` Twisted Edwards and `RSA-4096` applet support on that SKU).
2. Bench-check electrical continuity on the reflowed `0.4 mm` `HX2QFN20` PCB **before applying 3.3 V**: confirm `Pin 15 (VOUT)` is isolated from `3.3 V` (`1 µF` to `GND` only), center `VSS` pad + `Pins 1, 17, 20` grounded, `100 kΩ` pull-down on `Pin 14 (ENA / GPIO10)`, and `4.7 kΩ` pull-ups on dedicated `I2C_NUM_1` (`GPIO41/GPIO42`).
3. Scout Phase 1–3 `verikey_crypto_hal.h`, `applet_hooks.c` (`import`/`delete`/`wrap_ephemeral`/`oath`), and `verikey_ota.c`.

## Key Insights & Cryptographic Boundary (`ATECC608B` Replaced)

<!-- Red-Team Session 1: Applied Findings #1, #2, #3, #4, #6, #8, #11 -->
<!-- Updated: Validation Session 1 - Locked Option B Hybrid rk=false SE050 wrapping & mapped host protocol PINs to SE050 UserIDs (no on-device button PIN) -->
- **Dedicated Internal `I2C_NUM_1` (`GPIO41/GPIO42`):** Isolating `SE050` (`0x48`) from the exterior `0.92"` OLED (`I2C_NUM_0` on `GPIO8/9`) eliminates `i2c_master` binary-semaphore priority inversion, exterior ribbon `SDA`-short DoS, and external I²C NACK-timing side-channel probes.
- **Confirmed Option B Hybrid Key Lifecycle (Zero `SE050` NVM Leak):**
  - **100% In-Chip Persistent Keys (Never Leave `SE050` Hardware):** FIDO2 resident Passkeys (`rk=true`), OpenPGP (`Sign`, `Decrypt`, `Auth` — generated on-chip or imported via `applet_hooks.c` `verikey_crypto_import_key` during `gpg keytocard`, zeroizing the incoming host buffer immediately), PIV (`9A, 9C, 9D, 9E`), and OATH / CTAP2 `hmac-secret` HMAC objects.
  - **Unlimited Non-Resident FIDO2 (`rk=false`) via `SE050` AES-256 Wrapping:** Legacy `rk=false` U2F / OpenSSH `-sk` credentials do **not** allocate persistent `SE050` NVM objects (preventing `0x6A84` `SW_FILE_FULL` exhaustion). Instead, `verikey_crypto_wrap_ephemeral` encrypts/authenticates the credential's private scalar into the relying party's key handle using a non-exportable `SE050` `AES-256` + `HMAC-SHA256` master wrapping key; during `GetAssertion`, `SE050` unwraps the scalar into `DRAM_ATTR` for `< 5 ms` to sign and immediately calls `mbedtls_platform_zeroize()`.
  - **Deletion & Crash Recovery:** Overwriting/deleting OpenPGP, PIV, or CTAP2 `rk=true` keys invokes `Se05x_API_DeleteSecureObject`, and boot-time reconciliation sweeps `Se05x_API_ReadIDList` against valid LittleFS `"VKSE050\0"` envelopes to reclaim any object orphaned by a mid-write brownout.
  - **Strict Phase-4 Guard:** `CONFIG_VERIKEY_SE050_STRICT=y` disables unauthenticated raw software private-key fallbacks in `verikey_crypto_hal` (permitting only verified `"VKSE050\0"` hardware objects and `SE050`-unwrapped `rk=false` ephemeral handles).
- **Hardware-Enforced Protocol PINs Inside `SE050`:** Because on-device Cold-Boot button PIN is intentionally omitted, bind OpenPGP `PW1`/`PW3`, PIV `PIN`/`PUK`, and FIDO2 `ClientPIN` directly to `SE050` `UserID` / `Pin` authentication objects (`PBKDF2-HMAC-SHA256(device_salt, host_pin)`) with hardware retry counters (`max_attempts`) so offline ESP32-S3 flash dumps cannot unlock PIN-protected `SE050` keys!

## Requirements

- [ ] Integrate NXP Plug & Trust Nano (`se05x` `T=1oI2C` + `SCP03`) on **`I2C_NUM_1` (`GPIO41/42`, `0x48`)** with `GPIO10` (`SE050_ENA`, `25 ms` POR wait + 3-attempt ATR retry on wake, `rtc_gpio_hold_en` LOW in sleep `< 5 µA`), mixing `Se05x_API_GetRandom()` into system RNG.
- [ ] Implement `components/verikey_crypto/verikey_crypto_se050.c` (`CONFIG_VERIKEY_SE050_STRICT=y`) handling `"VKSE050\0"` ECC, RSA (`rsa_key_t.p`), and HMAC objects, `import`/`delete` hooks, boot orphan sweep, `SE050`-bound protocol PINs (`UserID`), and Option-B `SE050`-wrapped `rk=false` handles.
- [ ] Implement bounded **Power-On Self-Tests (`self_test.c`)**: run PSA KATs (`SHA-256`, `HMAC-SHA256`, `AES-256-GCM`) on every cold boot and `SE050` `SCP03` + test-slot `ECDSA P-256` KAT on cold boot / first crypto wake (skipping `SE050` NVM KAT on badge-only `ext0` wakes); if KATs fail after 3 POR retries, display `"CRYPTO FAULT"` for `10 s` then enter deep sleep (preventing LiPo deep-discharge) **without** calling `esp_ota_mark_app_valid_cancel_rollback()` so broken OTA images automatically roll back!
- [ ] Validate **ESP32-S3 Platform Security (`RSA-3072 PSS` Secure Boot v2 — never ECDSA — + Flash Encryption + NVS Encryption + Signed CTAPHID OTA)** on a spare board first, mapping eFuse key blocks `KEY0..KEY4` explicitly (avoiding `BLOCK9`/`KEY5` per `SOC_EFUSE_BLOCK9_KEY_PURPOSE_QUIRK`).
- [ ] Execute **Step 3b (User-Confirmed Daily-Driver Hardening Gate)** before live account enrollment: format `canokey_lfs` cleanly, rotate `SE050` factory `SCP03` keys to per-device random keys stored in `nvs_keys`-encrypted NVS (using dual-slot atomic staging), bind protocol `UserID` objects, and enable `esp_efuse_enable_rom_secure_download_mode()` + `DIS_USB_JTAG` + `DIS_PAD_JTAG` + `DIS_DOWNLOAD_MANUAL_ENCRYPT` (preserving signed UART recovery while blocking flash/NVS readout).

## Deep Mode: File Inventory Table (Planned Outline)

| Action | File Path | Est. Size | Test Impact |
|---|---|---|---|
| Create | `components/verikey_se050/CMakeLists.txt` | ~35 LOC | `REQUIRES esp_driver_i2c esp_driver_gpio` + Plug & Trust Nano |
| Create | `components/verikey_se050/se050_i2c_port.c` | ~195 LOC | Dedicated `I2C_NUM_1` (`GPIO41/42`), `25ms` POR + 3x retry, `GPIO10` hold |
| Create | `components/verikey_crypto/verikey_crypto_se050.c` | ~435 LOC | `"VKSE050\0"` persistent keys, `rk=false` `SE050` AES-wrap, `UserID` PINs, orphan sweep |
| Create | `components/verikey_crypto/self_test.c` | ~210 LOC | Bounded KATs, badge-wake skip, 10s fault auto-sleep, OTA rollback guard |
| Create | `components/verikey_usb/verikey_ota.c` | ~220 LOC | Signed vendor CTAPHID OTA image writer + `esp_ota_mark_app_valid_cancel_rollback` |
| Create | `sdkconfig.security_dev` | ~55 LOC | `RSA-3072` Secure Boot v2 + Flash Enc + NVS Enc + `KEY0..4` mapping |
| Create | `docs/CRYPTO_ARCHITECTURE.md` | ~190 LOC | FIPS 140-3-informed boundary map, Option-B `SE050` object map, eFuse `KEY0..4` layout |
| Create | `docs/DAILY_DRIVER_PROVISIONING.md` | ~160 LOC | Step 3b `SCP03` rotation + ROM Secure Download runbook + GPG/FIDO2 backup rules |
| Modify | `components/canokey_port/applet_hooks.c` | ~+70 LOC | Connects `import`/`delete`/`wrap_ephemeral` & protocol PINs to `SE050` |
| Modify | `main/main.c` | ~+45 LOC | Runs `self_test.c`, triggers OTA valid mark after USB + KAT pass |
| Modify | `test_app/main/test_verikey_phase1.c` | ~+155 LOC | Strict raw-scalar rejection, `rk=false` 200-call zero-NVM-leak test, `DRAM` zeroize, KAT rollback |

## Deep Mode: Test Scenario Matrix

| Priority | Scenario | Layer | Expected Observable Outcome |
|---|---|---|---|
| **Critical** | Private-Key Non-Exportability & Strict Guard | `verikey_crypto_se050` | LittleFS contains zero raw scalars; injecting a synthetic non-`"VKSE050\0"` persistent buffer is hard-rejected (`SW_SECURITY_STATUS_NOT_SATISFIED`) |
| **Critical** | Option-B `rk=false` 200-Credential Stress + Zeroize | `verikey_crypto_se050` + `ctap` | 200 `rk=false` `MakeCredential` + `GetAssertion` calls consume `0` bytes of `SE050` free NVM (`Se05x_API_ReadFreeMemory` constant) and zeroize transient `DRAM_ATTR` scalar |
| **Critical** | GPG `keytocard` Import + Overwrite Cleanup | `applet_hooks` + `se050` | Imported GPG subkeys execute inside `SE050`, host plaintext buffer is zeroized, and overwriting/resetting deletes prior `ObjectID` cleanly |
| **Critical** | Rotated `SCP03` Bus & Protocol `UserID` Gate | `se050_i2c_port` | `I2C1` (`GPIO41/42`) rejects public AN12436 default `SCP03` keys after Step 3b and enforces `SE050` hardware retry limits on `PW1` / PIV `PIN` / `ClientPIN` |
| **High** | KAT Fault Auto-Sleep & OTA Auto-Rollback | `self_test` + `verikey_ota` | Simulated KAT failure sleeps after `10 s` (no battery drain) and rolls back unconfirmed OTA slot on next boot |
| **Medium** | Held Deep-Sleep Current Budget | Power subsystem | Series ammeter on `3.7 V` LiPo (`VBUS=0`, `OLED 0xAE`, `GPIO10/16/38` held low) measures `< 50 µA` |

## Deep Mode: Cross-Phase Dependency Map

- **Consumes from Phases 1–3:** Dedicated `I2C_NUM_1` (`GPIO41/42`) + `GPIO10`, `0x10000` partition table + `nvs_keys` (`0x04`), `verikey_crypto_hal` (`"VKSE050\0"` + `rsa_key_t.p` + `import`/`delete`/`wrap_ephemeral`), `ZW111` UV gate, and `CPU0` `S(WTX)` NFC pipeline.

## Tasks & Steps (Outline — Refine After Pre-Phase Scout)

- [ ] **Step 1 (STOP GATE — Bench Electrical & SKU Check):** Confirm `SE050` SKU (`Ed25519`/`RSA` matrix), verify `0.4 mm` breakout continuity (`Pin 15 VOUT` isolated from `3.3 V`), and read `SE050` ATR on dedicated `I2C_NUM_1` (`GPIO41/42`).
- [ ] **Step 2:** Implement `se050_i2c_port.c`, `verikey_crypto_se050.c` (`CONFIG_VERIKEY_SE050_STRICT=y`, `import`/`delete`, boot orphan sweep, Option-B `rk=false` `SE050` AES-wrapping, protocol `UserID` binding), `self_test.c`, and `verikey_ota.c` signed CTAPHID OTA + rollback mark.
- [ ] **Step 3a:** Validate `sdkconfig.security_dev` (`RSA-3072 PSS` Secure Boot v2 + Flash Encryption + NVS Encryption + `KEY0..4` map) and CTAPHID signed OTA rollback on a **spare ESP32-S3 board**.
- [ ] **Step 3b (STOP GATE — User Confirmation Required Before Irreversible Writes):** Format `canokey_lfs` cleanly on the daily-driver board, bind `SE050 UserID` policies, rotate `SE050` `SCP03` keys (dual-slot NVS staging), and enable `esp_efuse_enable_rom_secure_download_mode()` + `DIS_USB_JTAG` + `DIS_PAD_JTAG` + `DIS_DOWNLOAD_MANUAL_ENCRYPT`.
- [ ] **Step 4:** Write `docs/CRYPTO_ARCHITECTURE.md` and `docs/DAILY_DRIVER_PROVISIONING.md`, import offline-backed-up GPG subkeys, and enroll live GitHub/Google/SSH/Windows/PIV accounts alongside a verified secondary backup security key.

## Verification

```bash
bash -c 'source /home/arcrek/esp/esp-idf/export.sh && idf.py build'
! grep -rni "ATECC608" main/ components/ CMakeLists.txt sdkconfig*
python3 scripts/verify_phase1_host.py --expect-se050-strict
gpg --card-status
```

## Risk Assessment & Security Considerations

- **Risk — Irreversible `SCP03` Key Desync on Power Loss During Rotation:** Write the candidate new `SCP03` keyset to an NVS staging slot (`scp03_pending`) and sync *before* calling `Se05x_API_WriteSymmKey`, promoting `scp03_pending -> scp03_active` only after `SCP03` re-authentication succeeds (trying both slots at boot if interrupted).
- **Risk — `ESP32-S3` `BLOCK9` (`KEY5`) XTS Quirk:** Explicitly assign Secure Boot v2 digest and XTS-AES keys within `EFUSE_BLK_KEY0..KEY4` (`soc_caps.h:428`).
