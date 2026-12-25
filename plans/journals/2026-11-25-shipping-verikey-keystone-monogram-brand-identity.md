---
title: Shipping VeriKey Keystone Monogram Brand Identity
date: 2026-11-25
summary: "Shipped Keystone Monogram brand identity (issue #27, verikey-web-manager 1.0.6 -> 1.0.7) after fixing all 6 code-reviewer findings."
---

# Shipping VeriKey Keystone Monogram Brand Identity

# Shipping VeriKey Keystone Monogram Brand Identity
**Date**: 2026-11-25 08:32
**Severity**: Low
**Component**: Brand Identity & Web Manager (`feat/keystone-brand-identity`, issue #27)
**Status**: Resolved

## What Happened

We shipped the approved **Keystone Monogram** brand identity on `feat/keystone-brand-identity` (issue #27, PR #28) and bumped `verikey-web-manager` from `1.0.6` to `1.0.7` (`web/package.json`). Starting from 3 graded concepts on an Open Design preview board, the user picked Concept A (*Keystone Monogram*), asked to remove the bottom rectangle under the `V`, and signed off on a dedicated Keystone board before repo integration. We delivered standalone SVGs, full 29-token JSON/CSS exports (`docs/design/brand/tokens/tokens.json` & `tokens.css`), GitHub OG/README/Launch Hero banners, PWA `web/public/manifest.webmanifest`, adaptive `web/public/favicon.svg`, and the inline theme-aware monogram in `web/src/components/AppShell.tsx`.

## The Brutal Truth

The creative sign-off felt great, which made it easy to treat repo integration too casually. Sending the branch to a fresh-context `code-reviewer` returned 0 critical bugs but 6 informational findings that exposed unwired PWA icons, an incomplete token dump, washed-out light-mode contrast on `brand-board.html`, missing SVG accessibility roles, and zero automated tests for brand assets.

## Technical Details

- **Token & Semantic Lock:** Locked 1:1 to all 29 light + 29 dark M3 roles in `docs/design/brand/tokens/tokens.json` (`#006874`/`#82D3E0` Security Teal; Amber-Bronze `#7C5800`/`#F6BE48` strictly reserved for physical hardware User Presence `UP_NEEDED` cues; `0px` drop shadows; zero-CDN self-hosted typography under `web/index.html` CSP `default-src 'self'`).
- **Adaptive Surfaces:** `web/public/favicon.svg` switches `#006874`/`#FFFFFF` to `#82D3E0`/`#00363D` via `@media (prefers-color-scheme: dark)`; `web/src/components/AppShell.tsx` (`L280-L303`) binds the `28×28` monogram directly to `var(--mui-palette-m3-primary)` and `var(--mui-palette-m3-onPrimary)`.
- **Review Fixes Applied (6/6):** Wired `./icon-192.png` and `./icon-512.png` in `web/public/manifest.webmanifest`, restored full 29-token M3 parity, fixed adaptive light-mode contrast in `docs/design/brand/brand-board.html`, added `role="img"` to lockup SVGs, and added a brand-asset/CSP/accessibility contract test in `web/src/components/ui-safety-and-ax.test.tsx`.

## Lessons Learned

Brand assets in a zero-CDN, CSP-locked security portal are production frontend infrastructure. Always ship an automated contract test enforcing token parity, CSP compliance, and `role="img"`/`aria-label` invariants alongside SVG lockups and PWA manifests.

## Next Steps

- **Maintainer:** Upload `docs/design/brand/banners/banner-github-og-1280x640.png` in GitHub Settings → General → Social preview.
- **Firmware owner:** Optionally port the 1-bit `docs/design/brand/logos/verikey-mark-oled.svg` onto the `128×32` `SSD1306` OLED boot splash.

> Historical work record — not durable authority. Prefer docs/specs/ADRs for current decisions.
