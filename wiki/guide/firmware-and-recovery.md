# Firmware Updates & Recovery

VeriKey supports two safe, credential-preserving firmware flashing methods—**Signed WebUSB Dual-OTA** for day-to-day updates and **Discrete WebSerial Recovery** for initial flashing or unbricking—plus an explicitly gated factory wipe for blanking flash.

## 1. Signed WebUSB Dual-OTA (Recommended for Updates)

Use **Firmware → Dual-OTA** in the [VeriKey Web Manager](https://verikey.datnd.io.vn/#firmware) whenever your VeriKey is already running VeriKey firmware with WebUSB enabled.

### How It Works

- **Dual-slot architecture:** VeriKey alternates between two app partitions (`ota_0` at `0x20000` and `ota_1` at `0x220000`) and updates `otadata` (`0x18000`) only after verification passes.
- **Preserves credentials:** Both `nvs` (`0x11000`) and `canokey_lfs` (`0x420000`) remain completely untouched—your passkeys, PINs, and 2FA accounts stay intact.
- **Cryptographic verification:**
  1. You select an official release from the same-origin `./firmware/manifest.json` catalog (or drop a local `.bin` + `.sig` pair).
  2. `OTA_BEGIN` (`0x31`) sends the total size, SHA-256 digest, and 64-byte **Ed25519 signature**, and requires a **physical button press** on VeriKey to authorize flashing.
  3. Firmware chunks (`<= 2048 B`) stream over `OTA_DATA` (`0x32`).
  4. `OTA_COMMIT` (`0x34`) verifies the SHA-256 hash, Ed25519 release signature, ESP-IDF `esp_app_desc_t` magic (`0xABCD5432`), and anti-downgrade policy before switching the boot partition and rebooting.
- **Automatic rollback safety:** After rebooting into the new slot, VeriKey waits until `canokey_task` completes **10 healthy iterations** on `CPU1` and USB enumerates (when `VBUS` is present) before calling `esp_ota_mark_app_valid_cancel_rollback()`. If a bad build panics or fails USB enumeration, the bootloader automatically reverts to the previous working slot on reset.

## 2. NVS-Preserving WebSerial Recovery (Initial Flash & Unbricking)

Use **Firmware → WebSerial Recovery** when flashing a brand-new `ESP32-S3-N16R8` board for the first time, upgrading from legacy firmware (`bcdDevice < 0x0101`), or recovering a device that cannot enumerate over WebUSB.

### Entering ESP32-S3 ROM Bootloader

1. Connect VeriKey's native USB-C port (`GPIO19/20`) to your computer.
2. **Hold** the `BOOT` button (`GPIO0`).
3. **Tap** (press and release) the `RESET` button.
4. **Release** the `BOOT` button.
5. Click **Connect ROM Bootloader** in the Web Manager (Chrome, Edge, or Brave) and select the ESP32-S3 serial port.

### Exact Recovery Flash Offsets

The default WebSerial recovery flasher writes **4 discrete segments** and explicitly skips `0x11000–0x17FFF` (`nvs` / `nvs_keys`) and `0x420000` (`canokey_lfs`), preserving all saved Passkeys and 2FA accounts:

| Flash Offset | Binary File | Purpose |
|---|---|---|
| `0x0` | `bootloader.bin` | ESP32-S3 2nd-stage bootloader |
| `0x10000` | `partition-table.bin` | Partition table (`CONFIG_PARTITION_TABLE_OFFSET=0x10000`) |
| `0x18000` | `ota_data_initial.bin` | Resets active boot slot to `ota_0` |
| `0x20000` | `verikey.bin` | Application binary (validated for `0xABCD5432` magic at offset `0x20`) |

::: tip Credentials Preserved
Because `0x11000–0x17FFF` (`nvs`/`nvs_keys`) and `0x420000` (`canokey_lfs`) are skipped, discrete WebSerial recovery keeps your existing FIDO2 passkeys, PINs, and OATH 2FA accounts intact.
:::

## 3. Destructive Merged `0x0` Factory Wipe

::: danger Permanently Erases All Credentials
Flashing a single merged binary starting at `0x0` writes contiguously across partition boundaries, **overwriting `nvs`, `nvs_keys`, and `canokey_lfs`**. Every passkey, PIN, and 2FA account on the device will be permanently destroyed.
:::

In the Web Manager, Merged `0x0` flashing is intentionally hidden inside a collapsed **Danger** accordion and requires typing **`WIPE`** in the confirmation dialog before flashing begins. Only use this when intentionally wiping a board clean or repurposing hardware.
