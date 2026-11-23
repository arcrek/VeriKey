# System Architecture & Decision Ledger

## 1. System & Trust Boundaries

VeriKey separates untrusted host/browser inputs, real-time USB/RF protocol framing on `CPU0`, single-threaded cryptographic applet execution on `CPU1`, and encrypted non-volatile storage.

```mermaid
flowchart LR
    subgraph Host["Host OS & Chromium Browser"]
        OS["OS FIDO2 / PC-SC (gpg, ssh, pkcs11)"]
        SPA["Static M3 Web Manager (web/)"]
        ROM_FL["WebSerial Recovery (esptool-js)"]
    end

    subgraph ESP32S3["VeriKey ESP32-S3-N16R8 (CONFIG_SPIRAM=n)"]
        subgraph CPU0["CPU0 (PRO_CPU)"]
            USB["usb_task: TinyUSB Composite (0x20A0:0x42D4)"]
            ITF0["ITF 0: CTAPHID (EP 0x01/0x81)"]
            ITF1["ITF 1: CCID (EP 0x02/0x82/0x83)"]
            ITF2["ITF 2: WebUSB 0xFF (0 EPs, EP0 Control)"]
            USB --> ITF0 & ITF1 & ITF2
        end

        subgraph CPU1["CPU1 (APP_CPU)"]
            LEASE["Exclusive Transport Lease & Session Lock"]
            CORE["canokey-core (CTAP2 / OpenPGP / PIV / OATH)"]
            OTA["Signed Dual-OTA Engine (verikey_ota.c)"]
            HAL["verikey_crypto_hal (VKSE050 Envelope + RNG Mutex)"]
            LFS["16B-Aligned LittleFS + NVS AES-256-GCM Wrapper"]
        end

        subgraph Periph["Isolated Physical Buses"]
            UI["I2C_NUM_0 (GPIO8/9): 0.92in OLED + RTC Buttons"]
            SE["I2C_NUM_1 (GPIO41/42): Internal SE050 Bus (Phase 4)"]
        end
    end

    OS <--> ITF0 & ITF1
    SPA <--> ITF2
    ROM_FL -.->|"0x0 / 0x10000 / 0x18000 / 0x20000"| ESP32S3
    ITF0 & ITF1 & ITF2 --> LEASE
    LEASE --> CORE & OTA
    CORE <--> UI
    OTA <--> UI
    CORE --> HAL & LFS
    HAL -.-> SE
```

### Core & Bus Isolation Boundaries

- **CPU0 vs CPU1 Split ([`../main/main.c`](../main/main.c), [`../components/verikey_usb/`](../components/verikey_usb/)):** `CPU0` services TinyUSB interrupts and stages incoming CTAPHID, CCID, and WebUSB EP0 packets into atomic buffers. `CPU1` (`canokey_task`, 16 KB stack) executes all `canokey-core` applets, CBOR/APDU state machines, User Presence waits, and LittleFS/OTA flash writes so `canokey-core`'s single-threaded globals are never mutated concurrently.
- **Physical Bus Isolation ([`../main/board_pins.h`](../main/board_pins.h)):** Exterior `I2C_NUM_0` (`GPIO8/9` for the `0.92"` OLED) is physically and logically separated from internal `I2C_NUM_1` (`GPIO41/42` reserved for the Phase 4 `NXP SE050`), preventing exterior display cable shorts or probing from stalling or observing the secure element bus.
- **Storage Encryption & Partition Geometry ([`../partitions.csv`](../partitions.csv), [`../components/canokey_port/lfs_port.c`](../components/canokey_port/lfs_port.c)):** Partition table sits at `0x10000` (reserving headroom for a Secure Boot v2 bootloader), pre-allocates an encrypted `nvs_keys` (`0x17000`) partition, and mounts `canokey_lfs` (`0x420000`) with 16-byte block alignment (required for ESP32-S3 XTS-AES Flash Encryption alignment) plus an NVS-keyed `AES-256-GCM` record wrapper (`verikey_lfs_encrypt_record`) binding each file's record identifier as AAD.

## 2. Invariants and Variation Points

### A. Cryptographic Backend Seam (`verikey_crypto_hal`)

