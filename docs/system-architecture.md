# System Architecture & Decision Ledger

## 1. Unified Multi-MCU Architecture & Trust Boundaries

VeriKey isolates untrusted host/browser/NFC inputs, USB protocol framing, single-threaded cryptographic applet execution (`canokey-core`), hybrid optional hardware modules, and platform-specific hardware Root-of-Trust behind a pure-C HAL (`firmware/core/include/`).

```mermaid
flowchart TB
    subgraph Host["Host OS, Mobile & Browser (Zero-Backend)"]
        OS["OS FIDO2 / PC-SC (OpenSC, PKCS#11, gpg, ssh)"]
        SPA["Capability-Aware Web Manager (Passkeys, 2FA, OTA v2, WebSerial & WebDFU)"]
    end

    subgraph Core["firmware/core/ (Pure C, vk_err_t, Zero SDK Includes)"]
        USB_PROTO["USB Protocol Core (CTAPHID / CCID / EP0 WebUSB 0x00..0x35 / 76B OTA_INFO v2 / Domain-Sep OTA)"]
        LEASE["Symmetric Transport Lease & Lock-Free Unmount Handoff"]
        CANO["canokey-core Glue (CTAP2 / OpenPGP / PIV / OATH; admin excluded 0x6A82)"]
        CRYPTO_CORE["Standalone Ed25519 Sign+Verify & VKSE050 Key-Reference Envelope"]
        UI_SM["UI/UP State Machine (Mandatory Fresh-Edge BTN_OK + Atomic Capability Registry)"]
        HAL_HDR["6 Pure-C HAL Contracts (vk_err, vk_config, platform, storage, crypto, ota, bus)"]
    end

    subgraph Mods["firmware/modules/ (Hybrid Compile-Time + Boot-Probe Fallback)"]
        OLED["oled_ssd1306 (0.92\" I2C, NACK fallback)"]
        BTNS["input_buttons (BTN_OK mandatory; Nav gated on OLED)"]
        NFC["nfc_pn7160 (NXP PN7160A1HN I2C NCI 2.0: HCE / Reader / Tag)"]
        TRUSTM["[Optional ESP32-S3 Seam] se_trustm (OPTIGA Trust M I2C_NUM_1)"]
    end

    subgraph Ports["Native Best-Fit SDK Ports"]
        ESP["firmware/ports/esp32s3/ (ESP-IDF v6.1.1 + TinyUSB)\nCPU0 USB / CPU1 Core • PSA-SW + NVS • esp_ota_ops • 16B LittleFS\n(Currently in main/ + components/ until Phase 2 migration)"]
        STM["firmware/ports/stm32u585/ (Zephyr RTOS + TF-M + MCUboot)*\nWeAct STM32U585CIU6 • usbd Composite • TF-M PROFILE_MEDIUM (HUK/ITS/P-256)\n+ Compact NS mbedTLS (RSA/SECP256K1) • 2 MB Internal Dual-Bank Flash"]
    end

    OS <-->|"USB 0x20A0:0x42D4 (ITF 0/1)"| USB_PROTO
    SPA <-->|"EP0 WebUSB ITF 2 (0xFF) + 76B OTA_INFO v2"| USB_PROTO
    USB_PROTO --> LEASE --> CANO
    CANO --> CRYPTO_CORE & UI_SM & HAL_HDR
    NFC --> LEASE
    OLED & BTNS & NFC & TRUSTM --> HAL_HDR
    HAL_HDR --> ESP & STM
```

> `*` **Shipped vs Planned Status:** The pure-C HAL contracts (`firmware/core/include/`) and `ESP32-S3` firmware (`main/`, `components/`, `test_app/`) + Web Manager v1 (`web/`) are currently in tree. Core extraction (`firmware/core/`, `firmware/ports/esp32s3/`), `STM32U585` (`Zephyr + TF-M + MCUboot`), `NXP PN7160` NFC, `OTA_INFO` v2 runtime, and optional `OPTIGA Trust M` cutover are planned in [`../plans/261225-0649-verikey-unified-multi-mcu-firmware/plan.md`](../plans/261225-0649-verikey-unified-multi-mcu-firmware/plan.md) and [`../plans/261206-0705-verikey-thesis-trustm-digital-sign/plan.md`](../plans/261206-0705-verikey-thesis-trustm-digital-sign/plan.md).

