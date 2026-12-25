---
title: phase-2-pr36-post-bench-review-fixes
date: 2026-12-25
summary: "Fixed all 10 blocking and 8 hardening findings from PR #36 code review on fix/phase-2-review-hardening"
---

# phase-2-pr36-post-bench-review-fixes

## What happened
- Reviewed merged PR #36 (`f989b4d` / `5d0bff5`) after ESP32-S3 bench verification and branched `fix/phase-2-review-hardening` from `origin/main`.
- Repaired all 3 CRITICAL and 7 HIGH findings plus 8 MEDIUM/LOW hardening items across `firmware/core/`, `firmware/modules/`, `firmware/ports/esp32s3/`, `firmware/host_sim/`, `test_app/`, `scripts/`, and `.github/workflows/firmware-build.yml`:
  - Rejected extended-length APDUs and clamped `capdu.le <= sizeof(s_tx_buf) - 2` in `usb_proto_webusb.c` (prevents BSS overflow on Case 2E OATH LIST/CALCULATE_ALL).
  - Upgraded `scripts/sign_ota.py` + `scripts/test_sign_ota.py` and `.github/workflows/firmware-build.yml` `release` job to OTA v2 72-byte domain-separated signatures (`"VeriKey-OTA-v2" || mcu_id || ota_format || board_preset[24] || SHA256(bin)`).
  - Removed unconditional periodic `s_ccid_wtx_timer` from `tusb_adapter.c` (stopping idle Bulk-IN WTX packets, `bulkin_ephemeral` corruption, and `ota_reboot_cb` stomping) and added a `s_reboot_deadline_us` watchdog fallback in `usb_proto_ota.c`.
  - Fixed CI `-B firmware/ports/esp32s3/${{ matrix.profile.build_dir }}` + `if-no-files-found: error` and added a `build-test-app` CI job.
  - Enforced symmetric preemption checks (`device_applet_session_owner`, `CTAPHID_TxBusy`, `CCID_CanReceive`, `apdu_session_can_preempt`), prevented WebUSB APDU/CTAP or 5s OATH timeouts from clearing OTA's busy lease, moved CTAPHID RX to an 8-slot lock-free SPSC ring drained solely on CPU1, staged CCID Bulk-OUT exclusively on CPU1, deferred mount/open init to CPU1, and cleared DRAM PINs/sessions + CCID state on USB unmount.
  - Bracketed `ADC_UNIT_1` init in `esp_platform.c` with `vk_rng_lock_for_adc()` / `vk_rng_unlock_after_adc()`, fixed `SECP521R1` 66-byte digest signing + SE envelope ECDH guard + truncated NVS key fail-closed handling in `esp_crypto_psa.c`, moved initial `vk_ui_show_status` before spawning `canokey_task` in `main.c`, debounced pre-held button release in `input_buttons.c`, fixed signed negative shift UB in `ed25519_standalone.c`, expanded `board_pins.h` LED collision guards, and fixed stack UAF in `test_verikey_phase1.c`.

## Verification
- Built and ran `firmware/host_sim/` with `gcc -Wall -Wextra -Werror -fsanitize=address,undefined` (6/6 test suites passing, 0 warnings, 0 ASan/UBSan errors) including new regression tests for Case 2E APDU rejection, OTA mid-flash lease preservation, chatter-glitch UP rejection, CCID/CTAPHID symmetric busy/unmount/SPSC burst paths.
- Verified 0 forbidden SDK headers under `firmware/core/` and `firmware/modules/`.
- Verified Python syntax (`py_compile`) and 72-byte OTA v2 digest parity between `scripts/sign_ota.py` and `usb_proto_ota.c`.

## Next steps
- Commit and push `fix/phase-2-review-hardening` to run GitHub Actions CI (`host-sim`, `esp32s3-headless`, `esp32s3-full`, `build-test-app`, `test-signing-tool`), and re-verify on ESP32-S3 hardware if desired.

> Historical work record — not durable authority. Prefer docs/specs/ADRs for current decisions.