- **Executable Owner:** [`../components/verikey_crypto/include/verikey_crypto_hal.h`](../components/verikey_crypto/include/verikey_crypto_hal.h) and [`../components/canokey_port/applet_hooks.c`](../components/canokey_port/applet_hooks.c)
- **Cross-Variant Invariants:**
  1. Every persistent private-key slot can be represented by the 32-byte **`"VKSE050\0"` Key-Reference Envelope** (`8B` magic + `4B` big-endian object ID + `20B` `HMAC-SHA256` over `object_id || applet_id || slot_ctx`).
  2. For RSA keys (`rsa_key_t`), the 32-byte envelope resides in `rsa_key_t.p[0..31]` while `q, dp, dq, qinv` are zeroized and `nbits` + public exponent `e` remain intact.
  3. Hardware RNG access and `ADC1_CH4` (`VBAT_ADC`) sampling are always serialized via `sar_adc_rng_mutex` (`verikey_rng_lock_for_adc()`).
- **Variation Seam & Why It Sits Here:** `canokey-core` applets assume raw key structs in LittleFS. Placing the seam at `verikey_crypto_hal` and `applet_hooks.c` (`import`/`delete`/`wrap_ephemeral`/`oath_hmac`) allows Phases 1–3 to execute with `TF-PSA-Crypto` (`mbedTLS 4.1.1`) plus standalone C `Ed25519`/`X25519` ([`../components/verikey_crypto/verikey_crypto_psa.c`](../components/verikey_crypto/verikey_crypto_psa.c), [`../components/verikey_crypto/ed25519_standalone.c`](../components/verikey_crypto/ed25519_standalone.c)) and Phase 4 to cut over to `NXP SE050` in-chip storage + Option-B Hybrid `rk=false` AES-256 wrapping without changing LittleFS record formats or applet code.

### B. Hardware Bring-Up Profile Seam (`CONFIG_VERIKEY_HEADLESS_DEVKIT`)

- **Executable Owners:** [`../main/Kconfig.projbuild`](../main/Kconfig.projbuild), [`../main/board_pins.h`](../main/board_pins.h), [`../sdkconfig.defaults`](../sdkconfig.defaults), [`../sdkconfig.devkit`](../sdkconfig.devkit)
- **Cross-Variant Invariants:** Identical USB descriptors (`0x20A0:0x42D4`), CTAPHID/CCID/WebUSB protocols, 5-minute idle `applets_poweroff()`, and the fresh post-prompt debounced press-edge User Presence rule.
- **Variation Seam:** `CONFIG_VERIKEY_HEADLESS_DEVKIT=y` maps `BTN_OK` to onboard `GPIO0` (`BOOT`), stubs OLED calls to `UART0` logs, and treats `VBUS` as always present so firmware and WebUSB changes can be verified on a bare `ESP32-S3-N16R8` devkit before external peripherals are wired.

### C. Exclusive Transport Session Lease (`verikey_transport_t`)

- **Executable Owners:** [`../components/canokey_port/include/verikey_canokey_port.h`](../components/canokey_port/include/verikey_canokey_port.h) and [`../components/canokey_port/device_port.c`](../components/canokey_port/device_port.c)
- **Cross-Variant Invariants:** Only one transport (`USB_CTAPHID`, `USB_CCID`, `USB_WEBUSB`, or planned `NFC`) may hold the active session lease at a time; competing transports receive busy responses (`CCID_BUSY`, CTAPHID busy, or WebUSB `STAT_BUSY 0x01`), preventing cross-transport APDU interleaving or PIN-state bleed.

### D. WebUSB Interface 2 (`0xFF`) Protocol & Applet Allowlist Seam

- **Executable Owners:** [`../components/verikey_usb/include/verikey_usb.h`](../components/verikey_usb/include/verikey_usb.h), [`../components/verikey_usb/usb_webusb_driver.c`](../components/verikey_usb/usb_webusb_driver.c), [`../web/src/usb/webusb-transport.ts`](../web/src/usb/webusb-transport.ts)
- **Cross-Variant Invariants:** Interface 2 uses 0 dedicated endpoints (EP0 vendor control transfers `wIndex = 2` with `<= 2048 B` payload chunks), requires physical `SESSION_UNLOCK` (`0x03`) before any management command, never exposes CTAP2 `MakeCredential`/`GetAssertion`, and always rejects `applets/admin` (`0x6A82`).
- **Variation Seam:** `usb_webusb_driver.c` gates raw ISO 7816-4 APDUs via an explicit AID allowlist table (currently `{ OATH_AID }`) while keeping upstream `ENABLE_IFACE_WEBUSB=0`. A committed v2 extension widens only that allowlist (and adds browser protocol clients) for OpenPGP and PIV management without altering USB descriptors or WinUSB bindings.

