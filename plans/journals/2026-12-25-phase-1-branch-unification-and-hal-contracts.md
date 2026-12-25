---
title: phase-1-branch-unification-and-hal-contracts
date: 2026-12-25
summary: "Unified main, retired v2/thesis branches, locked pure-C HAL contracts and shared canokey CMake codegen"
---

# phase-1-branch-unification-and-hal-contracts

## What happened
- Fast-forwarded local `main` to `origin/main` (`0a265bd`), preserving PR `#35` npm dependency updates and `plans/261206-0705-verikey-thesis-trustm-digital-sign/`.
- Selectively reconciled `WeAct STM32U585CIU6` (`Zephyr + TF-M + MCUboot`) and `NXP PN7160A1HN` (I2C NCI 2.0) specifications from `v2` into all 8 evergreen docs (`README.md`, `docs/*.md`, `wiki/diy/bom-and-wiring.md`) while keeping `OPTIGA Trust M` documented as an optional `ESP32-S3` module seam.
- Authored 7 pure-C, zero-SDK-include headers in `firmware/core/include/` (`vk_err.h`, `vk_config.h`, `vk_hal_{platform,storage,crypto,ota,bus}.h`) locking 76-byte `OTA_INFO (0x30)` v2 (`_Static_assert`), domain-separated `"VeriKey-OTA-v2"` preimage constants, `"VKSE050\0"` 32-byte envelope + `rsa_key_t.p` view, managed `vk_crypto_lfs_{encrypt,decrypt}()`, `vk_zeroize()`, and compile-time `#error` capability guards.
- Extracted `firmware/core/cmake/canokey_codegen.cmake` with `CANOKEY_VERSIONS_FILE` (fixing the latent zero-version overwrite from upstream `ReleaseVersions.cmake`), TinyCBOR 7.0 shims, `ctap_get_info_cbor.inc`, `canokey-core-git-rev.h`, `ENABLE_NFC` toggle, and `-Wl,--wrap=wait_for_user_presence` + conditional `-Wl,--wrap=is_nfc`.
- Committed changes on `main` (`311a366`, `5944216`), pushed `main` to `origin`, and deleted both local and remote `v2` and `thesis` branches as authorized in Validation Session 1.

## Verification
- `grep -rn "esp_err\.h\|freertos/\|zephyr/\|stm32u5xx\|psa/crypto\.h" firmware/core/` returned 0 matches.
- `gcc -std=gnu11 -fsyntax-only -Wall -Wextra -Werror` passed all 7 headers standalone and combined across `ESP32-S3` and `STM32U585` macro matrices, plus all 6 negative `#error` compile checks.
- `python3 external/canokey-core/scripts/gen_ctap_get_info.py` succeeded with `--restrict-algorithms 0 --credential-id-size 70` (`FIRMWARE_VERSION = 1`). Note: `cmake` binary is not installed in this container, so `canokey_codegen.cmake` was verified by static audit + direct Python generator execution; full CMake execution will run in Phase 2 (`host-sim` / ESP-IDF CI).

## Next steps
- Proceed to Phase 2 (`phase-02-core-extraction-and-esp32s3-port.md`): extract `firmware/core/`, hybrid `firmware/modules/{oled_ssd1306,input_buttons}`, native `firmware/ports/esp32s3/`, and Linux `host-sim` test suite.

> Historical work record — not durable authority. Prefer docs/specs/ADRs for current decisions.
