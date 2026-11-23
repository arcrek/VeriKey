---
phase: 4
title: "Phase 4: OPTIGA Trust M (SLS32AIA010ML) Cutover & ESP32-S3 Hardening"
status: pending
priority: P1
effort: 12h
dependencies: [1, 2, 3]
decision_gate: "PENDING — SLS32AIA010ML V1 vs V3 (keep Path A [V3 AES-256/HKDF KEK] and Path B [V1/V3 Universal P-256 ECDH KEK] open until Step 1 bench probe / vendor OPN confirmation)"
---

# Phase 4: OPTIGA™ Trust M (`SLS32AIA010ML`) Cutover & ESP32-S3 Hardening

> **Hardware Pivot Note (filename preserved for link stability):** Originally planned for bare `NXP EdgeLock SE050` (`0.4 mm` HX2QFN20). Updated to **Infineon OPTIGA™ Trust M (`SLS32AIA010ML`, `PG-USON-10` on Adafruit PID 4351 STEMMA QT breakout)** due to retail availability/cost and solderability. Because `SLS32AIA010ML` ships in both **V1** and **V3** firmware generations and the Chinese vendor revision is not yet confirmed, **the KEK derivation path remains PENDING** with both **Path A (V3)** and **Path B (V1/V3 Universal)** retained until Step 1 confirms the live chip revision.

## Goal

Cut `verikey_crypto_hal` and `lfs_port.c` over from Phase-1 NVS software keys to an **Infineon OPTIGA™ Trust M (`SLS32AIA010ML` / Adafruit 4351)** hardware root-of-trust on **dedicated internal `I2C_NUM_1` (`GPIO41/42`, address `0x30`)** with rotated **Shielded Connection** (`0xE140`), hardware TRNG mixing, **Monotonic Counter** (`0xE120–0xE123`) anti-rollback protection, and `GPIO10` active-low `RST` + Hibernate sleep (`< 2.5 µA` chip / `< 50 µA` system after cutting the Adafruit Power LED jumper). Preserve 100% `canokey-core` functionality (unlimited `rk=true`/`rk=false` FIDO2 Passkeys, `Ed25519`/`X25519`, `RSA-4096`, `gpg keytocard` import, PIV, OATH) behind a Trust M-rooted KEK + bounded power-on KATs + signed CTAPHID OTA rollback verification, then execute a user-confirmed **Daily-Driver Hardening Gate** (`RSA-3072` Secure Boot v2, Flash & NVS Encryption, ROM Secure Download Mode) before live account enrollment.

## Pending Technical Decision Gate: `SLS32AIA010ML` V1 vs V3

Because `SLS32AIA010ML` has **fixed, scarce asymmetric key slots** (4 ECC slots `0xE0F0`–`0xE0F3`, 2 RSA-2048 slots, 10 KB user NVM), **no native Ed25519/X25519**, **no RSA-4096**, and **forbids plaintext private key import** (`gpg keytocard`), Phase 4 uses a **Hardware KEK / Root-of-Trust Wrapping** architecture instead of storing every applet key inside the SE.

The exact KEK derivation mechanism is **PENDING** vendor OPN (`SP00...`) / Step 1 live probe of OID `0xE0C2` (Coprocessor UID + capability check):

