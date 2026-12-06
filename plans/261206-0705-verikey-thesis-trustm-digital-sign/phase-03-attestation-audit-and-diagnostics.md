---
phase: 3
title: "Phase 3: Hardware Key Attestation (0xE0E0), Tamper-Evident Audit Log & Diagnostics/Benchmark"
status: pending
priority: P1
effort: "12h"
dependencies: [1, 2]
---

# Phase 3: Hardware Key Attestation, Tamper-Evident Audit Log & Security Diagnostics

## Goal

Implement the remaining three zero-extra-hardware thesis security features over existing EP0-only WebUSB Interface 2 (`0xFF`, 0 extra endpoints) and expose them in a new Material 3 **`#security` (Diagnostics & Audit)** view plus attestation badges in **`#sign`**:

1. **Hardware Key Attestation (`0xE0E0`)**
2. **Tamper-Evident Hash-Chain Audit Log (`0xE120`)**
3. **Security Posture & Live Crypto Benchmark Panel (CSV Export)**

## WebUSB Interface 2 Wire Protocol Extension (`wIndex = 2`, EP0 Control, `<= 2048 B`)

| Opcode | Name | Direction | Gate | Purpose |
|---|---|---|---|---|
| `0x40` | `DIAG_POSTURE` | IN | Connected | Return live eFuse/HAL posture: Secure Boot v2, Flash Enc, NVS Enc, `SPIRAM=n`, Trust M `0xE0C2` UID, Shielded I²C `0xE140`, KAT status, Monotonic Counter `0xE120`, free internal SRAM. |
| `0x41` | `BENCH_RUN` | OUT/IN | `SESSION_UNLOCK` | Run bounded `N` iterations (`N <= 20`) of `PSA Software P-256` vs `OPTIGA Trust M On-Chip P-256` signing and return per-iteration microsecond timings (`esp_timer_get_time()`). |
| `0x42` | `AUDIT_INFO` | IN | Connected | Return audit chain head sequence, current Trust M Monotonic Counter `0xE120`, entry count, and chain head SHA-256 digest. |
| `0x43` | `AUDIT_READ` | IN (`wValue = page`) | `SESSION_UNLOCK` | Read paginated tamper-evident audit entries (`seq`, `event_type`, `context_hash[8]`, `prev_hash[32]`, `entry_mac[32]`). |
| `0x44` | `SIGN_ATTEST` | IN | `SESSION_UNLOCK` | Return Infineon Factory Device Cert (`0xE0E0`), Slot `9C` (`0xE0F2`) public key, and hardware-signed attestation statement proving on-chip key origin. |

## Tasks

- [ ] **Step 1 (Hardware Key Attestation `0xE0E0`):** Read Infineon Factory Device Certificate from OID `0xE0E0` and generate a hardware-signed attestation statement over the `0xE0F2`/`0xE0FC` public key + OID metadata (`SIGN_ATTEST 0x44`); display verified chain (`Infineon Root -> 0xE0E0 -> 0xE0F2`) in `DigitalSignView.tsx`.
- [ ] **Step 2 (Tamper-Evident Audit Log `0xE120`):** Append hash-chained records in encrypted `canokey_lfs` on every on-chip sign, PIN failure, keygen, and OTA event, binding each record's `seq` to Trust M Monotonic Counter `0xE120`; implement `AUDIT_INFO (0x42)` and `AUDIT_READ (0x43)` plus client-side chain verifier detecting missing, edited, or flash-rolled-back entries (`TAMPER DETECTED`).
- [ ] **Step 3 (Security Posture & Live Crypto Benchmark):** Implement `DIAG_POSTURE (0x40)` (querying `esp_secure_boot_enabled()`, `esp_flash_encryption_enabled()`, `heap_caps_get_free_size()`, Trust M OID/KAT telemetry) and `BENCH_RUN (0x41)` on `CPU1` under exclusive transport lease.
- [ ] **Step 4 (Material 3 `#security` View & CSV Export):** Build `web/src/protocols/diagnostics-client.ts` and `web/src/views/SecurityDiagnosticsView.tsx` (`#security`) presenting Security Posture badges, Audit Log table with **Verify Chain**, and Live Benchmark runner with **Export CSV** for thesis graphs/tables.
- [ ] **Step 5 (Tests):** Add firmware Unity tests (audit hash-chain tamper rejection, monotonic counter mismatch detection, posture bitmask) and Vitest tests (attestation chain validation, audit chain tamper detection, benchmark stats/CSV export).
