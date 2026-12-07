# DIY Hardware: BOM & Wiring Guide

VeriKey runs on an **`ESP32-S3-N16R8`** module (`16 MB` QIO Flash at `80 MHz`, with on-package `8 MB` Octal PSRAM permanently disabled via `CONFIG_SPIRAM=n` so cryptographic material never touches external `GPIO33–37` traces).

You can build VeriKey in two shipped firmware profiles from the same source tree:

1. **Bare Devkit (`headless-devkit` — Primary `main` / `thesis` Baseline)** — Minimal USB-C setup on a stock `ESP32-S3-N16R8` development board (`CONFIG_VERIKEY_HEADLESS_DEVKIT=y`) paired with `Infineon OPTIGA™ Trust M` (`SLS32AIA010ML` / Adafruit PID 4351). Uses the onboard `BOOT` button (`GPIO0`) as `BTN_OK`, logs UI events to `UART0` (`GPIO43/44`), and runs over USB-C bus power.
2. **Full Hardware (`full-hardware` — Moved to Branch `v2`)** — Standalone, battery-powered build (`CONFIG_VERIKEY_HEADLESS_DEVKIT=n`) with a `0.92"` monochrome `SSD1306` OLED, 4 tactile RTC buttons, and a `3.7 V` LiPo + USB-C power path, alongside the `v2` expansion roadmap (`HLK-ZW111` fingerprint, `TI TRF7970A` NFC).

## Key Hardware Components

| Profile | Component | Key Specification |
|---|---|---|
| **Bare Devkit** | `ESP32-S3-N16R8` Dev Board | `16 MB` QIO Flash, native USB OTG on `GPIO19/20`, `CONFIG_SPIRAM=n` |
| **Bare Devkit** | USB-C Data Cable | Connected to native USB OTG (`GPIO19/20`); optional 2nd cable on `UART0` (`GPIO43/44`) for logs |
| **Full Hardware** | `0.92"` Monochrome OLED | `128×32` `SSD1306` I²C (`0x3C`) on dedicated exterior `I2C_NUM_0` (`GPIO8/9`) |
| **Full Hardware** | 4× Tactile Push-Buttons | Momentary active-low switches (`BTN_OK`, `BTN_UP`, `BTN_DOWN`, `BTN_BACK`) |
| **Full Hardware** | `3.7 V` LiPo + USB-C Power Path | Sensed via `VBAT_ADC` (`GPIO5`) and `VBUS_SENSE` (`GPIO6`) with required voltage dividers |

For exact wiring constraints and the full core vs `v2` peripheral breakdown (`OPTIGA Trust M` active on `main`/`thesis`; `HLK-ZW111` and `TI TRF7970A` deferred to branch `v2`), see the [Hardware Parts List (BOM)](/internals/parts-list).

## Verified GPIO Pin Map (`main/board_pins.h`)

All GPIO assignments below are enforced at compile time in [`main/board_pins.h`](https://github.com/arcrek/VeriKey/blob/main/main/board_pins.h).

### Shipped Phase 1 Pins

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

### Reserved Expansion Pins (Phases 2–4 — Drivers Not Yet Shipped)

| Phase | Subsystem | Signals & GPIOs |
|---|---|---|
| **Phase 2** | `HLK-ZW111` Fingerprint (`UART_NUM_1`) | `ZW_TX` `GPIO17`, `ZW_RX` `GPIO18`, `ZW_TOUCH_IRQ` `GPIO21`, `ZW_PWR_EN` `GPIO38` (`100 kΩ` PD) |
| **Phase 3** | `TI TRF7970A` NFC (`SPI2_HOST`) | `TRF_CS` `GPIO11`, `TRF_MOSI` `GPIO12`, `TRF_CLK` `GPIO13`, `TRF_MISO` `GPIO14`, `TRF_IRQ` `GPIO15`, `TRF_EN` `GPIO16` (`100 kΩ` PD) |
| **Phase 4** | Internal Secure Element (`I2C_NUM_1`) | `SE050_ENA` / `TRUSTM_RST` `GPIO10`, `SE050_SDA` `GPIO41`, `SE050_SCL` `GPIO42` |

::: warning Forbidden GPIOs (Compile-Time Guarded)
Do not wire peripherals to strapping pins (`GPIO0`, `GPIO3`, `GPIO45`, `GPIO46` — except `GPIO0` as `BTN_OK` in `headless-devkit`), native USB (`GPIO19–20`), internal QIO SPI Flash (`GPIO26–32`), or Octal PSRAM package pins (`GPIO33–37`).
:::

## Next Steps

- Review exact passive values and wiring warnings in the [Full Hardware Parts List (BOM)](/internals/parts-list)
- Build and flash either profile with ESP-IDF `v6.1.1` in the [Deployment & Build Guide](/internals/deployment-guide)
- Flash prebuilt binaries directly in your browser using [WebSerial Recovery](/guide/firmware-and-recovery)
