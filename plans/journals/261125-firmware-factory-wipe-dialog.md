# Factory Wipe Accordion Clipped Below the Fold in FirmwareView

**Date**: 2026-11-25 07:44
**Severity**: Medium
**Component**: VeriKey Web Manager v1.0.6 (`web/src/views/FirmwareView.tsx`, branch `fix/firmware-factory-wipe-dialog`, issue #25)
**Status**: Resolved

## What Happened

On desktop viewports, the standalone red `Factory Wipe & Flash (Merged 0x0)` accordion sitting underneath the WebSerial Recovery card was clipped below the fold. Users looking for a merged `0x0` factory wipe couldn't see the control without scrolling past a tall card stack, making the recovery UI feel incomplete.

## The Brutal Truth

Honestly, this was a self-inflicted layout mess. We bolted a full-width danger accordion onto the bottom of an already tall Recovery view and never checked whether it actually sat inside a normal desktop viewport. Worse, even during the fix, code review had to catch three basic oversights: the dialog trigger wasn't locked during an active discrete flash, the progress bar lacked an accessible label, and we initially reached for deprecated MUI v6 `TransitionProps` in a `@mui/material@^7.0.0` codebase.

## Technical Details

- **Trigger & Dialog**: `web/src/views/FirmwareView.tsx` (lines 662–832). Replaced the bottom danger accordion with a compact `variant="text" color="error" size="small"` button (`Advanced: Factory Wipe & Flash (Merged 0x0)`) inline in the Recovery card's action row, opening an M3 confirmation `Dialog` (`aria-labelledby="factory-wipe-dialog-title"`, `aria-modal="true"`).
- **Review polish**:
  - Added `disabled={flashing}` to the trigger button so a user cannot open the wipe dialog mid-discrete-flash.
  - Added `aria-label="Factory wipe flash progress"` to the dialog's `<LinearProgress>` (and `aria-label="Recovery flash progress"` to the discrete recovery progress bar).
  - Migrated `TransitionProps` to MUI v7 `slotProps={{ transition: { onEntered: () => cancelWipeRef.current?.focus() } }}` so focus lands safely on `Cancel`.
  - Expanded Vitest coverage to assert the WebSerial `WIPE` confirmation unlock path (`wipeConfirm !== 'WIPE'`).

## What We Tried

We rejected keeping the standalone accordion or cramming vertical padding across the Running Firmware, Releases, and Recovery cards just to squeeze it above the fold—that would have made the whole page feel cramped without solving the visual noise of a permanently visible red block.

## Root Cause Analysis

We treated a rare, destructive action as a permanent sibling block in the vertical layout instead of following the modal confirmation pattern already established in `web/src/views/PinResetView.tsx` for FIDO2 Factory Reset.

## Lessons Learned

- Secondary destructive actions belong behind a compact action-row trigger and a confirmation `Dialog`, never stacked below tall cards where desktop viewports silently clip them.
- In MUI v7, default to `slotProps.transition` instead of `TransitionProps`, and always verify shared `flashing` mutexes on every button that can open a competing flow.

## Next Steps

- **Maintainer (before next UI release)**: Audit remaining views in `web/src/views/` for any legacy `TransitionProps` usage or stacked danger accordions below the fold.
- **CI / PR review (ongoing)**: Keep Vitest coverage on destructive confirmation gates (`WIPE` / reset modals) mandatory on PRs touching `web/src/views/`.
