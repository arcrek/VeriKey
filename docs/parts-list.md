# Hardware Parts List (BOM — Unified Multi-MCU)

This document lists the physical hardware components, optional modules, and required passives for **VeriKey** across both supported MCU targets (**`ESP32-S3-N16R8`** and **`WeAct STM32U585CIU6`**) and hybrid optional modules.

For compile-time feature guards, see [`../firmware/core/include/vk_config.h`](../firmware/core/include/vk_config.h). For `ESP32-S3` GPIO assignments and forbidden-pin `_Static_assert` guards, see [`../main/board_pins.h`](../main/board_pins.h) and [`../main/Kconfig.projbuild`](../main/Kconfig.projbuild).

---

## 1. Supported Main MCU Platforms

Choose **one** MCU platform (both share `firmware/core/` and the Web Manager):

| Platform | Qty | Part | Specification / Constraints | Role & Provisioning Notes |
|---|---:|---|---|---|
| **`ESP32-S3` (Shipped Baseline)** | 1–2 | **`ESP32-S3-N16R8` DevKit** | `16 MB` QIO Flash at `80 MHz`; on-package `8 MB` Octal PSRAM **permanently disabled** (`CONFIG_SPIRAM=n`). Native USB OTG on `GPIO19/20`; onboard `BOOT` (`GPIO0`) as `BTN_OK` in `headless-devkit` mode. | Shipped `ESP-IDF v6.1.1` baseline (`headless-devkit` and `full-hardware`). Buy 2 boards if performing irreversible eFuse hardening (`RSA-3072` Secure Boot v2, Flash/NVS Encryption, JTAG disable) so 1 stays un-fused for development. |
| **`STM32U585` (Planned Multifunction Target)** | 2 | **`WeAct STM32U585CIU6` Core Board** (`STM32U585`) | `UFQFPN48` (**LDO-only** — do **not** enable SMPS), ARM Cortex-M33 (`160 MHz`), **TrustZone**, **2 MB Dual-Bank Internal Flash** (no external OSPI), **784 KB SRAM** (+ `2 KB` Backup SRAM), USB-C OTG FS + ROM DFU (`BOOT0`), HW PKA/SAES-HUK/HASH/TRNG, Active Tamper (`TAMP`), zero Wi-Fi/BLE radio. | Built-in PSA/SESIP Level 3 hardware Root-of-Trust (`Zephyr RTOS` + `TF-M` + `MCUboot BL2`) — **no external Secure Element required**. Buy 2 boards + 1 `ST-Link V2`/`DAPLink` (for TF-M `TZEN=1` SWD `.hex` flashing and reserving 1 un-locked board before irreversible `RDP Level 2`). Remove board Power LED before `< 50 µA` STOP2 LiPo tests. |
| **All Targets** | 1–2 | **USB-C Data Cable(s)** | Data-capable USB-C cable for FIDO2/CCID/WebUSB and WebSerial/WebDFU; optional second cable/adapter for UART debug console (`GPIO43/44` on `ESP32-S3` or SWD/UART on `STM32U585`). | Powers headless builds directly from host USB-C (desktop or Android/iPhone 15+ USB-C). |

---

## 2. Hybrid Optional Hardware Modules

All modules below can be omitted at compile time (`VK_CFG_* = 0`) for minimal headless builds or compiled in with runtime boot-probe graceful fallback on default release presets (`BTN_OK` Fresh-Edge UP is unconditionally mandatory):

| Module | Compatible MCU(s) | Qty | Part | Specification / Interface | Notes & Constraints |
|---|---|---:|---|---|---|
| **`OLED`** (`VK_CFG_OLED`) | `ESP32-S3`, `STM32U585` | 1 | **`0.92"` Monochrome OLED** | `128×32` `SSD1306` I²C (`0x3C`, `400 kHz`); `128×64` height and `SH1106` `2 px` X-offset configurable. Dedicated exterior I²C bus (`I2C_NUM_0` `GPIO8/9` on `ESP32-S3`; `i2c1` on `STM32U585`). | Boot-probes with `50 ms` timeout; on NACK, atomically clears `VK_FEAT_OLED` and degrades cleanly to UART logs. |
| **`Nav Buttons`** (`VK_CFG_NAV_BUTTONS`) | `ESP32-S3`, `STM32U585` *(requires `OLED`)* | 4 | **Tactile Push-Buttons** | Momentary active-low switches: mandatory `BTN_OK` + optional `BTN_UP`, `BTN_DOWN`, `BTN_BACK` (`GPIO1/2/4/7` on `ESP32-S3` full-hardware). | `VK_CFG_NAV_BUTTONS=1` requires `VK_CFG_OLED=1` (enforced via `#error`). Minimal/headless builds use onboard `BOOT`/`KEY` button for `BTN_OK`. |
| **`Power Path`** | `ESP32-S3`, `STM32U585` | 1 | **`3.7 V` LiPo Battery & USB-C Charger** | Rechargeable LiPo cell (`VBAT_ADC` divider + `VBUS_SENSE` divider) for untethered OLED/NFC operation. | Optional; omit on pure USB-C bus-powered builds (`CONFIG_VERIKEY_HAS_BATTERY_SENSE=n`). |
| **`NFC`** (`VK_CFG_NFC_PN7160`) *(Planned Phase 4)* | `STM32U585` *(primary)*, `ESP32-S3` *(portable via `vk_hal_bus.h`)* | 1 | **`NXP PN7160` NFC Controller Breakout** (`OM27160` / MikroE NFC 4 Click / compact breakout) | `13.56 MHz` NFC Forum **NCI 2.0** with integrated Cortex-M0 firmware. **Primary locked variant:** **`PN7160A1HN` (I²C, `0x28`, dedicated `i2c2` bus separate from OLED)** + `IRQ` (`EXTI`) + `VEN` (`100 kΩ` pull-down). *(Modular transport also supports `PN7160B1HN` SPI — bus is SKU-fixed in silicon.)* | Supports ISO-DEP FIDO2/PIV HCE, 13.56 MHz Reader scanning, and Type-4 Tag / static 4B/7B UID (`LA_NFCID1`) emulation with mandatory `BTN_OK` UP. **No passive RF energy harvesting** (requires USB or LiPo `2.7–5.25 V`; `VEN=0` Hard Power Down in sleep). No `125 kHz` LF or MIFARE Classic Crypto-1. |
| **`OPTIGA Trust M`** (`VK_CFG_SE_TRUSTM`) *(Optional Seam)* | **`ESP32-S3` ONLY** (`#error` on `STM32U585`) | 1–2 | **`Infineon OPTIGA™ Trust M` (`SLS32AIA010ML`)** | **Adafruit PID 4351** STEMMA QT breakout on dedicated `I2C_NUM_1`: `VIN/3Vo -> 3.3 V`, `GND -> GND`, `SDA -> GPIO41`, `SCL -> GPIO42` (`0x30`), `RST -> GPIO10` (active-low, held HIGH). | Optional EAL6+ Root-of-Trust (Shielded I²C `0xE140`, TRNG, Monotonic Counter `0xE120`), Factory Cert Attestation (`0xE0E0`), and On-Chip Digital Sign (`0xE0F2`/`0xE0FC` + `0xE0E1`). On-board I²C pull-ups are already populated; never fit a pull-down on `GPIO10` when using Trust M. **Current wiring warning:** do not wire `GPIO10` until the `OPTIGA Trust M` module lands (shipped Phase 1 `session_power.c` drives `GPIO10` LOW). |

