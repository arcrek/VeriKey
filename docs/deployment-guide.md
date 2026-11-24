# Deployment & Operational Guide

This guide records the firmware build profiles, on-device flashing boundaries, and operational lookup routes for VeriKey's CI and Cloudflare Pages pipelines.

## 1. Local Firmware Build Profiles (`ESP-IDF v6.1.1`)

VeriKey builds two firmware profiles from the same source tree via `SDKCONFIG_DEFAULTS` (owned by [`../.github/workflows/firmware-build.yml`](../.github/workflows/firmware-build.yml), [`../sdkconfig.defaults`](../sdkconfig.defaults), and [`../sdkconfig.devkit`](../sdkconfig.devkit)):

1. **`headless-devkit` (`build_devkit`):** Combines `sdkconfig.defaults;sdkconfig.devkit` (`CONFIG_VERIKEY_HEADLESS_DEVKIT=y`). Use on a bare `ESP32-S3-N16R8` development board before wiring external peripherals: maps `BTN_OK` to onboard `GPIO0` (`BOOT`), logs OLED output to `UART0` (`GPIO43/44`), and bypasses floating `GPIO5/6` deep-sleep triggers while retaining the 5-minute idle `applets_poweroff()` timer.
2. **`full-hardware` (`build_full`):** Uses `sdkconfig.defaults` (`CONFIG_VERIKEY_HEADLESS_DEVKIT=n`). Targets wired hardware with the `0.92"` SSD1306 OLED on `I2C_NUM_0` (`GPIO8/9`), 4 external RTC buttons (`GPIO1, 2, 4, 7`), and `VBAT_ADC`/`VBUS_SENSE` (`GPIO5/6`) power management.

## 2. On-Device Flashing & Partition Preservation Boundaries

Flash geometry is owned by [`../partitions.csv`](../partitions.csv) (`CONFIG_PARTITION_TABLE_OFFSET=0x10000`).

| Update Path | Transport & Owner | Flash Regions Written | Credential Preservation (`nvs` & `canokey_lfs`) | Requirements & Guards |
|---|---|---|---|---|
| **In-App Signed Dual-OTA** | WebUSB Interface 2 (`0x30–0x35`), [`../components/verikey_usb/verikey_ota.c`](../components/verikey_usb/verikey_ota.c), [`../web/src/protocols/ota-client.ts`](../web/src/protocols/ota-client.ts) | Inactive slot (`ota_0` at `0x20000` or `ota_1` at `0x220000`) + `otadata` (`0x18000`) | **Preserved** (`nvs` `0x11000` and `canokey_lfs` `0x420000` untouched) | Physical button touch (`OTA_BEGIN`), `<= 2048 B` chunks, `0xABCD5432` app magic, anti-downgrade, and Ed25519 signature (`CONFIG_VERIKEY_OTA_RELEASE_PUBKEY_HEX`) unless dev override `CONFIG_VERIKEY_ALLOW_UNSIGNED_OTA=y` is compiled in. |
| **Discrete WebSerial Recovery (Recommended Recovery)** | ESP32-S3 ROM Bootloader via [`../web/src/flasher/webserial-flasher.ts`](../web/src/flasher/webserial-flasher.ts) (`esptool-js`) | `0x0` (`bootloader.bin`), `0x10000` (`partition-table.bin`), `0x18000` (`ota_data_initial.bin`), `0x20000` (`verikey.bin`) | **Preserved** (explicitly skips `0x11000–0x17FFF` and `0x420000`) | Requires physical ROM Bootloader entry (`Hold BOOT -> Tap RESET -> Release BOOT`). Resets active boot slot to `ota_0`. |
| **Merged `0x0` Factory Wipe** | Gated Danger Accordion in [`../web/src/views/FirmwareView.tsx`](../web/src/views/FirmwareView.tsx) | Contiguous write starting at `0x0` across partition boundaries | **DESTRUCTIVE — Erases all Passkeys, PINs, NVS keys, and OATH accounts** | Requires typing `WIPE` in the Web Manager confirmation dialog. |

