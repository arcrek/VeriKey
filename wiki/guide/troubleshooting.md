# Troubleshooting

Most connection and flashing issues come down to OS USB permissions, competing smart-card daemons, or browser API support. Use the checklist below to resolve them quickly.

## Windows Driverless WinUSB

VeriKey firmware with `bcdDevice 0x0101` includes a WebUSB BOS descriptor and a **Microsoft OS 2.0 WinUSB descriptor** scoped specifically to Interface 2 (`0xFF`).

- Windows 10/11 automatically binds WinUSB to Interface 2 with **no Zadig steps** while keeping Interface 0 (`CTAPHID`) and Interface 1 (`CCID`) on their standard Windows drivers.
- If you are upgrading from an older pre-`0x0101` firmware build and Windows does not let Chrome claim Interface 2, flash the latest release once via **Firmware → WebSerial Recovery** (see [Firmware & Recovery](/guide/firmware-and-recovery)).

## Linux udev Permissions

If Chrome, Edge, or Brave reports `Access denied` or `SecurityError` when opening VeriKey over WebUSB, add a `udev` rule granting your user group access to `0x20A0:0x42D4`.

1. Create `/etc/udev/rules.d/69-verikey.rules`:

```text
SUBSYSTEM=="usb", ATTR{idVendor}=="20a0", ATTR{idProduct}=="42d4", MODE="0666", GROUP="plugdev"
```

2. Reload `udev` rules and re-trigger devices:

```bash
sudo udevadm control --reload-rules && sudo udevadm trigger
```

3. Unplug and replug your VeriKey, then retry connecting in the Web Manager.

## Competing Smart-Card & Serial Software

VeriKey enforces an **exclusive transport lease** across `CTAPHID` (Interface 0), `CCID` (Interface 1), and `WebUSB` (Interface 2). If the Web Manager reports `BUSY` or fails to claim Interface 2:

- Stop or close background smart-card services and tools such as `pcscd`, **Yubico Authenticator**, `gpg-agent` smart-card sessions, or OpenSC utilities.
- Close any open serial monitors (`idf.py monitor`, `minicom`, `screen`, Arduino Serial Monitor) before using WebSerial Recovery.
- On Linux, you can temporarily stop `pcscd` while managing VeriKey:

```bash
sudo systemctl stop pcscd.socket pcscd.service
```

## Non-Chromium Browsers

WebUSB and WebSerial are Chromium-only browser APIs:

- Use **Google Chrome**, **Microsoft Edge**, or **Brave** to access the [VeriKey Web Manager](https://verikey.datnd.io.vn/) and WebSerial Recovery Flasher.
- Firefox and Safari can still use VeriKey for normal website FIDO2/WebAuthn logins (through the OS CTAPHID driver), browse this documentation, and download firmware release files.

## Entering ESP32-S3 ROM Bootloader (WebSerial)

If WebSerial cannot find your device or fails to sync during recovery flashing:

1. Verify you are plugged into the **native USB OTG** port (`GPIO19/20`), not the `UART0` debug port (`GPIO43/44`), using a **data-capable** USB-C cable (charge-only cables will not enumerate).
2. **Hold** the `BOOT` button (`GPIO0`).
3. **Tap** (press and release) the `RESET` button.
4. **Release** the `BOOT` button.
5. Re-open the WebSerial port picker in the Web Manager.