### Platform Isolation Boundaries

- **`ESP32-S3-N16R8` (`ESP-IDF v6.1.1`):**
  - **CPU0 vs CPU1 Split:** `CPU0` services TinyUSB interrupts and stages incoming CTAPHID, CCID, and WebUSB EP0 packets into atomic/lock-free buffers; `CPU1` (`canokey_task`, 16 KB stack) runs all `canokey-core` applets, CBOR/APDU state machines, UP waits, and LittleFS/OTA writes.
  - **Storage & Flash Encryption Alignment ([`../partitions.csv`](../partitions.csv), [`../components/canokey_port/lfs_port.c`](../components/canokey_port/lfs_port.c)):** Partition table at `0x10000` reserves `RSA-3072` Secure Boot v2 headroom, pre-allocates `nvs_keys` (`0x17000`), and mounts `canokey_lfs` (`0x420000`) with 16-byte block alignment plus `AES-256-GCM` record encryption.
  - **Optional `OPTIGA Trust M` Bus (`I2C_NUM_1`):** Dedicated internal `I2C_NUM_1` (`GPIO41/42`, `0x30`, `TRUSTM_RST` `GPIO10`) protected by Shielded Connection (`0xE140`), physically isolated from exterior `I2C_NUM_0` (`GPIO8/9`) OLED.
- **`STM32U585` (`WeAct STM32U585CIU6`, `Zephyr RTOS` + `TF-M` + `MCUboot` — Planned):**
  - **TrustZone Secure / Non-Secure Split:** Pure 2 MB internal dual-bank flash with contiguous Bank 1 Secure (`BL2 + ITS/PS/OTP + TF-M S Slot 0` under single `SECWM1`) + `NS Slot 0` + Bank 2 Secondary + `canokey_lfs` (plus independent pre-mount KV/platform-config storage — never backed by `canokey_lfs`).
  - **Crypto Boundary:** `TF-M PROFILE_MEDIUM` owns HUK/SAES, ITS, P-256, AES-GCM/CBC, HMAC, SHA-2, and NIST TRNG (keys never exported to NS RAM). Compact NS mbedTLS executes raw unpadded CRT RSA (`rsa_private()`) and `SECP256K1`/`384R1`/`521R1`, with private keys encrypted at rest via TF-M managed AEAD (`vk_crypto_lfs_{encrypt,decrypt}()`) and zeroized via `vk_zeroize()` immediately after use.
  - **Bus Isolation:** `PN7160A1HN` NFC (`0x28`, NCI 2.0) runs on a dedicated I²C bus (`i2c2`) isolated from the exterior `0.92"` OLED I²C bus (`i2c1`).

## 2. Invariants and Variation Points

### A. Pure-C Crypto HAL & Key-Reference Envelope (`vk_hal_crypto.h`)

- **Executable Owners:** [`../firmware/core/include/vk_hal_crypto.h`](../firmware/core/include/vk_hal_crypto.h), [`../components/verikey_crypto/include/verikey_crypto_hal.h`](../components/verikey_crypto/include/verikey_crypto_hal.h), and [`../components/canokey_port/applet_hooks.c`](../components/canokey_port/applet_hooks.c)
- **Cross-Variant Invariants:**
  1. Every persistent hardware-referenced private key uses the 32-byte **`"VKSE050\0"` Key-Reference Envelope** (`8B` magic + `4B` big-endian object ID + `20B` `HMAC-SHA256` over `object_id || applet_id || slot_ctx`). For RSA (`rsa_key_t`), the envelope lives in `rsa_key_t.p[0..31]` with `q, dp, dq, qinv` zeroized.
  2. Managed LittleFS record encryption (`vk_crypto_lfs_{encrypt,decrypt}()`) executes inside the crypto HAL using a persistent HAL-owned key handle; raw master key bytes are never exported into `firmware/core/` or Non-Secure RAM.
  3. Hardware RNG access and SAR ADC sampling on `ESP32-S3` are serialized via `sar_adc_rng_mutex`. Transient unwrapped scalars are cleared immediately via `vk_zeroize()`.

### B. Hybrid Optional Modules & Compile-Time Guards (`vk_config.h`)

