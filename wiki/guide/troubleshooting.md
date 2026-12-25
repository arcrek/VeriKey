# Troubleshooting

Most connection and flashing issues come down to OS USB permissions, competing smart-card daemons, browser API support, or Fresh-Edge User Presence timing. Use the checklist below to resolve them quickly.

## Windows Driverless WinUSB

VeriKey firmware with `bcdDevice 0x0101` (`ESP32-S3` and `STM32U585`) includes a WebUSB BOS descriptor and a **Microsoft OS 2.0 WinUSB descriptor** scoped specifically to Interface 2 (`0xFF`).

- Windows 10/11 automatically binds WinUSB to Interface 2 with **no Zadig steps** while keeping Interface 0 (`CTAPHID`) and Interface 1 (`CCID`) on their standard Windows drivers.
- If you are upgrading an `ESP32-S3` board from an older pre-`0x0101` build and Windows does not let Chrome claim Interface 2, flash the latest release once via **Firmware → WebSerial Recovery** (see [Firmware & Recovery](/guide/firmware-and-recovery)).
- If Windows does not expose an `STM32U585` board in **STM32 ROM DFU** (`0x0483:0xDF11`) to Chrome WebDFU, verify the STM32 Bootloader device uses a WinUSB driver (via STM32CubeProgrammer / Zadig on the `0x0483:0xDF11` DFU interface only—never on Interface 0/1 of running VeriKey firmware).

## Linux udev Permissions

If Chrome, Edge, or Brave reports `Access denied` or `SecurityError` when opening VeriKey over WebUSB or STM32 WebDFU, add a `udev` rule granting your user group access to VeriKey (`0x20A0:0x42D4`) and optionally STM32 ROM DFU (`0x0483:0xDF11`).

1. Create `/etc/udev/rules.d/69-verikey.rules`:

```text
SUBSYSTEM=="usb", ATTR{idVendor}=="20a0", ATTR{idProduct}=="42d4", MODE="0666", GROUP="plugdev"
# Optional: allow Chromium WebDFU access when STM32U585 is in ROM DFU mode
SUBSYSTEM=="usb", ATTR{idVendor}=="0483", ATTR{idProduct}=="df11", MODE="0666", GROUP="plugdev"
```

2. Reload `udev` rules and re-trigger devices:

```bash
sudo udevadm control --reload-rules && sudo udevadm trigger
```

3. Unplug and replug your VeriKey, then retry connecting in the Web Manager.

## Competing Smart-Card & Serial Software

VeriKey enforces an **exclusive transport lease** across `CTAPHID` (Interface 0), `CCID` (Interface 1), `WebUSB` (Interface 2), and `PN7160` NFC (when enabled). If the Web Manager reports `BUSY` or fails to claim Interface 2:

- Stop or close background smart-card services and tools such as `pcscd`, **Yubico Authenticator**, `gpg-agent` smart-card sessions, or OpenSC utilities.
- Close any open serial monitors (`idf.py monitor`, `minicom`, `screen`, Arduino Serial Monitor) before using `ESP32-S3` WebSerial Recovery.
- On Linux, you can temporarily stop `pcscd` while managing VeriKey:

```bash
sudo systemctl stop pcscd.socket pcscd.service
```

## Non-Chromium Browsers

WebUSB, WebSerial, and WebDFU are Chromium-only browser APIs:

- Use **Google Chrome**, **Microsoft Edge**, or **Brave** to access the [VeriKey Web Manager](https://verikey.datnd.io.vn/), `ESP32-S3` WebSerial Recovery, and `STM32U585` WebDFU Quick-Start Flasher.
- Firefox and Safari can still use VeriKey for normal website FIDO2/WebAuthn logins (through the OS CTAPHID driver), browse this documentation, and download firmware release files.

## Entering `ESP32-S3` ROM Bootloader (WebSerial)

If WebSerial cannot find your `ESP32-S3` device or fails to sync during recovery flashing:

1. Verify you are plugged into the **native USB OTG** port (`GPIO19/20`), not the `UART0` debug port (`GPIO43/44`), using a **data-capable** USB-C cable (charge-only cables will not enumerate).
2. **Hold** the `BOOT` button (`GPIO0`).
3. **Tap** (press and release) the `RESET` button.
4. **Release** the `BOOT` button.
5. Re-open the WebSerial port picker in the Web Manager.

## Entering `STM32U585` ROM DFU Mode (WebDFU)

If Chrome cannot find your `WeAct STM32U585CIU6` board in WebDFU mode:

1. Connect a **data-capable** USB-C cable directly to the board's USB-C OTG FS port.
2. **Hold** `BOOT0`, **tap** `NRST`, and **release** `BOOT0`.
3. Confirm the device enumerates as `0x0483:0xDF11` (STM32 Bootloader) and retry **Firmware → WebDFU**.
4. If the board was already provisioned with `TZEN=1` (`TF-M` Hardware RoT) or readout protection, ROM WebDFU cannot modify Secure World—use an `ST-Link` / `DAPLink` SWD probe with the signed `.hex` bundle instead (see [Firmware & Recovery](/guide/firmware-and-recovery)).

## Fresh-Edge `BTN_OK` Timeout & Optional OLED Fallback

- **Pre-held button ignored:** VeriKey enforces **Fresh-Edge User Presence**. If `BTN_OK` is held down *before* a WebUSB `SESSION_UNLOCK`, FIDO2, OATH Touch-to-Reveal, or Dual-OTA prompt opens, that press is ignored. Release the button completely and press it again cleanly within the 25-second timeout window.
- **Missing or loose `0.92"` OLED:** The exterior OLED bus is probed at boot with bounded `50 ms` I²C timeouts. If the ribbon cable is disconnected, VeriKey disables OLED rendering cleanly and continues running USB, NFC, and cryptographic operations without blocking.