### Rollback Safety Contract

After a Dual-OTA commit and reboot, [`../main/main.c`](../main/main.c) defers `esp_ota_mark_app_valid_cancel_rollback()` until `canokey_task` completes 10 healthy iterations on `CPU1` and USB enumerates (when `VBUS` is present). If a newly flashed slot panics or fails USB initialization, the ESP-IDF bootloader automatically reverts to the previous working `ota_0`/`ota_1` slot on reset.

## 3. Operational Lookup Routes

### Route 1: ESP-IDF Firmware Matrix Build & Binary Artifacts

| Field | Operational Contract |
|---|---|
| **When to use** | Verifying firmware compilation across `headless-devkit` and `full-hardware` profiles or retrieving prebuilt `.bin` artifacts from CI |
| **Scope** | Repository GitHub Actions workflow (`Build (headless-devkit)` and `Build (full-hardware)` jobs in `espressif/idf:v6.1.1` container) |
| **Source of truth** | [`../.github/workflows/firmware-build.yml`](../.github/workflows/firmware-build.yml) |
| **How to look up** | Triggered on push/PR touching firmware paths or via `workflow_dispatch`; inspect runs with `gh run list --workflow=firmware-build.yml` and download `verikey-firmware-headless-devkit` / `verikey-firmware-full-hardware` artifacts (`14-day` retention) |
| **Access and permission** | Default GitHub Actions `contents: read` token for CI runs; repository read access to inspect logs and artifacts |
| **Limits** | Container build executes compilation and `idf.py size` only; physical USB composite enumeration requires a local host bench run via [`../scripts/verify_phase1_host.py`](../scripts/verify_phase1_host.py) |
| **Verification and fallback** | Confirm both matrix jobs exit `0` and emit `verikey.bin`, `bootloader.bin`, `partition-table.bin`, and `ota_data_initial.bin`. If running locally without Docker, source `/opt/esp/idf/export.sh` (ESP-IDF `v6.1.1`) and run the exact `idf.py -B <build_dir> -DSDKCONFIG_DEFAULTS="..." build` command from the workflow |

### Route 2: Web Manager Static Portal & Same-Origin Firmware Catalog Deployment

| Field | Operational Contract |
|---|---|
| **When to use** | Deploying [`../web/`](../web/) to Cloudflare Pages (`https://verikey-web-manager.pages.dev/`) or packaging published GitHub Release `.bin`/`.sig` assets into same-origin `/firmware/manifest.json` |
| **Scope** | Cloudflare Pages project `verikey-web-manager` (GitHub Actions environment `cloudflare-pages`, concurrency group `cloudflare-pages-verikey-web-manager`) |
| **Source of truth** | [`../.github/workflows/deploy-web-manager.yml`](../.github/workflows/deploy-web-manager.yml) |
| **How to look up** | Triggered on pushes to `main` touching `web/**`, on `release: [published]`, or via `workflow_dispatch`; inspect with `gh run list --workflow=deploy-web-manager.yml` or `npx wrangler pages deployment list --project-name=verikey-web-manager` |
| **Access and permission** | Scoped workflow permissions (`contents: read`, `deployments: write`) plus repository secrets `CLOUDFLARE_API_TOKEN` (Cloudflare Pages: Edit) and `CLOUDFLARE_ACCOUNT_ID` |
| **Limits** | When no GitHub Release exists yet, the workflow writes an empty `releases: []` schema v1 [`../web/public/firmware/manifest.json`](../web/public/firmware/manifest.json) and still deploys the functional Web Manager (custom local `.bin` + `.sig` dropzone remains usable) |
| **Verification and fallback** | Confirm `tsc --noEmit`, `npm test`, and `npm run build` succeed before `cloudflare/wrangler-action@v3`, and verify `/`, `/llms.txt`, and `/firmware/manifest.json` return HTTP `200` on `https://verikey-web-manager.pages.dev/`. Manual fallback: `cd web && npm run build && cd .. && npx wrangler pages deploy web/dist --project-name=verikey-web-manager --branch=main` |
