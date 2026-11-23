# Research Report 02: ESP32-S3 (`ESP32-S3-N16R8`) TinyUSB Composite HID+CCID, 0.92" OLED, and RTC Sleep

**Date:** 2026-11-23
**Local Host Verification:** `/home/arcrek/esp/esp-idf` (`v6.1.1`):
- `SOC_USB_OTG_SUPPORTED = 1` (`/home/arcrek/esp/esp-idf/components/soc/esp32s3/include/soc/soc_caps.h:53`)
- `esp_lcd_panel_ssd1306.h` (`/home/arcrek/esp/esp-idf/components/esp_lcd/include/esp_lcd_panel_ssd1306.h`)
- `i2c_master.h` (`/home/arcrek/esp/esp-idf/components/esp_driver_i2c/include/driver/i2c_master.h`; legacy `driver/i2c.h` removed in v6.1.1)

## Key Findings

1. **TinyUSB Composite (`CTAPHID` + `CCID`):**
   - Upstream TinyUSB has **NO `CFG_TUD_CCID` macro**.
   - Use `CFG_TUD_HID=1` (`TUD_HID_REPORT_DESC_FIDO_U2F(64)` **without** `HID_REPORT_ID`, sending via `tud_hid_n_report(0, 0, buf, 64)`) for Interface 0 (`0x03` HID).
   - Register a custom `usbd_class_driver_t` via `usbd_app_driver_get_cb()` (`#include "device/usbd_pvt.h"`) matching `TUSB_CLASS_SMART_CARD` (`0x0B`) for Interface 1 (with 54-byte `0x21` Smart Card Class Descriptor advertising **Short + Extended APDU exchange level `0x00040040`**).
   - Device descriptor uses `bDeviceClass = 0x00, bDeviceSubClass = 0x00, bDeviceProtocol = 0x00` (per-interface discovery).

2. **ESP32-S3 DWC2 Endpoint & FIFO Budget:**
   - Synopsys DWC2 OTG has **1 KB total FIFO RAM** and max **5 active IN endpoints with dedicated TX FIFOs** (including `EP0 IN`).
   - Allocation: `EP0` (`0x00/0x80`), CTAPHID (`0x01/0x81`), CCID Bulk (`0x02/0x82`), CCID Slot Notify (`0x83`) = **4 IN, 3 OUT**.
   - Must set `CONFIG_TINYUSB_CDC_ENABLED=n` and `CONFIG_TINYUSB_MSC_ENABLED=n`; use hardware `UART0` (`GPIO43/44`) for debug console logging.

3. **`0.92"` SSD1306 (`128x32`, `0x3C`) via `esp_lcd`:**
   - Pass `esp_lcd_panel_ssd1306_config_t { .height = 32 }` via `.vendor_config` so MUX (`0x1F`) and COM pins (`0x02`) match `128x32` panels; set `.dc_bit_offset = 6` in `esp_lcd_panel_io_i2c_config_t`.
   - Call `esp_lcd_panel_disp_on_off(panel, false)` (`0xAE`) before deep sleep to drop OLED current to `<10 uA`.

4. **Conflict-Free `ESP32-S3-N16R8` Pin Map:**
   - **FORBIDDEN:** `GPIO26–32` (SPI Flash) and **`GPIO33–37` (8 MB Octal PSRAM)**; `GPIO19/20` (USB D-/D+); `GPIO0/3/45/46` (Strapping — `GPIO45` controls `VDD_SPI`).
   - **Valid RTC GPIOs (`ext0`/`ext1`):** `GPIO0–GPIO21` only.
   - **Assigned Pins:** `GPIO1` (`BTN_OK` + RTC `ext0` wake), `GPIO2` (`BTN_UP`), `GPIO4` (`BTN_DOWN`), `GPIO7` (`BTN_BACK`), `GPIO5` (`VBAT_ADC` `ADC1_CH4`), `GPIO6` (`VBUS_SENSE` to inhibit deep sleep when USB 5V is attached), `GPIO8/GPIO9` (`I2C0 SDA/SCL` shared by `0.92"` OLED `0x3C` and Phase-4 `SE050` `0x48`), `GPIO10` (`SE050_ENA`), `GPIO11/12/13/14/15/16` (`SPI2 TRF7970A` + `IRQ` + `EN`), `GPIO17/18/21` (`UART1 ZW111 TX/RX` + `TOUCH_OUT` RTC + `PWR_EN`), `GPIO43/44` (`UART0` debug).
