# Codebase Summary & Navigation Map

Pointer-first navigation to VeriKey's entry points, module boundaries, and machine-owned manifests. Do not duplicate per-file inventories here; inspect the linked executable owners directly.

## Unified Pure-C Core & Hybrid Modules (`firmware/core/`, `firmware/modules/`)

| Boundary | Executable Owner | Role |
|---|---|---|
| Pure-C HAL Contracts | [`../firmware/core/include/`](../firmware/core/include/) | Zero-SDK-include headers: `vk_err.h`, `vk_config.h`, `vk_hal_{platform,storage,crypto,ota,bus}.h`, `vk_core.h`, `vk_usb_core.h`, `vk_ed25519.h` |
| Shared `canokey-core` CMake Codegen | [`../firmware/core/cmake/canokey_codegen.cmake`](../firmware/core/cmake/canokey_codegen.cmake) | Generates `firmware-version.h`, TinyCBOR 7.0 shims, `ctap_get_info_cbor.inc`, `canokey-core-git-rev.h`, `ENABLE_NFC` toggle, and `-Wl,--wrap={wait_for_user_presence,is_nfc}` |
| Consolidated Curve25519 & Envelope | [`../firmware/core/crypto/`](../firmware/core/crypto/) | Single RFC 8032 `Ed25519` (sign + verify) / RFC 7748 `X25519` implementation ([`ed25519_standalone.c`](../firmware/core/crypto/ed25519_standalone.c)) and 32B `"VKSE050\0"` envelope ([`vk_envelope.c`](../firmware/core/crypto/vk_envelope.c)) |
| CanoKey Core Glue | [`../firmware/core/canokey/`](../firmware/core/canokey/) | Symmetric transport lease + wrapped UP ([`vk_device_port.c`](../firmware/core/canokey/vk_device_port.c)), excluded `applets/admin` (`0x6A82`) + key hooks ([`vk_applet_hooks.c`](../firmware/core/canokey/vk_applet_hooks.c)), and LittleFS core delegating AEAD to `vk_crypto_lfs_*` ([`vk_lfs_core.c`](../firmware/core/canokey/vk_lfs_core.c)) |
| USB Protocol & Dual-OTA Core | [`../firmware/core/usb/`](../firmware/core/usb/) | Shared BOS/MSOS20/CCID/HID descriptors ([`usb_desc_shared.h`](../firmware/core/usb/usb_desc_shared.h)), lock-free CTAPHID/CCID/WebUSB protocol cores, 76B `OTA_INFO (0x30)` v2, and domain-separated `"VeriKey-OTA-v2"` receiver ([`usb_proto_ota.c`](../firmware/core/usb/usb_proto_ota.c)) |
| Core UI & Capability Registry | [`../firmware/core/ui/vk_ui_manager.c`](../firmware/core/ui/vk_ui_manager.c) | Atomic `compiled_features` / `detected_features` registry, UP coordinator, and 5-minute idle PIN-clear timer |
| Hybrid Optional Modules | [`../firmware/modules/`](../firmware/modules/) | Pure-C SSD1306/SH1106 OLED with 50 ms boot-probe NACK fallback ([`oled_ssd1306/`](../firmware/modules/oled_ssd1306/)) and mandatory Fresh-Edge `BTN_OK` + optional Nav buttons ([`input_buttons/`](../firmware/modules/input_buttons/)) |

## `ESP32-S3` Native Port (`firmware/ports/esp32s3/`)

