---
phase: 4
title: "Phase 4: Threat Model Evaluation, Fault Injection & Thesis Defense Readiness"
status: pending
priority: P1
effort: "6h"
dependencies: [1, 2, 3]
---

# Phase 4: Threat Model Evaluation, Fault Injection & Thesis Defense Readiness

## Goal

Produce reproducible quantitative benchmarks, formal Threat Model verification evidence, fault-injection test logs, and live demo scripts required to defend the VeriKey graduation thesis.

## Evaluation Matrix

| Evaluation Dimension | Concrete Measurable Evidence |
|---|---|
| **Threat Model & Attack Matrix** | Documented attacker capabilities (SPI flash dump, I²C bus sniff/inject, flash rollback, malicious host WebUSB/CCID, unsigned/downgrade OTA) mapped 1:1 to implemented mitigations and observed test results. |
| **Fault Injection & Negative Tests** | (1) Disconnect Trust M → boot fail-closed `"CRYPTO FAULT"` & OTA rollback preserved; (2) Flip 1 byte in `canokey_lfs` → AES-256-GCM reject; (3) Restore older Flash dump → Monotonic Counter `0xE120` audit/PIN rollback `TAMPER DETECTED`; (4) Unsigned/downgrade OTA → rejected; (5) Modify 1 byte of signed PDF or revoke cert in CRL → `#sign` Verify fails. |
| **Cryptographic & Resource Benchmarks** | CSV measurements from `#security` (`BENCH_RUN`): `PSA Software P-256` vs `OPTIGA Trust M On-Chip P-256` (including Shielded I²C `0xE140` overhead), `Ed25519` & `RSA-2048` latency, `idf.py size` Flash & internal SRAM usage (`CONFIG_SPIRAM=n`). |
| **Cross-Platform & Mobile USB-C Interop** | Verified test log on Windows 11 (driverless WinUSB), Ubuntu Linux (`pcscd`/`OpenSC`/`gpg`), macOS, Chrome WebUSB (`#sign`, `#security`, `#oath`, `#passkeys`), and direct USB-C ↔ USB-C mobile FIDO2/WebUSB on Android / iPhone 15+. |

## Tasks

- [ ] **Step 1:** Run full hardware-in-the-loop verification (`test_verikey_phase1.c` + Phase 4/Digital Sign/Attestation/Audit tests + `scripts/verify_phase1_host.py --expect-trustm-strict`).
- [ ] **Step 2:** Collect and archive benchmark CSVs (`PSA` vs `Trust M`), `idf.py size` breakdown, and fault-injection capture logs.
- [ ] **Step 3:** Execute live 5-minute defense demo rehearsal on the hardened demo board (USB-C Passkey login → `#security` live posture & benchmark → `#sign` PDF thesis signing + Hardware Attestation badge + 1-byte tamper & CRL revocation demo → Audit Log hash-chain check).
