---
title: "VeriKey: FIPS 140-3-Informed Multifunction ESP32-S3 Security Key"
description: "4-phase ESP-IDF v6.1.1 implementation plan for a rechargeable daily-driver token adapting canokey-core (FIDO2, OpenPGP, PIV, OATH) across USB, HLK-ZW111 biometrics, TRF7970A multi-card NFC, and OPTIGA Trust M (SLS32AIA010ML) hardware root-of-trust."
status: in-progress
priority: P1
effort: 70h
branch: main
tags: [feature, auth, infra, critical]
blockedBy: []
blocks: []
created: 2026-11-23
---

# VeriKey: FIPS 140-3-Informed Multifunction Security Key

## Overview

Design and build **VeriKey** in `/home/arcrek/workspace/VeriKey` on local **ESP-IDF v6.1.1** (`mbedTLS 4.1.1` PSA Crypto + standalone Curve25519, `espressif/esp_tinyusb: "^3.0.0"`) as a standalone, rechargeable daily-driver security key (`ESP32-S3-N16R8 + 0.92" OLED + 4 Buttons + HLK-ZW111 + TI TRF7970A + Infineon OPTIGA Trust M SLS32AIA010ML / Adafruit 4351`). Adapts `canokeys/canokey-core` (excluding `applets/admin`) with plug-and-play `0x20A0:0x42D4` USB enumeration behind a capability-aware `verikey_crypto_hal` boundary across four progressive hardware bring-up phases without claiming formal FIPS 140-3 certification or risking live account lockouts.

## Architecture Map

<!-- Updated: Hardware Pivot to OPTIGA Trust M SLS32AIA010ML (Adafruit 4351) — V1 vs V3 KEK path pending Step 1 bench probe -->
```mermaid
flowchart LR
    USB["USB-C 0x20A0:0x42D4 (usb_task: HID FIDO2 + CCID 0x0B)"] --> Lease["Exclusive Session Lease"]
    NFC["CPU0: TRF7970A (4B/7B Badge UID + ISO-DEP S(WTX))"] <--> Lease
    Lease --> CK["CPU1 canokey-core (CTAP2 / OpenPGP v3.4 / PIV / OATH)"]
    UI["I2C0: 0.92in OLED + 4-Btn Menu"] --> UV["UV & Host-PIN Policy Gate"]
    ZW["UART1: HLK-ZW111 (1:N Bio Match / 0xE0-0xE4 Gate)"] --> UV
    UV --> CK
    CK --> HAL["verikey_crypto_hal (KEK-Wrapped LittleFS + DRAM_ATTR Zeroize)"]
    HAL --> PSA["Phases 1-3: PSA Crypto + C Ed25519 (NVS KEK)"]
    HAL --> SE["Phase 4: I2C1 OPTIGA Trust M SLS32AIA010ML 0x30 (Shielded I2C + Path A V3 AES-256/HKDF OR Path B V1/V3 P-256 ECDH KEK [PENDING])"]
```

## Phases

