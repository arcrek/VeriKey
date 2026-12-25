---
title: "VeriKey CTAP 2.1 Bio: HLK-ZW111 Biometric UV, Dedicated GPIO1 Button & PIN-Gated Web Manager (DRAFT — Gate 0 Pending)"
description: "Draft plan (pending Gate 0 HLK-ZW111 bench-probe approval) adding full CTAP 2.1 Built-in UV and BioEnrollment (0x09/0x40), a dedicated GPIO1 button, anti-swap module pairing, and PIN-mandatory WebUSB/credential boundaries to VeriKey's headless USB-C baseline."
status: pending
priority: P1
effort: "38h"
branch: main
tags: [feature, auth, security, ctap21, biometric, zw111, webusb, draft-gate0]
blockedBy: []
blocks: []
created: 2026-12-10
---

# VeriKey CTAP 2.1 Bio (`HLK-ZW111` + Dedicated `GPIO1` Button) — DRAFT

> **APPROVAL GATE (DO NOT COOK PHASES 2–5 BEFORE GATE 0 SIGN-OFF):** Per user directive, this plan is a **DRAFT** until **Phase 1 (Gate 0 Bench-Probe)** executes on physical `HLK-ZW111` hardware and reports whether the unit supports an encrypted UART channel (`Path A: 0xE0–0xE4`) or operates in plaintext UART (`Path B: anti-swap pairing + strict PIN-mandatory boundaries`). Phases 2–5 require explicit user approval after Gate 0 results are reviewed.

## Overview

Integrates the `HLK-ZW111` capacitive fingerprint module (`UART1` `GPIO17/18`, `TOUCH_IRQ` `GPIO21`, `ZW_PWR_EN` `GPIO38`) and a dedicated physical tactile button on `GPIO1` (eliminating `GPIO0 BOOT` confirmation) into VeriKey's headless USB-C baseline (`main`/`thesis`: `ESP32-S3-N16R8` + `OPTIGA Trust M` + Web Manager, no OLED). Delivers YubiKey Bio-class **CTAP 2.1 Built-in UV (`CP 0x06/0x07`) + `authenticatorBioEnrollment` (`0x09`/`0x40`)** while enforcing anti-swap pairing (`PS_GetChipSN` + random `PS_SetPwd` + 32B `PS_WriteNotepad` + `TOUCH_IRQ`) and strict **PIN-mandatory security boundaries** across Web Manager `SESSION_UNLOCK`, `CredentialManagement` (`cm`), `BioEnrollment` (`be`), `Config` (`acfg`), OATH, and PIV Slot `9C` signing to contain Active UART MITM threats.

## Architecture & Security Boundary

```mermaid
flowchart TB
    subgraph Host["Host OS & Browser (Headless USB-C)"]
        OS["Windows / macOS / Chrome / libfido2\n(Passkey 1-Touch UV + CTAP 2.1 Bio 0x09/0x40)"]
        WM["VeriKey Web Manager\n(PIN-Gated Unlock + #bio + #passkeys + #oath + #sign)"]
    end

    subgraph ESP["ESP32-S3-N16R8 (main/thesis Headless USB-C, CONFIG_SPIRAM=n)"]
        USB["CPU0: TinyUSB Composite\nITF0 CTAPHID | ITF1 CCID | ITF2 EP0 WebUSB (0 extra EPs)"]
        CTAP["CPU1: external/canokey-core (CTAP 2.1 Bio)\n- Dynamic GetInfo (uv, bioEnroll, uvModality)\n- CP 0x06 UV Token: ONLY mc|ga (NEVER cm/be/acfg)\n- CP 0x09 PIN Token: cm|be|acfg + WebUSB Unlock MAC\n- 0x09/0x40 BioEnrollment (PIN be required)"]
        HAL["verikey_bio_hal.h + biometric_gate.c\n- Anti-swap check (ChipSN + Pwd + Notepad + TOUCH_IRQ)\n- Persistent 5-strike UV lockout (NVS + Trust M hook)\n- Zero PS_UpChar/PS_UpImage"]
        BTN["Dedicated GPIO1 Button (VERIKEY_PIN_BTN_OK)\nFresh-Edge UP / Fallback / WebUSB Unlock / Reset\n(GPIO0 BOOT completely disabled for UP)"]
    end

    subgraph HW["Hardware Peripherals"]
        ZW["HLK-ZW111 (UART1 GPIO17/18, IRQ GPIO21, PWR GPIO38)\n[Gate 0: Path A 0xE0-0xE4 | Path B Plaintext]"]
        TM["OPTIGA Trust M (I2C1 GPIO41/42, RST GPIO10)\nRoot KEK + Monotonic Counter + PIV 9C (Untouched OIDs)"]
    end

    OS <-->|"CTAPHID"| USB
    WM <-->|"EP0 WebUSB (0x03 PIN MAC + 0x04 Nonce + 0x10 CTAP 0x09)"| USB
    USB --> CTAP
    CTAP --> HAL
    HAL -->|"1:N Match + Anti-Swap"| ZW
    HAL -->|"Button-Only UP / Fallback"| BTN
    HAL -.->|"Encrypted NVS / KEK Inheritance"| TM
```