| Boundary | Executable Owner | Role |
|---|---|---|
| ESP-IDF Project Root | [`../firmware/ports/esp32s3/CMakeLists.txt`](../firmware/ports/esp32s3/CMakeLists.txt) | Canonical `ESP-IDF v6.1.1` project root (`idf.py -C firmware/ports/esp32s3`) |
| Unified ESP-IDF Component | [`../firmware/ports/esp32s3/components/verikey_fw/CMakeLists.txt`](../firmware/ports/esp32s3/components/verikey_fw/CMakeLists.txt) | Builds `firmware/core/`, `firmware/modules/`, `hal/`, `usb/`, and `external/canokey-core` for both firmware and `test_app/` |
| Flash Partition Layout | [`../firmware/ports/esp32s3/partitions.csv`](../firmware/ports/esp32s3/partitions.csv) | `0x10000`-offset table (`nvs`, encrypted `nvs_keys`, `otadata`, dual `2 MB` `ota_0`/`ota_1`, `256 KB` `canokey_lfs`) |
| Production & Headless Presets | [`../firmware/ports/esp32s3/sdkconfig.defaults`](../firmware/ports/esp32s3/sdkconfig.defaults), [`../firmware/ports/esp32s3/sdkconfig.devkit`](../firmware/ports/esp32s3/sdkconfig.devkit) | `esp32s3-full` defaults (`CONFIG_SPIRAM=n`, `CONFIG_BOOTLOADER_APP_ANTI_ROLLBACK=y`, `CONFIG_APP_SECURE_VERSION=1`) and `esp32s3-headless` overlay |
| Kconfig, Pin Map & Boot Entry | [`../firmware/ports/esp32s3/main/Kconfig.projbuild`](../firmware/ports/esp32s3/main/Kconfig.projbuild), [`../firmware/ports/esp32s3/main/board_pins.h`](../firmware/ports/esp32s3/main/board_pins.h), [`../firmware/ports/esp32s3/main/main.c`](../firmware/ports/esp32s3/main/main.c) | Modular Kconfig options, `_Static_assert` pin guards, `app_main()`, and deferred OTA boot-health confirmation |
| ESP32-S3 HALs & TinyUSB Adapter | [`../firmware/ports/esp32s3/hal/`](../firmware/ports/esp32s3/hal/), [`../firmware/ports/esp32s3/usb/tusb_adapter.c`](../firmware/ports/esp32s3/usb/tusb_adapter.c) | FreeRTOS/NVS/PSA-SW/OTA/I²C-GPIO HAL implementations (fail-closed NVS keys) and `CPU0` TinyUSB composite adapter |

## `STM32U585` Native Port (`firmware/ports/stm32u585/`, Phase 3 `TZEN=0` Bring-Up)

| Boundary | Executable Owner | Role |
|---|---|---|
| Zephyr Manifest & App Build | [`../firmware/ports/stm32u585/west.yml`](../firmware/ports/stm32u585/west.yml), [`../firmware/ports/stm32u585/CMakeLists.txt`](../firmware/ports/stm32u585/CMakeLists.txt) | Pinned Zephyr `v4.3.2` workspace manifest (`hal_stm32`, `mbedtls`, `mcuboot`, `trusted-firmware-m`, `zcbor`), shared `canokey_codegen.cmake`, and `-Wl,--wrap=wait_for_user_presence` |
| Out-of-Tree Board & DTS | [`../firmware/ports/stm32u585/boards/weact/weact_stm32u585/`](../firmware/ports/stm32u585/boards/weact/weact_stm32u585/) | `WeAct STM32U585CIU6` (`25 MHz` HSE → `160 MHz` SYSCLK, `HSI48` USB OTG FS `PA11/PA12`, `i2c1` OLED `PB6/PB7`, disjoint `i2c2` NFC `PB10/PB14`, `2 MB` internal flash with separate `kv_partition` and `canokey_lfs_partition`) |
| Kconfig & Presets | [`../firmware/ports/stm32u585/Kconfig`](../firmware/ports/stm32u585/Kconfig), [`../firmware/ports/stm32u585/prj.conf`](../firmware/ports/stm32u585/prj.conf), [`../firmware/ports/stm32u585/conf/`](../firmware/ports/stm32u585/conf/) | `stm32u585-full` / `stm32u585-headless` presets, OTA release pubkey parity with `ESP32-S3`, and `CONFIG_UDC_BUF_POOL_SIZE=8192` |
| STM32U585 HALs & `usbd` Adapter | [`../firmware/ports/stm32u585/src/`](../firmware/ports/stm32u585/src/), [`../firmware/ports/stm32u585/usb/usbd_verikey.c`](../firmware/ports/stm32u585/usb/usbd_verikey.c) | `_Static_assert` pin guards (`board_pins.h`), 128-bit ECC LittleFS + pre-mount ZMS KV (`hal_storage.c`), PSA + HW TRNG (`hal_crypto_nontfm.c`), 76B `OTA_INFO` v2 stub (`hal_ota_stub.c`), and lock-free Zephyr `usbd` 3-interface composite (`CTAPHID`/`CCID`/`WebUSB` + BOS) |

## Linux Host-Sim Suite (`firmware/host_sim/`)

| Boundary | Executable Owner | Role |
|---|---|---|
| Host-Sim Build & Mock HAL | [`../firmware/host_sim/CMakeLists.txt`](../firmware/host_sim/CMakeLists.txt), [`../firmware/host_sim/mock_hal.c`](../firmware/host_sim/mock_hal.c) | Fast native Linux CTest runner mocking platform, storage, crypto, OTA, and bus HALs |
| Core & Module Unit Tests | [`../firmware/host_sim/test_core_and_modules.c`](../firmware/host_sim/test_core_and_modules.c) | Verifies Ed25519 RFC 8032 + verify, `VKSE050` envelope, 76B `OTA_INFO` v2, domain-separated OTA & `0x69` unsigned reject, WebUSB allowlist/`s_oath_selected`/5s chain expiry, Fresh-Edge `BTN_OK`, and OLED NACK fallback |

