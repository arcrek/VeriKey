import fs from 'node:fs';
import path from 'node:path';
import { fireEvent, render, screen } from '@testing-library/react';
import { afterEach, describe, expect, it, vi } from 'vitest';
import { App } from '../App';
import { ServiceIcon } from '../components/ServiceIcon';
import { MockTransport } from '../usb/mock-transport';
import {
  getMonogramFallback,
  resolveByIssuer,
  resolveByRpId,
} from './resolve-service-icon';
import { SERVICE_ICONS } from './service-icons';

const STRICT_SVG_PATH_RE = /^[MmLlHhVvCcSsQqTtAaZz0-9.,\s+\-eE]+$/;

describe('Offline Service Icons Catalog & Resolver', () => {
  afterEach(() => {
    window.location.hash = '';
    vi.restoreAllMocks();
  });

  it('maintains a clean, collision-free, round-trip-resolvable SVG path catalog', () => {
    expect(SERVICE_ICONS.length).toBeGreaterThanOrEqual(50);
    const ids = new Set<string>();
    const domains = new Map<string, string>();
    const compactIssuers = new Map<string, string>();

    for (const entry of SERVICE_ICONS) {
      expect(ids.has(entry.id), `Duplicate service id: ${entry.id}`).toBe(false);
      ids.add(entry.id);
      expect(entry.path.length).toBeGreaterThan(10);
      expect(entry.path, `Invalid SVG path syntax for ${entry.id}`).toMatch(STRICT_SVG_PATH_RE);
      expect(entry.domains.length).toBeGreaterThan(0);
      expect(entry.issuers.length).toBeGreaterThan(0);

      for (const domain of entry.domains) {
        const key = domain.toLowerCase();
        expect(
          domains.has(key),
          `Domain collision "${key}" between ${domains.get(key)} and ${entry.id}`,
        ).toBe(false);
        domains.set(key, entry.id);
        expect(resolveByRpId(domain)?.id, `Round-trip failed for domain ${domain}`).toBe(entry.id);
      }

      for (const issuer of entry.issuers) {
        const key = issuer.normalize('NFC').trim().toLowerCase().replace(/[\s_-]+/g, '');
        const existing = compactIssuers.get(key);
        expect(
          existing !== undefined && existing !== entry.id,
          `Issuer collision "${key}" between ${existing} and ${entry.id}`,
        ).toBe(false);
        compactIssuers.set(key, entry.id);
        expect(resolveByIssuer(issuer)?.id, `Round-trip failed for issuer ${issuer}`).toBe(
          entry.id,
        );
      }

      if (entry.viewBox) {
        expect(entry.viewBox).toMatch(/^0 0 \d+ \d+$/);
      }
    }
  });

  it('resolves Passkey rpIds strictly without substring, RFC-1123, or URL-spoofing false positives', () => {
    expect(resolveByRpId('google.com')?.id).toBe('google');
    expect(resolveByRpId('accounts.google.com')?.id).toBe('google');
    expect(resolveByRpId('GOOGLE.COM.')?.id).toBe('google');
    expect(resolveByRpId('google.com:443')?.id).toBe('google');
    expect(resolveByRpId('github.com')?.id).toBe('github');
    expect(resolveByRpId('dash.cloudflare.com')?.id).toBe('cloudflare');
    expect(resolveByRpId('login.microsoftonline.com')?.id).toBe('microsoft');

    // Most-specific suffix precedence: aws.amazon.com beats amazon.com
    expect(resolveByRpId('signin.aws.amazon.com')?.id).toBe('aws');
    expect(resolveByRpId('www.amazon.com')?.id).toBe('amazon');

    // Unlisted, RFC-1123-invalid, lookalike, and crafted authority/path strings must NOT match
    expect(resolveByRpId('webauthn.io')).toBeNull();
    expect(resolveByRpId('evil-google.com')).toBeNull();
    expect(resolveByRpId('google.com.evil.org')).toBeNull();
    expect(resolveByRpId('google.com:evil.org')).toBeNull();
    expect(resolveByRpId('google.com/evil.org')).toBeNull();
    expect(resolveByRpId('github.com:pass@evil.com')).toBeNull();
    expect(resolveByRpId('-.google.com')).toBeNull();
    expect(resolveByRpId('-a.google.com')).toBeNull();
    expect(resolveByRpId('google.com...')).toBeNull();
    expect(resolveByRpId('localhost')).toBeNull();
    expect(resolveByRpId('')).toBeNull();
  });

  it('resolves OATH 2FA issuers strictly with NFC/Unicode preservation and userinfo rejection', () => {
    expect(resolveByIssuer('GitHub')?.id).toBe('github');
    expect(resolveByIssuer('AWS')?.id).toBe('aws');
    expect(resolveByIssuer('Amazon Web Services')?.id).toBe('aws');
    expect(resolveByIssuer('Digital Ocean')?.id).toBe('digitalocean');
    expect(resolveByIssuer('Digital-Ocean')?.id).toBe('digitalocean');
    expect(resolveByIssuer('DigitalOcean')?.id).toBe('digitalocean');
    expect(resolveByIssuer('Proton Mail')?.id).toBe('proton');
    expect(resolveByIssuer('ProtonMail')?.id).toBe('proton');
    expect(resolveByIssuer('github.com')?.id).toBe('github');
    expect(resolveByIssuer('google.com.')?.id).toBe('google');
    expect(resolveByIssuer('google.com:443')?.id).toBe('google');
    expect(resolveByIssuer('accounts.google.com')?.id).toBe('google');
    expect(resolveByIssuer('https://github.com/login')?.id).toBe('github');
    expect(resolveByIssuer('X')?.id).toBe('x');

    // Unlisted, userinfo-bearing URLs, NFD combining marks, zero-width, symbols, and punctuation must NOT match
    expect(resolveByIssuer('CorpVPN')).toBeNull();
    expect(resolveByIssuer('My GitHub Clone')).toBeNull();
    expect(resolveByIssuer('CorpX')).toBeNull();
    expect(resolveByIssuer('Example')).toBeNull();
    expect(resolveByIssuer('https://github.com:pass@evil.com')).toBeNull();
    expect(resolveByIssuer('https://evil-portal.example:pass@github.com')).toBeNull();
    expect(resolveByIssuer('https://evil.com@github.com')).toBeNull();
    expect(resolveByIssuer('GitHub 伪造')).toBeNull();
    expect(resolveByIssuer('銀行X')).toBeNull();
    expect(resolveByIssuer('Éx')).toBeNull();
    expect(resolveByIssuer('С-GitHub')).toBeNull();
    expect(resolveByIssuer('g\u0301ithub')).toBeNull();
    expect(resolveByIssuer('x\u0301')).toBeNull();
    expect(resolveByIssuer('g\u200Bithub')).toBeNull();
    expect(resolveByIssuer('💀X')).toBeNull();
    expect(resolveByIssuer('$X')).toBeNull();
    expect(resolveByIssuer('@github')).toBeNull();
    expect(resolveByIssuer('://x')).toBeNull();
    expect(resolveByIssuer('github/')).toBeNull();
    expect(resolveByIssuer('   ')).toBeNull();
  });

  it('generates clean 2-char uppercase monograms with NFC normalization and no punctuation or ports', () => {
    expect(getMonogramFallback('webauthn.io')).toBe('WE');
    expect(getMonogramFallback('www.example.com')).toBe('EX');
    expect(getMonogramFallback('https://www.test.org/path')).toBe('TE');
    expect(getMonogramFallback('https://user:pass@evil.example')).toBe('EV');
    expect(getMonogramFallback('CorpVPN')).toBe('CO');
    expect(getMonogramFallback('x.io')).toBe('XI');
    expect(getMonogramFallback('A Corp')).toBe('AC');
    expect(getMonogramFallback('a:8080')).toBe('A');
    expect(getMonogramFallback(':8080')).toBe('?');
    expect(getMonogramFallback('üß')).toBe('ÜS');
    expect(getMonogramFallback('e\u0301cole')).toBe('ÉC');
    expect(getMonogramFallback('a')).toBe('A');
    expect(getMonogramFallback('   ')).toBe('?');
  });

  it('renders decorative monochrome SVG (default and non-24x24 viewBox) or monogram fallback in ServiceIcon', () => {
    const { container, rerender } = render(<ServiceIcon kind="rpId" value="google.com" />);
    const matched = container.querySelector('[data-service-icon="google"]');
    expect(matched).not.toBeNull();
    expect(matched).toHaveAttribute('aria-hidden', 'true');
    const svg = matched?.querySelector('svg');
    expect(svg).not.toBeNull();
    expect(svg).toHaveAttribute('fill', 'currentColor');
    expect(svg).toHaveAttribute('viewBox', '0 0 24 24');
    expect(svg).toHaveAttribute('width', '20');

    // Non-24x24 viewBox entry (Font Awesome Free Brands) with custom size scaling
    rerender(<ServiceIcon kind="issuer" value="AWS" size={32} />);
    const awsMatched = container.querySelector('[data-service-icon="aws"]');
    expect(awsMatched).not.toBeNull();
    const awsSvg = awsMatched?.querySelector('svg');
    expect(awsSvg).toHaveAttribute('viewBox', '0 0 640 512');
    expect(awsSvg).toHaveAttribute('width', '16');
    expect(awsSvg).toHaveAttribute('height', '16');

    rerender(<ServiceIcon kind="rpId" value="webauthn.io" />);
    const fallback = container.querySelector('[data-service-icon="fallback"]');
    expect(fallback).not.toBeNull();
    expect(fallback).toHaveAttribute('aria-hidden', 'true');
    expect(fallback).toHaveTextContent('WE');
    expect(fallback?.querySelector('svg')).toBeNull();
  });

  it('renders offline service icons and fallbacks on Passkeys and 2FA views with zero network requests', async () => {
    const fetchSpy = vi.spyOn(globalThis, 'fetch');

    const transport = new MockTransport({ startUnlocked: true, touchDelayMs: 5 });
    transport.credentials.push(
      {
        rpId: 'google.com',
        rpName: 'Google',
        credentialId: new Uint8Array([0x11, 0x22, 0x33, 0x01]),
        userId: new Uint8Array([0x09]),
        userName: 'user@gmail.com',
        userDisplayName: 'Google User',
      },
      {
        rpId: 'webauthn.io',
        rpName: 'webauthn.io',
        credentialId: new Uint8Array([0x11, 0x22, 0x33, 0x02]),
        userId: new Uint8Array([0x0a]),
        userName: 'tester',
        userDisplayName: 'Tester',
      },
    );
    await transport.connect();

    // 1. Passkeys page
    window.location.hash = '#passkeys';
    const { container, unmount } = render(<App initialTransport={transport} />);
    const pinInput = await screen.findByLabelText(/^FIDO2 PIN/i);
    fireEvent.change(pinInput, { target: { value: '1234' } });
    fireEvent.click(screen.getByRole('button', { name: /Unlock Passkeys/i }));

    expect(await screen.findByText('webauthn.io')).toBeInTheDocument();
    expect(container.querySelector('[data-service-icon="github"] svg')).not.toBeNull();
    expect(container.querySelector('[data-service-icon="cloudflare"] svg')).not.toBeNull();
    expect(container.querySelector('[data-service-icon="google"] svg')).not.toBeNull();

    const passkeyFallback = container.querySelector('[data-service-icon="fallback"]');
    expect(passkeyFallback).not.toBeNull();
    expect(passkeyFallback).toHaveTextContent('WE');
    expect(passkeyFallback?.querySelector('svg')).toBeNull();
    unmount();

    // 2. 2FA (OATH) page
    window.location.hash = '#oath';
    const oathView = render(<App initialTransport={transport} />);
    expect(await screen.findByText('CorpVPN')).toBeInTheDocument();
    expect(oathView.container.querySelector('[data-service-icon="github"] svg')).not.toBeNull();
    expect(oathView.container.querySelector('[data-service-icon="aws"] svg')).not.toBeNull();

    const oathFallback = oathView.container.querySelector('[data-service-icon="fallback"]');
    expect(oathFallback).not.toBeNull();
    expect(oathFallback).toHaveTextContent('CO');
    expect(oathFallback?.querySelector('svg')).toBeNull();
    oathView.unmount();

    // Zero outbound requests triggered by rendering icons
    expect(fetchSpy).not.toHaveBeenCalled();

    // CSP in web/index.html remains strictly self-only for images and connections
    const indexHtml = fs.readFileSync(path.resolve(__dirname, '../../index.html'), 'utf8');
    expect(indexHtml).toContain("connect-src 'self'");
    expect(indexHtml).toContain("img-src 'self' data:");
  });
});
