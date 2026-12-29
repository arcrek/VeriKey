import fs from 'node:fs';
import path from 'node:path';
import { act, cleanup, fireEvent, render, screen, waitFor } from '@testing-library/react';
import { afterEach, describe, expect, it, vi } from 'vitest';
import { App } from '../App';
import { OathClient } from '../protocols/oath-client';
import { MockTransport } from '../usb/mock-transport';

describe('Follow-up Hardening & Migration Verification (#46, #47, #48)', () => {
  afterEach(() => {
    cleanup();
    vi.restoreAllMocks();
    vi.useRealTimers();
    window.location.hash = '';
  });

  it('clears expired touch-revealed TOTP on 30s rollover and mid-touch rollover while preserving HOTP copy affordance (#46)', async () => {
    vi.useFakeTimers({ toFake: ['Date', 'setInterval', 'clearInterval'] });
    vi.setSystemTime(new Date('2026-12-29T20:00:05.000Z'));

    const transport = new MockTransport({ startUnlocked: true, touchDelayMs: 5 });
    await transport.connect();
    window.location.hash = '#oath';
    render(<App initialTransport={transport} />);

    // Reveal touch-required TOTP (AWS)
    const revealBtn = await screen.findByRole('button', { name: /Touch to reveal/i });
    fireEvent.click(revealBtn);
    expect(
      await screen.findByRole('button', { name: /Copy 2FA code \d{3} \d{3} for AWS/i }),
    ).toBeInTheDocument();

    // Generate HOTP code (CorpVPN) and verify copy affordance
    const nextCodeBtn = screen.getByRole('button', { name: /Next code/i });
    fireEvent.click(nextCodeBtn);
    const hotpCopyBtn = await screen.findByRole('button', {
      name: /Copy 2FA code \d{3} \d{3} for CorpVPN/i,
    });
    expect(hotpCopyBtn).toBeInTheDocument();
    expect(screen.getByRole('button', { name: /^Copy 2FA code for CorpVPN$/i })).toBeInTheDocument();

    // Advance past 30-second boundary -> touch-revealed TOTP clears, HOTP stays intact
    await act(async () => {
      vi.advanceTimersByTime(30_000);
    });

    expect(await screen.findByRole('button', { name: /Touch to reveal/i })).toBeInTheDocument();
    expect(
      screen.getByRole('button', { name: /Copy 2FA code \d{3} \d{3} for CorpVPN/i }),
    ).toBeInTheDocument();

    // Cross a 30-second boundary DURING physical touch -> expired step-N code must NOT display in step N+1
    const origCalcOne = OathClient.prototype.calculateOne;
    vi.spyOn(OathClient.prototype, 'calculateOne').mockImplementation(async function (
      this: OathClient,
      name: string,
      timestampMs?: number,
    ) {
      const code = await origCalcOne.call(this, name, timestampMs);
      vi.setSystemTime(new Date(Date.now() + 30_000));
      return code;
    });
    fireEvent.click(screen.getByRole('button', { name: /Touch to reveal/i }));
    expect(
      await screen.findByText(/2FA window rolled over during touch for AWS/i),
    ).toBeInTheDocument();
    expect(
      screen.queryByRole('button', { name: /Copy 2FA code \d{3} \d{3} for AWS/i }),
    ).not.toBeInTheDocument();
    expect(await screen.findByRole('button', { name: /Touch to reveal/i })).toBeInTheDocument();
  });

  it('dedupes OATH select/calculateAll after password unlock, confirms password removal, and bans deprecated MUI v7 props (#46 #47 #48)', async () => {
    // #48: Static check banning deprecated MUI v7 props across all non-test TSX files
    const srcRoot = path.resolve(process.cwd(), 'src');
    const allTsxFiles = [
      path.join(srcRoot, 'App.tsx'),
      ...['views', 'components'].flatMap((sub) =>
        fs
          .readdirSync(path.join(srcRoot, sub))
          .filter((f) => f.endsWith('.tsx') && !f.endsWith('.test.tsx'))
          .map((f) => path.join(srcRoot, sub, f)),
      ),
    ];
    const deprecatedMuiProp =
      /\b(?:ContentProps|InputProps|inputProps|PaperProps|TransitionProps|InputLabelProps|FormHelperTextProps|SelectProps|BackdropProps|MenuProps|ClickAwayListenerProps)\s*=/;
    for (const filePath of allTsxFiles) {
      const content = fs.readFileSync(filePath, 'utf8');
      expect(
        content,
        `Deprecated MUI prop found in ${path.basename(filePath)} — migrate to slotProps`,
      ).not.toMatch(deprecatedMuiProp);
    }

    // #46: Single select() + single calculateAll() on OATH password unlock
    const selectSpy = vi.spyOn(OathClient.prototype, 'select');
    const calcAllSpy = vi.spyOn(OathClient.prototype, 'calculateAll');
    const transport = new MockTransport({
      startUnlocked: true,
      oathPassword: 'secret',
      touchDelayMs: 5,
    });
    await transport.connect();
    window.location.hash = '#oath';
    const oathRender = render(<App initialTransport={transport} />);

    const pwInput = await screen.findByLabelText(/^OATH Password/i);
    expect(selectSpy).toHaveBeenCalledTimes(1);
    expect(calcAllSpy).not.toHaveBeenCalled();
    fireEvent.change(pwInput, { target: { value: 'secret' } });
    fireEvent.click(screen.getByRole('button', { name: /Unlock 2FA/i }));

    expect(await screen.findByText('GitHub')).toBeInTheDocument();
    expect(selectSpy).toHaveBeenCalledTimes(1);
    expect(calcAllSpy).toHaveBeenCalledTimes(1);
    oathRender.unmount();

    // #47: Confirmation dialog required before removing OATH password
    const pinTransport = new MockTransport({
      startUnlocked: true,
      oathPassword: 'secret',
      touchDelayMs: 5,
    });
    await pinTransport.connect();
    const setPwSpy = vi.spyOn(OathClient.prototype, 'setPassword');
    window.location.hash = '#pin-reset';
    render(<App initialTransport={pinTransport} />);

    const removeTrigger = await screen.findByRole('button', { name: /^Remove Password$/i });
    fireEvent.click(removeTrigger);

    // Dialog opens without calling setPassword yet; Cancel receives focus and dismisses cleanly
    const dialog = await screen.findByRole('dialog');
    expect(dialog).toHaveTextContent(/Remove OATH 2FA password\?/i);
    expect(setPwSpy).not.toHaveBeenCalled();
    const cancelBtn = screen.getByRole('button', { name: /^Cancel$/i });
    await waitFor(() => expect(cancelBtn).toHaveFocus());
    fireEvent.click(cancelBtn);
    await waitFor(() => expect(screen.queryByRole('dialog')).not.toBeInTheDocument());
    expect(setPwSpy).not.toHaveBeenCalled();

    // Reopen and confirm removal inside dialog
    fireEvent.click(screen.getByRole('button', { name: /^Remove Password$/i }));
    await screen.findByRole('dialog');
    const confirmBtns = screen.getAllByRole('button', { name: /^Remove Password$/i });
    fireEvent.click(confirmBtns[confirmBtns.length - 1]);
    expect(await screen.findByText('Unprotected')).toBeInTheDocument();
    expect(setPwSpy).toHaveBeenCalledTimes(1);
    expect(setPwSpy).toHaveBeenCalledWith(null, expect.any(Uint8Array));
  });
});
