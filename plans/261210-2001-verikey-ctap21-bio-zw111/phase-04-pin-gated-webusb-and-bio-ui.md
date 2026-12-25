---
phase: 4
title: "Phase 4: PIN-Gated WebUSB SESSION_UNLOCK & Web Manager #bio UI"
status: pending
priority: P1
effort: "8h"
dependencies: [1, 2, 3]
---

# Phase 4: PIN-Gated WebUSB `SESSION_UNLOCK` & Web Manager `#bio` UI

> **Pre-condition:** Phase 3 CTAP 2.1 `CP 0x06/0x07` and `0x09/0x40` verified on firmware.

## Goal

Harden WebUSB Interface 2 (`SESSION_UNLOCK 0x03`) so unlocking VeriKey Web Manager requires **both a cryptographic FIDO2 PIN proof (zero plaintext PIN on USB, rejecting UV tokens) and a fresh `GPIO1` button press** (blocking Active UART MITM from reading OATH/Passkeys), expose CTAP 2.1 `0x09`/`0x40` over existing `CTAP_MGMT_CMD (0x10)` with zero extra USB endpoints, and ship the `#bio` Fingerprint Management view in Web Manager.

## Context & Verified Codebase Surfaces

<!-- Red-Team Session 1: Applied Findings #2, #3, #6, #9, #11, #12, #13, #14 -->
- **WebUSB driver (`components/verikey_usb/include/verikey_usb.h:33-55`, `components/verikey_usb/usb_webusb_driver.c:41-50, 86-131, 197-325, 374-666`):**
  - Existing `bRequest` values: `0x00–0x03`, `0x10–0x11`, `0x20`, `0x30–0x35`. Thesis Phase 3 reserves `0x40–0x44`. **`0x04` (`UNLOCK_CHALLENGE`) and `0x05` (`SESSION_LOCK`) are unallocated**.
  - `VERIKEY_WEBUSB_REQ_STAT (0x02)` (`usb_webusb_driver.c:209-215`) currently overrides `IDLE` to `SESSION_LOCKED (0x03)` whenever `!webusb_session_is_unlocked()`. Must add a dedicated `VERIKEY_WEBUSB_STAT_BOOTSTRAP_IDLE (0x05)` (or explicit session-state distinction) so pre-unlock CTAP bootstrap commands complete cleanly without `DeviceContext.tsx:201, 298` falsely inferring `sessionUnlocked === true`.
  - `VERIKEY_WEBUSB_REQ_SESSION_UNLOCK (0x03)` (`usb_webusb_driver.c:285-294, 314-328`) currently enforces `wLength == 0` in `CONTROL_STAGE_SETUP` and must migrate to `tud_control_xfer(..., s_rx_buf)` + `CONTROL_STAGE_DATA` release-barrier handoff.
  - **Threat-model clarity on CCID OATH:** OATH over CCID Interface 1 (`apdu.c:680-682`, `oath.c:84-86`) is independent of WebUSB `SESSION_UNLOCK`; touch-required OATH entries use `GPIO1` (`BUTTON_ONLY`), and full CCID protection relies on setting an OATH password.
- **Web frontend (`web/src/`):**
  - `web/src/usb/transport.ts:1-29` & `webusb-transport.ts:265-322` (`unlockSession()` + `waitUntilIdle()` + `transmitCtapMgmt()`).
  - `web/src/protocols/ctap2-client.ts:18-24, 246-280`: uses `cbor2`, `getPinToken(pin)` currently **hardcodes permission `0x04` (`cm` only)** at `:264`!
  - `web/src/usb/error-messages.ts:29-48`: existing table has shifted/wrong codes vs `ctap-errors.h:15-35` (`0x17` wrongly mapped to `LIMIT_EXCEEDED`, `0x2D` wrongly mapped to `USER_ACTION_TIMEOUT`, `0x12`/`0x14`/`0x16` shifted, `0x2F`/`0x3C`/`0x3E`/`0x3F`/`0x40` missing) — must be reconciled 1:1.
  - `web/src/state/DeviceContext.tsx:20, 92-99, 179-190, 295-364` & `web/src/components/AppShell.tsx:48-58, 203-209, 403`: `"Tap to Unlock"` chip (`AppShell.tsx:203-209`) and snackbar action (`DeviceContext.tsx:353-364`) call 0-arg `unlockSession()`, and `"Lock Session Now"` (`AppShell.tsx:403`) calls local-only `lockSessionLocal()`.

