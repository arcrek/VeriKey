# Firmware Updates & Recovery

VeriKey provides target-guarded, credential-preserving firmware workflows across both supported MCUs: **Signed WebUSB Dual-OTA v2** for day-to-day updates (`ESP32-S3` and `STM32U585`), **Discrete WebSerial Recovery** for `ESP32-S3`, and **WebDFU (`Non-TrustZone / Quick-Start (no HUK/TF-M)`)** plus **SWD `.hex` TF-M Provisioning** for `STM32U585`.

## 1. Signed WebUSB Dual-OTA v2 (`ESP32-S3` & `STM32U585`)

Use **Firmware → Dual-OTA** in the [VeriKey Web Manager](https://verikey.datnd.io.vn/#firmware) whenever your VeriKey is already running VeriKey firmware with WebUSB enabled.

### Capability & Target Guards (`OTA_INFO 0x30` v2)

- **76-byte `OTA_INFO` v2 handshake:** The Web Manager reads `mcu_id`, `ota_format`, `compiled_features`, `detected_features`, and `board_preset[24]` from the device and filters `./firmware/manifest.json` releases so incompatible cross-MCU or cross-preset binaries cannot be sent.
- **Dual-slot architecture:**
  - **`ESP32-S3`:** Alternates between `ota_0` (`0x20000`) and `ota_1` (`0x220000`), updating `otadata` (`0x18000`) only after verification passes.
  - **`STM32U585` (`MCUboot BL2`):** Writes the signed MCUboot payload to the Bank 2 secondary slot and schedules a trial swap on reboot.
- **Preserves credentials:** Both `canokey_lfs` (`0x420000` on `ESP32-S3`; dedicated internal flash partition on `STM32U585`) and `nvs` / `TF-M ITS` remain completely untouched—your passkeys, PINs, and 2FA accounts stay intact.
- **Domain-separated Ed25519 verification:**
  1. Select an official release from same-origin `./firmware/manifest.json` (or drop a local `.bin` + `.sig` pair).
  2. `OTA_BEGIN` (`0x31`) sends the total size, SHA-256 digest, and 64-byte **Ed25519 signature** computed over the domain-separated message `SHA256("VeriKey-OTA-v2" || mcu_id || ota_format || board_preset[24] || SHA256(bin))`. Signature and anti-downgrade checks execute *before* erasing flash or prompting for **Fresh-Edge `BTN_OK` User Presence**.
  3. Firmware chunks (`<= 2048 B`) stream over `OTA_DATA` (`0x32`).
  4. `OTA_COMMIT` (`0x34`) verifies the final SHA-256 digest, Ed25519 release signature, image header (`esp_app_desc_t` magic `0xABCD5432` on `ESP32-S3`; MCUboot header on `STM32U585`), and anti-downgrade counter before switching the boot slot and rebooting.
- **Automatic rollback safety:**
  - **`ESP32-S3`:** Defers `esp_ota_mark_app_valid_cancel_rollback()` until `canokey_task` completes **10 healthy iterations** on `CPU1` and USB enumerates (when `VBUS` is present).
  - **`STM32U585`:** `MCUboot BL2` reverts automatically to the previous confirmed slot on reset if the trial boot fails to confirm health.

## 2. `ESP32-S3` NVS-Preserving WebSerial Recovery

Use **Firmware → WebSerial Recovery** when flashing a brand-new `ESP32-S3-N16R8` board for the first time, upgrading from legacy firmware (`bcdDevice < 0x0101`), or recovering a device that cannot enumerate over WebUSB.

### Entering `ESP32-S3` ROM Bootloader

1. Connect VeriKey's native USB-C port (`GPIO19/20`) to your computer.
2. **Hold** the `BOOT` button (`GPIO0`).
3. **Tap** (press and release) the `RESET` button.
4. **Release** the `BOOT` button.
5. Click **Connect ROM Bootloader** in the Web Manager (Chrome, Edge, or Brave) and select the ESP32-S3 serial port.

### Exact Recovery Flash Offsets

For official releases, the Web Manager verifies the SHA-256 digest and Ed25519 signature before flashing. The default WebSerial recovery flasher writes **4 discrete segments** and explicitly skips `0x11000–0x17FFF` (`nvs` / `nvs_keys`) and `0x420000` (`canokey_lfs`), preserving all saved Passkeys and 2FA accounts:

| Flash Offset | Binary File | Purpose |
|---|---|---|
| `0x0` | `bootloader.bin` | ESP32-S3 2nd-stage bootloader |
| `0x10000` | `partition-table.bin` | Partition table (`CONFIG_PARTITION_TABLE_OFFSET=0x10000`) |
| `0x18000` | `ota_data_initial.bin` | Resets active boot slot to `ota_0` |
| `0x20000` | `verikey.bin` | Application binary (validated for `0xABCD5432` magic at offset `0x20`) |

::: tip Credentials Preserved
Because `0x11000–0x17FFF` (`nvs`/`nvs_keys`) and `0x420000` (`canokey_lfs`) are skipped, discrete WebSerial recovery keeps your existing FIDO2 passkeys, PINs, and OATH 2FA accounts intact.
:::

## 3. `ESP32-S3` Destructive Merged `0x0` Factory Wipe

::: danger Permanently Erases All Credentials
Flashing a single merged binary starting at `0x0` writes contiguously across partition boundaries, **overwriting `nvs`, `nvs_keys`, and `canokey_lfs`**. Every passkey, PIN, and 2FA account on the device will be permanently destroyed.
:::

In the Web Manager, Merged `0x0` flashing is intentionally hidden inside a collapsed **Danger** accordion and requires typing **`WIPE`** in the confirmation dialog before flashing begins. Only use this when intentionally wiping a board clean or repurposing hardware.

## 4. `STM32U585` WebDFU Quick-Start & SWD TF-M Provisioning

`WeAct STM32U585CIU6` supports two distinct provisioning workflows depending on whether you need zero-probe browser onboarding or full TrustZone Hardware Root-of-Trust (`TF-M`).

### Option A: Browser WebDFU (`0x08000000`) — `Non-TrustZone / Quick-Start (no HUK/TF-M)`

::: warning Non-TrustZone / Quick-Start (no HUK/TF-M)
The WebDFU binary `stm32u585-<preset>-recovery-nontfm.bin` targets unprovisioned `TZEN=0` boards at `0x08000000`. **It runs without Arm TrustZone, Hardware Unique Key (`HUK`), or `TF-M` Secure World isolation.** Use it for rapid evaluation, zero-ST-Link onboarding, or unbricking `TZEN=0` boards—never confuse it with full `TZEN=1` Hardware Root-of-Trust production provisioning.
:::

1. Connect the `WeAct STM32U585CIU6` USB-C port with a data-capable cable.
2. **Hold** `BOOT0`, **tap** `NRST` (reset), and **release** `BOOT0` to enter STM32 ROM DFU (`0x0483:0xDF11`).
3. Open **Firmware → WebDFU** in the Web Manager (Chrome, Edge, or Brave).
4. Select a signed `stm32u585-<preset>-recovery-nontfm.bin` release (SHA-256 + Ed25519 verified before flashing) and flash to `0x08000000`.

### Option B: SWD `.hex` Provisioning (`Zephyr + TF-M` Hardware RoT, `TZEN=1`)

To enable VeriKey's full **PSA/SESIP Hardware Root-of-Trust** (`TF-M PROFILE_MEDIUM` HUK/SAES, ITS, P-256, `MCUboot BL2`, and Bank 1 `SECWM1` Secure/Non-Secure boundary):

1. Connect an **SWD debug probe** (`ST-Link V2` or `DAPLink`) to the `WeAct STM32U585CIU6` SWD header (`SWDIO`, `SWCLK`, `NRST`, `GND`).
2. Provision `TZEN=1` option bytes and flash the combined signed `.hex` bundle (`BL2` + `TF-M Secure` + `Non-Secure App`) using `STM32CubeProgrammer` or `west flash` (see [Deployment & Build Guide](/internals/deployment-guide)).
3. Once `TZEN=1` TF-M provisioning is complete, perform routine firmware updates over **Signed WebUSB Dual-OTA v2**—do not overwrite a `TZEN=1` device with `Non-TrustZone / Quick-Start (no HUK/TF-M)` binaries.

::: danger Hardware Safety Notes (`WeAct STM32U585CIU6`)
The `STM32U585CIU6` (`UFQFPN48`) package is **LDO-only**—never enable internal SMPS in option bytes or devicetree. Reserve a spare unlocked board before enabling irreversible `RDP Level 2` readout protection.
:::