| Dimension | **Path A — Trust M V3 Native Symmetric KEK** *(if V3 confirmed)* | **Path B — V1/V3 Universal ECC P-256 ECDH KEK** *(if V1, or chosen for V1/V3 uniformity)* |
|---|---|---|
| **Chip Revision Required** | `SLS32AIA010ML` **V3 only** (requires Crypto ToolBox AES-256 + HMAC/HKDF) | **Both V1 and V3** (uses baseline NIST P-256 ECDH + SHA-256/TLS-PRF) |
| **On-Chip Root Object** | Dedicated AES-256 symmetric slot **`0xE200`** (generated on-chip via `optiga_crypt_symmetric_generate_key`; never exported) | Non-exportable NIST P-256 private key in slot **`0xE0F1`** (generated on-chip via `optiga_crypt_ecc_generate_keypair`; never exported) |
| **KEK Provisioning & Unlock Flow** | Wrap/unwrap `lfs_mk` and `verikey_crypto_wrap_ephemeral` keys directly through Trust M `0xE200` (AES-256) / `HKDF-SHA256` over Shielded I²C (`0xE140`). | At provisioning: generate ephemeral P-256 keypair on ESP32-S3, compute `shared = optiga_crypt_ecdh(0xE0F1, eph_pub)`, derive 32B Master KEK via `HKDF/SHA-256`, **zeroize `eph_priv` permanently**, and store only `eph_pub` (+ HMAC/NVS integrity) in encrypted NVS. On every boot/unlock: send `eph_pub` over Shielded I²C to recompute `shared` → Master KEK in `DRAM_ATTR`. |
| **Hardware Key-Unwrap Boundary** | Master KEK never leaves `0xE200` when wrapping/unwrapping per-record/ephemeral DEKs directly on-chip (can also derive session wrapping key into `DRAM_ATTR`). | Recomputed 32B Master KEK lives in ESP32-S3 internal SRAM (`DRAM_ATTR`, `CONFIG_SPIRAM=n`) while unlocked; individual unwrapped signing scalars live in `DRAM_ATTR` for `< 5 ms` and are immediately `mbedtls_platform_zeroize()`d. |
| **Bonus On-Chip Capabilities** | Direct hardware `HMAC-SHA256/512` (usable for OATH / envelope MAC), `HKDF-SHA512`, `P-521`. | Optional 2nd ECC P-256 slot (`0xE0F2`) for pure on-chip Device Attestation or primary PIV/FIDO2 key. |
| **Switching / Maintenance Cost** | Slightly cleaner symmetric API, but **fails on V1 chips** if vendor ships V1 stock. | **Zero revision risk** — compiles and runs identically on both V1 and V3 Adafruit 4351 boards. |

**Decision Trigger (Step 1 STOP GATE):** Before writing `verikey_crypto_trustm.c`, run the non-destructive bench probe on `I2C_NUM_1` (`0x30`) to read `0xE0C2` and test `0xE200` AES-256 capability. Lock **Path A** (if V3 verified and user prefers native AES/HKDF) or **Path B** (if V1 detected, or if user prefers V1/V3 portability). Implement **only the locked path** — do **not** ship speculative dual-path runtime factories.

## Pre-Execution Deep Scout Gate

Before executing Phase 4 during `/ak-cook`:
1. **Confirm Chip Revision (V1 vs V3):** Record vendor OPN (`SP00...` / laser marking) and probe live `0xE0C2` Coprocessor UID + `0xE200` AES capability on `I2C_NUM_1` (`GPIO41/42`, `0x30`) to lock **Path A** vs **Path B**.
2. **Adafruit 4351 Hardware Prep (STOP GATE before power-budget tests):**
   - Verify `3.3 V` supply on `VIN`/`3Vo`, `GND`, `SDA -> GPIO41`, `SCL -> GPIO42` (on-board pull-ups present; do **not** stack redundant low-value external pull-ups).
   - Repurpose `GPIO10` (`VERIKEY_PIN_SE050_ENA` → `VERIKEY_PIN_TRUSTM_RST`): **remove** any external `100 kΩ` pull-down (active-low `RST` must be held **HIGH** in active and Hibernate sleep states via pull-up + `rtc_gpio_hold_en`).
   - **Cut the Adafruit 4351 Power LED jumper** (or desolder the LED series resistor) to eliminate `1–3 mA` continuous draw; keep `VIN` tied to `3.3 V` and use Trust M native **Hibernate mode (`< 2.5 µA`)** instead of cutting `VIN` while I²C lines are pulled high (prevents ESD diode back-powering).
3. **Scout Phase 1–3 Seams & SDK Compatibility:**
   - Scout `verikey_crypto_hal.h`, `verikey_crypto_psa.c`, `lfs_port.c` (`s_lfs_master_key`, `s_ephemeral_wrap_key`, `s_envelope_mac_key`), `applet_hooks.c`, `board_pins.h`, and `verikey_ota.c`.
   - Verify `Infineon/optiga-trust-m` C host library PAL (`pal_i2c`, `pal_os_timer`, `pal_os_event`, `pal_os_lock`) compiles cleanly on **ESP-IDF v6.1.1** (`esp_driver_i2c`, `esp_driver_gpio`, `mbedTLS 4.1.1` / `TF-PSA-Crypto`) with zero symbol collisions.