## Requirements

### Firmware: PIN-Gated `SESSION_UNLOCK (0x03)` & Bio Allowlist (`components/verikey_usb/`)
- [ ] Add `VERIKEY_WEBUSB_REQ_UNLOCK_CHALLENGE = 0x04` (IN, 16-byte single-use random nonce) and `VERIKEY_WEBUSB_REQ_SESSION_LOCK = 0x05` (OUT, 0 B — immediately locks `s_session_unlocked = false`, calls `device_applet_context_reset()` -> wipes PUAT, and releases WebUSB lease).
  - **Cross-core & RNG safety:** Pre-generate/refill the 16-byte nonce on **CPU1** via `random_buffer()` (respecting `s_sar_adc_rng_mutex`) and synchronize nonce/expiry/valid reads with **CPU0** via a `portMUX_TYPE` spinlock copied into a `CFG_TUSB_MEM_ALIGN` static TX buffer. Never call blocking mutexes or raw `esp_fill_random()` inside CPU0 `CONTROL_STAGE_SETUP`.
- [ ] Add `VERIKEY_WEBUSB_STAT_BOOTSTRAP_IDLE = 0x05` (returned by `STAT 0x02` when `!webusb_session_is_unlocked() && s_last_cmd_was_bootstrap && !s_webusb_busy && s_last_stat == IDLE`), clearing `s_last_cmd_was_bootstrap` on `CTAP_MGMT_RESP` read or unmount so `connectDevice()` NEVER confuses bootstrap completion with `sessionUnlocked === true`. Do NOT call `webusb_touch_session()` during pre-unlock bootstrap commands.
- [ ] Add a strict **pre-unlock CTAP bootstrap allowlist** (`usb_webusb_driver.c:479-564` + `ctap_client_pin()` post-CBOR-parse guard):
  - Permit ONLY `0x04` (`GetInfo`), `0x06` (`ClientPIN` subcommands `0x01`, `0x02`, `0x03` [virgin `SetPIN`], `0x05`, `0x09` — enforced inside `ctap_client_pin()` after duplicate-key-rejecting CBOR parse), and **`0x07` (`CTAP_RESET` — already protected by `< 10 s` boot window + dedicated `GPIO1` button so PIN-blocked users are never trapped!)**.
  - Reject `ClientPIN 0x04` (`ChangePIN`), `0x06` (UV token), `0x07`, and ALL of `0x09`/`0x40` (`BioEnrollment`), `0x0A`/`0x41` (`CredMgmt`), and `APDU_CMD (0x00)` (OATH/PIV) until `s_session_unlocked == true`.
  - Hold `verikey_transport_set_webusb_busy(true)` (or keep transport lease pinned briefly during the 30 s unlock window) so a background `pcscd` CCID poll cannot trigger `device_applet_context_reset()` between `ClientPIN 0x09` and `SESSION_UNLOCK 0x03`.