## Web Manager SPA (`web/`)

| Boundary | Executable Owner | Responsibility |
|---|---|---|
| Package & Scripts | [`../web/package.json`](../web/package.json) | React 19, MUI v7, `cbor2`, `esptool-js`, and Vitest scripts (`dev`, `build`, `typecheck`, `test`) |
| HTML & Strict CSP | [`../web/index.html`](../web/index.html) | Self-contained entry HTML enforcing `default-src 'self'; connect-src 'self'; object-src 'none'` |
| Material 3 Theme | [`../web/src/theme/m3-theme.ts`](../web/src/theme/m3-theme.ts) | 28-token light/dark Security Teal (`#006874`) and Amber-Bronze UP (`#7C5800` / `#F6BE48`) palette with 0px elevation shadows |
| Transport Abstraction | [`../web/src/usb/transport.ts`](../web/src/usb/transport.ts) | Transport contract implemented by EP0-mutex [`../web/src/usb/webusb-transport.ts`](../web/src/usb/webusb-transport.ts) and DEV-only [`../web/src/usb/mock-transport.ts`](../web/src/usb/mock-transport.ts) |
| Error Recovery Matrix | [`../web/src/usb/error-messages.ts`](../web/src/usb/error-messages.ts) | Maps CTAP2, ISO 7816-4 SW1/SW2, OTA, and WebUSB exceptions to actionable user guidance |
| Protocol Clients | [`../web/src/protocols/`](../web/src/protocols/) | Browser clients for CTAP2 management & `PinProtocolV1` ECDH (`ctap2-client.ts`, `ctap2-crypto.ts`), OATH 2FA (`oath-client.ts`), and signed Dual-OTA (`ota-client.ts`) |
| WebSerial Flasher | [`../web/src/flasher/webserial-flasher.ts`](../web/src/flasher/webserial-flasher.ts) | NVS-preserving discrete 4-segment recovery flashing (`0x0`, `0x10000`, `0x18000`, `0x20000`) and gated factory-wipe (`0x0` merged) over `esptool-js` |
| Session & Idle State | [`../web/src/state/DeviceContext.tsx`](../web/src/state/DeviceContext.tsx) | Connection lifecycle, `SESSION_UNLOCK` (`0x03`), `CANCEL` (`0x20`), 5-minute idle auto-lock, and hidden-tab TOTP polling pause |
| App Shell & Views | [`../web/src/components/AppShell.tsx`](../web/src/components/AppShell.tsx), [`../web/src/views/`](../web/src/views/) | Adaptive M3 Navigation Rail/Bar and the four primary destinations (`PasskeysView.tsx`, `OathView.tsx`, `PinResetView.tsx`, `FirmwareView.tsx`) |
| Offline Service Icons | [`../web/src/icons/`](../web/src/icons/), [`../web/src/components/ServiceIcon.tsx`](../web/src/components/ServiceIcon.tsx) | 100% offline curated monochrome brand catalog (61 services), strict `rpId`/issuer resolvers, and `40×40` M3 tonal badge with 2-letter monogram fallback |
| Release Catalog & `llms.txt` | [`../web/public/firmware/manifest.json`](../web/public/firmware/manifest.json), [`../web/public/llms.txt`](../web/public/llms.txt) | Same-origin firmware manifest populated by Pages CI and `llmstxt.org` discovery index |
| PWA Manifest & Brand Assets | [`../web/public/manifest.webmanifest`](../web/public/manifest.webmanifest), [`../web/public/favicon.svg`](../web/public/favicon.svg), [`./design/brand/`](./design/brand/) | Keystone Monogram web icons, PWA manifest, and brand token/banner sources |

## Verification & CI Workflows

- **Linux Host-Sim Unit Tests:** [`../firmware/host_sim/test_core_and_modules.c`](../firmware/host_sim/test_core_and_modules.c)
- **On-Target Firmware Unity Tests:** [`../test_app/main/test_verikey_phase1.c`](../test_app/main/test_verikey_phase1.c)
- **Host USB Composite & `OTA_INFO` v2 Bench Script:** [`../scripts/verify_phase1_host.py`](../scripts/verify_phase1_host.py)
- **Firmware Matrix & Host-Sim Build CI:** [`../.github/workflows/firmware-build.yml`](../.github/workflows/firmware-build.yml)
- **Web Manager & Release Packaging Pages CI:** [`../.github/workflows/deploy-web-manager.yml`](../.github/workflows/deploy-web-manager.yml)
