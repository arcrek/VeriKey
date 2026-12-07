# System Architecture & Decision Ledger

## 1. System & Trust Boundaries (Core Baseline — `main` / `thesis`)

VeriKey separates untrusted host/browser inputs, real-time USB protocol framing on `CPU0`, single-threaded cryptographic applet/signing execution on `CPU1`, encrypted non-volatile storage, and an isolated **`Infineon OPTIGA™ Trust M` (`SLS32AIA010ML`)** hardware security module over Shielded I²C (`0xE140`).

```mermaid
flowchart LR
    subgraph Host["Host OS & Mobile USB-C (Zero-Backend)"]
        OS["OS FIDO2 / PC-SC (OpenSC, PKCS#11, gpg, ssh, Adobe)"]
        SPA["Static Web Manager (Passkeys, 2FA, #sign*, #security*, OTA)"]
        ROM_FL["WebSerial Recovery (esptool-js)"]
    end

    subgraph ESP32S3["VeriKey ESP32-S3-N16R8 (Headless USB-C, CONFIG_SPIRAM=n)"]
        subgraph CPU0["CPU0 (PRO_CPU)"]
            USB["usb_task: TinyUSB Composite (0x20A0:0x42D4)"]
            ITF0["ITF 0: CTAPHID (EP 0x01/0x81)"]
            ITF1["ITF 1: CCID (EP 0x02/0x82/0x83)"]
            ITF2["ITF 2: WebUSB 0xFF (0 EPs, EP0 Control)"]
            USB --> ITF0 & ITF1 & ITF2
        end

        subgraph CPU1["CPU1 (APP_CPU)"]
            LEASE["Exclusive Transport Lease & Session Lock"]
            CORE["canokey-core (CTAP2 / OpenPGP / PIV 9C / OATH)"]
            OTA["Signed Dual-OTA Engine (verikey_ota.c)"]
            DIAG["Audit Log & Posture/Benchmark Engine*"]
            HAL["verikey_crypto_hal (VKSE050 Envelope + RNG Mutex)"]
            LFS["16B-Aligned LittleFS + NVS AES-256-GCM Wrapper"]
        end

        subgraph LocalUI["Minimal Onboard UI (Headless)"]
            BTN["Onboard BOOT (GPIO0) Fresh-Edge UP + Onboard LED"]
        end
    end

    subgraph SE["Infineon OPTIGA Trust M SLS32AIA010ML (I2C_NUM_1 GPIO41/42, 0x30, RST GPIO10)*"]
        KEK["Root KEK [PENDING: Path A V3 0xE200 | Path B V1/V3 0xE0F1] + TRNG + Monotonic Counter 0xE120"]
        SIGN["On-Chip Sign Key (0xE0F2 P-256 / 0xE0FC RSA-2048) + X.509 Cert (0xE0E1) + Factory Cert (0xE0E0)"]
    end

    OS <--> ITF0 & ITF1
    SPA <--> ITF2
    ROM_FL -.->|"0x0 / 0x10000 / 0x18000 / 0x20000"| ESP32S3
    ITF0 & ITF1 & ITF2 --> LEASE
    LEASE --> CORE & OTA & DIAG
    CORE & OTA & DIAG <--> BTN
    CORE & DIAG --> HAL & LFS
    HAL -.->|"Shielded I2C (0xE140)"| KEK & SIGN
```

> `*` Components marked with `*` (`OPTIGA Trust M` cutover, `#sign`, `#security`, Audit/Benchmark engine) are planned in [`../plans/261206-0705-verikey-thesis-trustm-digital-sign/plan.md`](../plans/261206-0705-verikey-thesis-trustm-digital-sign/plan.md) and not yet shipped in code. The 4-phase multifunction expansion (exterior OLED, `HLK-ZW111` fingerprint, `TI TRF7970A` NFC) is tracked on branch `v2`.

### Core & Bus Isolation Boundaries

