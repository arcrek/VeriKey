---
phase: 2
title: "Phase 2: Firmware WebUSB 0xFF & Dual-OTA"
status: pending
priority: P1
effort: "12h"
dependencies: [1]
---

# Phase 2: Firmware WebUSB 0xFF & Dual-OTA

## Overview

Add USB Interface 2 (`bInterfaceClass = 0xFF`, **0 endpoints — EP0 control transfers only**) with WebUSB BOS and Microsoft OS 2.0 WinUSB descriptors to the VeriKey ESP32-S3 firmware, routing physically gated OATH APDUs, allowlisted CTAP2 management commands, and CPU1-offloaded signed Dual-OTA (`OTA_WITH_SEQUENTIAL_WRITES`) without regressing existing CTAPHID/CCID, creating circular CMake dependencies, or exceeding the 5-IN-EP / 1 KB FIFO hardware ceiling.

## Files to Create / Modify

- Modify: `components/verikey_usb/usb_descriptors.c` (bump `bcdUSB=0x0210`, `bcdDevice=0x0101`, add `ITF_NUM_WEBUSB=2` 0-EP interface descriptor, string index 6, `tud_descriptor_bos_cb()`, MS OS 2.0 WinUSB descriptor scoped to Interface 2, `tud_vendor_control_xfer_cb()` for `TUSB_REQ_RCPT_DEVICE` `0x21`/`0x22`, invoke `verikey_webusb_service()` inside `device_usb_service()`, invoke `verikey_webusb_on_unmount()` in `TINYUSB_EVENT_DETACHED`) <!-- Red-Team: Findings 4, 8, 12 -->
- Create: `components/verikey_usb/usb_webusb_driver.c` (custom 0-EP `usbd_class_driver_t` for Interface 2 handling `TUSB_REQ_RCPT_INTERFACE`, SETUP-stage atomic busy check + static DRAM `s_rx_buf`, DATA-stage release-barrier handoff to CPU1, physical session unlock gate, `STAT_UP_NEEDED`/`CANCEL`/`ABORT`) <!-- Red-Team: Findings 3, 7, 8, 9, 10, 12 -->
- Modify: `components/verikey_usb/usb_ccid_driver.c` & `components/verikey_usb/usb_ctaphid_bridge.c` (export `s_ccid_class_driver` for contiguous `{ s_ccid_class_driver, s_webusb_class_driver }` registration via `usbd_app_driver_get_cb(*driver_count = 2)`; wire `verikey_transport_acquire()` across CCID and CTAPHID) <!-- Red-Team: Findings 1, 12 -->
- Modify: `components/verikey_usb/verikey_ota.c` (implement signed Dual-OTA state machine using `OTA_WITH_SEQUENTIAL_WRITES`, Ed25519 release signature verification in Phases 1–3 / RSA-3072 in Phase 4, opt-in `CONFIG_VERIKEY_ALLOW_UNSIGNED_OTA=n` dev flag + physical touch, `esp_app_desc_t` `0xABCD5432` magic + partition size + anti-downgrade check, `ABORT` + 30s idle watchdog, monotonic chunk index `wValue`, >=500 ms post-`COMMIT` reboot delay; keep CTAPHID `0xC0` isolated at `0x69`) <!-- Red-Team: Findings 5, 6, 8 -->
- Modify: `components/verikey_usb/include/verikey_usb.h` & `components/verikey_usb/CMakeLists.txt`
- Modify: `components/canokey_port/include/verikey_canokey_port.h`, `components/canokey_port/device_port.c`, & `components/canokey_port/CMakeLists.txt` (add `VERIKEY_TRANSPORT_USB_WEBUSB`, enforce true exclusive transport lease with busy-rejection during active WebUSB transactions/`0x61` chains, add WebUSB branch in `up_keepalive_poll_cb()`/`strong_user_presence_test()` skipping HID/CCID keepalives and polling `s_webusb_cancel`; keep `ENABLE_IFACE_WEBUSB=0` and sync `CANOKEY_USB_BCD_DEVICE` to `0x0101` — no dependency on `verikey_usb`) <!-- Red-Team: Findings 1, 3, 4, 12 -->
- Modify: `main/main.c` & `main/Kconfig.projbuild` (defer `esp_ota_mark_app_valid_cancel_rollback()` until `canokey_task` runs cleanly and USB mounts when VBUS is present; add `CONFIG_VERIKEY_ALLOW_UNSIGNED_OTA` default `n`) <!-- Red-Team: Findings 5, 6 -->

