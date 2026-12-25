---
title: Standardizing VeriKey Copy to Web Manager
date: 2026-11-25
summary: "Removed user-facing Material 3 branding across banners, web metadata, and docs (issue #29, verikey-web-manager 1.0.7 -> 1.0.8)."
---

# Standardizing VeriKey Copy to Web Manager

# Standardizing VeriKey Copy to Web Manager
**Date**: 2026-11-25 08:50
**Severity**: Low
**Component**: Brand Assets, Web Manager Metadata & Docs (`fix/remove-material3-branding`, issue #29)
**Status**: Resolved

## What Happened
Removed user-facing `"Material 3"` product branding across `README.md`, `docs/design/brand/` (3 banner SVGs + re-rendered PNGs, `brand-board.html`), `web/` (`index.html`, `package.json` bumped `1.0.7` → `1.0.8`, `manifest.webmanifest`, `llms.txt`), and top-level docs (`docs/README.md`, `design-guidelines.md`, `project-overview-pdr.md`, `project-roadmap.md`, `system-architecture.md`) so the product consistently reads **"Web Manager"**.

## Technical Details
- Added automated regression guards (`not.toMatch(/material\s*3/i)`) for `web/index.html`, `manifest.webmanifest`, and `llms.txt` in `web/src/components/ui-safety-and-ax.test.tsx`.
- Left internal technical M3 token specs (`docs/design/verikey-web-manager-m3-spec.md`, `web/src/theme/m3-theme.ts`) intact.
- Fresh-context `code-reviewer` returned 0 critical and 2 informational findings (updated `docs/system-architecture.md:11` Mermaid label too).

> Historical work record — not durable authority. Prefer docs/specs/ADRs for current decisions.
