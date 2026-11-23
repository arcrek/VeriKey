# Project Overview & Product Design Requirements (PDR)

## Product Intent

**VeriKey** is a rechargeable, standalone `ESP32-S3-N16R8` hardware security key and companion zero-install Material 3 Web Manager (`web/`). It adapts `canokey-core` applets (**FIDO2 CTAP2**, **OpenPGP v3.4**, **PIV**, and **OATH 2FA**) behind a hardware-isolated cryptographic abstraction (`verikey_crypto_hal`) and an EP0-only WebUSB management channel (`Interface 2`, class `0xFF`).

The project solves three practical constraints of commodity open-source tokens:

1. **Zero-Setup Cross-Platform Interoperability:** Enumerates by default as `0x20A0:0x42D4` (`bcdUSB 0x0210`, `bcdDevice 0x0101`) with a USB Composite layout (Interface 0 CTAPHID, Interface 1 CCID, Interface 2 EP0 WebUSB + Microsoft OS 2.0 WinUSB) so Linux `pcscd`/`libccid`, macOS, Windows, and Chromium browsers connect without custom kernel drivers or Zadig.
2. **Progressive Hardware Hardening Without Data Wipe:** Isolates key storage behind the 32-byte `"VKSE050\0"` Key-Reference Envelope ([`../components/verikey_crypto/include/verikey_crypto_hal.h`](../components/verikey_crypto/include/verikey_crypto_hal.h)) and a dedicated `canokey_lfs` partition ([`../partitions.csv`](../partitions.csv)), enabling development on a bare `ESP32-S3-N16R8` devkit (`CONFIG_VERIKEY_HEADLESS_DEVKIT`) before cutting over to external peripherals (`0.92"` OLED, `HLK-ZW111` fingerprint sensor, `TI TRF7970A` NFC, and `NXP EdgeLock SE050`).
3. **Zero-Backend Browser Management & Safe Recovery:** Provides a static, strict-CSP React 19 + Material 3 portal ([`../web/`](../web/)) that manages Passkeys, OATH 2FA codes, PINs, Ed25519-signed WebUSB Dual-OTA updates, and NVS-preserving discrete WebSerial recovery directly from the browser.

## Explicit Non-Goals

- **No Formal FIPS 140-3 CMVP Certification Claim:** VeriKey applies FIPS 140-3-informed physical/logical boundaries (bus isolation, zeroization on shutdown, power-on self-tests, hardware key isolation in Phase 4) without claiming formal government validation.
- **No On-Device 4-Button Cold-Boot PIN:** Intentionally omitted to eliminate wake-up button-sequence friction. Authentication relies on physical User Presence (`BTN_OK` / `GPIO0`, upgraded to `HLK-ZW111` biometric touch in Phase 2) paired with host-entered protocol PINs (`FIDO2 ClientPIN`, `OpenPGP PW1/PW3`, `PIV PIN`, `OATH Password`) enforced by retry counters.
- **No Raw CTAP2 Signing or Admin Applet Over WebUSB:** WebUSB Interface 2 rejects `MakeCredential` (`0x01`) and `GetAssertion` (`0x02`) to preserve browser WebAuthn origin binding, and `applets/admin` is excluded across all transports (`0x6A82` `SW_FILE_NOT_FOUND`).
- **No Backend Server, Cloud Sync, or Telemetry:** The Web Manager is a 100% static bundle enforcing `default-src 'self'; connect-src 'self'; object-src 'none'` ([`../web/index.html`](../web/index.html)).
- **No 125 kHz LF or MIFARE Classic Crypto-1 Emulation:** Planned Phase 3 NFC hardware (`TI TRF7970A`) targets `13.56 MHz` `ISO14443-3A` (4B/7B UID) and `ISO-DEP` (`ISO14443-4`) only.
- **No Automatic eFuse Burning in Build/Test Scripts:** One-way ESP32-S3 eFuse hardening (Secure Boot v2, Flash Encryption, ROM Secure Download Mode) requires explicit operator confirmation during Phase 4 provisioning.

## Domain Terminology