- [ ] Harden `VERIKEY_WEBUSB_REQ_SESSION_UNLOCK (0x03)` (`usb_webusb_driver.c:285-329, 374-399`):
  - **Migrate to `CONTROL_STAGE_DATA` OUT handoff:** Accept `{ uint8_t pin_protocol (1 or 2); uint8_t mac[16 or 32]; }` (`wLength = 17` for P1 or `33` for P2; reject `wLength == 0` with STALL/`SESSION_LOCKED`), copy via `tud_control_xfer(..., s_rx_buf, wLength)`, publish `s_webusb_busy = true` in `CONTROL_STAGE_DATA`, and pass `rx_len` into `webusb_handle_session_unlock(rx_len)`.
  - Call public wrapper **`verikey_canokey_verify_webusb_unlock_proof(pin_protocol, mac, mac_len, nonce_16B)`** exported in `components/canokey_port/include/verikey_canokey_port.h` (never including private `applets/ctap/secret.h` in `verikey_usb`) verifying ALL of:
    1. `has_pin() > 0` and `consecutive_pin_counter > 0`
    2. Single-use 16B challenge nonce is active & unexpired (immediately zeroized under spinlock on read to prevent replay)
    3. `cp_is_token_from_pin() == true` (rejects any UV-derived token!)
    4. `cp_get_user_verified_flag_value() == true`, `!cp_has_associated_rp_id()`, and `cp_has_permission(CP_PERMISSION_CM | CP_PERMISSION_BE)` (rejects spent, zero-permission, or RP-scoped tokens!)
    5. `cp_verify_pin_token("VK_WEBUSB_UNLOCK" || nonce_16B, 32, mac, pin_protocol)` succeeds.
  - Then require fresh-edge physical confirmation via **`verikey_uv_request(VERIKEY_UV_POLICY_BUTTON_ONLY, ...)` (`GPIO1` button strictly — NEVER `ZW111` fingerprint!)** with `verikey_webusb_up_set_active(true)` and `CANCEL (0x20)` support.
  - On confirm -> call `cp_refresh_pin_uv_auth_token_timeout()` (so user gets a fresh 30 s window after pressing `GPIO1`), set `s_session_unlocked = true`, `s_last_stat = IDLE (0x00)`.
- [ ] Widen `webusb_is_ctap_mgmt_allowed()` (`usb_webusb_driver.c:119-131`) to allow `0x09` (`VK_CTAP_BIO_ENROLLMENT`) and `0x40` (`VK_CTAP_BIO_ENROLLMENT_PRE`) ONLY when `s_session_unlocked == true` (keeping `0x01`/`0x02` permanently blocked with `0x27`).
- [ ] Ensure `device_bio_enroll_*` running over `VERIKEY_TRANSPORT_USB_WEBUSB` toggles `verikey_webusb_up_set_active(true/false)`, polls `verikey_webusb_cancel_is_set()`, and NEVER sends HID keepalives on EP `0x81`.

### Web Manager Frontend (`web/src/`)
- [ ] Update `web/src/usb/transport.ts` & `webusb-transport.ts`: add `UNLOCK_CHALLENGE: 0x04`, `SESSION_LOCK: 0x05`, `WEBUSB_STAT.BOOTSTRAP_IDLE: 0x05`; add `transmitCtapMgmtBootstrap()` accepting `BOOTSTRAP_IDLE` without setting `sessionUnlocked = true`; update `unlockSession(pinProof)` to pass `{protocol, mac}` on `SESSION_UNLOCK (0x03)` and add `lockSession()` calling `SESSION_LOCK (0x05)`.
- [ ] Reconcile `CTAP2_ERR_NAMES` in `web/src/usb/error-messages.ts:29-48` **1:1 against `external/canokey-core/applets/ctap/ctap-errors.h`** (fixing existing shifted `0x12`/`0x14`/`0x15`/`0x17`/`0x2D` entries and adding `0x2F` `USER_ACTION_TIMEOUT`, `0x3C` `UV_BLOCKED`, `0x3E` `INVALID_SUBCOMMAND`, `0x3F` `UV_INVALID`, `0x40` `UNAUTHORIZED_PERMISSION`).
- [ ] Update `web/src/protocols/ctap2-client.ts`:
  - Parameterize `getPinToken(pin, permissions = 0x04)` so callers can request `cm (0x04)`, `be (0x08)`, or `cm | be (0x0c)`, and add `computeWebUsbUnlockMac(token, protocol, nonce)` using `pinProtocolAuthenticate()` in `ctap2-crypto.ts`.
  - Add CTAP 2.1 `getUvRetries()` (`CP 0x07`) and full `bioEnrollment` (`0x09`) client methods: `getBioModality()`, `getSensorInfo()` (parsing key `0x08` `maxTemplateFriendlyName`), `bioEnrollBegin()`, `bioEnrollCaptureNext()`, `bioEnrollCancel()`, `bioEnumerate()`, `bioSetFriendlyName()`, `bioRemove()`.
  - Parse new `GetInfo` fields (`uv`, `bioEnroll`, `userVerificationMgmtPreview`, key `0x12` `uvModality`).