---

## 3. Required Passives & Electrical Rules

These discrete values cannot be inferred from firmware source alone and are required for safe ADC levels, low-power sleep current (`< 50 µA` target), and bus integrity:

| Circuit | Parts Required | Purpose / Constraint |
|---|---|---|
| **`VBAT_ADC` Divider** *(LiPo builds)* | `2× 470 kΩ` resistors + `100 nF` capacitor | Halves `3.7–4.2 V` LiPo into MCU ADC range with minimal quiescent drain and RC noise filtering. |
| **`VBUS_SENSE` Divider** *(LiPo builds)* | `1× 10 kΩ` (`VBUS 5 V -> VBUS_SENSE`) + `1× 15 kΩ` (`VBUS_SENSE -> GND`) *(or `100 kΩ` / `150 kΩ` with internal PD disabled)* | Scales `5 V` USB VBUS safely into `3.3 V` GPIO wake logic to detect USB plug-in and inhibit deep sleep while plugged in. |
| **Button Pull-Ups** *(external tactile buttons)* | `1× 10 kΩ` (required on wake `BTN_OK`; optional `3× 10 kΩ` on `UP/DOWN/BACK`) | Ensures reliable active-low wake across deep sleep / STOP2. |
| **Exterior OLED I²C** | `2× 4.7 kΩ` pull-ups on `SDA/SCL` | Required if the `0.92"` OLED module does not include on-board I²C pull-ups. |
| **`PN7160` `VEN` Pull-Down** *(NFC builds)* | `1× 100 kΩ` pull-down on `PN7160_VEN` | Holds `PN7160` cleanly in Hard Power Down during `STM32U585` STOP2 sleep and reset. |
| **`OPTIGA Trust M` `RST` Pull-Up** *(`ESP32-S3` Trust M builds)* | `1× 10 kΩ–100 kΩ` pull-up on `GPIO10` (if not populated on breakout) | Active-low `TRUSTM_RST` must remain **HIGH** during normal operation. |

---

## 4. Explicitly Excluded / Superseded Parts

- **`HLK-ZW111` Capacitive Fingerprint Sensor & Load Switch (Dropped 2026-12-16):** Permanently removed to eliminate unencrypted UART wire-tap risk, standby power gating, and enclosure cutout complexity; replaced by physical `BTN_OK` Fresh-Edge UP + host protocol PINs.
- **`TI TRF7970A` & `ST25R3916B`/`ST25R3920B` NFC Transceivers (Superseded 2026-12-16):** Superseded by **`NXP PN7160`** (integrated NCI 2.0 firmware removes manual FIFO/FDT/RFAL tuning while supporting ISO-DEP HCE, Reader mode, and Type-4 Tag/UID emulation).
- **`FM11NT082C` / `FM11NC08`:** Not selected because it is a card-emulation tunnel tag IC only and cannot perform 13.56 MHz Reader/Writer scanning.
- **BLE Radio / Wireless Mode:** Rejected across all targets (Android/iOS discontinued CTAP-BLE; iOS lacks Web Bluetooth; adds radio attack surface).
- **`ATECC608B` & Bare `NXP SE050` (`0.4 mm` HX2QFN20):** Excised / superseded (retail availability, hand-solderability, and native `STM32U585` TrustZone RoT + `OPTIGA Trust M` breakout seam on `ESP32-S3`).
- **External Octal PSRAM (on `ESP32-S3-N16R8`):** Present on the module package, but permanently disabled in firmware (`CONFIG_SPIRAM=n`) to prevent heap secrets from crossing external `GPIO33–37` traces; eliminated natively on `STM32U585` (`784 KB` internal SRAM).