## Extension Trace (`verikey_bio_hal.h` -> `FPC2534 AllKey Pro` AES-GCM)

- **Credible next variant:** Swapping `HLK-ZW111` for an AEAD-encrypted biometric sensor such as **`FPC2534` (AllKey Pro, AES-128/256-GCM over SPI/UART)** if a future thesis/production revision requires cryptographic Active-MITM immunity even for 1-touch Passkey logins.
- **Stable contract (`components/verikey_biometric/include/verikey_bio_hal.h`):** Capability-aware static C seam (~9 functions: `init`, `get_caps`, `verify_pairing`, `enroll_step`, `cancel`, `match_1n`, `delete_slot`, `wipe_all`, `power_down` + capability flags `has_encrypted_channel`, `max_templates`, `samples_required`). No runtime plugin registry or factory table.
- **What changes on swap:** Replace `zw111_driver.c` with `fpc2534_driver.c`, update sensor bus pins in `main/board_pins.h` and `main/Kconfig.projbuild`, and add driver unit tests.
- **What stays unchanged:** All CTAP 2.1 patches in `external/canokey-core`, `biometric_gate.c` (5-strike lockout & permission enforcement), `components/canokey_port/device_port.c`, `components/verikey_usb/usb_webusb_driver.c`, and Web Manager `#bio`.
- **Proof in plan:** Phase 2 unit tests mock `verikey_bio_hal` to verify `biometric_gate.c` and Phase 3/4 tests run without touching `EF 01` wire bytes.

## Cross-Plan Coordination (`261206-0705-verikey-thesis-trustm-digital-sign`)

| Resource | Reserved by Thesis Plan | Used by This Plan (Zero Collision) |
|---|---|---|
| **WebUSB `bRequest` (`wIndex=2`)** | `0x40–0x44` (`DIAG_POSTURE`..`SIGN_ATTEST`) | `0x04` (`UNLOCK_CHALLENGE`), `0x05` (`SESSION_LOCK`), CTAP `0x09`/`0x40` inside existing `0x10`/`0x11` |
| **OPTIGA Trust M OIDs** | `0xE0C2`, `0xE0E0–E1`, `0xE0F1–F2`, `0xE0FC`, `0xE120–23`, `0xE140`, `0xE200` | None directly (bio metadata `"ctap_bio"` uses mandatory `verikey_lfs_encrypt_record()` AEAD; NVS `"vk_bio"` inherits Flash/NVS Encryption in Thesis Phase 4) |
| **GPIOs** | `GPIO10` (`TRUSTM_RST` HIGH), `GPIO41/42` (`I2C1`) | `GPIO1` (`BTN_OK`), `GPIO17/18/21/38` (pre-reserved `ZW111` pins in `board_pins.h`) |
| **Web Routes** | `#sign`, `#security` | `#bio` (or sub-view in `#pin-reset`; desktop Rail + compact mobile nav) |

## Goals

| # | Goal | Priority |
|---|------|----------|
| 1 | Verify `HLK-ZW111` encryption capability non-destructively at Gate 0 before approving implementation | P1 |
| 2 | Replace `GPIO0 BOOT` confirmation with a dedicated `GPIO1` tactile button in headless USB-C builds | P1 |
| 3 | Deliver YubiKey Bio-class CTAP 2.1 Built-in UV (`CP 0x06/0x07`) + `BioEnrollment` (`0x09`/`0x40`) | P1 |
| 4 | Block sensor swapping (anti-swap pairing) and contain Active UART MITM via mandatory PIN boundaries | P1 |
| 5 | Expose zero-extra-endpoint `#bio` enrollment in Web Manager using standard CTAP 2.1 `0x09` over WebUSB | P2 |

## Phases

