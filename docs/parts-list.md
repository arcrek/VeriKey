# Hardware Parts List (BOM — Core Baseline)

This document lists the physical hardware components required for the **core baseline (`main` / `thesis`)** of **VeriKey** (`ESP32-S3-N16R8` headless USB-C + `Infineon OPTIGA™ Trust M`), plus deferred multifunction peripherals moved to branch `v2`.

For compile-time-enforced GPIO assignments and forbidden-pin guards, see the executable owner [`../main/board_pins.h`](../main/board_pins.h). For configurable hardware parameters, see [`../main/Kconfig.projbuild`](../main/Kconfig.projbuild).

---

## 1. Active Core Baseline Hardware BOM (Minimal Headless USB-C)

This is the **complete** physical BOM for the `main` / `thesis` baseline (`CONFIG_VERIKEY_HEADLESS_DEVKIT=y` + `OPTIGA Trust M`):

| Qty | Part | Specification / Wiring | Role & Hardware Constraints |
|---:|---|---|---|
| **2–3** | **`ESP32-S3-N16R8` DevKit** | `16 MB` QIO Flash at `80 MHz`; Octal PSRAM **permanently disabled** (`CONFIG_SPIRAM=n`). Uses onboard `BOOT` (`GPIO0`) as `BTN_OK` (Fresh-Edge UP) and onboard LED (`CONFIG_VERIKEY_HEADLESS_LED_GPIO`). | **Buy at least 2 boards:** keep 1 un-fused board for daily development/debugging and reserve 1 dedicated demo board for one-way eFuse hardening (`RSA-3072` Secure Boot v2, Flash/NVS Encryption, JTAG disable). |
| **1–2** | **`Infineon OPTIGA™ Trust M` (`SLS32AIA010ML`)** | **Adafruit PID 4351** STEMMA QT breakout wired to dedicated `I2C_NUM_1`: `VIN/3Vo -> 3.3 V`, `GND -> GND`, `SDA -> GPIO41`, `SCL -> GPIO42` (`0x30`), `RST -> GPIO10` (active-low). | Hardware Root-of-Trust (Shielded I²C `0xE140`, TRNG, Monotonic Counter `0xE120`), Factory Cert Attestation (`0xE0E0`), and On-Chip Digital Sign (`0xE0F2`/`0xE0FC` + X.509 `0xE0E1`). On-board I²C pull-ups are already populated; do not stack redundant low-value pull-ups. **Phase 1 wiring warning:** do not wire `GPIO10` until Core Phase 1 updates [`../components/verikey_ui/session_power.c`](../components/verikey_ui/session_power.c) and [`../main/board_pins.h`](../main/board_pins.h) (shipped Phase 1 code currently drives `GPIO10` LOW). |
| **1–2** | **USB-C Data Cable(s)** | Native USB OTG port (`GPIO19/20`) for PC + direct USB-C ↔ USB-C mobile FIDO2/WebUSB; optional second cable on `UART0` (`GPIO43/44`) for debug console logs. | Powers the device directly from the host (no LiPo battery required). |
| **1** | **Jumper Wires / Pull-Up Resistor** | 5× jumper leads (`3.3 V`, `GND`, `GPIO41`, `GPIO42`, `GPIO10`) + `10 kΩ–100 kΩ` pull-up on `GPIO10` (`TRUSTM_RST`) if not populated on the breakout. | Active-low `TRUSTM_RST` must remain **HIGH** during normal operation. Never fit a pull-down on `GPIO10` for `OPTIGA Trust M`. |

---

## 2. Deferred Peripherals (Moved to Branch `v2` — Future Work)

The parts below belong to the 4-phase multifunction expansion roadmap on branch **`v2`** ([`../plans/261123-0212-verikey-multifunction-security-key/`](../plans/261123-0212-verikey-multifunction-security-key/)) and are **intentionally omitted** from the `main` / `thesis` baseline to minimize hardware risk and keep the device strictly air-gapped and USB-C powered:

- **`0.92"` SSD1306 OLED (`I2C_NUM_0`, `GPIO8/9`) & 4 External Tactile Buttons (`GPIO1/2/4/7`):** Replaced on the core baseline by onboard `BOOT` (`GPIO0`) Fresh-Edge UP + onboard status LED (`CONFIG_VERIKEY_HEADLESS_DEVKIT=y`).
- **LiPo Battery, Charging Path, `VBAT_ADC` (`GPIO5`), & `VBUS_SENSE` (`GPIO6`) Dividers:** Omitted because the core baseline runs exclusively over USB-C bus power (desktop + mobile USB-C OTG).
- **`HLK-ZW111` Capacitive Fingerprint Sensor & Load Switch (`v2` Phase 2):** Deferred to branch `v2`.
- **`TI TRF7970A` 13.56 MHz NFC Transceiver (`v2` Phase 3):** Deferred to branch `v2`.

---

## 3. Explicitly Excluded / Superseded Parts

- **BLE Radio / Battery-Powered Wireless Mode:** Rejected on the core baseline (Android/iOS discontinued CTAP-BLE; iOS lacks Web Bluetooth; headless BLE pairing degrades to MITM-prone Just Works; adds radio attack surface).
- **`ATECC608B`:** Excised — lacks the algorithm/slot flexibility required for VeriKey's cryptographic boundary.
- **Bare `NXP EdgeLock SE050` (`0.4 mm` HX2QFN20):** Superseded by `Infineon OPTIGA™ Trust M` (`SLS32AIA010ML` / Adafruit PID 4351) due to retail availability and hand-solderability.
- **External Octal PSRAM (on `ESP32-S3-N16R8`):** Present on the module package, but permanently disabled in firmware (`CONFIG_SPIRAM=n`) to prevent heap secrets from crossing external `GPIO33–37` traces.