## Key Insights & Cryptographic Boundary

- **Dedicated Internal `I2C_NUM_1` (`GPIO41/42`, `0x30`):** Isolating `SLS32AIA010ML` from the exterior `0.92"` OLED (`I2C_NUM_0` on `GPIO8/9`) eliminates `i2c_master` semaphore contention, exterior ribbon `SDA`-short DoS, and external I²C probing.
- **Explicit Threat-Model Delta vs `NXP SE050` (Documented Trade-Off):**
  - **What is preserved:** EAL6+ hardware root-of-trust, encrypted/authenticated I²C bus (**Shielded Connection** via `0xE140`), hardware TRNG entropy, hardware **Monotonic Counter** (`0xE120–0xE123`) anti-rollback, and 100% `canokey-core` applet coverage (`rk=true`/`rk=false` FIDO2, `Ed25519`/`X25519`, `RSA-4096`, `gpg keytocard`, PIV, OATH). Removing `SLS32AIA010ML` from the board renders `canokey_lfs` and NVS key handles cryptographically unreadable.
  - **What changes (and why ESP32-S3 hardening is mandatory):** Because unwrapped private scalars briefly reside in ESP32-S3 internal SRAM (`DRAM_ATTR`) during signing (`< 5 ms`, then `mbedtls_platform_zeroize()`) and `SLS32AIA` lacks smartcard-style `UserID` PIN objects, **ESP32-S3 Secure Boot v2 (`RSA-3072`) + Flash Encryption + NVS Encryption + ROM Secure Download Mode + `DIS_USB_JTAG` + `DIS_PAD_JTAG` + `CONFIG_SPIRAM=n`** are strictly required to protect the MCU execution boundary.
  - **Compensating PIN & Anti-Rollback Control:** Bind `canokey-core` protocol PIN failure counters (`ClientPIN`, `PW1`/`PW3`, PIV `PIN`) and FIDO2 `signCount` to `SLS32AIA` **Monotonic Counters (`0xE120`–`0xE123`)** so offline flash-image cloning cannot roll back PIN retry limits or WebAuthn counters.
- **Strict Phase-4 Guard (`CONFIG_VERIKEY_TRUSTM_STRICT=y`):** Disables Phase-1 NVS plaintext software KEK generation (`load_or_create_nvs_key` for `lfs_mk`, `wrap_aes_key`, `env_mac_key`). Boot fails closed into `"CRYPTO FAULT"` if Trust M Shielded Connection or KEK derivation fails.
- **Extension Trace (Future Variant Check):**
  - *Credible next variant:* Switching from **Path B (V1 ECDH-KEK)** to **Path A (V3 AES-256/HKDF)** — or migrating to `NXP SE050`/`SE051` on a future PCB revision.
  - *What stays stable:* `verikey_crypto_hal.h` (`verikey_crypto_wrap_ephemeral`, `verikey_crypto_unwrap_ephemeral`, `verikey_crypto_import_key`, `verikey_crypto_delete_key`, `random_buffer`), `lfs_port.c` AES-256-GCM record format, and all `canokey-core` applets.
  - *What changes:* Only `components/verikey_trustm/` + `components/verikey_crypto/verikey_crypto_trustm.c` (plus PCB pinout if changing IC package). No speculative multi-SE runtime registry or plugin layer is built in Phase 4.

## Requirements

