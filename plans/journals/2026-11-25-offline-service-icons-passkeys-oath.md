---
title: Offline Monochrome Service Icons for Passkeys and 2FA
date: 2026-11-25
summary: "Added 100% offline curated monochrome brand icons (61 services) with 2-letter monogram fallback to PasskeysView and OathView while preserving strict CSP and zero network calls."
---

# Offline Monochrome Service Icons for Passkeys and 2FA

**Date**: 2026-11-25 15:22
**Severity**: Low
**Component**: VeriKey Web Manager (`web/src/icons/`, `ServiceIcon.tsx`, `PasskeysView.tsx`, `OathView.tsx`)
**Status**: Resolved

## What Happened

Implemented 100% offline monochrome service icons across both the Passkeys (`PasskeysView.tsx`) and 2FA OATH (`OathView.tsx`) pages using a shared `40×40` Material 3 tonal badge (`ServiceIcon.tsx`) backed by a static TypeScript catalog of 61 curated passkey & 2FA providers (`service-icons.ts`, sourcing CC0 vector paths from Simple Icons v16.38.1 and CC BY 4.0 marks from Font Awesome Free Brands for trademark-removed brands such as Microsoft, AWS, Amazon, Slack, LinkedIn, and OpenAI).

## Key Findings & Review Fixes

1. **Bundle budget discipline:** The first 71-entry draft added `+25.23 kB` gzipped to `dist/assets/index-*.js` (0.23 kB over the `< 25 kB` target). Trimming 10 lower-frequency entries brought the delta to `+21.60 kB` gzipped (`213.74 kB -> 235.34 kB`).
2. **Independent code review caught 2 High spoofing bugs:**
   - Naive `:` and `/` slicing in `normalizeDomain` allowed `https://github.com:pass@evil.com`, `google.com:evil.org`, and `google.com/evil.org` to resolve to trusted brand icons. Replaced with `new URL()` authority parsing for `http(s)://` issuers and strict trailing `:\d+$` numeric port stripping plus invalid-character rejection for host domains.
   - ASCII-only `[^a-z0-9]+` stripping in issuer normalization silently dropped non-ASCII letters (`GitHub 伪造`, `銀行X`, `Éx`, `С-GitHub`), causing false-positive matches. Switched to Unicode-preserving `/[^\p{L}\p{N}]+/gu`.
3. **Layout & fallback hardening:** Added `minWidth: 0` + `noWrap` on the Passkeys RP heading (`flexShrink: 0` on the count chip), hardened `getMonogramFallback` against ports/punctuation/3-char Unicode case-folding (`üß -> ÜS`), and added strict SVG path allowlist and domain/issuer collision assertions in `service-icons.test.tsx`.

## Verification

- `npm --prefix web run typecheck` (`tsc --noEmit`): PASS
- `npm --prefix web test` (`vitest run`): 6/6 files, 32/32 tests PASS (including `ui-safety-and-ax.test.tsx` zero-raw-hex/zero-shadow/CSP invariants)
- `npm --prefix web run build` (`vite build`): PASS (`+21.60 kB` gzipped delta)

> Historical work record — not durable authority. Prefer docs/specs/ADRs for current decisions.