- **CPU0 vs CPU1 Split ([`../main/main.c`](../main/main.c), [`../components/verikey_usb/`](../components/verikey_usb/)):** `CPU0` services TinyUSB interrupts and stages incoming CTAPHID, CCID, and WebUSB EP0 packets into atomic buffers. `CPU1` (`canokey_task`, 16 KB stack) executes all `canokey-core` applets, CBOR/APDU state machines, User Presence waits, and LittleFS/OTA flash writes so `canokey-core`'s single-threaded globals are never mutated concurrently.
- **Dedicated Secure Element Bus (`I2C_NUM_1`):** `OPTIGA Trust M` (`0x30`) sits on dedicated internal `I2C_NUM_1` (`GPIO41/42`) with `GPIO10` repurposed as active-low `TRUSTM_RST` (held HIGH) and protected by rotated **Shielded Connection (`0xE140`)** so bus sniffing or injection on `GPIO41/42` is cryptographically blocked.
- **Storage Encryption & Partition Geometry ([`../partitions.csv`](../partitions.csv), [`../components/canokey_port/lfs_port.c`](../components/canokey_port/lfs_port.c)):** Partition table sits at `0x10000` (reserving headroom for an `RSA-3072` Secure Boot v2 bootloader), pre-allocates an encrypted `nvs_keys` (`0x17000`) partition, and mounts `canokey_lfs` (`0x420000`) with 16-byte block alignment (required for ESP32-S3 XTS-AES Flash Encryption alignment) plus an `AES-256-GCM` record wrapper (`verikey_lfs_encrypt_record`) binding each file's record identifier as AAD.

## 2. Invariants and Variation Points

### A. Dual Cryptographic Isolation Model (`verikey_crypto_hal`)

- **Executable Owner:** [`../components/verikey_crypto/include/verikey_crypto_hal.h`](../components/verikey_crypto/include/verikey_crypto_hal.h) and [`../components/canokey_port/applet_hooks.c`](../components/canokey_port/applet_hooks.c)
- **Cross-Variant Invariants:**
  1. Every persistent private-key slot can be represented by the 32-byte **`"VKSE050\0"` Key-Reference Envelope** (`8B` magic + `4B` big-endian object ID + `20B` `HMAC-SHA256` over `object_id || applet_id || slot_ctx`). For RSA keys (`rsa_key_t`), the envelope resides in `rsa_key_t.p[0..31]` with `q, dp, dq, qinv` zeroized.
  2. Hardware RNG access and any SAR ADC sampling are always serialized via `sar_adc_rng_mutex` (`verikey_rng_lock_for_adc()`).
  3. Unwrapped transient scalars in `DRAM_ATTR` live for `< 5 ms` and are immediately cleared via `mbedtls_platform_zeroize()`.
- **Two Complementary Security Boundaries (Planned Core Target):**
  1. **Model 1 — Hardware-KEK-Wrapped Applet Storage (`canokey-core`):** Preserves unlimited `rk=true`/`rk=false` Passkeys, `Ed25519`/`X25519`, `RSA-4096`, `gpg keytocard`, and OATH behind a Trust M-rooted KEK (**PENDING V1 vs V3 bench probe:** Path A V3 `0xE200` AES-256/HKDF vs Path B V1/V3 `0xE0F1` P-256 ECDH) plus Monotonic Counter (`0xE120–0xE123`) anti-rollback and ESP32-S3 Secure Boot v2 + Flash/NVS Encryption.
  2. **Model 2 — Pure On-Chip Hardware Signing (`0xE0F2`/`0xE0FC` + `0xE0E1` + `0xE0E0`):** Generates and retains the Digital Signature private key inside `OPTIGA Trust M` (never touching ESP32-S3 SRAM), wired to both CCID **PIV Slot `9C`** and WebUSB `#sign`, backed by Infineon Factory Cert (`0xE0E0`) Hardware Key Attestation.

### B. Headless USB-C Hardware Profile (`CONFIG_VERIKEY_HEADLESS_DEVKIT`)

