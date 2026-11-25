# Getting Started with VeriKey

VeriKey is an open-source **ESP32-S3-N16R8** hardware security key powered by `canokey-core`. It exposes a 3-interface USB Composite device (`VID:PID 0x20A0:0x42D4`, `bcdUSB 0x0210`, `bcdDevice 0x0101`):

- **Interface 0 (`CTAPHID`)** — FIDO2 / WebAuthn passkeys and U2F authentication
- **Interface 1 (`CCID`)** — OpenPGP v3.4, PIV, and OATH smart-card applets
- **Interface 2 (`WebUSB 0xFF`)** — Zero-endpoint EP0 control interface used by the [VeriKey Web Manager](https://verikey.datnd.io.vn/) for passkey listing, 2FA management, PIN setup, and signed Dual-OTA firmware updates

## Supported Browsers

The VeriKey Web Manager runs entirely in your browser with **zero backend** and **zero desktop software installation**.

| Feature | Chromium (Chrome, Edge, Brave) | Non-Chromium (Firefox, Safari) |
|---|---|---|
| FIDO2 / WebAuthn sign-in on websites | Supported (OS CTAPHID) | Supported (OS CTAPHID) |
| Web Manager (Passkeys, 2FA, PIN, Dual-OTA) | Supported via **WebUSB** | Not supported (no WebUSB API) |
| Firmware Recovery Flasher | Supported via **WebSerial** | Not supported (no WebSerial API) |
| Browse Documentation & Download Firmware Releases | Supported | Supported |

::: tip Non-Chromium Browsers
Even without WebUSB or WebSerial, you can still use VeriKey as a normal FIDO2 security key in Firefox and Safari, read this documentation, and download firmware `.bin` / `.sig` releases from GitHub.
:::

## Connecting via WebUSB

1. Plug VeriKey into your computer using a **USB-C data cable** on the native USB OTG port (`GPIO19/20`).
2. Open the [VeriKey Web Manager](https://verikey.datnd.io.vn/) in **Chrome**, **Edge**, or **Brave**.
3. Click **Connect VeriKey** and select **VeriKey** (`0x20A0:0x42D4`) in the browser's USB device picker.

### Operating System Notes

- **Windows:** Firmware with `bcdDevice 0x0101` advertises a WebUSB BOS + Microsoft OS 2.0 WinUSB descriptor scoped to Interface 2, so Windows binds WinUSB automatically with **no Zadig steps**.
- **Linux:** You need a one-time `udev` rule (`/etc/udev/rules.d/69-verikey.rules`) so Chromium can open the USB device without root. See [Linux udev Permissions](/guide/troubleshooting#linux-udev-permissions).
- **macOS:** Works out of the box in Chromium browsers. If `BUSY` appears, close competing smart-card tools (see [Troubleshooting](/guide/troubleshooting)).

## Unlocking a Management Session

For security, connecting over WebUSB does **not** automatically allow management commands. VeriKey enforces a physical **Session Unlock** (`0x03`):

1. After selecting your device, the Web Manager requests `SESSION_UNLOCK`.
2. Press the physical **OK** button on your VeriKey:
   - **`full-hardware` profile:** `BTN_OK` (`GPIO1`)
   - **`headless-devkit` profile:** Onboard `BOOT` button (`GPIO0`)
3. Once confirmed, the management session unlocks and grants exclusive access to the Web Manager.

### Auto-Lock & Exclusive Lease

- **Auto-lock:** The management session automatically locks when you **unplug** VeriKey or after **5 minutes of inactivity**.
- **Exclusive transport lease:** Only one USB interface (`CTAPHID`, `CCID`, or `WebUSB`) can hold an active session at a time, preventing cross-transport APDU interleaving or PIN-state bleed. If another app (such as `pcscd` or Yubico Authenticator) is actively using CCID, WebUSB will report `BUSY`.

## Next Steps

- [Manage Passkeys, 2FA & PIN](/guide/passkeys-oath-pin)
- [Update or Recover Firmware](/guide/firmware-and-recovery)
- [Build Your Own VeriKey (DIY Hardware)](/diy/bom-and-wiring)