| # | Phase | Status |
|---|-------|--------|
| 1 | [Phase 1: Gate 0 — Non-Destructive HLK-ZW111 Bench-Probe & Approval](./phase-01-start.md) | Pending |
| 2 | [Phase 2: Dedicated GPIO1 Button, `verikey_bio_hal` Seam & `HLK-ZW111` Anti-Swap Driver](./phase-02-gpio1-button-and-zw111-hal.md) | Pending |
| 3 | [Phase 3: CTAP 2.1 Built-in UV (`CP 0x06/0x07`), Dynamic `GetInfo` & `BioEnrollment` (`0x09/0x40`)](./phase-03-canokey-ctap21-bio-and-uv.md) | Pending |
| 4 | [Phase 4: PIN-Gated WebUSB `SESSION_UNLOCK` & Web Manager `#bio` UI](./phase-04-pin-gated-webusb-and-bio-ui.md) | Pending |
| 5 | [Phase 5: Cross-OS Interop, Fault Injection & Threat-Model Verification](./phase-05-interop-fault-injection-and-hardening.md) | Pending |

## Success Criteria

- [ ] Phase 1 Gate 0 bench-probe log recorded on real `HLK-ZW111`, Path A vs Path B locked, and user explicitly approves Phases 2–5.
- [ ] Headless USB-C build uses `GPIO1` (`BTN_OK`), `GPIO0 BOOT` never confirms UP, and static audit shows 0 `PS_UpChar`/`PS_UpImage` references.
- [ ] Anti-swap pairing (`ChipSN` + `SetPwd` + `Notepad` + `TOUCH_IRQ`) fails closed on sensor replacement; 5-strike UV lockout persists across power cycles (`CTAP2_ERR_UV_BLOCKED 0x3C`).
- [ ] `fido2-token`, Chrome, and Windows/macOS Settings enroll/delete fingers via CTAP 2.1 `0x09`/`0x40` (PIN `be` required) and complete `uv=required` Passkey logins in 1 touch (`FLAGS_UV=1`, `< 1000 ms`).
- [ ] Active UART MITM containment verified: `CP 0x06` rejects `cm`/`be`/`acfg` (`0x40`); WebUSB `SESSION_UNLOCK (0x03)` requires PIN-derived MAC + `GPIO1` button; `CTAP_RESET (0x07)`, PIV `9C`, OpenPGP, and touch-OATH strictly require `GPIO1` (`VERIKEY_UV_POLICY_BUTTON_ONLY`); CCID OATH password policy documented honestly in Threat Model.

## Red Team Review

### Session 1 — 2026-12-10
**Reviewers:** Security Adversary (Fact Checker), Failure Mode Analyst (Flow Tracer), Assumption Destroyer (Scope Auditor)
**Findings:** 14 deduplicated (14 accepted, 0 rejected)
**Severity breakdown:** 7 Critical, 6 High, 1 Medium

| # | Finding | Severity | Disposition | Applied To |
|---|---|---|---|---|
| 1 | `VERIKEY_UV_POLICY_TOUCH` routed `CTAP_RESET`, PIV `9C`, OpenPGP, OATH & post-PIN UP to ZW111 instead of `GPIO1` | Critical | Accept | Phase 2, Phase 3 |
| 2 | Pre-unlock CTAP bootstrap deadlocked on `STAT (0x02)` & `SESSION_UNLOCK (0x03)` missed `CONTROL_STAGE_DATA` | Critical | Accept | Phase 4 |
| 3 | Wrong CTAP 2.1 `GetInfo` CBOR keys (`0x11`/`0x13` vs `0x12`/`0x08`) & 24-entry map header `sizeof` truncation | Critical | Accept | Phase 3, Phase 4, Phase 5 |
| 4 | Random NVS-only `PS_SetPwd` permanently bricks `HLK-ZW111` on `erase-flash` / NVS recovery / Flash Encryption | Critical | Accept | Phase 2 |
| 5 | `enumerateEnrollments (0x04)` overflows 544B `applet_session_scratch.buffer` at 8–10 templates + 1B OOB `memmove` | Critical | Accept | Phase 3 |
| 6 | PUAT lifetime/scope bypass (`ctap_poweroff` leak, spent/RP-scoped token, duplicate-key CBOR, 30s timeout, `SESSION_LOCK`) | Critical | Accept | Phase 3, Phase 4 |
| 7 | Boot-order hazard (`verikey_lfs_init` -> `ctap_install(0)` before `verikey_bio_init`) & unhooked enrollment teardown | Critical | Accept | Phase 2, Phase 3 |
| 8 | `ctap_make_credential` & `ctap_get_assertion` still rejected `options.uv = true` despite `GetInfo.options.uv = true` | High | Accept | Phase 3 |
| 9 | Blocking `CTAP_RESET (0x07)` behind PIN `SESSION_UNLOCK` trapped PIN-blocked users & broke 10s boot window | High | Accept | Phase 4 |
| 10 | Passive UART1 sniff -> off-board re-enrollment on original `ZW111`, raw LittleFS/NVS unencrypted reality & slot check | High | Accept | `plan.md`, Phase 2, Phase 3, Phase 5 |
| 11 | OATH over CCID Interface 1 bypasses WebUSB `SESSION_UNLOCK` when no OATH password is set | High | Accept | `plan.md`, Phase 4, Phase 5 |
| 12 | Raw `esp_fill_random()` bypassed `s_sar_adc_rng_mutex` (`ADC1_CH4`) + cross-core `UNLOCK_CHALLENGE` nonce race | High | Accept | Phase 2, Phase 4 |
| 13 | WebUSB `CTAP_SRC_HID` keepalive leak on EP `0x81`, circular CMake dep (`verikey_ui <-> verikey_biometric`), private `secret.h` | High | Accept | Phase 2, Phase 4 |
| 14 | 64-bit host test overflow (`MAX_SEGMENTS=40`), corrupted `error-messages.ts`, 0-arg `unlockSession()` callers, `OTA begin` vs `commit` | Medium | Accept | Phase 2, Phase 3, Phase 4 |