- **Executable Owners:** [`../main/Kconfig.projbuild`](../main/Kconfig.projbuild), [`../main/board_pins.h`](../main/board_pins.h), [`../sdkconfig.defaults`](../sdkconfig.defaults), [`../sdkconfig.devkit`](../sdkconfig.devkit)
- **Role on Core Baseline (`main` / `thesis`):** `CONFIG_VERIKEY_HEADLESS_DEVKIT=y` is the primary baseline hardware profile: maps `BTN_OK` to onboard `GPIO0` (`BOOT`), drives optional onboard status LED (`CONFIG_VERIKEY_HEADLESS_LED_GPIO`), logs UI prompts to `UART0`, and treats USB-C `VBUS` as always present while keeping the 5-minute idle `applets_poweroff()` PIN-clear timer and Fresh-Edge UP rule active.

### C. Exclusive Transport Session Lease (`verikey_transport_t`)

- **Executable Owners:** [`../components/canokey_port/include/verikey_canokey_port.h`](../components/canokey_port/include/verikey_canokey_port.h) and [`../components/canokey_port/device_port.c`](../components/canokey_port/device_port.c)
- **Cross-Variant Invariants:** Only one transport (`USB_CTAPHID`, `USB_CCID`, or `USB_WEBUSB`) may hold the active session lease at a time; competing transports receive busy responses (`CCID_BUSY`, CTAPHID busy, or WebUSB `STAT_BUSY 0x01`), preventing cross-transport APDU interleaving or PIN-state bleed.

### D. WebUSB Interface 2 (`0xFF`) Protocol & Core Extension Seam

- **Executable Owners:** [`../components/verikey_usb/include/verikey_usb.h`](../components/verikey_usb/include/verikey_usb.h), [`../components/verikey_usb/usb_webusb_driver.c`](../components/verikey_usb/usb_webusb_driver.c), [`../web/src/usb/webusb-transport.ts`](../web/src/usb/webusb-transport.ts)
- **Cross-Variant Invariants:** Interface 2 uses 0 dedicated endpoints (EP0 vendor control transfers `wIndex = 2` with `<= 2048 B` payload chunks), requires physical `SESSION_UNLOCK` (`0x03`) before management/signing/audit/benchmark commands, never exposes CTAP2 `MakeCredential`/`GetAssertion`, and always rejects `applets/admin` (`0x6A82`).
- **Planned Core Extension (Zero New USB Endpoints):**
  - Widen the APDU AID allowlist in `usb_webusb_driver.c` from `{ OATH_AID }` to `{ OATH_AID, PIV_AID }` for on-chip Digital Sign (`Slot 9C`).
  - Add EP0 vendor opcodes `0x40` (`DIAG_POSTURE`), `0x41` (`BENCH_RUN`), `0x42` (`AUDIT_INFO`), `0x43` (`AUDIT_READ`), and `0x44` (`SIGN_ATTEST`) per [`../plans/261206-0705-verikey-thesis-trustm-digital-sign/phase-03-attestation-audit-and-diagnostics.md`](../plans/261206-0705-verikey-thesis-trustm-digital-sign/phase-03-attestation-audit-and-diagnostics.md).

## 3. Architectural Decision Ledger