- **Executable Owners:** [`../firmware/core/include/vk_config.h`](../firmware/core/include/vk_config.h), [`../main/Kconfig.projbuild`](../main/Kconfig.projbuild), and [`../main/board_pins.h`](../main/board_pins.h)
- **Cross-Variant Invariants:**
  1. `BTN_OK` (Fresh-Edge UP) is unconditionally mandatory on every MCU and preset.
  2. `VK_CFG_NAV_BUTTONS=1` requires `VK_CFG_OLED=1` (compile-time `#error` otherwise).
  3. `VK_CFG_SE_TRUSTM=1` is valid only when `VK_TARGET_MCU == VK_MCU_ESP32S3` (compile-time `#error` on `STM32U585`).
  4. Default release presets compile in optional modules and probe hardware at boot; missing peripherals (e.g., OLED or PN7160 NACK) atomically clear their `detected_features` bit and degrade gracefully without blocking USB/crypto.

### C. Symmetric Transport Lease & Fresh-Edge UP

- **Executable Owners:** [`../components/canokey_port/include/verikey_canokey_port.h`](../components/canokey_port/include/verikey_canokey_port.h) and [`../components/canokey_port/device_port.c`](../components/canokey_port/device_port.c)
- **Cross-Variant Invariants:** Only one transport (`USB_CTAPHID`, `USB_CCID`, `USB_WEBUSB`, or `NFC`) may hold the active session lease at a time; handoff clears previous applet security state (`applets_poweroff()`). Physical Fresh-Edge `BTN_OK` UP is enforced across USB and NFC (including overriding `canokey-core`'s default NFC UP bypass when `ENABLE_NFC=1`).

### D. WebUSB Interface 2 (`0xFF`) & `OTA_INFO (0x30)` v2 Contract

- **Executable Owners:** [`../firmware/core/include/vk_hal_ota.h`](../firmware/core/include/vk_hal_ota.h), [`../components/verikey_usb/include/verikey_usb.h`](../components/verikey_usb/include/verikey_usb.h), and [`../web/src/usb/webusb-transport.ts`](../web/src/usb/webusb-transport.ts)
- **Cross-Variant Invariants:**
  - Interface 2 uses 0 dedicated endpoints (EP0 vendor control transfers `wIndex = 2`, `<= 2048 B` payload chunks), requires physical `SESSION_UNLOCK` (`0x03`), rejects CTAP2 `MakeCredential`/`GetAssertion`, and always rejects `applets/admin` (`0x6A82`).
  - `OTA_INFO (0x30)` v2 extends the 40-byte v1 layout to **76 bytes** (`ext_version=0x02`, `mcu_id`, `ota_format`, `compiled_features`, `detected_features`, `board_preset[24]`) while keeping bytes `0..39` byte-identical to v1.
  - Domain-separated Ed25519 signatures over `SHA256("VeriKey-OTA-v2" || mcu_id || ota_format || board_preset[24] || SHA256(bin))` are verified on-device at `OTA_BEGIN` before touching flash or prompting UP; unsigned OTA is rejected (`0x69`) unless explicitly compiled with `VK_CFG_ALLOW_UNSIGNED_OTA == 1`.

## 3. Architectural Decision Ledger

| Decision | Chosen Approach | Rejected Alternatives | Why / Trade-Off Accepted |
|---|---|---|---|
| **Single Unified `main` Branch** | Pure-C `firmware/core/` + hybrid `firmware/modules/` + native `firmware/ports/{esp32s3,stm32u585}/` on `main` | Maintaining diverging `main`, `thesis`, and `v2` branches | Prevents protocol, WebUSB, OTA, and Web Manager drift across MCUs while preserving zero-regression `ESP32-S3` support and the optional `OPTIGA Trust M` seam. |
| **Native Best-Fit SDKs Per MCU** | `ESP-IDF v6.1.1` (TinyUSB) on `ESP32-S3`; `Zephyr RTOS` (`usbd` + `TF-M` + `MCUboot BL2`) on `STM32U585` | Forcing Zephyr onto `ESP32-S3` or hand-integrating raw STM32CubeHAL + TF-M + TinyUSB | Uses each silicon's strongest production stack (`ESP-IDF` on ESP32-S3; upstream `TF-M` + `MCUboot` + `usbd` on `STM32U585`) while keeping all security/protocol logic SDK-agnostic in `firmware/core/`. |
| **`STM32U585` Native RoT & Crypto Split** | `TF-M PROFILE_MEDIUM` (HUK/ITS/P-256/AES/HMAC/TRNG) + compact NS mbedTLS (raw CRT RSA + `SECP256K1`/`384R1`/`521R1`, TF-M wrapped at rest, zeroized immediately) | Custom TF-M Secure Partition for raw CRT RSA, or adding an external SE chip to `STM32U585` | Avoids multi-week custom Secure Partition complexity while keeping HUK/ITS/P-256/AES/TRNG strictly in Secure World and encrypting all stored keys at rest. |
| **Optional `OPTIGA Trust M` Seam (`ESP32-S3` Only)** | Keep `vk_hal_crypto.h` + `VK_FEAT_OPTIGA_TRUSTM` seam for `SLS32AIA010ML` on `ESP32-S3` `I2C_NUM_1` (`GPIO41/42`, `RST=GPIO10`) | Hard-deleting Trust M support or enabling it on `STM32U585` | Preserves the `ESP32-S3` on-chip digital-sign/attestation path without burdening `STM32U585` (which has native TrustZone/HUK/PKA). |
| **Optional NFC Controller (`NXP PN7160`)** | **`NXP PN7160A1HN`** (I²C `0x28` on dedicated bus, NCI 2.0, modular transport allowing `PN7160B1HN` SPI) | `TI TRF7970A` (manual FIFO/FDT), `ST25R3916B` (RFAL tuning), or `FM11NT082C` (no Reader mode) | On-chip Cortex-M0 NCI 2.0 firmware handles ISO 14443-3/4, FDT timing, chaining, and `S(WTX)` reliably for HCE + Reader + Tag modes. Trade-off: active USB/LiPo power required (no passive RF harvesting). |
| **No Biometrics (`HLK-ZW111` Dropped)** | Physical Fresh-Edge `BTN_OK` UP + retry-counted host protocol PINs | `HLK-ZW111` UART fingerprint sensor + load switch | Eliminates unencrypted UART wire-tap risk, standby power gating, and enclosure cutout complexity across all builds. |
| **External PSRAM (`ESP32-S3`)** | Permanently disabled (`CONFIG_SPIRAM=n`) on `ESP32-S3`; eliminated natively on `STM32U585` (`784 KB` internal SRAM) | Enable 8 MB Octal PSRAM for heap expansion | Prevents `malloc` from placing decrypted keys or PIN tokens onto external `GPIO33–37` package pins. |
| **USB `VID:PID` & Composite Layout** | Default `0x20A0:0x42D4` (`bcdUSB 0x0210`, `bcdDevice 0x0101`), ITF 0 CTAPHID, ITF 1 CCID, ITF 2 EP0-only WebUSB (`0xFF`) + MS OS 2.0 WinUSB | Custom vendor VID:PID or bulk-endpoint WebUSB | Zero-setup Linux `libccid_Info.plist` compatibility and stays within `ESP32-S3`'s 5-IN-EP DWC2 hardware budget. |
| **Standalone Curve25519** | Single consolidated C RFC 8032 `Ed25519` (sign + verify) & RFC 7748 `X25519` in `firmware/core/crypto/` | Relying solely on `TF-PSA-Crypto` / STM32 PKA, or duplicating Ed25519 verify in OTA | Neither `TF-PSA-Crypto` nor STM32 PKA exposes Twisted Edwards `Ed25519`; consolidating removes duplicate field math between core and OTA. |
| **Excluded `applets/admin`** | Compile out / stub `admin_process_apdu()` to return `0x6A82` across all transports | Expose upstream CanoKey vendor `applets/admin` (`F000000000`) | Upstream `applets/admin` allows single-PIN factory reset and raw flash export; replaced by physically gated CTAP2 `authenticatorReset` and signed Dual-OTA. |
| **Verified Dual-Target Browser Recovery** | `ESP32-S3`: discrete 4-segment WebSerial (`esptool-js`) preserving `nvs`/`canokey_lfs`; `STM32U585`: signed `TZEN=0` WebDFU Quick-Start/Recovery (explicitly badged Non-TrustZone) + SWD `.hex` TF-M provisioning | Unverified raw flashing or dropping zero-ST-Link WebDFU for `STM32U585` | Verifies SHA-256 + Ed25519 signatures before flashing and enables zero-ST-Link WebDFU onboarding on fresh `TZEN=0` boards without hiding TrustZone security differences. |