## 3. Architectural Decision Ledger

| Decision | Chosen Approach | Rejected Alternatives | Why / Trade-Off Accepted |
|---|---|---|---|
| **External PSRAM on `ESP32-S3-N16R8`** | Permanently disabled (`CONFIG_SPIRAM=n` in [`../sdkconfig.defaults`](../sdkconfig.defaults)) | Enable 8 MB Octal PSRAM for heap expansion | Prevents `malloc` from placing decrypted keys or PIN tokens onto external `GPIO33–37` package pins vulnerable to physical probing. `512 KB` internal SRAM is sufficient. |
| **USB `VID:PID` & Composite Layout** | Default `0x20A0:0x42D4` (`bcdUSB 0x0210`, `bcdDevice 0x0101`) with ITF 0 CTAPHID, ITF 1 CCID, ITF 2 EP0-only WebUSB (`0xFF`) + MS OS 2.0 WinUSB | Custom Espressif `0x303A` VID:PID or bulk-endpoint WebUSB interface | `0x20A0:0x42D4` matches pre-installed Linux `libccid_Info.plist` for zero-setup `gpg`/`ssh`. Zero-endpoint EP0 WebUSB stays within ESP32-S3's 5-IN-EP DWC2 hardware limit (`4 IN / 3 OUT` total). |
| **Curve25519 in ESP-IDF v6.1.1** | Retain standalone C RFC 8032 `Ed25519` & RFC 7748 `X25519` ([`../components/verikey_crypto/ed25519_standalone.c`](../components/verikey_crypto/ed25519_standalone.c)) alongside `TF-PSA-Crypto` | Rely solely on `mbedTLS 4.1.1` (`TF-PSA-Crypto`) | `TF-PSA-Crypto` in ESP-IDF `v6.1.1` does not implement Twisted Edwards `Ed25519` signing required for FIDO2 `EdDSA (-8)` and OpenPGP `Ed25519`/`Curve25519`. |
| **On-Device Cold-Boot PIN** | Omitted; use physical User Presence (`BTN_OK` / `GPIO0`, Phase 2 `HLK-ZW111` fingerprint) + host protocol PINs (`ClientPIN`, `PW1`/`PW3`, `PIV PIN`) | 6–8 tap 4-button chord PIN on the `0.92"` OLED at boot | Eliminates tedious button-typing on wake-up while preserving retry-counted cryptographic PIN enforcement inside `canokey-core` (and Phase 4 `SE050` `UserID` objects). |
| **Excluded `applets/admin`** | Compile out / stub `admin_process_apdu()` to return `0x6A82` (`SW_FILE_NOT_FOUND`) across CCID and WebUSB ([`../components/canokey_port/applet_hooks.c`](../components/canokey_port/applet_hooks.c)) | Expose upstream CanoKey vendor `applets/admin` (`F000000000`) | Upstream `applets/admin` allows single-PIN factory reset, raw flash export, and unauthenticated config mutation. VeriKey replaces it with physically gated CTAP2 `authenticatorReset` (`10s` boot window + hold confirm) and Ed25519-signed Dual-OTA. |
| **Phase 4 FIDO2 Key Storage Strategy** | Option B Hybrid: `rk=true` Passkeys, OpenPGP, PIV, and OATH live 100% inside `NXP SE050`; `rk=false` legacy U2F keys are AES-256-wrapped by an `SE050` master key | Option A Strict: store 100% of `rk=false` keys as persistent `SE050` NVM objects | Prevents `SE050`'s `~50 KB` NVM (`0x6A84` `SW_FILE_FULL`) from being exhausted after ~60 legacy U2F registrations while keeping unwrapped `rk=false` scalars in `DRAM` for `< 5 ms` with immediate zeroization. |
| **WebSerial Recovery Default** | Discrete 4-segment flashing (`0x0`, `0x10000`, `0x18000`, `0x20000`) skipping `0x11000–0x17FFF` (`nvs`/`nvs_keys`) and `0x420000` (`canokey_lfs`) | Flashing a single merged `0x0` image by default | A merged `0x0` image pads across `0x11000` and overwrites `nvs`/`canokey_lfs`, destroying all user credentials during firmware recovery. |