### Whole-Plan Consistency Sweep
- Files reread: `plan.md`, `phase-01-start.md`, `phase-02-gpio1-button-and-zw111-hal.md`, `phase-03-canokey-ctap21-bio-and-uv.md`, `phase-04-pin-gated-webusb-and-bio-ui.md`, `phase-05-interop-fault-injection-and-hardening.md`
- Decision deltas checked: 14
- Reconciled stale references: 7 (`MAX_SEGMENTS=40`, `maxTemplateFriendlyName=64`, `0x11`/`0x13` GetInfo keys, `staged PS_SetPwd`/`zw_pwd_pending`, `OTA commit`, `esp_fill_random`, `600 s` PUAT reuse)
- Unresolved contradictions: 0

## Validation Log

### Session 1 — 2026-12-10
**Trigger:** Post-Red-Team `--hard` validation gate before handoff
**Questions asked:** 4 (3 answered, 1 skipped -> kept Recommended default)

### Verification Results
- **Tier:** Full (5 phases; Fact Checker + Flow Tracer + Scope Auditor completed in Red Team Session 1)
- **Claims checked:** 26
- **Verified:** 24 | **Failed:** 0 (all 14 Red Team failures resolved and reconciled) | **Unverified:** 2 (hardware-only runtime gates: Gate 0 physical `HLK-ZW111` `0xE0–0xE4` probe in Phase 1 and live cross-OS interop matrix in Phase 5)

#### Questions & Answers

1. **[Architecture]** Bạn muốn quản lý mã vá CTAP 2.1 Bio (~800 LOC) trong submodule `external/canokey-core` theo cách nào?
   - Options: Fork `canokeys/canokey-core` sang repo GitHub riêng của bạn và trỏ `.gitmodules` tới nhánh CTAP 2.1 Bio (Recommended) | Giữ submodule upstream và áp thư mục `patches/canokey-core/*.patch` lúc cấu hình CMake
   - **Answer:** Fork `canokeys/canokey-core` sang repo GitHub riêng của bạn và trỏ `.gitmodules` tới nhánh CTAP 2.1 Bio
   - **Rationale:** Keeps ESP-IDF / GitHub Actions builds deterministic with standard git submodule checkout and clean upstream rebase history.

2. **[Architecture]** Để tránh tràn buffer 544 B khi liệt kê 10 mẫu vân tay (`enumerateEnrollments 0x04`), bạn chọn phương án nào?
   - Options: Giữ 10 mẫu vân tay với `maxTemplateFriendlyName = 32` byte UTF-8 (`<= 413 B` vừa khít buffer 544 B, đơn giản, không cần CBOR streamer) (Recommended) | Giữ `maxTemplateFriendlyName = 64` byte và viết thêm bộ stream `CTAPHID_TxSource` cho `enumerateEnrollments`
   - **Answer:** User Skipped (retained Recommended default: `MAX_TEMPLATES = 10`, `maxTemplateFriendlyName = 32` B UTF-8 with `_Static_assert` <= 543 B)
   - **Rationale:** Guarantees worst-case `enumerateEnrollments` (413 B) never overflows `applet_session_scratch.buffer` (544 B) without adding ~150 LOC of custom CBOR streaming.

