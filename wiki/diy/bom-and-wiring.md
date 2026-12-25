# DIY Hardware: BOM & Wiring Guide

VeriKey uses a unified single-branch (`main`) architecture targeting two MCU platforms with hybrid optional hardware modules (**`0.92"` OLED**, **Nav Buttons**, **`NXP PN7160` NFC**, and an `ESP32-S3`-only optional **`OPTIGA Trust M`** seam):

1. **`ESP32-S3-N16R8` (`ESP-IDF v6.1.1` — Shipped Baseline):** `16 MB` QIO Flash at `80 MHz` with on-package `8 MB` Octal PSRAM permanently disabled (`CONFIG_SPIRAM=n`) so cryptographic material never touches external `GPIO33–37` traces. Ships in two profiles:
   - **Bare Devkit (`headless-devkit`):** Minimal USB-C setup (`CONFIG_VERIKEY_HEADLESS_DEVKIT=y`) using onboard `BOOT` (`GPIO0`) as `BTN_OK`, UART0 logs (`GPIO43/44`), and optional **`OPTIGA Trust M`** seam on `I2C_NUM_1`.
   - **Full Hardware (`full-hardware`):** Standalone, battery-powered build (`CONFIG_VERIKEY_HEADLESS_DEVKIT=n`) with a `0.92"` monochrome `SSD1306` OLED (`I2C_NUM_0`), 4 tactile RTC buttons, and a `3.7 V` LiPo + USB-C power path.
2. **`WeAct STM32U585CIU6` (`STM32U585`, `Zephyr RTOS` + `TF-M` + `MCUboot` — Planned Multifunction Target):** `UFQFPN48` (**LDO-only** — never enable SMPS), ARM Cortex-M33 (`160 MHz`), `2 MB` Dual-Bank Internal Flash, `784 KB` SRAM, native TrustZone/HUK/SAES/HW PKA Hardware Root-of-Trust (no external Secure Element required), USB-C OTG FS + ROM DFU (`BOOT0`), and optional **`NXP PN7160A1HN`** I²C (`0x28`) NCI 2.0 NFC on a dedicated I²C bus separate from the `0.92"` OLED.

## Key Hardware Components

| Platform / Module | Component | Key Specification |
|---|---|---|
| **`ESP32-S3` (Shipped)** | `ESP32-S3-N16R8` Dev Board | `16 MB` QIO Flash, native USB OTG on `GPIO19/20`, `CONFIG_SPIRAM=n` |
| **`STM32U585` (Planned)** | `WeAct STM32U585CIU6` Core Board | `UFQFPN48` LDO-only, 2 MB Dual-Bank Flash, 784 KB SRAM, TrustZone/HUK/PKA, USB-C OTG FS + DFU (`BOOT0`) |
| **Optional `OLED`** | `0.92"` Monochrome OLED | `128×32` `SSD1306` I²C (`0x3C`) on dedicated exterior I²C bus (`I2C_NUM_0` `GPIO8/9` on `ESP32-S3`; `i2c1` on `STM32U585`) with boot-probe fallback |
| **Optional `Nav Buttons`** | 4× Tactile Push-Buttons | Momentary active-low switches (`BTN_OK` mandatory; `BTN_UP`/`BTN_DOWN`/`BTN_BACK` require OLED) |
| **Optional `Power Path`** | `3.7 V` LiPo + USB-C Power Path | Sensed via `VBAT_ADC` and `VBUS_SENSE` voltage dividers (omit on USB-C bus-powered builds) |
| **Optional `NFC` (Planned)** | `NXP PN7160A1HN` Breakout | `13.56 MHz` NCI 2.0 I²C (`0x28`, dedicated `i2c2` bus) + `IRQ` (`EXTI`) + `VEN` (`100 kΩ` pull-down); ISO-DEP FIDO2/PIV HCE, Reader, Type-4 Tag |
| **Optional `SE` (`ESP32-S3` Only)** | `Infineon OPTIGA™ Trust M` (`SLS32AIA010ML`) | Adafruit PID 4351 STEMMA QT on `I2C_NUM_1` (`GPIO41/42`, `0x30`, `RST=GPIO10` active-low HIGH) |

For exact passive component values (resistor dividers, pull-ups, `PN7160_VEN` pull-down) and excluded/superseded parts (`HLK-ZW111` dropped; `TI TRF7970A` superseded by `NXP PN7160`), see the [Hardware Parts List (BOM)](/internals/parts-list).

## Verified `ESP32-S3` GPIO Pin Map (`main/board_pins.h`)

All `ESP32-S3` GPIO assignments below are enforced at compile time in [`main/board_pins.h`](https://github.com/arcrek/VeriKey/blob/main/main/board_pins.h). (`WeAct STM32U585CIU6` devicetree pins will be locked in `firmware/ports/stm32u585/boards/weact_stm32u585.dts` during Phase 3 bench bring-up.)

### Shipped `ESP32-S3` Pins

| Subsystem | Signal | GPIO | Notes |
|---|---|---|---|
| **USB OTG (Fixed PHY)** | `USB_DM` / `USB_DP` | `GPIO19` / `GPIO20` | Native DWC2 USB OTG |
| **Buttons (RTC GPIOs)** | `BTN_OK` | `GPIO1` (`GPIO0` in `headless-devkit`) | `RTC_GPIO1` (`ext0` active-low wake); `GPIO0` onboard `BOOT` in devkit mode |
| | `BTN_UP` | `GPIO2` | `RTC_GPIO2` |
| | `BTN_DOWN` | `GPIO4` | `RTC_GPIO4` |
| | `BTN_BACK` | `GPIO7` | `RTC_GPIO7` |
| **Power & Battery Sense** | `VBAT_ADC` | `GPIO5` | `ADC1_CH4` (`2× 470 kΩ` divider + `100 nF` cap) |
| | `VBUS_SENSE` | `GPIO6` | `RTC_GPIO6` (`10 kΩ` top / `15 kΩ` bottom divider; `ext1` USB wake) |
| **Exterior OLED (`I2C_NUM_0`)** | `OLED_SDA` / `OLED_SCL` | `GPIO8` / `GPIO9` | Physically isolated from internal `I2C_NUM_1` |
| **Debug Console (`UART_NUM_0`)** | `DBG_TX` / `DBG_RX` | `GPIO43` / `GPIO44` | Optional serial debug console |

### Reserved `ESP32-S3` Optional Module Pins

| Module | Subsystem | Signals & GPIOs |
|---|---|---|
| **Optional `OPTIGA Trust M`** (`ESP32-S3` only) | Internal Secure Element (`I2C_NUM_1`) | `TRUSTM_RST` `GPIO10` (active-low, held HIGH once driver lands), `SDA` `GPIO41`, `SCL` `GPIO42` |

::: warning Forbidden `ESP32-S3` GPIOs (Compile-Time Guarded)
Do not wire peripherals to strapping pins (`GPIO0`, `GPIO3`, `GPIO45`, `GPIO46` — except `GPIO0` as `BTN_OK` in `headless-devkit`), native USB (`GPIO19–20`), internal QIO SPI Flash (`GPIO26–32`), or Octal PSRAM package pins (`GPIO33–37`).
:::

## Next Steps

- Review exact passive values and multi-MCU wiring warnings in the [Full Hardware Parts List (BOM)](/internals/parts-list)
- Build and flash `ESP32-S3` profiles with ESP-IDF `v6.1.1` in the [Deployment & Build Guide](/internals/deployment-guide)
- Flash prebuilt binaries directly in your browser using [WebSerial / WebDFU Recovery](/guide/firmware-and-recovery)
