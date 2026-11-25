# Passkeys, 2FA (OATH) & PIN Management

Once your VeriKey is connected and unlocked in the [VeriKey Web Manager](https://verikey.datnd.io.vn/), you can manage FIDO2 passkeys, OATH 2FA codes, PINs, and factory resets directly in your browser.

## FIDO2 Passkeys (`#passkeys`)

VeriKey stores discoverable FIDO2 credentials (passkeys) in encrypted on-device storage (`canokey_lfs`).

1. Open the **Passkeys** section in the Web Manager.
2. Enter your **FIDO2 PIN** to unlock credential management (CTAP2 `CredentialManagement` `0x0A` / `0x41`).
3. Review the **discoverable credential capacity bar** and your **Relying Party (RP)-grouped** passkey list.
4. To remove an old credential, select it and confirm deletion.

::: info Volatile PIN Handling
Your FIDO2 PIN is held in **volatile browser memory only**—it is never written to `localStorage` or sent to any server—and automatically locks after **5 minutes of idle time** or when the device is detached.
:::

## OATH 2FA Accounts (`#oath`)

VeriKey implements the ISO 7816-4 OATH applet (`AID A0000005272101`), accessible over both CCID and WebUSB Interface 2.

- **Live TOTP codes:** Displays 30-second time-based codes. Automatic polling pauses when the browser tab is hidden or after **5 minutes of inactivity**.
- **Touch-to-Reveal (`0x7C`):** Accounts configured with touch-required protection prompt for a physical button press on VeriKey before returning the code.
- **HOTP (`0x77`):** Event/counter-based accounts generate the next code on demand.
- **Adding Accounts (`+ Add Account`):** Enroll new 2FA accounts by pasting an `otpauth://` URI (or scanning a QR code) or entering the issuer, account name, and Base32 secret manually.
- **OATH Password:** If an OATH password is set on VeriKey, the Web Manager validates it using **PBKDF2-HMAC-SHA1** before listing or calculating codes.

## PIN & OATH Password (`#pin-reset`)

### FIDO2 PIN

- **Length:** `4` to `63` UTF-8 bytes.
- Use **PIN & Reset** in the Web Manager to set an initial FIDO2 PIN or change an existing PIN.
- FIDO2 PIN retry limits are enforced on-device by `canokey-core`.

### OATH Password

- Independently protects your OATH 2FA accounts on the key.
- You can **set**, **change**, or **remove** the OATH password from the **PIN & Reset** view.

## Guided FIDO2 Factory Reset

::: danger Destructive Operation
A FIDO2 Factory Reset (`authenticatorReset 0x07`) **permanently erases all FIDO2 passkeys and your FIDO2 PIN**. Make sure you have backup authentication methods configured on your accounts before resetting.
:::

VeriKey intentionally compiles out the legacy upstream CanoKey `applets/admin` (`0x6A82`) interface so no single-PIN command can wipe the device silently. Instead, FIDO2 reset enforces a **10-second USB boot window** with physical confirmation:

1. Open **PIN & Reset** in the Web Manager and start the two-step **Factory Reset** flow.
2. Unplug and replug VeriKey (or press `RESET`) so it enters a fresh boot window.
3. Within **10 seconds of boot**, reconnect and confirm the reset command.
4. Physically hold/press the confirmation button on VeriKey when prompted to complete `authenticatorReset`.