- [ ] Update `SessionLockedCard.tsx`, `AppShell.tsx`, & `DeviceContext.tsx`:
  - Route ALL unlock entry points (`SessionLockedCard`, `AppShell.tsx:203-209` `"Tap to Unlock"` chip, and `DeviceContext.tsx:353-364` snackbar action) through a single shared **PIN + `GPIO1` Unlock Dialog** (zero 0-arg `unlockSession()` calls left).
  - Route `"Lock Session Now"` (`AppShell.tsx:403`) through firmware `SESSION_LOCK (0x05)` + local secret zeroization.
<!-- Updated: Validation Session 1 - Locked mandatory virgin-key SetPIN bootstrap before Web Manager unlock -->
  - Enforce mandatory virgin-key PIN bootstrap (`clientPin === false`): block `#passkeys`/`#oath`/`#bio` until the user sets a FIDO2 PIN inline via pre-unlock `ClientPIN 0x03`, while keeping `#firmware` OTA and a `"Factory Reset (within 10s of plug-in)"` recovery button on `SessionLockedCard` accessible for `PIN_BLOCKED` / forgotten-PIN recovery.
  - Handle CTAP 2.1's real **30-second PUAT inactivity timeout** gracefully in `#bio` and `#passkeys` (prompting for PIN re-auth on `CTAP2_ERR_PIN_AUTH_INVALID` instead of assuming a 5-minute PUAT lifetime).
- [ ] Create `web/src/views/BioView.tsx` (route `#bio`, desktop Navigation Rail + compact mobile access from `#pin-reset` so mobile bottom bar never overflows with Thesis `#sign`/`#security`):
  - Displays sensor status (Ready / Locked 5-strike / Swap Warning), UV retries remaining (`X / 5`), enrolled templates list (up to 10) with inline rename (<= 32 B UTF-8) and confirmed delete, plus CCID OATH password advisory note.
  - Multi-sample enrollment wizard showing live sample progress (`remainingSamples`), sample feedback (`lastEnrollSampleStatus`), and clean Cancel (`bioEnrollCancel()` + WebUSB `CANCEL 0x20`).
- [ ] Update `web/src/usb/mock-transport.ts` to simulate `UNLOCK_CHALLENGE (0x04)`, `SESSION_LOCK (0x05)`, `BOOTSTRAP_IDLE (0x05)`, PIN-gated `SESSION_UNLOCK (0x03)`, `CP 0x07`, and CTAP 2.1 `0x09`, and add Vitest suites (`ctap2-client.test.ts`, `webusb-transport.test.ts`, `BioView.test.tsx`).

## Files to Create / Modify

- Create: `web/src/views/BioView.tsx`
- Create: `web/src/views/BioView.test.tsx`
- Modify: `components/verikey_usb/include/verikey_usb.h` (add `VERIKEY_WEBUSB_REQ_UNLOCK_CHALLENGE = 0x04`, `VERIKEY_WEBUSB_REQ_SESSION_LOCK = 0x05`, `VERIKEY_WEBUSB_STAT_BOOTSTRAP_IDLE = 0x05`)
- Modify: `components/verikey_usb/usb_webusb_driver.c` (pre-unlock bootstrap allowlist incl. `0x07`, `BOOTSTRAP_IDLE`, `CONTROL_STAGE_DATA` PIN-MAC + `GPIO1` `SESSION_UNLOCK`, `SESSION_LOCK`, widen CTAP allowlist to `0x09`/`0x40`)
- Modify: `web/src/usb/transport.ts`, `web/src/usb/webusb-transport.ts`, `web/src/usb/mock-transport.ts`, `web/src/usb/error-messages.ts`
- Modify: `web/src/protocols/ctap2-client.ts`, `web/src/protocols/ctap2-client.test.ts`, `web/src/usb/webusb-transport.test.ts`
- Modify: `web/src/state/DeviceContext.tsx`, `web/src/state/DeviceContext.test.tsx`
- Modify: `web/src/components/SessionLockedCard.tsx`, `web/src/components/AppShell.tsx`, `web/src/App.tsx`

## Tasks & Steps