3. **[Tradeoffs]** Với mật khẩu giao tiếp `PS_SetPwd (0x12)` của `HLK-ZW111` để tránh brick cảm biến khi `erase-flash`, bạn chọn cơ chế nào?
   - Options: Luôn dẫn xuất `PS_SetPwd` 4 byte tất định từ định danh phần cứng bất biến của ESP32-S3 (eFuse MAC + chip key / Trust M) (Recommended) | Giữ mật khẩu mặc định `0x00000000` khi dev (`CONFIG_VERIKEY_ZW111_LOCK_PWD=n`), chỉ bật `PS_SetPwd` dẫn xuất phần cứng khi build bản production/demo
   - **Answer:** Luôn dẫn xuất `PS_SetPwd` 4 byte tất định từ định danh phần cứng bất biến của ESP32-S3 (eFuse MAC + chip key / Trust M)
   - **Rationale:** Prevents sensor swap across boards while guaranteeing `idf.py erase-flash` / NVS recovery on the same ESP32-S3 never bricks the physical `HLK-ZW111`.

4. **[Scope]** Với khóa mới tinh chưa đặt FIDO2 PIN (`has_pin == 0`), Web Manager nên xử lý mở khóa phiên ra sao?
   - Options: Bắt buộc đặt FIDO2 PIN ngay ở bước mở khóa Web Manager trước khi vào `#passkeys`/`#oath`/`#bio` (vẫn mở sẵn `#firmware` OTA và `CTAP_RESET 0x07` trong cửa sổ 10s) (Recommended) | Cho phép khóa mới chưa đặt PIN mở tạm bằng nút `GPIO1`, chỉ bắt buộc PIN sau khi người dùng đã thiết lập PIN hoặc thêm vân tay đầu tiên
   - **Answer:** Bắt buộc đặt FIDO2 PIN ngay ở bước mở khóa Web Manager trước khi vào `#passkeys`/`#oath`/`#bio` (vẫn mở sẵn `#firmware` OTA và `CTAP_RESET 0x07` trong cửa sổ 10s)
   - **Rationale:** Eliminates any unauthenticated Web Manager unlock path while preserving OTA recovery and 10-second Factory Reset access.

#### Confirmed Decisions
- **`external/canokey-core` fork:** Dedicated fork on user's GitHub pointed via `.gitmodules` (no CMake patch scripts).
- **`enumerateEnrollments` sizing:** `VERIKEY_BIO_MAX_TEMPLATES = 10` with `maxTemplateFriendlyName = 32` B UTF-8 (`<= 413 B <= 543 B`, `_Static_assert` enforced).
- **`PS_SetPwd` derivation:** Always deterministic HMAC-SHA256 from immutable ESP32-S3 hardware identity (eFuse MAC + chip key / Trust M).
- **Virgin-key Web Manager policy:** Mandatory FIDO2 PIN bootstrap before unlocking `#passkeys`/`#oath`/`#bio`; `#firmware` OTA and pre-unlock 10s `CTAP_RESET (0x07)` remain accessible.

#### Impact on Phases
- Phase 2: Locked deterministic hardware-bound `PS_SetPwd` (no dev-mode `0x00000000` bypass flag).
- Phase 3: Locked user's `canokey-core` fork workflow and `maxTemplateFriendlyName = 32` B UTF-8 (`_Static_assert` <= 543 B, no streamer option left ambiguous).
- Phase 4: Locked mandatory virgin-key SetPIN bootstrap before Web Manager unlock (while preserving `#firmware` OTA and pre-unlock 10s `CTAP_RESET 0x07`).

### Whole-Plan Consistency Sweep (Post-Validation)
- Files reread: `plan.md`, `phase-01-start.md`, `phase-02-gpio1-button-and-zw111-hal.md`, `phase-03-canokey-ctap21-bio-and-uv.md`, `phase-04-pin-gated-webusb-and-bio-ui.md`, `phase-05-interop-fault-injection-and-hardening.md`
- Decision deltas checked: 4
- Reconciled stale references: 3 (removed optional patch-folder & 64B-streamer ambiguity in Phase 3; locked deterministic `PS_SetPwd` in Phase 2; locked mandatory virgin SetPIN in Phase 4)
- Unresolved contradictions: 0

<!-- slug: verikey-ctap21-bio-zw111 -->