## Canonical WebUSB Wire Protocol (`TUSB_REQ_RCPT_INTERFACE`, `wIndex = 2`) <!-- Red-Team: Findings 3, 7, 8, 10 -->

| `bRequest` | Name | Dir | `wValue` | Payload / Semantics |
|---:|---|---|---|---|
| `0x00` | `APDU_CMD` | OUT | `0` | Raw ISO 7816-4 C-APDU (requires unlocked WebUSB session; OATH AID `A0000005272101` allowlisted only) |
| `0x01` | `APDU_RESP` | IN | `0` | Raw R-APDU (`Data \|\| SW1 SW2`) |
| `0x02` | `STAT` | IN | `0` | 1 byte: `0x00=IDLE`, `0x01=BUSY`, `0x02=UP_NEEDED`, `0x03=SESSION_LOCKED`, `0x04=ERROR` (does NOT reset idle timer) |
| `0x03` | `SESSION_UNLOCK` | OUT | `0` | Requests physical button press (`verikey_ui_prompt_confirm`) to open WebUSB management session (expires on detach or 5-min idle) |
| `0x10` | `CTAP_MGMT_CMD` | OUT | `0` | Raw `[ctap_cmd_byte \|\| cbor_map]`; allowlisted ONLY: `0x04` `GetInfo`, `0x06` `ClientPIN`, `0x07` `Reset`, `0x0A`/`0x41` `CredentialManagement`. Reject `0x01`/`0x02` (`CTAP2_ERR_OPERATION_DENIED`). |
| `0x11` | `CTAP_MGMT_RESP` | IN | `0` | Raw `[ctap_status_byte \|\| cbor_map]` |
| `0x20` | `CANCEL` | OUT | `0` | Sets atomic `s_webusb_cancel = 1` to abort active `verikey_ui_prompt_confirm()` immediately |
| `0x30` | `OTA_INFO` | IN | `0` | Running slot (`0`/`1`), `esp_app_desc_t.version`, `max_chunk` (`<= 2048` B), `part_size`, `sig_required` |
| `0x31` | `OTA_BEGIN` | OUT | `0` | `[u32 total_size, u8 sha256[32], u8 ed25519_sig[64]]` (validates size `<= part_size`, triggers physical touch confirmation) |
| `0x32` | `OTA_DATA` | OUT | `chunk_idx` | `<= 2048` B chunk (monotonic `chunk_idx` for idempotent retry; strictly under 4096 B kernel EP0 `PAGE_SIZE`) |
| `0x33` | `OTA_STAT` | IN | `0` | `[u8 state, u8 err_code, u16 last_chunk_idx]` (does NOT reset idle timer) |
| `0x34` | `OTA_COMMIT` | OUT | `0` | Verifies SHA-256 + signature + `0xABCD5432` magic + anti-downgrade, `esp_ota_end()`, `esp_ota_set_boot_partition()`, schedules reboot `>= 500 ms` after response |
| `0x35` | `OTA_ABORT` | OUT | `0` | Calls `esp_ota_abort()` and resets OTA state to `IDLE` |

## Unverified Submodule Items (Check First in Step 1)

- `[UNVERIFIED]` `external/canokey-core` is currently uninitialized in this workspace (`git submodule status` shows `-a349b268...`). Before editing CMake/C files, initialize the submodule and verify:
  1. Exact CTAP2 `authenticatorCredentialManagement` command byte (`0x0A` vs `0x41` `FIDO_2_1_PRE`) and subcommand enum (`deleteCredential` `0x06` vs `0x09`) in `external/canokey-core/applets/ctap/ctap-internal.h`.
  2. Exact `esp_tinyusb ^3.0.0` weak-symbol linkage for `tud_descriptor_bos_cb` and `tud_vendor_control_xfer_cb` in `managed_components/espressif__esp_tinyusb`.

