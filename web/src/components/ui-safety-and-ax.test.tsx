import fs from 'node:fs';
import path from 'node:path';
import { act, cleanup, fireEvent, render, screen, waitFor } from '@testing-library/react';
import { afterEach, describe, expect, it, vi } from 'vitest';
import { App } from '../App';
import { TouchPromptDialog } from './TouchPromptDialog';
import { Ctap2Client } from '../protocols/ctap2-client';
import {
  M3_DARK_TOKENS,
  M3_LIGHT_TOKENS,
  M3_MOTION,
  M3_SHAPE,
  ZERO_SHADOWS,
  m3Theme,
} from '../theme/m3-theme';
import { ctap2ErrorFromCode, mapErrorToRecovery } from '../usb/error-messages';
import { MockTransport } from '../usb/mock-transport';

describe('Phase 4 UX/AX DONE Contract Verification', () => {
  afterEach(() => {
    cleanup();
    vi.restoreAllMocks();
    vi.useRealTimers();
    window.location.hash = '';
  });

  it('TouchPromptDialog ignores backdrop click and dispatches CANCEL (0x20) on Cancel or Escape', () => {
    const onCancel = vi.fn();
    render(
      <TouchPromptDialog
        open
        message="Touch VeriKey button to unlock session"
        onCancel={onCancel}
      />,
    );

    // Backdrop click must NOT trigger onCancel
    const backdrop = document.querySelector('.MuiBackdrop-root');
    if (backdrop) {
      fireEvent.click(backdrop);
    }
    expect(onCancel).not.toHaveBeenCalled();

    // Escape key dispatches CANCEL (0x20)
    const dialog = screen.getByRole('dialog');
    fireEvent.keyDown(dialog, { key: 'Escape', code: 'Escape' });
    expect(onCancel).toHaveBeenCalledTimes(1);

    // Cancel button dispatches CANCEL (0x20)
    fireEvent.click(screen.getByRole('button', { name: /cancel/i }));
    expect(onCancel).toHaveBeenCalledTimes(2);
  });

  it('pauses OATH TOTP polling on visibilitychange=hidden and has no aria-live on countdown ring', async () => {
    const transport = new MockTransport({ startUnlocked: true, touchDelayMs: 5 });
    await transport.connect();
    window.location.hash = '#oath';

    render(<App initialTransport={transport} />);

    // Wait for TOTP countdown progressbar to render
    const progressbars = await screen.findAllByRole('progressbar');
    expect(progressbars.length).toBeGreaterThan(0);
    for (const bar of progressbars) {
      expect(bar).not.toHaveAttribute('aria-live');
      expect(bar).toHaveAttribute('aria-valuemax', '30');
    }

    // Simulate tab hidden
    Object.defineProperty(document, 'visibilityState', {
      configurable: true,
      get: () => 'hidden',
    });
    act(() => {
      document.dispatchEvent(new Event('visibilitychange'));
    });

    expect(
      await screen.findByText(/Live 2FA codes paused to protect your session/i),
    ).toBeInTheDocument();
    expect(screen.getByRole('button', { name: /resume/i })).toBeInTheDocument();

    // Restore visibilityState
    Object.defineProperty(document, 'visibilityState', {
      configurable: true,
      get: () => 'visible',
    });
  });

  it('auto-locks session after idle timeout and displays polite lock notice', async () => {
    const transport = new MockTransport({ startUnlocked: true, touchDelayMs: 5 });
    await transport.connect();
    window.location.hash = '#passkeys';

    // Use short 80ms idleTimeoutMs to verify timer behavior deterministically
    render(<App initialTransport={transport} idleTimeoutMs={80} />);

    expect(
      await screen.findByText(/Session locked after 5 minutes of inactivity/i),
    ).toBeInTheDocument();
  });

  it('enforces FIDO2 Reset two-step checkbox, Cancel focus, and CTAP2_ERR_NOT_ALLOWED recovery', async () => {
    const transport = new MockTransport({
      startUnlocked: true,
      touchDelayMs: 5,
      resetWindowExpired: true,
    });
    await transport.connect();
    window.location.hash = '#pin-reset';

    render(<App initialTransport={transport} />);

    const triggerBtn = await screen.findByRole('button', {
      name: /Reset FIDO2 \(Clears PIN & Deletes All Passkeys\)/i,
    });
    fireEvent.click(triggerBtn);

    const continueBtn = await screen.findByRole('button', {
      name: /Continue to Touch Confirm/i,
    });
    expect(continueBtn).toBeDisabled();
    expect(screen.getByText(/Within 10 seconds of plugging in/i)).toBeInTheDocument();

    const checkbox = screen.getByRole('checkbox');
    fireEvent.click(checkbox);
    expect(continueBtn).toBeEnabled();

    fireEvent.click(continueBtn);
    expect(
      await screen.findByText(/10-second boot window expired/i),
    ).toBeInTheDocument();
  });

  it('guards Merged 0x0 Factory Wipe behind typed WIPE and displays discrete NVS-preserving offsets', async () => {
    window.location.hash = '#firmware';
    // Stub fetch for manifest.json
    const fetchSpy = vi.spyOn(globalThis, 'fetch').mockResolvedValue(
      new Response(
        JSON.stringify({
          schemaVersion: 1,
          generatedAt: '2026-11-23T00:00:00Z',
          releases: [
            {
              version: 'v1.2.0',
              date: '2026-11-23',
              app: { file: 'v1.2.0/verikey.bin', sha256: 'abcdef0123456789' },
              signature: { file: 'v1.2.0/verikey.bin.sig' },
            },
          ],
        }),
        { status: 200 },
      ),
    );

    // Ensure non-Chromium degraded mode banner renders when usb & serial are absent
    Object.defineProperty(navigator, 'usb', { configurable: true, value: undefined });
    Object.defineProperty(navigator, 'serial', { configurable: true, value: undefined });

    const firstRender = render(<App />);

    expect(
      screen.getByText(/VeriKey Web Manager requires WebUSB\/WebSerial/i),
    ).toBeInTheDocument();

    // Official release downloads remain active in non-Chromium mode
    await waitFor(() => {
      const binLink = screen.getByRole('link', { name: /\.bin/i });
      expect(binLink).toHaveAttribute('href', './firmware/v1.2.0/verikey.bin');
    });

    // Default discrete NVS-preserving recovery offsets visible
    expect(screen.getByText('0x0 bootloader')).toBeInTheDocument();
    expect(screen.getByText('0x10000 partition-table')).toBeInTheDocument();
    expect(screen.getByText('0x18000 ota_data_initial')).toBeInTheDocument();
    expect(screen.getByText('0x20000 app')).toBeInTheDocument();
    expect(screen.getByText(/preserves saved Passkeys & 2FA accounts/i)).toBeInTheDocument();

    // Open Advanced Factory Wipe dialog from Recovery card and verify WIPE confirmation gate
    expect(screen.queryByRole('dialog')).not.toBeInTheDocument();
    fireEvent.click(
      screen.getByRole('button', { name: /Advanced: Factory Wipe & Flash \(Merged 0x0\)/i }),
    );
    expect(await screen.findByRole('dialog')).toBeInTheDocument();
    const wipeBtn = screen.getByRole('button', { name: /^Factory Wipe & Flash$/i });
    expect(wipeBtn).toBeDisabled();

    // Verify WIPE input binding (still disabled without WebSerial)
    const wipeInput = screen.getByLabelText(/Type WIPE to confirm/i);
    fireEvent.change(wipeInput, { target: { value: 'WIPE' } });
    expect(wipeInput).toHaveValue('WIPE');
    expect(wipeBtn).toBeDisabled();

    // Cancel closes the dialog cleanly
    fireEvent.click(screen.getByRole('button', { name: /^Cancel$/i }));
    await waitFor(() => {
      expect(screen.queryByRole('dialog')).not.toBeInTheDocument();
    });
    firstRender.unmount();

    // Reopen with WebSerial supported: wipeConfirm resets and exact "WIPE" unlocks button
    Object.defineProperty(navigator, 'serial', { configurable: true, value: {} });
    const { unmount } = render(<App />);
    const advancedBtn = screen.getByRole('button', {
      name: /Advanced: Factory Wipe & Flash \(Merged 0x0\)/i,
    });
    fireEvent.click(advancedBtn);
    expect(await screen.findByRole('dialog')).toBeInTheDocument();
    const wipeInputSerial = screen.getByLabelText(/Type WIPE to confirm/i);
    const wipeBtnSerial = screen.getByRole('button', { name: /^Factory Wipe & Flash$/i });
    expect(wipeInputSerial).toHaveValue('');
    expect(wipeBtnSerial).toBeDisabled();
    fireEvent.change(wipeInputSerial, { target: { value: 'wipe' } });
    expect(wipeBtnSerial).toBeDisabled();
    fireEvent.change(wipeInputSerial, { target: { value: 'WIPE' } });
    expect(wipeBtnSerial).toBeEnabled();
    unmount();
    Object.defineProperty(navigator, 'serial', { configurable: true, value: undefined });

    fetchSpy.mockRestore();
  }, 10000);

  it('enforces zero raw hex colors, zero box-shadows in views/components, and all 28 M3 tokens', () => {
    expect(Object.keys(M3_LIGHT_TOKENS).length).toBeGreaterThanOrEqual(28);
    expect(Object.keys(M3_DARK_TOKENS).length).toBeGreaterThanOrEqual(28);
    expect(ZERO_SHADOWS.every((s) => s === 'none')).toBe(true);

    const srcRoot = path.resolve(process.cwd(), 'src');
    const dirs = [path.join(srcRoot, 'views'), path.join(srcRoot, 'components')];
    const hexPattern = /#[0-9a-fA-F]{3,8}\b/;
    const shadowPattern = /boxShadow\s*:\s*(?!['"]none['"])/;

    for (const dir of dirs) {
      for (const file of fs.readdirSync(dir)) {
        if (!file.endsWith('.tsx') || file.endsWith('.test.tsx')) continue;
        const content = fs.readFileSync(path.join(dir, file), 'utf8');
        expect(content, `Hardcoded hex found in ${file}`).not.toMatch(hexPattern);
        expect(content, `Non-none boxShadow found in ${file}`).not.toMatch(shadowPattern);
      }
    }
  });

  it('serializes concurrent CTAP2 enumerateRPs calls and distinguishes empty search from empty device', async () => {
    const transport = new MockTransport({ startUnlocked: true, touchDelayMs: 5 });
    await transport.connect();

    // Direct concurrency test: overlapping enumerateRPs + getCredsMetadata must not race
    const client = new Ctap2Client(transport);
    const { token, protocol } = await client.getPinToken('1234');
    const [rpsA, rpsB, meta] = await Promise.all([
      client.enumerateRPs(token, protocol),
      client.enumerateRPs(token, protocol),
      client.getCredsMetadata(token, protocol),
    ]);
    expect(rpsA.map((r) => r.rpId)).toEqual(['github.com', 'cloudflare.com']);
    expect(rpsB.map((r) => r.rpId)).toEqual(['github.com', 'cloudflare.com']);
    expect(meta.existingResidentCredentialsCount).toBe(3);

    window.location.hash = '#passkeys';
    render(<App initialTransport={transport} />);

    // Page exposes semantic h1 heading
    expect(await screen.findByRole('heading', { level: 1, name: /Passkeys/i })).toBeInTheDocument();

    // Unlock passkeys with mock PIN
    const pinInput = screen.getByLabelText(/^FIDO2 PIN/i);
    fireEvent.change(pinInput, { target: { value: '1234' } });
    fireEvent.click(screen.getByRole('button', { name: /Unlock Passkeys/i }));

    expect(await screen.findByText('github.com')).toBeInTheDocument();

    // Filtering with non-matching query shows filter empty state + Clear filter button
    const searchInput = screen.getByPlaceholderText(/Filter by website/i);
    fireEvent.change(searchInput, { target: { value: 'nonexistent.invalid' } });
    expect(screen.getByText(/No passkeys match/i)).toBeInTheDocument();

    fireEvent.click(screen.getByRole('button', { name: /Clear filter/i }));
    expect(screen.getByText('github.com')).toBeInTheDocument();
  });

  it('displays the Web Manager version from package.json and scopes nav animation to pill without TouchRipple', () => {
    const pkg = JSON.parse(
      fs.readFileSync(path.resolve(process.cwd(), 'package.json'), 'utf8'),
    ) as { version: string };

    window.location.hash = '#passkeys';
    render(<App />);

    // Web Manager version badge matches package.json
    const versionBadge = screen.getByTestId('web-manager-version');
    expect(versionBadge).toHaveTextContent(`v${pkg.version}`);
    expect(versionBadge).toHaveAttribute('title', `VeriKey Web Manager v${pkg.version}`);

    // Primary navigation items use pill-scoped indicator without outer MuiTouchRipple
    const nav = screen.getByRole('navigation', { name: /Primary navigation/i });
    const navButtons = Array.from(nav.querySelectorAll('button'));
    expect(navButtons.length).toBe(4);
    for (const btn of navButtons) {
      expect(btn.querySelector('.MuiTouchRipple-root')).toBeNull();
      expect(btn.querySelector('.nav-pill')).not.toBeNull();
      expect(btn.querySelector('.nav-pill-indicator')).not.toBeNull();
    }

    // Switching pages updates aria-current cleanly
    const pinResetBtn = screen.getByRole('button', { name: /^PIN & Reset$/i });
    fireEvent.click(pinResetBtn);
    expect(pinResetBtn).toHaveAttribute('aria-current', 'page');

    // Troubleshooting drawer also surfaces Web Manager version
    fireEvent.click(screen.getByRole('button', { name: /Open USB troubleshooting/i }));
    expect(screen.getAllByText(`VeriKey Web Manager v${pkg.version}`).length).toBeGreaterThanOrEqual(
      1,
    );
  });

  it('maps CTAP2_ERR_PIN_AUTH_INVALID / PIN_TOKEN_EXPIRED and clears stale pinToken to re-prompt PIN', async () => {
    const authInvalid = mapErrorToRecovery(ctap2ErrorFromCode(0x33));
    expect(authInvalid.title).toBe('FIDO2 PIN Session Expired');
    expect(authInvalid.message).toMatch(/30 seconds/i);

    const tokenExpired = mapErrorToRecovery(ctap2ErrorFromCode(0x38));
    expect(tokenExpired.title).toBe('FIDO2 PIN Session Expired');

    const transport = new MockTransport({ startUnlocked: true, touchDelayMs: 5 });
    await transport.connect();
    window.location.hash = '#passkeys';
    render(<App initialTransport={transport} />);

    // Unlock Passkeys with mock PIN
    const pinInput = await screen.findByLabelText(/^FIDO2 PIN/i);
    fireEvent.change(pinInput, { target: { value: '1234' } });
    fireEvent.click(screen.getByRole('button', { name: /Unlock Passkeys/i }));
    expect(await screen.findByText('github.com')).toBeInTheDocument();

    // Simulate authenticator expiring pinUvAuthToken (0x33) on next CredentialManagement call
    const origTransmit = transport.transmitCtapMgmt.bind(transport);
    vi.spyOn(transport, 'transmitCtapMgmt').mockImplementation(async (payload, label) => {
      if (payload[0] === 0x0a || payload[0] === 0x41) {
        return new Uint8Array([0x33]); // CTAP2_ERR_PIN_AUTH_INVALID
      }
      return origTransmit(payload, label);
    });

    // Trigger a credential management call (delete confirm)
    const deleteButtons = screen.getAllByRole('button', { name: /Delete passkey/i });
    fireEvent.click(deleteButtons[0]);
    const confirmDelete = await screen.findByRole('button', { name: /^Delete passkey$/i });
    fireEvent.click(confirmDelete);

    // Should clear stale pinToken, show friendly expiry notice, and return to PIN entry card
    expect(await screen.findByText(/FIDO2 PIN Session Expired/i)).toBeInTheDocument();
    expect(await screen.findByLabelText(/^FIDO2 PIN/i)).toBeInTheDocument();
  });

  it('opens documentation links in a new tab from AppBar, Non-Chromium banner, and TroubleshootingDrawer', () => {
    Object.defineProperty(navigator, 'usb', { configurable: true, value: undefined });
    Object.defineProperty(navigator, 'serial', { configurable: true, value: undefined });

    window.location.hash = '#passkeys';
    render(<App />);

    // AppBar documentation icon link
    const appBarDocsLink = screen.getByRole('link', { name: /Open documentation/i });
    expect(appBarDocsLink).toHaveAttribute('href', './docs/');
    expect(appBarDocsLink).toHaveAttribute('target', '_blank');
    expect(appBarDocsLink).toHaveAttribute('rel', 'noopener noreferrer');

    // Non-Chromium degraded mode banner "browse docs" link
    const bannerDocsLink = screen.getByRole('link', { name: /browse docs/i });
    expect(bannerDocsLink).toHaveAttribute('href', './docs/');
    expect(bannerDocsLink).toHaveAttribute('target', '_blank');
    expect(bannerDocsLink).toHaveAttribute('rel', 'noopener noreferrer');

    // TroubleshootingDrawer full documentation link
    fireEvent.click(screen.getByRole('button', { name: /Open USB troubleshooting/i }));
    const drawerDocsLink = screen.getByRole('link', { name: /Open Full Documentation/i });
    expect(drawerDocsLink).toHaveAttribute('href', './docs/guide/troubleshooting');
    expect(drawerDocsLink).toHaveAttribute('target', '_blank');
    expect(drawerDocsLink).toHaveAttribute('rel', 'noopener noreferrer');
  });

  it('ships CSP-safe Keystone Monogram brand assets, manifest icons, and accessible AppBar SVG', () => {
    const webRoot = process.cwd();
    const indexHtml = fs.readFileSync(path.join(webRoot, 'index.html'), 'utf8');
    expect(indexHtml).toContain("default-src 'self'");
    expect(indexHtml).toContain('href="./favicon.svg"');
    expect(indexHtml).toContain('href="./apple-touch-icon.png"');
    expect(indexHtml).toContain('href="./manifest.webmanifest"');
    expect(indexHtml).toContain('content="https://verikey.datnd.io.vn/og-image.png"');
    expect(indexHtml).not.toMatch(/material\s*3/i);

    for (const asset of [
      'favicon.svg',
      'apple-touch-icon.png',
      'icon-192.png',
      'icon-512.png',
      'og-image.png',
      'manifest.webmanifest',
    ]) {
      expect(fs.existsSync(path.join(webRoot, 'public', asset)), `Missing web/public/${asset}`).toBe(
        true,
      );
    }

    const faviconSvg = fs.readFileSync(path.join(webRoot, 'public', 'favicon.svg'), 'utf8');
    expect(faviconSvg).not.toMatch(/<script|\bon[a-z]+\s*=|javascript:/i);
    expect(faviconSvg).toMatch(/<rect[^>]*x="20"[^>]*\/>/);
    expect(faviconSvg).toMatch(/<rect[^>]*x="34"[^>]*\/>/);

    const manifestRaw = fs.readFileSync(path.join(webRoot, 'public', 'manifest.webmanifest'), 'utf8');
    expect(manifestRaw).not.toMatch(/material\s*3/i);
    const manifest = JSON.parse(manifestRaw) as { icons: Array<{ src: string }> };
    expect(manifest.icons.map((i) => i.src)).toEqual(['./icon-192.png', './icon-512.png']);

    const llmsTxt = fs.readFileSync(path.join(webRoot, 'public', 'llms.txt'), 'utf8');
    expect(llmsTxt).not.toMatch(/material\s*3/i);

    for (const [label, content] of [
      ['web/index.html', indexHtml],
      ['web/public/manifest.webmanifest', manifestRaw],
      ['web/public/llms.txt', llmsTxt],
    ] as const) {
      expect(content, `${label} must advertise STM32U585`).toContain('STM32U585');
      expect(content, `${label} must advertise ESP32-S3`).toContain('ESP32-S3');
    }

    const brandTokensPath = path.resolve(webRoot, '..', 'docs/design/brand/tokens/tokens.json');
    expect(fs.existsSync(brandTokensPath), `Missing ${brandTokensPath}`).toBe(true);
    const brandTokens = JSON.parse(fs.readFileSync(brandTokensPath, 'utf8')) as {
      color: {
        light: Record<string, string>;
        dark: Record<string, string>;
      };
    };
    expect(M3_LIGHT_TOKENS).toEqual(brandTokens.color.light);
    expect(M3_DARK_TOKENS).toEqual(brandTokens.color.dark);

    window.location.hash = '#passkeys';
    render(<App />);
    const header = screen.getByRole('banner');
    const brandSvg = header.querySelector('svg[viewBox="0 0 64 64"]');
    expect(brandSvg).not.toBeNull();
    expect(brandSvg).toHaveAttribute('aria-hidden', 'true');
    const datumRects = Array.from(brandSvg!.querySelectorAll('rect'));
    expect(datumRects.map((rect) => rect.getAttribute('x'))).toEqual(
      expect.arrayContaining(['20', '34']),
    );
  });

  it('enforces M3 shape scale tokens, exit-faster-than-enter motion tokens, and accessible TOTP copy buttons', async () => {
    // M3 shape scale & motion invariants
    expect(M3_SHAPE).toEqual({
      xs: '4px',
      sm: '8px',
      md: '12px',
      lg: '16px',
      xl: '28px',
      full: '9999px',
    });
    expect(M3_MOTION.durationExitMs).toBeLessThan(M3_MOTION.durationEnterMs);
    expect(m3Theme.transitions.duration.enteringScreen).toBe(M3_MOTION.durationEnterMs);
    expect(m3Theme.transitions.duration.leavingScreen).toBe(M3_MOTION.durationExitMs);

    // Ban bare numeric border*Radius multipliers (1..9) in App, views, and components (MUI multiplies by shape.borderRadius=12)
    const srcRoot = path.resolve(process.cwd(), 'src');
    const uiFiles = [
      path.join(srcRoot, 'App.tsx'),
      ...['views', 'components'].flatMap((sub) =>
        fs
          .readdirSync(path.join(srcRoot, sub))
          .filter((f) => f.endsWith('.tsx') && !f.endsWith('.test.tsx'))
          .map((f) => path.join(srcRoot, sub, f)),
      ),
    ];
    const numericRadiusTrap = /border(?:Top|Bottom)?(?:Left|Right)?Radius\s*:\s*[1-9]\b/;
    for (const filePath of uiFiles) {
      const content = fs.readFileSync(filePath, 'utf8');
      expect(
        content,
        `Bare numeric borderRadius multiplier found in ${path.basename(filePath)} — use M3_SHAPE.* instead`,
      ).not.toMatch(numericRadiusTrap);
    }

    // TouchPromptDialog pulse rings expose .verikey-touch-pulse class for reduced-motion override
    const { unmount } = render(
      <TouchPromptDialog open message="Touch VeriKey" onCancel={() => {}} />,
    );
    expect(document.querySelectorAll('.verikey-touch-pulse').length).toBeGreaterThanOrEqual(1);
    unmount();

    // OATH TOTP code itself is exposed as a semantic keyboard-focusable button with digits
    const transport = new MockTransport({ startUnlocked: true, touchDelayMs: 5 });
    await transport.connect();
    window.location.hash = '#oath';
    render(<App initialTransport={transport} />);
    const semanticCodeButton = await screen.findByRole(
      'button',
      { name: /Copy 2FA code \d{3} \d{3} for GitHub/i },
      { timeout: 3000 },
    );
    expect(semanticCodeButton).toBeInTheDocument();
  });
});
