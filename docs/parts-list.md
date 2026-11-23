# Hardware Parts List (BOM)

This document lists the physical hardware components, breakouts, and required passive parts for **VeriKey**, separated by build profile and implementation phase.

For compile-time-enforced GPIO assignments and forbidden-pin guards, see the executable owner [`../main/board_pins.h`](../main/board_pins.h). For configurable hardware parameters (OLED geometry/address, headless devkit mode), see [`../main/Kconfig.projbuild`](../main/Kconfig.projbuild).

---

## 1. Bare-Devkit Bring-Up (`headless-devkit` Profile — Shipped)

Minimum hardware required to build, flash, and validate the Phase 1 USB Composite stack (`CTAPHID` + `CCID` + `WebUSB`) using `sdkconfig.defaults;sdkconfig.devkit` (`CONFIG_VERIKEY_HEADLESS_DEVKIT=y`):

| Qty | Part | Specification / Notes | Executable Owner |
|---:|---|---|---|
| 1 | **Main MCU Board** | `ESP32-S3-N16R8` development board (`16 MB` QIO Flash at `80 MHz`). On-package `8 MB` Octal PSRAM is **permanently disabled** (`CONFIG_SPIRAM=n`) so cryptographic material never spills onto `GPIO33–37`. Uses onboard `BOOT` (`GPIO0`) as `BTN_OK`. | [`../sdkconfig.defaults`](../sdkconfig.defaults), [`../sdkconfig.devkit`](../sdkconfig.devkit) |
| 1–2 | **USB-C Data Cable(s)** | Native USB OTG port (`GPIO19/20`) for FIDO2/CCID/WebUSB enumeration and WebSerial ROM recovery; optional second cable on `UART0` (`GPIO43/44`) for debug logs. | [`../main/board_pins.h`](../main/board_pins.h) |

---

## 2. Full Hardware Core & UI (`full-hardware` Profile — Shipped)

Additional parts required for standalone, battery-powered Phase 1 operation (`CONFIG_VERIKEY_HEADLESS_DEVKIT=n`):

| Qty | Part | Specification / Notes | Executable Owner |
|---:|---|---|---|
| 1 | **`0.92"` Monochrome OLED** | `128×32` `SSD1306` I²C module at `0x3C` on dedicated exterior `I2C_NUM_0` (`GPIO8/9`). `128×64` height and `SH1106` column offset (`2 px`) are configurable via Kconfig. | [`../components/verikey_ui/oled_ssd1306.c`](../components/verikey_ui/oled_ssd1306.c), [`../main/Kconfig.projbuild`](../main/Kconfig.projbuild) |
| 4 | **Tactile Push-Buttons** | Momentary active-low switches for `BTN_OK` (`GPIO1`, RTC `ext0` deep-sleep wake), `BTN_UP` (`GPIO2`), `BTN_DOWN` (`GPIO4`), and `BTN_BACK` (`GPIO7`). | [`../components/verikey_ui/input_buttons.c`](../components/verikey_ui/input_buttons.c) |
| 1 | **LiPo Battery & USB-C Power Path** | `3.7 V` rechargeable LiPo cell (sensed via `VBAT_ADC` on `GPIO5` / `ADC1_CH4`) with `5 V -> 3.3 V` charging/regulation and `VBUS_SENSE` (`GPIO6`, RTC `ext1` wake) to inhibit deep sleep while plugged in. | [`../components/verikey_ui/session_power.c`](../components/verikey_ui/session_power.c) |

---

## 3. Planned Peripheral Expansion Modules (Phases 2–4 — Not Yet Shipped)

> **Authority Note:** Pin reservations exist in [`../main/board_pins.h`](../main/board_pins.h), but firmware drivers for these modules have not yet landed on `main`. See [`./project-roadmap.md`](./project-roadmap.md) and [`../plans/261123-0212-verikey-multifunction-security-key/plan.md`](../plans/261123-0212-verikey-multifunction-security-key/plan.md).