| Decision | Chosen Approach | Rejected Alternatives | Why / Trade-Off Accepted |
|---|---|---|---|
| **External PSRAM on `ESP32-S3-N16R8`** | Permanently disabled (`CONFIG_SPIRAM=n` in [`../sdkconfig.defaults`](../sdkconfig.defaults)) | Enable 8 MB Octal PSRAM for heap expansion | Prevents `malloc` from placing decrypted keys or PIN tokens onto external `GPIO33–37` package pins vulnerable to physical probing. `512 KB` internal SRAM is sufficient. |
| **USB `VID:PID` & Composite Layout** | Default `0x20A0:0x42D4` (`bcdUSB 0x0210`, `bcdDevice 0x0101`) with ITF 0 CTAPHID, ITF 1 CCID, ITF 2 EP0-only WebUSB (`0xFF`) + MS OS 2.0 WinUSB | Custom Espressif `0x303A` VID:PID or bulk-endpoint WebUSB interface | `0x20A0:0x42D4` matches pre-installed Linux `libccid_Info.plist` for zero-setup `gpg`/`ssh`/`OpenSC`. Zero-endpoint EP0 WebUSB stays within ESP32-S3's 5-IN-EP DWC2 hardware limit (`4 IN / 3 OUT` total). |
| **Secure Element Selection** | **`Infineon OPTIGA™ Trust M` (`SLS32AIA010ML` / Adafruit PID 4351)** on `I2C_NUM_1` (`GPIO41/42`, `0x30`, `RST=GPIO10`) with V1/V3 KEK gate pending | Bare `NXP SE050` (`0.4 mm` HX2QFN20) or `ATECC608B` | Retail availability and hand-solderability (STEMMA QT breakout), EAL6+ Shielded I²C (`0xE140`), Factory Cert (`0xE0E0`) Attestation, Monotonic Counters (`0xE120`), and native on-chip P-256/RSA-2048 signing slots (`0xE0F2`/`0xE0FC`). |
| **Minimal Headless Core Baseline** | `ESP32-S3-N16R8` (onboard `GPIO0` `BOOT` UP + LED) + `OPTIGA Trust M`, USB-C bus-powered (`main` / `thesis`); OLED/fingerprint/NFC moved to `v2` | Keeping exterior `0.92"` OLED, 4 tactile buttons, LiPo battery, `HLK-ZW111` fingerprint, and `TRF7970A` NFC on `main` | Eliminates display/power/deep-sleep/RF tuning risk on the core baseline while preserving physical Fresh-Edge UP and focusing depth on hardware root-of-trust, on-chip digital signing, attestation, audit logs, and security evaluation. |
| **No BLE Wireless Transport** | Air-gapped USB-C only (desktop + direct USB-C ↔ USB-C on Android / iPhone 15+) | Add LiPo battery + NimBLE BLE GATT for phones | Android and iOS discontinued CTAP-BLE; iOS Safari/Chrome lack Web Bluetooth; headless BLE pairing degrades to MITM-prone Just Works; NimBLE consumes ~70–100 KB internal SRAM and expands radio attack surface. |
| **On-Chip Digital Sign Route** | Wire `OPTIGA Trust M` (`0xE0F2`/`0xE0FC` + `0xE0E1`) to **PIV Slot `9C`** (CCID + WebUSB `#sign`) | Custom proprietary-only signing protocol or software-only signing | Combines standard OS/PKCS#11/OpenSC/Adobe compatibility with zero-install browser PDF (PAdES/CMS) signing + PKI CSR/CRL while keeping signing private keys 100% inside the EAL6+ chip. |
| **Curve25519 in ESP-IDF v6.1.1** | Retain standalone C RFC 8032 `Ed25519` & RFC 7748 `X25519` ([`../components/verikey_crypto/ed25519_standalone.c`](../components/verikey_crypto/ed25519_standalone.c)) alongside `TF-PSA-Crypto` | Rely solely on `mbedTLS 4.1.1` (`TF-PSA-Crypto`) | `TF-PSA-Crypto` in ESP-IDF `v6.1.1` and `OPTIGA Trust M` do not implement Twisted Edwards `Ed25519` signing required for FIDO2 `EdDSA (-8)` and OpenPGP `Ed25519`/`Curve25519`. |
| **Excluded `applets/admin`** | Compile out / stub `admin_process_apdu()` to return `0x6A82` (`SW_FILE_NOT_FOUND`) across CCID and WebUSB ([`../components/canokey_port/applet_hooks.c`](../components/canokey_port/applet_hooks.c)) | Expose upstream CanoKey vendor `applets/admin` (`F000000000`) | Upstream `applets/admin` allows single-PIN factory reset, raw flash export, and unauthenticated config mutation. VeriKey replaces it with physically gated CTAP2 `authenticatorReset` (`10s` boot window) and Ed25519-signed Dual-OTA. |
| **WebSerial Recovery Default** | Discrete 4-segment flashing (`0x0`, `0x10000`, `0x18000`, `0x20000`) skipping `0x11000–0x17FFF` (`nvs`/`nvs_keys`) and `0x420000` (`canokey_lfs`) | Flashing a single merged `0x0` image by default | A merged `0x0` image pads across `0x11000` and overwrites `nvs`/`canokey_lfs`, destroying all user credentials during firmware recovery. |