- [ ] **Step 1 Gate:** Probe `SLS32AIA010ML` (`0x30`) on dedicated `I2C_NUM_1` (`GPIO41/42`), read `0xE0C2` UID + test `0xE200` capability, and lock **Path A (V3 AES-256/HKDF)** vs **Path B (V1/V3 ECDH-KEK)**; verify Adafruit 4351 Power LED cut and `GPIO10` active-low `RST` HIGH hold.
- [ ] Integrate `Infineon/optiga-trust-m` PAL (`components/verikey_trustm/`) over `esp_driver_i2c` (`I2C_NUM_1`, `0x30`) + `esp_driver_gpio` (`GPIO10` `RST` active-low, `t_STARTUP` POR wait + 3x retry, native Hibernate `< 2.5 µA`), enabling **Shielded Connection** (`0xE140`) and mixing `optiga_crypt_random()` into `random_buffer()` under `sar_adc_rng_mutex`.
- [ ] Implement `components/verikey_crypto/verikey_crypto_trustm.c` (`CONFIG_VERIKEY_TRUSTM_STRICT=y`) for the locked path (**Path A** or **Path B**) to root `lfs_mk` (`components/canokey_port/lfs_port.c`), `verikey_crypto_wrap_ephemeral`/`unwrap_ephemeral`, and envelope MAC keys inside `SLS32AIA010ML`, with immediate `mbedtls_platform_zeroize()` of transient `DRAM_ATTR` scalars (`< 5 ms`), plus Monotonic Counter (`0xE120–0xE123`) anti-rollback hooks.
- [ ] Implement bounded **Power-On Self-Tests (`self_test.c`)**: run PSA KATs (`SHA-256`, `HMAC-SHA256`, `AES-256-GCM`) on every cold boot and `SLS32AIA` Shielded Connection + `0xE0C2` UID + locked-path KEK KAT on cold boot / first crypto wake (skipping Trust M wake on badge-only `ext0` wakes); if KATs fail after 3 retries, display `"CRYPTO FAULT"` for `10 s` then enter deep sleep **without** calling `esp_ota_mark_app_valid_cancel_rollback()` so broken OTA images automatically roll back.
- [ ] Validate **ESP32-S3 Platform Security (`RSA-3072 PSS` Secure Boot v2 — never ECDSA — + Flash Encryption + NVS Encryption + Signed CTAPHID OTA)** on a spare board first, mapping eFuse key blocks `KEY0..KEY4` explicitly (avoiding `BLOCK9`/`KEY5` per `SOC_EFUSE_BLOCK9_KEY_PURPOSE_QUIRK`).
- [ ] Execute **Step 3b (User-Confirmed Daily-Driver Hardening Gate)** before live account enrollment: format `canokey_lfs` cleanly, provision on-chip root key (`0xE200` for Path A or `0xE0F1` for Path B), rotate Shielded Connection **Platform Binding Secret (`0xE140`)** to a per-device random secret stored in `nvs_keys`-encrypted NVS using **dual-slot atomic staging** (`trustm_bs_pending` → `trustm_bs_active`), lock OID metadata (`LcsO -> Operational`), and enable `esp_efuse_enable_rom_secure_download_mode()` + `DIS_USB_JTAG` + `DIS_PAD_JTAG` + `DIS_DOWNLOAD_MANUAL_ENCRYPT`.

## Deep Mode: File Inventory Table (Planned Outline)

| Action | File Path | Est. Size | Test Impact |
|---|---|---|---|
| Create | `components/verikey_trustm/CMakeLists.txt` | ~45 LOC | `REQUIRES esp_driver_i2c esp_driver_gpio nvs_flash` + `optiga-trust-m` sources |
| Create | `components/verikey_trustm/trustm_pal_esp32.c` | ~220 LOC | Dedicated `I2C_NUM_1` (`GPIO41/42`, `0x30`), `GPIO10` `RST` active-low, Hibernate, Shielded Connection `0xE140` dual-slot staging |
| Create | `components/verikey_crypto/verikey_crypto_trustm.c` | ~320 LOC | Locked-path KEK (**Path A** `0xE200` AES/HKDF *or* **Path B** `0xE0F1` P-256 ECDH), `CONFIG_VERIKEY_TRUSTM_STRICT=y`, TRNG mix, Monotonic Counter `0xE120–0xE123` |
| Create | `components/verikey_crypto/self_test.c` | ~210 LOC | Bounded PSA + Trust M KATs, badge-wake skip, 10s fault auto-sleep, OTA rollback guard |
| Create | `sdkconfig.security_dev` | ~55 LOC | `RSA-3072` Secure Boot v2 + Flash Enc + NVS Enc + `KEY0..4` mapping |
| Create | `docs/CRYPTO_ARCHITECTURE.md` | ~190 LOC | Trust M KEK boundary map (locked path documented), OID map (`0xE0C2/0xE140/0xE120/0xE0F1|0xE200`), eFuse `KEY0..4` layout |
| Create | `docs/DAILY_DRIVER_PROVISIONING.md` | ~160 LOC | Step 3b Binding Secret rotation + `LcsO` lock + ROM Secure Download runbook + GPG/FIDO2 backup rules |
| Modify | `main/board_pins.h` | ~+12 LOC | Update `GPIO10` comment/alias (`VERIKEY_PIN_TRUSTM_RST`, active-low HIGH hold in sleep) & I²C1 `0x30` note |
| Modify | `components/verikey_ui/session_power.c` | ~+15 LOC | Change `GPIO10` (`TRUSTM_RST`) from active-LOW drive/hold to HIGH drive/hold (`rtc_gpio_hold_en`) for Trust M Hibernate |
| Modify | `components/canokey_port/lfs_port.c` | ~+35 LOC | Source `s_lfs_master_key` from `verikey_crypto_trustm` when `CONFIG_VERIKEY_TRUSTM_STRICT=y` (zero plaintext NVS `lfs_mk`) |
| Modify | `components/verikey_crypto/verikey_crypto_psa.c` | ~+40 LOC | Guard NVS software KEKs behind `!CONFIG_VERIKEY_TRUSTM_STRICT`; delegate `wrap_ephemeral`/`unwrap_ephemeral` & TRNG to Trust M |
| Modify | `main/main.c` | ~+45 LOC | Runs `self_test.c`, triggers OTA valid mark after USB + KAT pass |
| Modify | `test_app/main/test_verikey_phase1.c` | ~+155 LOC | Strict no-NVS-KEK guard, disconnected-TrustM fail-closed test, `rk=false` 200-call stress + `DRAM_ATTR` zeroize, Monotonic Counter increment, KAT rollback |