## Requirements

- [ ] **Endpoint, FIFO & CMake Discipline:** Keep `CONFIG_TINYUSB_VENDOR_COUNT=0` and `ENABLE_IFACE_WEBUSB=0` (`components/canokey_port/CMakeLists.txt:121`). Interface 2 has `bNumEndpoints = 0`, keeping total USB allocation at **4 IN / 3 OUT** endpoints and 0 extra DWC2 FIFO words. Keep component dependency strictly one-way (`verikey_usb` → `canokey_port`), dispatching `verikey_webusb_service()` from `device_usb_service()` in `usb_descriptors.c`.
- [ ] **Windows Driverless WinUSB:** Set `.bcdUSB = 0x0210` and `.bcdDevice = 0x0101` in `usb_descriptors.c` and sync `CANOKEY_USB_BCD_DEVICE` to `0x0101` in `canokey_port/CMakeLists.txt`. Expose 57-byte BOS descriptor (`0x21`/`0x22`) and 178-byte MS OS 2.0 descriptor scoped to `bFirstInterface = 2` with `WINUSB\0\0` + unique VeriKey UUIDv4. Handle `TUSB_REQ_RCPT_DEVICE` (`0x21`/`0x22`) in `tud_vendor_control_xfer_cb()` and `TUSB_REQ_RCPT_INTERFACE` (`index=2`) in `webusb_drv_control_xfer_cb()`.
- [ ] **Physical Session Gate & Exclusive Transport Lease:** Require `SESSION_UNLOCK` (`0x03`, physical button confirm) before executing any OATH APDU or CTAP2 management command on Interface 2 (auto-locking on detach or 5-minute idle timer). Wire `VERIKEY_TRANSPORT_USB_WEBUSB` + `verikey_transport_acquire()` across CTAPHID, CCID, and WebUSB with busy-rejection for background `pcscd` polls during active WebUSB transactions/`0x61` chains, calling `device_applet_context_reset()` on genuine transport switch.
- [ ] **WebUSB User-Presence & Cancel:** Add a WebUSB branch in `up_keepalive_poll_cb()` and `strong_user_presence_test()` so WebUSB touch prompts never emit HID keepalives on EP `0x81`, report `STAT = UP_NEEDED (0x02)`, and abort immediately on `CANCEL (0x20)` or USB detach.
- [ ] **CPU0/CPU1 EP0 Safety & Signed Rollback-Safe Dual-OTA:** Check `s_webusb_busy` atomically in `CONTROL_STAGE_SETUP` (STALL non-`STAT`/`CANCEL`/`ABORT` requests if busy), pass static DRAM `s_rx_buf` to `tud_control_xfer()` in `CONTROL_STAGE_SETUP`, and set `s_webusb_busy = true` (release barrier) in `CONTROL_STAGE_DATA`. Execute `esp_ota_begin(..., OTA_WITH_SEQUENTIAL_WRITES, ...)` and `esp_ota_write()` strictly on CPU1. Enforce Ed25519 release signature verification by default (opt-in `CONFIG_VERIKEY_ALLOW_UNSIGNED_OTA=n` for local dev + touch), 30s idle `esp_ota_abort()` watchdog, `verikey_webusb_on_unmount()` cleanup, and deferred `esp_ota_mark_app_valid_cancel_rollback()` in `main/main.c` until `canokey_task` runs and USB mounts (when VBUS present).

## Implementation Steps

