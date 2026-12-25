# Getting Started with VeriKey

VeriKey is an open-source **Unified Multi-MCU Hardware Security Key** powered by `canokey-core` behind a pure-C hardware abstraction layer (`firmware/core/`), paired with a zero-install [VeriKey Web Manager](https://verikey.datnd.io.vn/).

## Supported Silicon & Modular Hardware

VeriKey runs one shared protocol and cryptographic core across two silicon families:

- **`STM32U585` (`WeAct STM32U585CIU6`, `Zephyr RTOS` + `TF-M` + `MCUboot` — Planned Flagship Hardware RoT):** Native Arm TrustZone Hardware Root-of-Trust (`TF-M PROFILE_MEDIUM` HUK/SAES, ITS, P-256, TRNG), `2 MB` internal dual-bank flash, `784 KB` SRAM, and `usbd` composite USB.
- **`ESP32-S3-N16R8` (`ESP-IDF v6.1.1` — Shipped Baseline):** Native TinyUSB composite device with external Octal PSRAM permanently disabled (`CONFIG_SPIRAM=n`), `nvs` / `canokey_lfs` encrypted storage, and an optional `OPTIGA Trust M` (`I2C_NUM_1`) Secure Element seam. *(TrustZone/HUK hardware isolation does not exist on `ESP32-S3` or `TZEN=0` WebDFU builds.)*

Across both targets, optional hardware modules are boot-probed with graceful fallback while **physical `BTN_OK` User Presence is unconditionally mandatory** (including headless builds):

- **Hybrid Optional Modules:** `0.92"` monochrome `128×32` OLED (`SSD1306/SH1106` on an isolated exterior I²C bus), OLED-coupled navigation buttons (`BTN_UP`/`BTN_DOWN`/`BTN_BACK`), **`NXP PN7160`** (`PN7160A1HN` I²C NCI 2.0 `13.56 MHz` NFC, planned), and `ESP32-S3`-only `OPTIGA Trust M`.

### USB Composite Interfaces

VeriKey exposes a 3-interface USB Composite device (`VID:PID 0x20A0:0x42D4`, `bcdUSB 0x0210`, `bcdDevice 0x0101`):

- **Interface 0 (`CTAPHID`)** — FIDO2 / WebAuthn passkeys and U2F authentication
- **Interface 1 (`CCID`)** — OpenPGP v3.4, PIV, and OATH smart-card applets
- **Interface 2 (`WebUSB 0xFF`)** — Zero-endpoint EP0 control interface used by the [VeriKey Web Manager](https://verikey.datnd.io.vn/) for passkey listing, 2FA management, PIN setup, capability discovery (`OTA_INFO 0x30` v2), and signed Dual-OTA v2 firmware updates

## Supported Browsers

The VeriKey Web Manager runs entirely in your browser with **zero backend** and **zero desktop software installation**.

| Feature | Chromium (Chrome, Edge, Brave) | Non-Chromium (Firefox, Safari) |
|---|---|---|
| FIDO2 / WebAuthn sign-in on websites | Supported (OS CTAPHID) | Supported (OS CTAPHID) |
| Web Manager (Passkeys, 2FA, PIN, Dual-OTA v2) | Supported via **WebUSB** | Not supported (no WebUSB API) |
| `ESP32-S3` Firmware Recovery Flasher | Supported via **WebSerial** | Not supported (no WebSerial API) |
| `STM32U585` Quick-Start / Recovery Flasher (`TZEN=0`) | Supported via **WebDFU** | Not supported (no WebDFU API) |
| Browse Documentation & Download Firmware Releases | Supported | Supported |

::: tip Non-Chromium Browsers
Even without WebUSB, WebSerial, or WebDFU, you can still use VeriKey as a normal FIDO2 security key in Firefox and Safari, read this documentation, and download firmware `.bin` / `.hex` / `.sig` releases from GitHub.
:::

## Connecting via WebUSB

1. Plug VeriKey into your computer using a **USB-C data cable** (`GPIO19/20` native USB OTG on `ESP32-S3`, or USB-C OTG FS on `STM32U585`).
2. Open the [VeriKey Web Manager](https://verikey.datnd.io.vn/) in **Chrome**, **Edge**, or **Brave**.
3. Click **Connect VeriKey** and select **VeriKey** (`0x20A0:0x42D4`) in the browser's USB device picker.

### Operating System Notes

- **Windows:** Firmware with `bcdDevice 0x0101` advertises a WebUSB BOS + Microsoft OS 2.0 WinUSB descriptor scoped to Interface 2, so Windows binds WinUSB automatically with **no Zadig steps**.
- **Linux:** You need a one-time `udev` rule (`/etc/udev/rules.d/69-verikey.rules`) so Chromium can open the USB device without root. See [Linux udev Permissions](/guide/troubleshooting#linux-udev-permissions).
- **macOS:** Works out of the box in Chromium browsers. If `BUSY` appears, close competing smart-card tools (see [Troubleshooting](/guide/troubleshooting)).

## Unlocking a Management Session (Fresh-Edge `BTN_OK`)

For security, connecting over WebUSB does **not** automatically allow management commands. VeriKey enforces a physical **Session Unlock** (`0x03`) using **Fresh-Edge User Presence**:

1. After selecting your device, the Web Manager requests `SESSION_UNLOCK`.
2. Any button held down *before* the prompt opens is ignored. Release first, then press and release the physical **`BTN_OK`** button cleanly:
   - **`ESP32-S3` `full-hardware` profile:** `BTN_OK` (`GPIO1`)
   - **`ESP32-S3` `headless-devkit` profile:** Onboard `BOOT` button (`GPIO0`)
   - **`STM32U585` (`WeAct STM32U585CIU6`):** Dedicated `BTN_OK` (or onboard `KEY` button in headless builds)
3. Once confirmed, the management session unlocks and grants exclusive access to the Web Manager.

### Auto-Lock & Exclusive Transport Lease

- **Auto-lock:** The management session automatically locks when you **unplug** VeriKey or after **5 minutes of inactivity**.
- **Exclusive transport lease:** Only one transport (`CTAPHID`, `CCID`, `WebUSB`, or `PN7160` NFC when enabled) can hold an active session at a time, preventing cross-transport APDU interleaving or PIN-state bleed. If another app (such as `pcscd` or Yubico Authenticator) is actively using CCID, WebUSB will report `BUSY`.

## Next Steps

- [Manage Passkeys, 2FA & PIN](/guide/passkeys-oath-pin)
- [Update or Recover Firmware](/guide/firmware-and-recovery)
- [Build Your Own VeriKey (DIY Hardware)](/diy/bom-and-wiring)