1. Implement `UNLOCK_CHALLENGE (0x04)` (CPU1 `random_buffer()` + spinlock), `SESSION_LOCK (0x05)`, `BOOTSTRAP_IDLE (0x05)`, `CONTROL_STAGE_DATA` PIN-MAC + `GPIO1`-only `SESSION_UNLOCK (0x03)` (via `verikey_canokey_verify_webusb_unlock_proof`), and `0x09`/`0x40` allowlist in `components/verikey_usb/`.
2. Extend `web/src/usb/` transport & `mock-transport.ts` for `BOOTSTRAP_IDLE`, PIN-gated unlock, `SESSION_LOCK`, and 1:1 reconciled `ctap-errors.h` codes.
3. Parameterize `getPinToken()` permissions and implement CTAP 2.1 `bioEnrollment` (`0x09`) + `getUvRetries()` (`0x07`) in `ctap2-client.ts`.
4. Route all unlock/lock entry points (`SessionLockedCard`, `AppShell` chip, `DeviceContext` snackbar, `"Lock Session Now"`, virgin SetPIN + 10s Reset recovery) and build `BioView.tsx` (`#bio`) with 30 s PUAT re-prompt handling.
5. Add unit & component tests and verify zero TypeScript/Vitest/Vite build errors.

## Todo

- [ ] Implement `UNLOCK_CHALLENGE (0x04)`, `SESSION_LOCK (0x05)`, `BOOTSTRAP_IDLE (0x05)`, & `CONTROL_STAGE_DATA` `SESSION_UNLOCK (0x03)` in `usb_webusb_driver.c`
- [ ] Widen WebUSB CTAP allowlist to `0x09`/`0x40` (and pre-unlock `0x07`) with `UP_NEEDED` + `CANCEL (0x20)` & zero HID EP `0x81` keepalives
- [ ] Reconcile `error-messages.ts` 1:1 with `ctap-errors.h` and extend `ctap2-client.ts`, `webusb-transport.ts`, `mock-transport.ts`
- [ ] Update `SessionLockedCard.tsx`, `AppShell.tsx`, `DeviceContext.tsx` for PIN+`GPIO1` unlock, `SESSION_LOCK`, virgin SetPIN, & 10s Reset recovery
- [ ] Build `BioView.tsx` (`#bio`) with 30 s PUAT re-auth handling and pass `npm run typecheck && npm test && npm run build`

## Verification

```bash
# Firmware build (zero extra USB endpoints verified)
idf.py -B build_devkit -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.devkit" build
# Web Manager strict typecheck, Vitest suite, and production bundle
cd web && npm run typecheck && npm test && npm run build
```

## Success Criteria

- `SESSION_UNLOCK (0x03)` with empty payload, replayed nonce, wrong MAC, or UV-derived token is rejected (`SESSION_LOCKED`); valid PIN-derived MAC + fresh `GPIO1` press unlocks session.
- `APDU_CMD` (OATH/PIV), `CredMgmt (0x0A)`, and `BioEnrollment (0x09)` remain blocked (`0x6982` / `0x27`) until PIN + `GPIO1` unlock succeeds.
- Web Manager `#bio` enrolls, renames, lists, cancels, and deletes fingerprints cleanly in both `?mock=1` and live hardware modes; `npm run typecheck && npm test && npm run build` all pass.

## Risk Assessment

- **30-Second CTAP 2.1 PUAT Inactivity Timeout vs 5-Minute Web Manager Session:** `secret.c:27` expires `pinUvAuthToken` after 30 s of inactivity (whereas `s_session_unlocked` lasts 5 minutes). Mitigated by refreshing `timeout_value` after blocking `GPIO1` / enrollment prompts and prompting for PIN re-auth cleanly on `CTAP2_ERR_PIN_AUTH_INVALID` in `#bio` and `#passkeys`.
- **Background CCID Poll During Pre-Unlock Sequence:** Mitigated by keeping the WebUSB lease pinned across the `ClientPIN -> SESSION_UNLOCK` handshake so `pcscd` cannot trigger `device_applet_context_reset()` mid-unlock.
- **Mobile Bottom Navigation Overflow:** With Thesis adding `#sign` and `#security`, mobile `< 900px` bottom nav keeps 4–5 primary tabs and surfaces `#bio` via `#pin-reset` quick link + desktop Navigation Rail.