| Term | Meaning in VeriKey | Executable Owner |
|---|---|---|
| **`"VKSE050\0"` Envelope** | 32-byte authenticated key reference (`8B` magic + `4B` big-endian object ID + `20B` truncated `HMAC-SHA256` bound to applet and slot/RP context). For RSA, stored in `rsa_key_t.p[0..31]` with `q, dp, dq, qinv` zeroized. | [`../components/verikey_crypto/include/verikey_crypto_hal.h`](../components/verikey_crypto/include/verikey_crypto_hal.h) |
| **Exclusive Transport Lease** | Full-session arbitration lock ensuring only one transport (`USB_CTAPHID`, `USB_CCID`, `USB_WEBUSB`, or `NFC`) drives `canokey-core` on `CPU1` at a time. | [`../components/canokey_port/include/verikey_canokey_port.h`](../components/canokey_port/include/verikey_canokey_port.h) |
| **`SESSION_UNLOCK` (`0x03`)** | Physical User Presence gate required on WebUSB Interface 2 before any CTAP2 management command or OATH APDU is accepted; auto-locks on USB detach or 5-minute idle timeout. | [`../components/verikey_usb/usb_webusb_driver.c`](../components/verikey_usb/usb_webusb_driver.c) |
| **Fresh-Edge User Presence (UP)** | Security rule requiring a new debounced button release-to-press transition (`30–50 ms`) *after* a prompt opens; pre-held buttons never auto-confirm. | [`../components/verikey_ui/input_buttons.c`](../components/verikey_ui/input_buttons.c) |
| **NVS-Preserving Discrete Recovery** | WebSerial ROM bootloader flashing mode that writes `0x0`, `0x10000`, `0x18000`, and `0x20000` while skipping `0x11000–0x17FFF` (`nvs`/`nvs_keys`) and `0x420000` (`canokey_lfs`). | [`../web/src/flasher/webserial-flasher.ts`](../web/src/flasher/webserial-flasher.ts) |
| **Headless Devkit Profile** | Reversible build overlay (`CONFIG_VERIKEY_HEADLESS_DEVKIT=y`) mapping `BTN_OK` to onboard `GPIO0` (`BOOT`) and stubbing OLED output to `UART0` for bare `ESP32-S3-N16R8` validation. | [`../sdkconfig.devkit`](../sdkconfig.devkit), [`../main/Kconfig.projbuild`](../main/Kconfig.projbuild) |

## Hardware & Security Constraints

- **Target Silicon & Memory Policy:** `ESP32-S3-N16R8` (`16 MB` QIO Flash at `80 MHz`). Octal PSRAM is **permanently disabled** (`CONFIG_SPIRAM=n` in [`../sdkconfig.defaults`](../sdkconfig.defaults)) so cryptographic material never spills onto external PSRAM package pins (`GPIO33–37`).
- **Compile-Time GPIO & Bus Isolation:** [`../main/board_pins.h`](../main/board_pins.h) enforces `_Static_assert` guards forbidding strapping pins (`GPIO0, 3, 45, 46`, with `GPIO0` relaxed as input-only `BTN_OK` strictly under `CONFIG_VERIKEY_HEADLESS_DEVKIT=y`), native USB PHY pins (`GPIO19, 20`), SPI flash/PSRAM pins (`GPIO26–37`), and isolating the exterior `0.92"` OLED (`I2C_NUM_0`, `GPIO8/9`) from the internal `NXP SE050` bus (`I2C_NUM_1`, `GPIO41/42`).
- **DWC2 Endpoint Budget:** ESP32-S3 USB OTG supports at most 5 active IN endpoints (`EP0` + 4 function IN endpoints). CTAPHID (`0x81`) and CCID (`0x82`, `0x83`) consume 3 function IN endpoints; therefore WebUSB Interface 2 (`0xFF`) must operate with **0 dedicated endpoints** (EP0 vendor control transfers only), and TinyUSB CDC/MSC/MTP/MIDI remain disabled ([`../sdkconfig.defaults`](../sdkconfig.defaults)).
- **No Coredump Leak:** `CONFIG_ESP_COREDUMP_ENABLE_TO_NONE=y` prevents panic stack/DRAM dumps containing active session keys from being written to flash.