| # | Phase | Status |
|---|-------|--------|
| 1 | [Bare ESP32-S3 USB Composite, CanoKey Core & 0.92" UI](./phase-01-start.md) | Completed |
| 2 | [HLK-ZW111 Biometric User Verification & Pairing Gate](./phase-02-hlk-zw111-biometric-uv-gate.md) | Pending |
| 3 | [TI TRF7970A Multi-Card 13.56 MHz Emulator & NFC CTAP](./phase-03-trf7970a-nfc-badge-and-ctap.md) | Pending |
| 4 | [OPTIGA Trust M (SLS32AIA010ML) Cutover & ESP32-S3 Hardening](./phase-04-nxp-se050-cutover-and-hardening.md) | Pending (Decision Gate: V1 vs V3) |

## Key Constraints & Non-Goals

- **BOM & Bus Isolation:** `ESP32-S3-N16R8` (`CONFIG_SPIRAM=n`, `GPIO26–37` forbidden); `I2C_NUM_0` (`GPIO8/9`) for `0.92"` OLED isolated from internal `I2C_NUM_1` (`GPIO41/42`, `0x30`) for `Infineon OPTIGA Trust M (SLS32AIA010ML / Adafruit 4351)` (`ATECC608B` excised; `SE050` superseded due to retail sourcing/solderability). `GPIO10` serves as active-low `TRUSTM_RST` (held HIGH in sleep; Adafruit Power LED jumper cut).
- **Non-Goals:** No formal FIPS 140-3 CMVP claims; **no on-device Cold-Boot 4-button PIN** (uses `HLK-ZW111` touch + host-side FIDO2 `ClientPIN`, OpenPGP `PW1`/`PW3`, and PIV `PIN`); no `125 kHz` LF or `MIFARE Classic Crypto-1` sector emulation; no passive RF deep-sleep wake; no `coredump` partition; no automatic eFuse burning in scripts; no speculative dual-SE runtime plugin layer.
- **Deep Mode Rule:** Phase 1 is fully detailed; Phases 2–4 include structured `--deep` outlines and run a dedicated pre-phase `/ak-scout` + hardware bench probe before `/ak-cook` modifies code.

## Success Criteria

- [ ] Phase 1 builds cleanly on ESP-IDF `v6.1.1` (`OFFSET=0x10000`, `nvs_keys` `0x04`, `VID:PID 0x20A0:0x42D4`) for both `CONFIG_VERIKEY_HEADLESS_DEVKIT=y` (bare ESP32-S3 devkit using `BOOT`/`GPIO0` for UP confirmation) and `CONFIG_VERIKEY_HEADLESS_DEVKIT=n` (full `0.92"` 4-button OLED UI), and passes zero-setup Linux/Win/macOS USB FIDO2 (`CTAPHID`), OpenPGP (`gpg --card-status`), and headless PIV (`Slot 9A/9D`) checks.
- [ ] Phase 2 gates touch-required signing and sensitive OLED menus on `HLK-ZW111` `1:N` match (`PS_UpChar` omitted) while honoring cached PIV `9A/9D` policies (with `0xE0–0xE4` pairing if vendor-verified; physical internal UART wire-tap under Path B documented as an explicit hardware trade-off).
- [ ] Phase 3 runs `TRF7970A` on `CPU0` (`esp_driver_spi` in IRAM, `FWI >= 10` + pre-flash-write `S(WTX)`), passing 13.56 MHz 4B/7B UID badge capture/replay (gated by `ZW111` touch) and 20 consecutive mobile NFC WebAuthn taps without `FWT` drops or UP bypass.
- [ ] Phase 4 locks **Path A (V3 AES-256/HKDF)** or **Path B (V1/V3 P-256 ECDH)** at Step 1 bench probe, roots `lfs_mk` and `verikey_crypto_wrap_ephemeral` inside `SLS32AIA010ML` (`I2C1` `0x30` over rotated Shielded Connection `0xE140`, zero plaintext KEK in NVS, Monotonic Counter `0xE120–0xE123` anti-rollback, `< 50 µA` deep sleep with Adafruit LED cut), passes bounded KATs + signed CTAPHID OTA rollback, and hardens ESP32-S3 (RSA-3072 Secure Boot v2 + Flash/NVS Encryption + ROM Secure Download Mode).

## Red Team Review

### Session — 2026-11-23
**Findings:** 12 deduplicated from 3 parallel reviewers (12 accepted, 0 rejected)
**Severity breakdown:** 7 Critical, 5 High, 0 Medium

| # | Finding | Severity | Disposition | Applied To |
|---|---------|----------|-------------|------------|
| 1 | LittleFS + raw XTS-AES `0xFF` corruption, missing `nvs_keys` (`0x04`), `0x10000` offset & `coredump` leak | Critical | Accept | Phase 1, 4 |
| 2 | `"VKSE050\0"` envelope HMAC keying (`nvs_keys`/eFuse `HMAC_UP`), `rsa_key_t.p` placement & strict Phase-4 guard | Critical | Accept | Phase 1, 4 |
| 3 | `bootloader_random_enable()` vs `ADC1_CH4` SAR ADC contention serialized via `sar_adc_rng_mutex` | Critical | Accept | Phase 1, 4 |
| 4 | Applet key `import`/`delete` hooks, `rk=false` `SE050` wrapping (no NVM leak), `oath` HMAC & exclude `applets/admin` | Critical | Accept | Phase 1, 4 |
| 5 | USB inactivity / protocol PIN lockout & PIV `9A/9D` headless touch policy compatibility | Critical | Accept | Phase 1, 2, 4 |
| 6 | ESP32-S3 RSA-3072-only Secure Boot v2, `KEY0..4` map, `SE050_ENA` POR/fault-sleep, CTAPHID OTA & Step 3b gate | Critical | Accept | Phase 4 |
| 7 | `CPU0` NFC vs `CPU1` flash-erase stall (`FWI>=10` + pre-write `S(WTX)` + IRAM SPI) & `esp_driver_*` CMake deps | Critical | Accept | Phase 1, 2, 3 |
| 8 | `TF-PSA-Crypto` (`mbedTLS 4.1.1`) lacks `Ed25519` — retain `canokey-crypto` C `ed25519`/`x25519`/`sha512` | High | Accept | Phase 1, 4 |
| 9 | Dedicated `usb_task` for CCID `0x80` thread safety, override `set_nfc_state(1)` UP skip & session transport lease | High | Accept | Phase 1, 3 |
| 10 | Deep-sleep `rtc_gpio_pullup_en(GPIO1)`, `ext1` `VBUS` (`GPIO6`) plug-in wake & `100k` pull-downs + `gpio_hold_en` | High | Accept | Phase 1, 2, 4 |
| 11 | Isolate `SE050` on dedicated internal `I2C_NUM_1` (`GPIO41/42`), `50 ms` OLED timeout & `TWDT_PANIC=y` | High | Accept | Phase 1, 4 |
| 12 | Set `CONFIG_SPIRAM=n` on `ESP32-S3-N16R8` to prevent `malloc` secret spill onto `GPIO33–37` package pins | High | Accept | Phase 1 |

### Whole-Plan Consistency Sweep
- Files reread: `plan.md`, `phase-01-start.md`, `phase-02-hlk-zw111-biometric-uv-gate.md`, `phase-03-trf7970a-nfc-badge-and-ctap.md`, `phase-04-nxp-se050-cutover-and-hardening.md`
- Decision deltas checked: 12
- Reconciled stale references: 12
- Unresolved contradictions: 0

## Validation Log

### Session 1 — 2026-11-23
**Trigger:** Post-Red-Team `/ak-plan --deep` validation gate
**Questions asked:** 3 (plus 1 clarification round on trade-offs & Linux `pcscd` behavior)

### Verification Results
- **Tier:** Standard (Fact Checker + Contract Verifier across 4 phases)
- **Claims checked:** 42
- **Verified:** 38 | **Failed:** 0 | **Unverified:** 4 (physical bench items: `0.92"` OLED IC `SSD1306` vs `SH1106`, `SE050` exact SKU suffix, `HLK-ZW111` `0xE0–0xE4` vendor manual, and building reader `UID` vs `Crypto-1`)

#### Questions & Answers

1. **[Tradeoffs]** Seeing the comparison above, which Phase-4 FIDO2 key strategy do you choose?
   - Options: `(Recommended) Option B Hybrid — Passkeys (rk=true), GPG, and PIV stay 100% inside SE050; legacy rk=false U2F keys use SE050 AES-wrapping for unlimited 2FA/SSH compatibility` | `Option A Strict — 100% of FIDO2 keys stored inside SE050 (~60 site cap total, zero ephemeral DRAM keys ever)`
   - **Answer:** `(Recommended) Option B Hybrid — Passkeys (rk=true), GPG, and PIV stay 100% inside SE050; legacy rk=false U2F keys use SE050 AES-wrapping for unlimited 2FA/SSH compatibility`
   - **Rationale:** Preserves permanent hardware isolation for high-value Passkeys, GPG, and PIV while supporting unlimited legacy U2F / OpenSSH `-sk` accounts without exhausting `SE050`'s ~50 KB NVM.

2. **[Architecture]** Confirming "left pin not implemented": should we remove the on-device 4-button Cold-Boot PIN and rely on ZW111 fingerprint + host-side protocol PINs?
   - Options: `(Recommended per your preference) Leave on-device 4-button Cold-Boot PIN unimplemented — use ZW111 fingerprint + standard PC/phone FIDO2/GPG/PIV PINs` | `Implement a simple 6-8 tap 4-button Cold-Boot PIN on the OLED after all`
   - **Answer:** `(Recommended per your preference) Leave on-device 4-button Cold-Boot PIN unimplemented — use ZW111 fingerprint + standard PC/phone FIDO2/GPG/PIV PINs`
   - **Custom input:** `left pin not implemented` (from initial pass)
   - **Rationale:** Eliminates button-sequence typing friction on wake-up; standard protocol PINs (`ClientPIN`, `PW1`/`PW3`, PIV `PIN`) enforce retry lockouts inside `canokey-core` / `SE050`, while `ZW111` gates physical user verification and OLED admin/badge actions.

3. **[Scope]** Now that the Linux pcscd allowlist behavior is clear, which default USB VID:PID should VeriKey use?
   - Options: `(Recommended) Default to 0x20A0:0x42D4 (CanoKey open-source VID:PID, Kconfig-changeable) for zero-setup plug-and-play on Linux gpg/ssh, Windows, and macOS` | `Default to 0x303A:0x4042 (Espressif VID:PID) + include a one-time Linux udev/libccid setup script in scripts/`
   - **Answer:** `(Recommended) Default to 0x20A0:0x42D4 (CanoKey open-source VID:PID, Kconfig-changeable) for zero-setup plug-and-play on Linux gpg/ssh, Windows, and macOS`
   - **Rationale:** Matches pre-installed `/etc/libccid_Info.plist` and `udev` rules on modern Linux distributions while keeping `VID:PID` configurable in Kconfig.

#### Confirmed Decisions
- **Phase-4 `rk=false` FIDO2 handling:** Hybrid Option B (`rk=true` + GPG + PIV stored permanently inside `SE050`; `rk=false` wrapped via `SE050` AES-256 master key and zeroized in `< 5 ms`).
- **On-device button PIN:** Omitted by explicit user choice; authentication relies on `HLK-ZW111` biometric touch + host-side FIDO2 `ClientPIN` / OpenPGP `PW1`/`PW3` / PIV `PIN` (backed by `SE050` hardware retry counters in Phase 4).
- **USB `VID:PID` & `esp_tinyusb` version:** Default `0x20A0:0x42D4` (Kconfig-overridable) on `espressif/esp_tinyusb: "^3.0.0"`.

#### Action Items
- [x] Remove on-device Cold-Boot chord-PIN state machine across Phases 1–4 and gate OLED sensitive submenus/badges on `ZW111` touch (once enrolled in Phase 2) + host protocol PINs.
- [x] Lock Option B Hybrid `SE050` key strategy in Phase 4 and `espressif/esp_tinyusb: "^3.0.0"` + `0x20A0:0x42D4` in Phase 1.

#### Impact on Phases
- **Phase 1:** Simplified `input_buttons.c` & `session_power.c` (removed chord-PIN entry), pinned `espressif/esp_tinyusb: "^3.0.0"`, set default `VID:PID = 0x20A0:0x42D4`.
- **Phase 2:** `ZW111` fingerprint gates FIDO2/GPG/PIV touch-required operations and local OLED Finger/Reset submenus; 5-strike bio failure requires a 30-second cooldown or host `ClientPIN`/`PW1` verification.
- **Phase 3:** OLED Badge Emulation & NFC Passkey activation require `ZW111` finger match (when enrolled) rather than a button PIN.
- **Phase 4:** Locked Option B Hybrid (`rk=false` wrapped by `SE050` AES-256 master key) and mapped protocol PINs (`ClientPIN`, `PW1`/`PW3`, PIV `PIN`) to `SE050` hardware retry-counted authentication objects.

### Whole-Plan Consistency Sweep
- Files reread: `plan.md`, `phase-01-start.md`, `phase-02-hlk-zw111-biometric-uv-gate.md`, `phase-03-trf7970a-nfc-badge-and-ctap.md`, `phase-04-nxp-se050-cutover-and-hardening.md`
- Decision deltas checked: 3 (Hybrid `rk=false`, No on-device button PIN, `0x20A0:0x42D4` + `esp_tinyusb ^3.0.0`)
- Reconciled stale references: 19
- Unresolved contradictions: 0

### Advisory Update — 2026-11-23 (`CONFIG_VERIKEY_HEADLESS_DEVKIT`)
- **Decision:** Add a temporary, reversible bare-devkit Kconfig profile (`CONFIG_VERIKEY_HEADLESS_DEVKIT`, default `n`, enabled via `sdkconfig.devkit` overlay) so Phase 1 USB Composite (`FIDO2 CTAPHID` + `CCID` OpenPGP/PIV) can be validated on a bare `ESP32-S3-N16R8` devkit before wiring the `0.92"` OLED, 4 external buttons, or `VBUS_SENSE`/`VBAT_ADC` dividers.
- **Behavior when `CONFIG_VERIKEY_HEADLESS_DEVKIT=y`:** Maps `BTN_OK` to `GPIO0` (`BOOT`, input-only with pull-up and edge-triggered debounce; short press = UP confirm, timeout/host cancel = reject; relaxes `GPIO0` `_Static_assert` only under this flag), stubs OLED to `UART0` logs + optional Kconfig LED (`CONFIG_VERIKEY_HEADLESS_LED_GPIO`, default `-1`), and treats the board as always USB-powered (bypasses floating `GPIO6`/`GPIO5` deep-sleep checks while keeping 5-min idle `applets_poweroff()` active).
- **Impact:** Localized to Phase 1 (`sdkconfig.devkit`, `main/Kconfig.projbuild`, `main/board_pins.h`, `oled_ssd1306.c`, `input_buttons.c`, `session_power.c`); Phases 2–4 remain unchanged (`CONFIG_VERIKEY_HEADLESS_DEVKIT=n` on wired hardware).

### Hardware Pivot & Red-Team Update — 2026-11-23 (`OPTIGA Trust M SLS32AIA010ML` / Adafruit 4351 — Pending V1 vs V3)
- **Trigger:** Retail availability/solderability pivot from bare `NXP SE050` (`0.4 mm` HX2QFN20) to **Infineon OPTIGA™ Trust M (`SLS32AIA010ML`, `PG-USON-10` on Adafruit PID 4351 breakout)** via `$ak-plan --hard`.
- **Pending Decision Gate (Intentionally Unresolved Until Step 1 Bench Probe):** Because Chinese vendor stock under `SLS32AIA010ML` may ship either **V1** (no general-purpose AES-256/HKDF/HMAC) or **V3** (full AES-256/HKDF/HMAC), Phase 4 retains **both** approaches until Step 1 inspects OPN (`SP00...`) and probes live OID `0xE0C2` / `0xE200`:
  - **Path A (V3 Confirmed):** Native AES-256 (`0xE200`) / HKDF-SHA256 Hardware KEK + HMAC.
  - **Path B (V1 Detected or V1/V3 Uniformity Chosen):** On-chip NIST P-256 (`0xE0F1`) ECDH-derived 32-byte Master KEK (works identically on V1 and V3).
- **Red-Team Findings Applied to Phase 4:**
  1. **Critical — Slot/Algorithm Mismatch:** `SLS32AIA010ML` has only 4 ECC slots, 2 RSA-2048 slots, no `Ed25519`, and blocks plaintext private key import (`gpg keytocard`); shifted from SE-resident multi-object storage to **Hardware KEK / Wrapping** with mandatory ESP32-S3 Secure Boot v2 + Flash/NVS Encryption + `CONFIG_SPIRAM=n` + `< 5 ms` `DRAM_ATTR` zeroization.
  2. **Critical — Binding Secret (`0xE140`) Rotation Brick Risk:** Added dual-slot NVS atomic staging (`trustm_bs_pending -> trustm_bs_active`) mirroring the prior SCP03 anti-desync protocol.
  3. **High — Adafruit 4351 Deep-Sleep Drain & Back-Powering:** Added Step 1 gate to cut the Power LED jumper (`1–3 mA` draw) and use native Hibernate (`< 2.5 µA`) + `GPIO10` active-low `RST` held HIGH (removing `100 kΩ` pull-down) instead of cutting `VIN` while I²C pull-ups remain live.
  4. **High — Missing Hardware `UserID` PIN Objects:** Compensated with `SLS32AIA` Monotonic Counters (`0xE120–0xE123`) to prevent offline flash-clone PIN-counter / `signCount` rollback.
- **Whole-Plan Consistency Sweep:** Reconciled `plan.md`, `phase-02-hlk-zw111-biometric-uv-gate.md`, and `phase-04-nxp-se050-cutover-and-hardening.md` (filename preserved for `docs/project-roadmap.md` link stability); 0 unresolved contradictions.

<!-- slug: verikey-multifunction-security-key -->
