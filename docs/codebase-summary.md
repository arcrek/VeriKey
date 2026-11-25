# Codebase Summary & Navigation Map

Pointer-first navigation to VeriKey's entry points, module boundaries, and machine-owned manifests. Do not duplicate per-file inventories here; inspect the linked executable owners directly.

## Top-Level Manifests & Build Entry Points

| Boundary | Executable Owner | Role |
|---|---|---|
| ESP-IDF Root Project | [`../CMakeLists.txt`](../CMakeLists.txt) | Top-level ESP-IDF `verikey` project definition |
| Flash Partition Layout | [`../partitions.csv`](../partitions.csv) | `0x10000`-offset table (`nvs`, encrypted `nvs_keys`, `otadata`, dual `2 MB` `ota_0`/`ota_1`, `256 KB` `canokey_lfs`) |
| Production Firmware Defaults | [`../sdkconfig.defaults`](../sdkconfig.defaults) | `ESP32-S3-N16R8` (`16 MB` QIO, `CONFIG_SPIRAM=n`, no coredump, rollback enabled, TinyUSB HID=1) |
| Bare-Devkit Overlay | [`../sdkconfig.devkit`](../sdkconfig.devkit) | Enables `CONFIG_VERIKEY_HEADLESS_DEVKIT=y` for bare `ESP32-S3-N16R8` testing (`GPIO0` BOOT + `UART0` logs) |
| Firmware Kconfig Schema | [`../main/Kconfig.projbuild`](../main/Kconfig.projbuild) | Build-time options for USB `VID:PID`, OLED geometry, idle/sleep timers, and Ed25519 OTA signing pubkey |
| Hardware GPIO Map & Guards | [`../main/board_pins.h`](../main/board_pins.h) | Canonical pin assignments and compile-time `_Static_assert` isolation guards |
| Firmware Boot Entry Point | [`../main/main.c`](../main/main.c) | `app_main()` boot sequence, shutdown RAM zeroization handler, and `CPU1` `canokey_task` loop |

## Firmware Components (`components/`)

| Component | Public Header / Interface | Boundary & Responsibility |
|---|---|---|
| `verikey_crypto` | [`../components/verikey_crypto/include/verikey_crypto_hal.h`](../components/verikey_crypto/include/verikey_crypto_hal.h) | Capability-aware Crypto HAL, 32-byte `"VKSE050\0"` Key-Reference Envelope (`rsa_key_t.p`), `sar_adc_rng_mutex` ADC1/RNG lock, `TF-PSA-Crypto` + standalone RFC 8032/7748 Curve25519 ([`../components/verikey_crypto/ed25519_standalone.c`](../components/verikey_crypto/ed25519_standalone.c)) |
| `canokey_port` | [`../components/canokey_port/include/verikey_canokey_port.h`](../components/canokey_port/include/verikey_canokey_port.h) | Adapts `external/canokey-core` to ESP32-S3: 16B-aligned `AES-256-GCM` LittleFS wrapper ([`../components/canokey_port/lfs_port.c`](../components/canokey_port/lfs_port.c)), exclusive transport session lease, per-slot UV policy router ([`../components/canokey_port/device_port.c`](../components/canokey_port/device_port.c)), and applet key lifecycle hooks ([`../components/canokey_port/applet_hooks.c`](../components/canokey_port/applet_hooks.c)) |
| `verikey_ui` | [`../components/verikey_ui/include/verikey_ui.h`](../components/verikey_ui/include/verikey_ui.h) | `I2C_NUM_0` `0.92"` SSD1306 OLED driver / headless `UART0` stub ([`../components/verikey_ui/oled_ssd1306.c`](../components/verikey_ui/oled_ssd1306.c)), fresh-edge debounced 4-button / `GPIO0` UP prompt ([`../components/verikey_ui/input_buttons.c`](../components/verikey_ui/input_buttons.c)), and 5-minute idle PIN clear + `ext0`/`ext1` deep-sleep manager ([`../components/verikey_ui/session_power.c`](../components/verikey_ui/session_power.c)) |
| `verikey_usb` | [`../components/verikey_usb/include/verikey_usb.h`](../components/verikey_usb/include/verikey_usb.h) | `CPU0` TinyUSB composite descriptors (`0x20A0:0x42D4`, BOS + MS OS 2.0 WinUSB in [`../components/verikey_usb/usb_descriptors.c`](../components/verikey_usb/usb_descriptors.c)), Interface 0 CTAPHID bridge, Interface 1 bulk/interrupt CCID driver, Interface 2 EP0 WebUSB driver ([`../components/verikey_usb/usb_webusb_driver.c`](../components/verikey_usb/usb_webusb_driver.c)), and Ed25519-signed Dual-OTA state machine ([`../components/verikey_usb/verikey_ota.c`](../components/verikey_usb/verikey_ota.c)) |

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
| PWA Manifest & Brand Assets | [`../web/public/manifest.webmanifest`](../web/public/manifest.webmanifest), [`../web/public/favicon.svg`](../web/public/favicon.svg), [`./design/brand/`](./design/brand/) | Keystone Monogram web icons (`favicon.svg`, `apple-touch-icon.png`, `icon-192.png`, `icon-512.png`, `og-image.png`), PWA manifest, and brand token/banner sources |

## Verification & CI Workflows

- **On-Target Firmware Unity Tests:** [`../test_app/main/test_verikey_phase1.c`](../test_app/main/test_verikey_phase1.c)
- **Host USB Composite Bench Script:** [`../scripts/verify_phase1_host.py`](../scripts/verify_phase1_host.py)
- **Firmware Matrix Build CI:** [`../.github/workflows/firmware-build.yml`](../.github/workflows/firmware-build.yml)
- **Web Manager & Release Packaging Pages CI:** [`../.github/workflows/deploy-web-manager.yml`](../.github/workflows/deploy-web-manager.yml)