## Deep Mode: Test Scenario Matrix

| Priority | Scenario | Layer | Expected Observable Outcome |
|---|---|---|---|
| **Critical** | Hardware KEK Binding & Fail-Closed Strict Guard | `verikey_crypto_trustm` + `lfs_port` | Dumping NVS/LittleFS contains zero plaintext `lfs_mk` / `wrap_aes_key`; disconnecting `SLS32AIA` causes boot KAT failure (`"CRYPTO FAULT"`) and renders all stored Passkeys/GPG/PIV/OATH unreadable |
| **Critical** | Rotated Shielded Connection (`0xE140`) & Power-Loss Recovery | `trustm_pal_esp32` | `I2C_NUM_1` (`0x30`) rejects default factory Binding Secret after Step 3b; simulated brownout mid-rotation recovers cleanly via dual-slot `trustm_bs_pending`/`trustm_bs_active` |
| **Critical** | Full Applet Coverage (`Ed25519`, `RSA-4096`, `gpg keytocard`, 200x `rk=false`) | `verikey_crypto_trustm` + `canokey-core` | 200 `rk=false` calls, `rk=true` Passkeys (`Ed25519` & `P-256`), `gpg keytocard` (`RSA-4096` & `Ed25519`), PIV `9A/9C/9D`, and OATH all pass; unwrapped scalars are zeroized in `DRAM_ATTR` within `< 5 ms` |
| **High** | Monotonic Counter (`0xE120–0xE123`) Anti-Rollback | `verikey_crypto_trustm` | Restoring an older flash dump of `canokey_lfs`/`nvs` is detected against hardware monotonic counter state (blocks PIN-counter reset / `signCount` rollback) |
| **High** | KAT Fault Auto-Sleep & OTA Auto-Rollback | `self_test` + `verikey_ota` | Simulated KAT failure sleeps after `10 s` (no LiPo deep discharge) and rolls back unconfirmed OTA slot on next boot |
| **Medium** | Deep-Sleep Current Budget (Adafruit 4351 LED Cut) | Power subsystem | Series ammeter on `3.7 V` LiPo (`VBUS=0`, `OLED 0xAE`, Trust M Hibernate, `GPIO10` `RST` held HIGH, `GPIO16/38` held LOW) measures `< 50 µA` |

## Deep Mode: Cross-Phase Dependency Map

- **Consumes from Phases 1–3:** Dedicated `I2C_NUM_1` (`GPIO41/42`) + `GPIO10`, `0x10000` partition table + `nvs_keys` (`0x04`), `verikey_crypto_hal` (`wrap_ephemeral`/`unwrap_ephemeral`/`import`/`delete`), `lfs_port.c` AES-256-GCM record wrapper, `ed25519_standalone.c`, `ZW111` UV gate, and `CPU0` `S(WTX)` NFC pipeline.