1. Run `git submodule update --init --recursive` and resolve the `[UNVERIFIED]` `canokey-core` CTAP2 CredentialManagement & `esp_tinyusb` BOS linkage details.
2. Update `components/canokey_port/include/verikey_canokey_port.h`, `device_port.c`, and `CMakeLists.txt` (add `VERIKEY_TRANSPORT_USB_WEBUSB`, exclusive transport lease + busy-rejection, WebUSB UP/cancel poll branch, `CANOKEY_USB_BCD_DEVICE 0x0101`, keep `ENABLE_IFACE_WEBUSB=0`).
3. Update `components/verikey_usb/usb_descriptors.c` (`bcdUSB=0x0210`, `bcdDevice=0x0101`, Interface 2, BOS + MS OS 2.0, `tud_vendor_control_xfer_cb()`, `verikey_webusb_service()` in `device_usb_service()`, `verikey_webusb_on_unmount()` in `TINYUSB_EVENT_DETACHED`).
4. Create `components/verikey_usb/usb_webusb_driver.c` implementing the canonical wire-protocol table, SETUP/DATA atomic handoff, physical `SESSION_UNLOCK` gate, and register `{ s_ccid_class_driver, s_webusb_class_driver }` via `usbd_app_driver_get_cb(*driver_count = 2)` while wiring `verikey_transport_acquire()` into `usb_ccid_driver.c` and `usb_ctaphid_bridge.c`.
5. Complete signed Dual-OTA in `components/verikey_usb/verikey_ota.c` (`OTA_WITH_SEQUENTIAL_WRITES`, Ed25519 signature verification + opt-in `CONFIG_VERIKEY_ALLOW_UNSIGNED_OTA`, `ABORT`, 30s watchdog, monotonic `chunk_idx`, `0xABCD5432` magic + anti-downgrade, >=500 ms post-`COMMIT` reboot) keeping CTAPHID `0xC0` isolated at `0x69`, and defer `esp_ota_mark_app_valid_cancel_rollback()` in `main/main.c`.
6. Build both `CONFIG_VERIKEY_HEADLESS_DEVKIT=y` and `=n` profiles with `idf.py build` and verify with `scripts/verify_phase1_host.py`.

## Todo

- [ ] Initialize `external/canokey-core` submodule and confirm CTAP2 CredentialManagement & `esp_tinyusb` BOS linkage
- [ ] Add `VERIKEY_TRANSPORT_USB_WEBUSB`, cross-transport lease wiring, and WebUSB UP/cancel poll branch in `canokey_port`
- [ ] Update `usb_descriptors.c` with Interface 2 (`0xFF`, 0 EPs), BOS, MS OS 2.0 WinUSB, `device_usb_service()` & unmount hooks
- [ ] Implement `usb_webusb_driver.c` (SETUP/DATA atomic handoff, `SESSION_UNLOCK` gate, OATH/CTAP2 allowlists, `CANCEL`/`ABORT`)
- [ ] Implement signed `OTA_WITH_SEQUENTIAL_WRITES` Dual-OTA in `verikey_ota.c` and defer rollback cancellation in `main/main.c`
- [ ] Verify clean `idf.py build` (both profiles) and `python3 scripts/verify_phase1_host.py`

## Verification

- `idf.py build` exits `0` for both `sdkconfig.devkit` and full-hardware configs (zero circular CMake dependency errors).
- `python3 scripts/verify_phase1_host.py` exits `0` (CTAPHID `GetInfo`, CCID OpenPGP/PIV/OATH SELECT `0x9000`, Admin rejected `0x6A82`).
- `lsusb -v -d 20a0:42d4` confirms `bcdUSB 2.10`, `bcdDevice 1.01`, 3 interfaces (HID, CCID, Vendor `0xFF` with `bNumEndpoints 0`), BOS WebUSB + MS OS 2.0 descriptors, and `<= 4 IN / 3 OUT` endpoints.
- Negative security tests: WebUSB returns `SESSION_LOCKED` before physical `SESSION_UNLOCK`; CTAP2 `MakeCredential (0x01)` returns `CTAP2_ERR_OPERATION_DENIED`; `SELECT Admin` returns `0x6A82`; unsigned OTA fails with `AUTH_REQUIRED` when `CONFIG_VERIKEY_ALLOW_UNSIGNED_OTA=n`; `CANCEL (0x20)` aborts UP prompt immediately.
