---
phase: 1
title: "Phase 1: Bare ESP32-S3 USB Composite, CanoKey Core & 0.92\" UI"
status: completed
priority: P1
effort: 24h
dependencies: []
---

# Phase 1: Bare ESP32-S3 USB Composite, CanoKey Core & 0.92" UI

## Goal

Bring up a zero-setup USB Composite security token (`VID:PID 0x20A0:0x42D4`: `FIDO2 CTAPHID` + `CCID OpenPGP v3.4, NIST PIV & OATH`) on a bare `ESP32-S3-N16R8` board under local **ESP-IDF v6.1.1** (`espressif/esp_tinyusb: "^3.0.0"`), complete with the `0.92"` (`128×32`) paginated OLED UI (`I2C_NUM_0`), 4-button navigation, `AES-256-GCM` record-wrapped LittleFS storage (`CONFIG_PARTITION_TABLE_OFFSET=0x10000` + `nvs_keys`), and the `verikey_crypto_hal` Key-Reference Envelope (including `import`/`delete` hooks) backed in Phase 1 by PSA Crypto (`mbedTLS 4.1.1`) + standalone C Curve25519/Ed25519.

## Context & Research Links

- [Plan Overview](./plan.md)
- [Research 01: Porting `canokey-core` to ESP-IDF](./research/researcher-01-canokey-core-porting.md)
- [Research 02: ESP32-S3 TinyUSB Composite, 0.92" OLED & RTC GPIO](./research/researcher-02-esp32s3-usb-hardware.md)

## Key Insights (Verified vs. Unverified)

<!-- Red-Team Session 1: Applied Findings #1, #3, #5, #7, #8, #9, #10, #11, #12 -->
<!-- Updated: Validation Session 1 - Pinned esp_tinyusb ^3.0.0, set default VID:PID 0x20A0:0x42D4, removed on-device button PIN -->
1. **Local ESP-IDF `v6.1.1`, `TF-PSA-Crypto` (`mbedTLS 4.1.1`) & Split Driver Components (VERIFIED):**
   - `/home/arcrek/esp/esp-idf` is `v6.1.1` bundling `MBEDTLS_VERSION_STRING "4.1.1"` (`/home/arcrek/esp/esp-idf/components/mbedtls/mbedtls/include/mbedtls/build_info.h:39`), `psa/crypto.h`, and `mbedtls_platform_zeroize` (`/home/arcrek/esp/esp-idf/components/mbedtls/mbedtls/tf-psa-crypto/include/mbedtls/platform_util.h:159`).
   - **Ed25519 gap in `TF-PSA-Crypto`:** `/home/arcrek/esp/esp-idf/components/mbedtls/mbedtls/tf-psa-crypto/drivers/builtin/src/psa_crypto_ecp.c:44-91` lacks `PSA_ECC_FAMILY_TWISTED_EDWARDS`. Therefore, `verikey_crypto_psa.c` routes P-256/P-384, RSA, AES, and SHA-256/512 to `psa/crypto.h`, while keeping `canokey-crypto`'s standalone C `ed25519` / `x25519` / `sha512` sources active for Curve25519/Ed25519 in Phases 1–3.
   - **Granular `esp_driver_*` CMake components:** In `v6.1.1`, `/home/arcrek/esp/esp-idf/components/driver/CMakeLists.txt:10-50` stripped `esp_driver_spi`, `esp_driver_uart`, and public `esp_driver_gpio` (`driver/i2c.h` remains only with an EOL deprecation `#pragma`). Every VeriKey component must declare explicit `REQUIRES` (`esp_driver_i2c`, `esp_driver_gpio`, `esp_driver_uart`, `esp_driver_spi`, `esp_adc`, `esp_lcd`), never legacy `driver`.
2. **`espressif/esp_tinyusb: "^3.0.0"`, `0x20A0:0x42D4` VID:PID & DWC2 Endpoint Budget (VERIFIED):**
   - ESP-IDF `v6.1.1` pairs with **`espressif/esp_tinyusb: "^3.0.0"`**, which bundles TinyUSB (`0.21.x`) internally as a submodule (no separate `espressif/tinyusb` entry needed) and emits `TINYUSB_EVENT_SUSPENDED` / `TINYUSB_EVENT_RESUMED` events.
   - Defaulting USB `VID:PID` to **`0x20A0:0x42D4`** (CanoKey's registered open-source ID, overridable via `CONFIG_VERIKEY_USB_VID`/`PID` with `"VeriKey"` USB product strings) matches pre-installed `/etc/libccid_Info.plist` and `udev` `uaccess` rules on Linux (`pcscd`/`gpg`/`OpenSC`) while working natively on Windows and macOS.
   - `SOC_USB_OTG_SUPPORTED = 1` (`soc_caps.h:53`): Synopsys DWC2 supports max **5 IN endpoints with dedicated TX FIFOs** sharing **1 KB FIFO RAM**. Disabling CDC/MSC keeps VeriKey at **4 IN (`0x80, 0x81, 0x82, 0x83`) / 3 OUT (`0x00, 0x01, 0x02`)**.
   - Upstream TinyUSB has no `CFG_TUD_CCID`. Interface 0 (`CTAPHID`) uses `CFG_TUD_HID=1` (`TUD_HID_REPORT_DESC_FIDO_U2F(64)` with **no** `HID_REPORT_ID`), and Interface 1 (`CCID` `0x0B`) registers `usbd_class_driver_t` via `usbd_app_driver_get_cb()`.
   - Because `usbd_edpt_xfer()` is not thread-safe outside `tud_task()`, **`usb_task` runs separately from `canokey_task`** and owns all endpoint transfers—including transmitting 10-byte CCID `RDR_to_PC_DataBlock` Time Extensions (`bStatus = 0x80`) every `1.5 s` via task notification while `canokey_task` runs slow RSA/SE050 operations.
3. **Partition Table, Flash Encryption Physics & External PSRAM Disable (VERIFIED):**
   - Setting raw hardware `PART_FLAG_ENCRYPTED` on LittleFS (`0x83`) corrupts LittleFS because `esp_flash_encrypt_region()` writes `XTS-AES(0xFF)` ciphertext across erased pages, causing subsequent un-erased NOR appends (`1->0`) to corrupt metadata CRCs (`flash_encrypt.c:617-704`, `partition_target.c:46-58`). Instead: set `CONFIG_PARTITION_TABLE_OFFSET=0x10000` (fits Secure Boot v2 bootloader), set `CONFIG_ESP_COREDUMP_ENABLE_TO_NONE=y` (never dump DRAM stacks to flash), add `4 KB` `nvs_keys` (`0x04`, `encrypted`), enable `CONFIG_NVS_ENCRYPTION=y` on unflagged `nvs`, keep `canokey_lfs` (`0x83`) unflagged at the raw flash layer, and encrypt sensitive LittleFS records via `AES-256-GCM` keyed from an `nvs_keys`-protected NVS master key.
   - Set **`CONFIG_SPIRAM=n`** in `sdkconfig.defaults` while keeping `GPIO26–37` forbidden in `board_pins.h`: VeriKey uses `< 120 KB` of ESP32-S3's `512 KB` internal SRAM, and disabling `SPIRAM` guarantees `malloc()` never spills PINs, APDUs, or `SCP03` buffers onto external `GPIO33–37` package pins (`Kconfig.spiram.common:62-87`).
4. **SAR ADC RNG vs. `ADC1` Exclusivity & Dual-I²C Isolation (VERIFIED):**
   - `bootloader_random_enable()` and `adc_oneshot` (`GPIO5` `ADC1_CH4`) conflict on `ADC_UNIT_1` (`bootloader_random.h:18-45`). Serialize access behind `sar_adc_rng_mutex`: keep `bootloader_random_enable()` active by default, and once per 60 s when idle lock the mutex -> `bootloader_random_disable()` -> read `ADC1_CH4` -> `bootloader_random_enable()`.
   - ESP32-S3 has two HP I²C controllers (`SOC_HP_I2C_NUM = 2`, `soc_caps.h:193`). Place exterior `0.92"` OLED (`0x3C`) on **`I2C_NUM_0` (`GPIO8/GPIO9`, `.transaction_timeout_ms = 50`)** and reserve **`I2C_NUM_1` (`GPIO41/GPIO42`)** exclusively for internal `NXP SE050` (`0x48`) in Phase 4 so OLED ribbon faults/probes can never hang or observe `SE050`.
5. **Bench / Checkout Confirmations (`[UNVERIFIED]`):**
   - `[UNVERIFIED]` Physical `0.92"` OLED controller IC (`SSD1306` vs `SSD1315`/`SH1106`) and pixel matrix (`128×32` vs `128×64`); configurable via `CONFIG_VERIKEY_OLED_HEIGHT` (`32` default) and `CONFIG_VERIKEY_OLED_X_OFFSET` (`0` default).

## Load-Bearing Assumptions & Extension Trace

<!-- Red-Team Session 1: Applied Findings #2, #4 -->
### Extension Trace (`verikey_crypto_hal`: Phase 1 PSA + C-Ed25519 → Phase 4 NXP SE050 Hardware)
- **Stable Contract:**
  1. Strong overrides of `canokey-crypto` weak symbols (`ecc_generate`, `ecdsa_sign`, `ecdh`, `rsa_generate_key`, `rsa_private`, `hmac_sha1`, `hmac_sha256`, `random32`, `random_buffer`).
  2. Thin lifecycle hooks added in `components/canokey_port/applet_hooks.c` (`verikey_crypto_import_key`, `verikey_crypto_delete_key`, `verikey_crypto_wrap_ephemeral`, and boot-time orphan reconciliation) wired into `applets/{openpgp,piv,ctap}` key-import (`gpg keytocard` / PIV `PUT DATA`), key-overwrite, RK-delete, and factory-reset paths; **`applets/admin` (`AID A00000084700000001`, default PIN `"123456"`) is excluded from compilation** (local factory reset runs via the OLED menu with multi-step confirmation + `ZW111` match in Phase 2+).
- **Key-Reference Envelope Format (32 bytes):**
  - Bytes `0..7`: ASCII magic `"VKSE050\0"`
  - Bytes `8..11`: Big-endian `uint32_t se050_object_id`
  - Bytes `12..31`: `HMAC-SHA256(persistent_envelope_mac_key, object_id || applet_id || slot_or_rpid_hash)[0..19]`, where `persistent_envelope_mac_key` is a 256-bit random secret persisted in `nvs_keys`-encrypted NVS (or derived via ESP32-S3 hardware `HMAC_UP` eFuse `esp_hmac_calculate()`, `soc_caps.h:81`).
  - **RSA Layout Rule:** For `rsa_key_t`, write the 32-byte `"VKSE050\0"` envelope into private prime field `rsa_key_t.p` (zeroing `q, dp, dq, qinv`) while keeping public modulus `n` and exponent `e` intact for OpenPGP/PIV public-key reads.

## Requirements

### Functional
- [x] Initialize Git repo in `/home/arcrek/workspace/VeriKey` and vendor `external/canokey-core` (submodules `canokey-crypto`, `littlefs`, `tinycbor`), excluding `applets/admin` from `CMakeLists.txt`.
- [x] Enumerate Full-Speed USB Composite (`VID:PID 0x20A0:0x42D4` default, Kconfig-configurable, `bDeviceClass = 0x00`): Itf 0 = `CTAPHID` (`0x03`, 64B raw IN/OUT, no Report ID), Itf 1 = `CCID` (`0x0B`, 54B descriptor advertising Short+Extended APDU `0x00040040`), serviced by dedicated `usb_task` issuing thread-safe `bStatus = 0x80` CCID Time Extensions while `canokey_task` executes applets under an **exclusive full-session transport lease**.
- [x] Implement `0.92"` (`128×32`) paginated 3-line OLED driver (`I2C_NUM_0` on `GPIO8/GPIO9`, `.transaction_timeout_ms = 50`) + 4-button navigation (`GPIO1` `BTN_OK`, `GPIO2` `BTN_UP`, `GPIO4` `BTN_DOWN`, `GPIO7` `BTN_BACK`) supporting:
  - **No on-device Cold-Boot button PIN** (authentication uses standard host-side FIDO2 `ClientPIN`, OpenPGP `PW1`/`PW3`, and PIV `PIN` retry-counted in `canokey-core`, plus physical user confirmation).
  - Per-slot touch policy enforcement: `FIDO2`, `OpenPGP PSO:CDS`, and `PIV 9C` prompt OLED `"Confirm? [OK/BACK]"` in Phase 1 (upgraded to `ZW111` fingerprint scan in Phase 2), while `PIV 9A/9D` respect cached/PIN-gated policies so headless macOS/Windows logins succeed without per-APDU stalls.
  - 5-minute idle applet session auto-clear (`applets_poweroff()` clears cached `PW1`/PIV `PIN` verification state in `DRAM_ATTR` after 5 minutes of signing inactivity even while `VBUS_SENSE == 1`).
  - Mutex-serialized battery monitor (`GPIO5` `ADC1_CH4` via `sar_adc_rng_mutex` once per 60 s) and `VBUS_SENSE` (`GPIO6`).
- [x] Support a reversible **bare-devkit milestone profile** via `CONFIG_VERIKEY_HEADLESS_DEVKIT` (default `n`; enabled via `sdkconfig.devkit` overlay) so a bare `ESP32-S3-N16R8` devkit runs the full USB Composite stack before wiring external peripherals:
  - Map `BTN_OK` to the onboard `BOOT` button (`GPIO0`, `GPIO_MODE_INPUT` + `GPIO_PULLUP_ENABLE`, never driven as output) and relax the `GPIO0` `_Static_assert` **only** when `CONFIG_VERIKEY_HEADLESS_DEVKIT=y`.
  - Require a **fresh debounced press edge** (`30–50 ms`) *after* the prompt opens (ignoring an already-held button); short press confirms UP (`FIDO2`, `OpenPGP PSO:CDS`, `PIV 9C`), timeout (`15–30 s`) or host CTAPHID cancel rejects, while `usb_task` continues emitting `CTAPHID_KEEPALIVE` (`STATUS_UPNEEDED = 0x02`).
  - Stub OLED output to `UART0` logs (`ESP_LOGI`) plus an optional Kconfig-selectable status LED (`CONFIG_VERIKEY_HEADLESS_LED_GPIO`, default `-1` disabled; never hardcode `GPIO38`).
  - Treat the board as always USB-powered (`vbus_present = true`), skipping floating `GPIO6` (`VBUS_SENSE`) and `GPIO5` (`VBAT_ADC`) deep-sleep checks while keeping the 5-minute idle `applets_poweroff()` PIN-cache clear active.
- [x] Implement signed vendor CTAPHID firmware-update receiver stub (`verikey_ota.c`) + `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` so Dual-OTA partitions have an authenticated USB update & rollback path without needing CDC/DFU endpoints.

### Non-Functional
- [x] Set `CONFIG_PARTITION_TABLE_OFFSET=0x10000`, `CONFIG_ESP_COREDUMP_ENABLE_TO_NONE=y`, `CONFIG_SPIRAM=n`, `CONFIG_ESP_TASK_WDT_TIMEOUT_S=60`, and `CONFIG_ESP_TASK_WDT_PANIC=y` (registering `esp_register_shutdown_handler` to zeroize `DRAM_ATTR` applet PIN caches on panic/reset).
- [x] Configure deep sleep (entered only when `VBUS_SENSE == 0` and idle timer expires): send OLED `0xAE` (`esp_lcd_panel_disp_on_off(panel, false)`), call `applets_poweroff()`, hold peripheral enable pins low (`gpio_hold_en` + `gpio_deep_sleep_hold_en` / `rtc_gpio_hold_en` on `GPIO10, 16, 38` backed by external `100 kΩ` pull-downs), enable `rtc_gpio_pullup_en(GPIO_NUM_1)` + `esp_sleep_enable_ext0_wakeup(GPIO_NUM_1, 0)` (`BTN_OK` low), **and** enable `esp_sleep_enable_ext1_wakeup_io(BIT64(GPIO_NUM_6), ESP_EXT1_WAKEUP_ANY_HIGH)` so plugging in USB `5V` wakes VeriKey immediately.

## Architecture & Pin Allocation (`board_pins.h`)

| Functional Signal | `ESP32-S3-N16R8` Pin | Peripheral / Domain | Hardware Pull / Hold Rule |
|---|---|---|---|
| `USB_DM` / `USB_DP` | `GPIO19` / `GPIO20` | Native USB OTG (`DWC2`) | Fixed USB PHY |
| `BTN_OK` (Wake / Confirm) | `GPIO1` | `RTC_GPIO1` (`ext0` low wake) | `rtc_gpio_pullup_en` + ext `10 kΩ` PU |
| `BTN_UP` / `BTN_DOWN` / `BTN_BACK` | `GPIO2` / `GPIO4` / `GPIO7` | `RTC_GPIO2,4,7` | Internal / ext `10 kΩ` PU |
| `VBAT_ADC` | `GPIO5` | `ADC1_CH4` (`sar_adc_rng_mutex`) | `2× 470 kΩ` divider + `100 nF` cap |
| `VBUS_SENSE` | `GPIO6` | `RTC_GPIO6` (`ext1` high wake) | `5V -> 3.0V` divider (`100k/150k`) |
| `OLED_I2C0_SDA` / `SCL` | `GPIO8` / `GPIO9` | `I2C_NUM_0` (`0x3C`, 50ms timeout) | `4.7 kΩ` PU to switched/3.3V |
| `SE050_ENA` | `GPIO10` | `RTC_GPIO10` (SE050 sleep) | Ext `100 kΩ` PD + `rtc_gpio_hold_en` |
| `TRF_CS / MOSI / CLK / MISO` | `GPIO11 / 12 / 13 / 14` | `SPI2_HOST` (`CPU0` IRAM) | Reserved P1 -> P3 |
| `TRF_IRQ` / `TRF_EN` | `GPIO15` / `GPIO16` | `RTC_GPIO15,16` | `GPIO16` ext `100 kΩ` PD + `rtc_gpio_hold_en` |
| `ZW_TX` / `ZW_RX` | `GPIO17` / `GPIO18` | `UART_NUM_1` (`57600 8N1`) | Set input/low before cutting `GPIO38` |
| `ZW_TOUCH_IRQ` / `ZW_PWR_EN` | `GPIO21` / `GPIO38` | `RTC_GPIO21` / Digital Switch | `GPIO38` ext `100 kΩ` PD + `gpio_hold_en` |
| `SE050_I2C1_SDA` / `SCL` | `GPIO41` / `GPIO42` | `I2C_NUM_1` (`0x48` dedicated!) | Internal short traces + `4.7 kΩ` PU |
| `DBG_UART0_TX` / `RX` | `GPIO43` / `GPIO44` | `UART_NUM_0` (`ESP_LOG*`) | Debug / signed recovery header |

*(Compile-time `_Static_assert` blocks `GPIO0, 3, 19, 20, 26..37, 45, 46` from peripheral reassignment; `GPIO0` is relaxed **only** for `BTN_OK` when `CONFIG_VERIKEY_HEADLESS_DEVKIT=y`.)*

## Deep Mode: File Inventory Table

| Action | File Path | Est. Size | Test Impact |
|---|---|---|---|
| Create | `CMakeLists.txt` | ~25 LOC | Top-level ESP-IDF `v6.1.1` project |
| Create | `sdkconfig.defaults` | ~75 LOC | `OFFSET=0x10000`, `SPIRAM=n`, `COREDUMP=NONE`, `NVS_ENCRYPTION=y`, `TWDT_PANIC=y` |
| Create | `sdkconfig.devkit` | ~5 LOC | Bare-devkit overlay setting `CONFIG_VERIKEY_HEADLESS_DEVKIT=y` |
| Create | `partitions.csv` | ~14 LOC | `nvs` (24K), `nvs_keys` (4K `encrypted`), `otadata`, `ota_0`/`ota_1` (2M), `canokey_lfs` (256K `0x83`) |
| Create | `main/idf_component.yml` | ~10 LOC | Pins `espressif/esp_tinyusb: "^3.0.0"` for ESP-IDF `v6.1.1` |
| Create | `main/CMakeLists.txt` | ~25 LOC | Explicit `REQUIRES` (`esp_driver_gpio`, `nvs_flash`, `app_update`) |
| Create | `main/Kconfig.projbuild` | ~75 LOC | `VERIKEY_HEADLESS_DEVKIT`, `VERIKEY_HEADLESS_LED_GPIO`, OLED height (`32`/`64`), USB VID/PID (`0x20A0:0x42D4`), sleep timers |
| Create | `main/board_pins.h` | ~95 LOC | Dual-I²C pin map + `_Static_assert` guards (`GPIO0` relaxed only in headless devkit mode) + deep-sleep hold mask |
| Create | `main/main.c` | ~120 LOC | Shutdown zeroize hook, NVS/LFS mount, separate `usb_task` & `canokey_task` |
| Create | `components/canokey_port/CMakeLists.txt` | ~95 LOC | Builds `canokey-core` (**excluding `applets/admin`**), `littlefs`, `tinycbor` |
| Create | `components/canokey_port/lfs_port.c` | ~165 LOC | `16B` aligned LittleFS + `AES-256-GCM` record wrapper keyed from NVS |
| Create | `components/canokey_port/device_port.c` | ~185 LOC | Exclusive transport session lease, per-slot UV policy, 5-min `applets_poweroff` |
| Create | `components/canokey_port/applet_hooks.c` | ~145 LOC | Thin `import`/`delete`/`wrap_ephemeral` hooks for `openpgp`, `piv`, `ctap`, `oath` |
| Create | `components/verikey_usb/CMakeLists.txt` | ~20 LOC | USB composite build |
| Create | `components/verikey_usb/usb_descriptors.c` | ~190 LOC | `0x20A0:0x42D4`, `bDeviceClass=0x00`, 64B CTAPHID, 54B CCID (`0x0B`) |
| Create | `components/verikey_usb/usb_ctaphid_bridge.c` | ~145 LOC | `usb_task` CTAPHID RX/TX + vendor OTA frame hook (`verikey_ota.c`) |
| Create | `components/verikey_usb/usb_ccid_driver.c` | ~260 LOC | `usbd_app_driver_get_cb` + thread-safe `usb_task` `bStatus=0x80` timer |
| Create | `components/verikey_crypto/CMakeLists.txt` | ~30 LOC | Links `mbedtls` (PSA) + `canokey-crypto` standalone C `ed25519`/`x25519` |
| Create | `components/verikey_crypto/include/verikey_crypto_hal.h` | ~95 LOC | `"VKSE050\0"` NVS/eFuse-MAC envelope, `rsa_key_t.p` rule, `import`/`delete` API |
| Create | `components/verikey_crypto/verikey_crypto_psa.c` | ~360 LOC | PSA P-256/RSA/AES/SHA/HMAC + C Ed25519 + `sar_adc_rng_mutex` RNG |
| Create | `components/verikey_ui/CMakeLists.txt` | ~25 LOC | Explicit `REQUIRES esp_driver_i2c esp_driver_gpio esp_adc esp_lcd` |
| Create | `components/verikey_ui/oled_ssd1306.c` | ~230 LOC | `I2C_NUM_0` (`50 ms` timeout) + `esp_lcd_panel_ssd1306` (`128x32`), or `UART0` log + optional LED stub when `HEADLESS_DEVKIT=y` |
| Create | `components/verikey_ui/input_buttons.c` | ~145 LOC | 4-button debounce + menu/prompt actions, or edge-triggered `GPIO0` (`BOOT`) UP confirm when `HEADLESS_DEVKIT=y` |
| Create | `components/verikey_ui/session_power.c` | ~185 LOC | 5-min idle `applets_poweroff`, `sar_adc_rng_mutex` ADC, `ext0`/`ext1` sleep (VBUS/VBAT sleep bypassed when `HEADLESS_DEVKIT=y`) |
| Create | `test_app/main/test_verikey_phase1.c` | ~245 LOC | Unity tests: `rsa_key_t.p` envelope, `sar_adc_rng_mutex`, `admin` disabled, 16B LFS |
| Create | `scripts/verify_phase1_host.py` | ~175 LOC | Host CTAPHID, OpenPGP `keytocard`, headless PIV `9A/9D`, & `admin` AID rejection test |

## Deep Mode: Test Scenario Matrix

| Priority | Scenario | Layer | Expected Observable Outcome |
|---|---|---|---|
| **Critical** | Zero-Setup USB Enumeration & `admin` Blocked | `verikey_usb` + `canokey_port` | Enumerates `0x20A0:0x42D4` (`<= 4` IN EPs), auto-attaches to Linux `pcscd`; `SELECT A00000084700000001` (`admin`) returns `0x6A82` |
| **Critical** | FIDO2 P-256 & Ed25519 (`alg: -8`) + `ClientPIN` | `verikey_crypto_psa` + `ctap` | ES256 (`-7`) and EdDSA (`-8`) registration + assertion pass with host `ClientPIN` + `BTN_OK` (`GPIO0` in headless mode / `GPIO1` + OLED in full mode) consent |
| **Critical** | Bare-Devkit `BOOT` (`GPIO0`) Edge-Triggered UP & Dual-Profile Build | `verikey_ui` + `board_pins` | Both `HEADLESS_DEVKIT=y` and `=n` build cleanly; holding `GPIO0` before a prompt does not auto-confirm; single short press confirms while `CTAPHID_KEEPALIVE` (`0x02`) keeps host UI alive; floating `GPIO6` never triggers sleep |
| **Critical** | OpenPGP `keytocard` & Headless PIV `9A/9D` | `applet_hooks` + `ccid` | `gpg` RSA/Ed25519 subkey import invokes `verikey_crypto_import_key`; PIV `9A` signs headlessly after PIV PIN verify; RSA-4096 keygen emits `bStatus=0x80` on `usb_task` |
| **Critical** | `SAR ADC` RNG + `ADC1` Mutex Contention | `session_power` + `psa` | 1,000 concurrent `random_buffer` calls during forced `VBAT_ADC` reads complete with `0` deadlocks and pass continuous RNG checks |
| **High** | Envelope Persistence Across Deep Sleep | `verikey_crypto` | `"VKSE050\0"` (`rsa_key_t.p` & ECC) verifies cleanly across reboot and `ext0`/`ext1` sleep cycles |
| **High** | 5-Min Idle Applet PIN Cache Clear | `session_power` + `device_port` | Token left on `VBUS=1` clears cached `PW1`/PIV `PIN` via `applets_poweroff()` after 5 min idle while staying USB-enumerated |
| **Medium** | `ext0` Button Wake & `ext1` USB Plug-In Wake | `session_power` | Sleeping token wakes cleanly on either `BTN_OK` (`GPIO1` low) or plugging in USB-C (`GPIO6` `VBUS_SENSE` high) with `GPIO10/16/38` held low |

## Deep Mode: Cross-Phase Dependency Map

- **Exports to Phase 2 (`hlk-zw111-biometric-uv-gate`):** Per-slot `verikey_uv_request(policy, timeout_ms)` in `device_port.c`, OLED submenu auth hook, and `GPIO17, 18, 21, 38` (with `GPIO38` deep-sleep hold).
- **Exports to Phase 3 (`trf7970a-nfc-badge-and-ctap`):** Exclusive full-session transport lease (`verikey_transport_acquire(TRANSPORT_NFC)` + `applets_poweroff()`), overridden `wait_for_user_presence()` (never bypassing UP on NFC), and `GPIO11..16` reserved on `SPI2_HOST`.
- **Exports to Phase 4 (`nxp-se050-cutover-and-hardening`):** Dedicated internal `I2C_NUM_1` (`GPIO41/GPIO42`) pins + `GPIO10` (`SE050_ENA`), `nvs_keys` (`0x04`) + `0x10000` partition layout, and `verikey_crypto_hal` (`"VKSE050\0"` envelope + `import`/`delete` + `wrap_ephemeral` + `oath` HMAC hooks).

## Tasks & Steps

- [x] **Step 1 — Initialize repo & verify ESP-IDF `v6.1.1` + `esp_tinyusb ^3.0.0`:** Run `git init` in `/home/arcrek/workspace/VeriKey`, source `/home/arcrek/esp/esp-idf/export.sh`, scaffold `CMakeLists.txt` + `sdkconfig.defaults` (`OFFSET=0x10000`, `SPIRAM=n`, `COREDUMP=NONE`, `TWDT_PANIC=y`), add `espressif/esp_tinyusb: "^3.0.0"` in `main/idf_component.yml`, and verify bundled TinyUSB `device/usbd_pvt.h` `usbd_class_driver_t`.
- [x] **Step 2 — Vendor `canokey-core` (excluding `applets/admin`) & inspect headers:** Add `external/canokey-core` (with submodules `canokey-crypto`, `littlefs`, `tinycbor`), audit SPDX licenses, verify exact C prototypes in `canokey-crypto/include/*.h` and `interfaces/USB/class/{ctaphid,ccid}`, and wire `components/canokey_port/CMakeLists.txt` without `applets/admin`.
- [x] **Step 3 — Implement `board_pins.h`, `partitions.csv` (`nvs_keys`), & `AES-256-GCM` LittleFS port:** Create `partitions.csv` (`0x10000` offset, `nvs_keys` `0x04` `encrypted`, unflagged `canokey_lfs` `0x83`), add `CONFIG_VERIKEY_HEADLESS_DEVKIT` / `sdkconfig.devkit`, add `_Static_assert` pin guards (`GPIO0,3,19,20,26..37,45,46` with `GPIO0` relaxed only in headless devkit mode), and build `lfs_port.c` (`16B` alignment + `AES-256-GCM` sensitive-file encryption keyed from NVS).
- [x] **Step 4 — Implement `verikey_crypto_hal` (`psa/crypto.h` + C `Ed25519` + `import`/`delete`/`wrap`):** Implement `verikey_crypto_psa.c` + `applet_hooks.c` (PSA P-256/P-384/RSA/AES/SHA + `canokey-crypto` C `ed25519`/`x25519`, `sar_adc_rng_mutex` wrapping `bootloader_random_enable()`, persistent NVS/eFuse-keyed `"VKSE050\0"` envelope in `rsa_key_t.p` / ECC slots, and `import`/`delete`/`wrap_ephemeral`/`oath` hooks).
- [x] **Step 5 — Implement `0.92"` OLED (`I2C_NUM_0`), 4-button navigation, headless devkit profile, & `ext0`/`ext1` power manager:** Build `oled_ssd1306.c` (`esp_driver_i2c` on `GPIO8/9`, `.transaction_timeout_ms = 50`, `.height = 32`; `UART0` log + optional LED stub when `HEADLESS_DEVKIT=y`), `input_buttons.c` (4-button debounce + menu/prompt actions; edge-triggered `GPIO0` `BOOT` UP confirm when `HEADLESS_DEVKIT=y`), and `session_power.c` (5-min idle `applets_poweroff()`, `sar_adc_rng_mutex` battery ADC, `gpio_hold_en` on `GPIO10/16/38`, `ext0` `GPIO1` + `ext1` `GPIO6` wake; always-USB-powered sleep bypass when `HEADLESS_DEVKIT=y`).
- [x] **Step 6 — Implement `usb_task` Composite (`0x20A0:0x42D4` `CTAPHID` + `CCID`), OTA stub & `device_port.c`:** Build `usb_descriptors.c`, `usb_ctaphid_bridge.c` (+ signed CTAPHID OTA receiver stub & `esp_ota_mark_app_valid_cancel_rollback()`), `usb_ccid_driver.c` (emitting `bStatus = 0x80` strictly from `usb_task`), and `device_port.c` (exclusive transport lease + per-slot PIV `9A/9D` vs touch-required policies).
- [x] **Step 7 — Build Unity `test_app` & `scripts/verify_phase1_host.py`:** Compile both main app and `test_app` cleanly on ESP-IDF `v6.1.1` (`0` errors) and build the host verification script covering ES256 + Ed25519 FIDO2, OpenPGP `keytocard`, headless PIV `9A/9D`, and `admin` AID rejection.

## Verification

```bash
# 1a. Build target hardware firmware on local ESP-IDF v6.1.1 (CONFIG_VERIKEY_HEADLESS_DEVKIT=n)
bash -c 'source /home/arcrek/esp/esp-idf/export.sh && idf.py set-target esp32s3 && idf.py build && idf.py size-components'

# 1b. Build bare-devkit milestone firmware (CONFIG_VERIKEY_HEADLESS_DEVKIT=y via sdkconfig.devkit)
bash -c 'source /home/arcrek/esp/esp-idf/export.sh && idf.py -B build_devkit -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.devkit" set-target esp32s3 && idf.py -B build_devkit build'

# 2. Build Phase-1 Unity target test suite
bash -c 'source /home/arcrek/esp/esp-idf/export.sh && cd test_app && idf.py set-target esp32s3 && idf.py build'

# 3. Bench smoke verification once flashed via UART0 (GPIO43/44) and connected on native USB OTG (GPIO19/20):
python3 scripts/verify_phase1_host.py
gpg --card-status
```

## Risk Assessment

| Risk | Observable Break Signal | Pre-Decided Response |
|---|---|---|
| `esp_tinyusb ^3.0.0` event callback signature change | Compile warning/error on suspend hook | Use `esp_tinyusb` v3.x `TINYUSB_EVENT_SUSPENDED` / `TINYUSB_EVENT_RESUMED` event handler |
| `0.92"` OLED uses `SH1106` column offset (`+2 px`) instead of `SSD1306` | Left/right 2-pixel garbage column on bench power-up | Set `CONFIG_VERIKEY_OLED_X_OFFSET=2` in `oled_ssd1306.c` page flush |
| Software RSA-4096 keygen exceeds 5s `pcscd` timeout | `gpg` `generate` aborts mid-keygen | `usb_task` 1.5 s timer posts `bStatus = 0x80` CCID Time Extension independently of `canokey_task` |

## Security Considerations

- **Test-Only Credential Rule in Phases 1–3:** Software-wrapped keys are for **test accounts only** (`webauthn.io`, throwaway GPG ring) until Phase 4 (`NXP SE050` + Step 3b hardening).
- **Zero External RAM & Zero Coredump:** `CONFIG_SPIRAM=n` and `CONFIG_ESP_COREDUMP_ENABLE_TO_NONE=y` prevent sensitive heap or stack memory from ever leaving internal ESP32-S3 SRAM onto package pins or plaintext flash.