## Tasks & Steps (Outline — Refine After Step 1 Bench Probe)

- [ ] **Step 1 (STOP GATE — Revision Probe & Adafruit 4351 Prep):** Inspect vendor OPN (`SP00...`), cut Adafruit 4351 Power LED jumper, wire `I2C_NUM_1` (`GPIO41/42`, `0x30`) + `GPIO10` (`RST`, pull-up), read `0xE0C2` UID + probe `0xE200` AES-256 support, and **lock Path A (V3) vs Path B (V1/V3 ECDH-KEK)**.
- [ ] **Step 2:** Implement `components/verikey_trustm/` (`optiga-trust-m` PAL + Shielded Connection `0xE140` dual-slot staging + Hibernate), update `main/board_pins.h` and `components/verikey_ui/session_power.c` so `GPIO10` (`TRUSTM_RST`) drives and holds HIGH in sleep, implement `verikey_crypto_trustm.c` (locked path + `CONFIG_VERIKEY_TRUSTM_STRICT=y` + TRNG + Monotonic Counters), `lfs_port.c` KEK cutover, and `self_test.c` bounded KATs + OTA rollback guard.
- [ ] **Step 3a:** Validate `sdkconfig.security_dev` (`RSA-3072 PSS` Secure Boot v2 + Flash Encryption + NVS Encryption + `KEY0..4` map) and signed CTAPHID OTA rollback on a **spare ESP32-S3 board**.
- [ ] **Step 3b (STOP GATE — User Confirmation Required Before Irreversible Writes):** Format `canokey_lfs` cleanly on the daily-driver board, provision Trust M root key (`0xE200` or `0xE0F1`), rotate `0xE140` Shielded Connection Binding Secret (dual-slot NVS staging), lock OID metadata (`LcsO`), and enable `esp_efuse_enable_rom_secure_download_mode()` + `DIS_USB_JTAG` + `DIS_PAD_JTAG` + `DIS_DOWNLOAD_MANUAL_ENCRYPT`.
- [ ] **Step 4:** Write `docs/CRYPTO_ARCHITECTURE.md` and `docs/DAILY_DRIVER_PROVISIONING.md`, import offline-backed-up GPG subkeys, and enroll live GitHub/Google/SSH/Windows/PIV accounts alongside a verified secondary backup security key.

## Verification

```bash
bash -c 'source /home/arcrek/esp/esp-idf/export.sh && idf.py build'
! grep -rni "ATECC608" main/ components/ CMakeLists.txt sdkconfig*
python3 scripts/verify_phase1_host.py --expect-trustm-strict
gpg --card-status
```

## Risk Assessment & Security Considerations

- **Risk — Irreversible `0xE140` Binding Secret Desync on Power Loss During Rotation:** Write the candidate new Binding Secret to an NVS staging slot (`trustm_bs_pending`) and `nvs_commit()` *before* updating OID `0xE140` on Trust M, promoting `trustm_bs_pending -> trustm_bs_active` only after a Shielded Connection re-handshake succeeds (trying both slots at boot if interrupted).
- **Risk — Vendor Ships V1 Instead of V3 Under Same `SLS32AIA010ML` Prefix:** Mitigated by keeping **Path B (ECDH-KEK)** in the plan and gating implementation on Step 1 live probe of `0xE0C2` / `0xE200`.
- **Risk — Adafruit 4351 Deep-Sleep Battery Drain or I²C Back-Powering:** Cutting the Power LED jumper + using native Trust M Hibernate (`< 2.5 µA`) with `GPIO10` `RST` held HIGH avoids both the `1–3 mA` LED drain and I²C ESD diode back-powering.
- **Risk — `ESP32-S3` `BLOCK9` (`KEY5`) XTS Quirk:** Explicitly assign Secure Boot v2 digest and XTS-AES keys within `EFUSE_BLK_KEY0..KEY4` (`soc_caps.h:428`).
- **Risk — Unwrapped Scalars in ESP32-S3 Internal SRAM:** Mitigated by `CONFIG_SPIRAM=n` (zero external PSRAM spill), `< 5 ms` `DRAM_ATTR` lifetime with immediate `mbedtls_platform_zeroize()`, and mandatory Secure Boot v2 + Flash/NVS Encryption + JTAG disable.