| Phase | Qty | Part | Specification / Interface | Why / Hardware Constraints |
|---|---:|---|---|---|
| **Phase 2** | 1 | **`HLK-ZW111` Fingerprint Module** | Capacitive sensor on `UART_NUM_1` (`57600 8N1`, `GPIO17/18`) + `TOUCH_OUT` RTC IRQ (`GPIO21`) | On-module `1:N` matching (`PS_UpChar`/`PS_UpImage` excluded). Drive `GPIO17/18` low/input before cutting power to prevent ESD diode back-powering. |
| **Phase 2** | 1 | **Active-High High-Side Load Switch IC** | Controlled by `ZW_PWR_EN` (`GPIO38`) | Cuts `HLK-ZW111` standby current during deep sleep (`gpio_hold_en` LOW + external `100 kΩ` pull-down). If using a discrete P-MOSFET instead, add an N-MOSFET/NPN low-side pre-driver; never drive a bare P-MOSFET gate directly from active-LOW-held `GPIO38` (it would stay ON in sleep). |
| **Phase 3** | 1 | **`TI TRF7970A` NFC Breakout** | `13.56 MHz` transceiver, strapped for 4-wire SPI on `SPI2_HOST` (`GPIO11–14`) + `TRF_IRQ` (`GPIO15`) + `TRF_EN` (`GPIO16`) | Supports `ISO14443-3A` (4B/7B UID) and `ISO-DEP` (`ISO14443-4`) only; no `125 kHz` LF or MIFARE Classic Crypto-1. |
| **Phase 4** | 1 | **`Infineon OPTIGA™ Trust M` (`SLS32AIA010ML`)** | `PG-USON-10` on **Adafruit PID 4351** STEMMA QT breakout, dedicated internal `I2C_NUM_1` (`GPIO41/42`, `0x30`) + `GPIO10` active-low `TRUSTM_RST` | Physically isolated from exterior OLED `I2C_NUM_0`. Supersedes bare `NXP SE050` for retail sourcing and solderability. **Hardware prep:** cut the Adafruit 4351 Power LED jumper (eliminates `1–3 mA` drain), keep `VIN` tied to `3.3 V` for native Hibernate (`< 2.5 µA`), and do not stack extra low-value I²C pull-ups (already populated on the breakout). |

---

## 4. Required Passives & Electrical Rules

These discrete values cannot be inferred from firmware source alone and are required for safe ADC levels, deep-sleep current (`< 50 µA` target), and bus integrity:

| Circuit | Parts Required | Purpose / Constraint |
|---|---|---|
| **`VBAT_ADC` Divider (`GPIO5`)** | `2× 470 kΩ` resistors + `100 nF` capacitor | Halves `3.7–4.2 V` LiPo into `ADC1_CH4` range with minimal quiescent drain and RC noise filtering. |
| **`VBUS_SENSE` Divider (`GPIO6`)** | `1× 10 kΩ` (`VBUS 5 V -> GPIO6`) + `1× 15 kΩ` (`GPIO6 -> GND`) *(or `100 kΩ` top / `150 kΩ` bottom only if internal PD is disabled)* | Scales `5 V` USB VBUS to `~2.7 V` (`> 2.475 V` `V_IH`) while accounting for the ~`45 kΩ` internal pull-down enabled on `GPIO6` in [`../components/verikey_ui/session_power.c`](../components/verikey_ui/session_power.c). Using `100 kΩ / 150 kΩ` with internal PD enabled drops `GPIO6` to `~1.3 V` and breaks `ext1` USB plug-in wake. |
| **Button Pull-Ups (`GPIO1, 2, 4, 7`)** | `1× 10 kΩ` (required on `BTN_OK` `GPIO1`; optional `3× 10 kΩ` on `GPIO2/4/7`) | Ensures reliable active-low wake on `RTC_GPIO1` across deep sleep alongside `rtc_gpio_pullup_en`. |
| **Exterior OLED I²C (`I2C_NUM_0`)** | `2× 4.7 kΩ` pull-ups on `GPIO8/9` | Required if the `0.92"` OLED module does not include on-board I²C pull-ups. |
| **Peripheral Sleep Pull-Downs** | `2× 100 kΩ` pull-downs on `TRF_EN` (`GPIO16`) and `ZW_PWR_EN` (`GPIO38`) | Holds NFC and fingerprint power enables low during deep sleep and reset. |
| **Trust M Reset Pull-Up (Phase 4)** | `10 kΩ–100 kΩ` pull-up on `GPIO10` (`TRUSTM_RST`) if not populated on breakout | Active-low `RST` must stay **HIGH** in active and Hibernate states (`rtc_gpio_hold_en`); **do not** fit a `100 kΩ` pull-down on `GPIO10` for `OPTIGA Trust M`. **Phase 1 wiring warning:** do not wire `GPIO10` or this pull-up until Phase 4 updates [`../components/verikey_ui/session_power.c`](../components/verikey_ui/session_power.c) and [`../main/board_pins.h`](../main/board_pins.h), because shipped Phase 1 firmware still drives `GPIO10` (`VERIKEY_PIN_SE050_ENA`) LOW and latches it LOW in deep sleep. |

---

## 5. Explicitly Excluded / Superseded Parts

- **`ATECC608B`:** Excised — lacks the algorithm/slot flexibility required for VeriKey's cryptographic boundary.
- **Bare `NXP EdgeLock SE050` (`0.4 mm` HX2QFN20):** Superseded by `Infineon OPTIGA™ Trust M` (`SLS32AIA010ML` / Adafruit PID 4351) due to retail availability and hand-solderability (see [`../plans/261123-0212-verikey-multifunction-security-key/phase-04-nxp-se050-cutover-and-hardening.md`](../plans/261123-0212-verikey-multifunction-security-key/phase-04-nxp-se050-cutover-and-hardening.md)).
- **External Octal PSRAM (on `ESP32-S3-N16R8`):** Present on the module package, but permanently disabled in firmware (`CONFIG_SPIRAM=n`) to prevent heap secrets from crossing external `GPIO33–37` traces.
