import { SERVICE_ICONS } from './service-icons';

export interface ResolvedServiceIcon {
  readonly id: string;
  readonly path: string;
  readonly viewBox: string;
}

export type ServiceIconTarget =
  | { readonly kind: 'rpId'; readonly value: string }
  | { readonly kind: 'issuer'; readonly value: string };

const DEFAULT_VIEW_BOX = '0 0 24 24';

function normalizeIssuerSpacing(raw: string): string {
  return raw
    .normalize('NFC')
    .trim()
    .toLowerCase()
    .replace(/[\s_-]+/g, ' ')
    .trim();
}

function normalizeIssuerCompact(raw: string): string {
  return raw
    .normalize('NFC')
    .trim()
    .toLowerCase()
    .replace(/[\s_-]+/g, '');
}

const DOMAIN_TO_ICON = new Map<string, ResolvedServiceIcon>();
const ISSUER_EXACT_TO_ICON = new Map<string, ResolvedServiceIcon>();
const ISSUER_COMPACT_TO_ICON = new Map<string, ResolvedServiceIcon>();

for (const entry of SERVICE_ICONS) {
  const resolved: ResolvedServiceIcon = {
    id: entry.id,
    path: entry.path,
    viewBox: entry.viewBox ?? DEFAULT_VIEW_BOX,
  };
  for (const domain of entry.domains) {
    DOMAIN_TO_ICON.set(domain.toLowerCase(), resolved);
  }
  for (const issuer of entry.issuers) {
    const lower = issuer.normalize('NFC').trim().toLowerCase();
    if (lower) {
      ISSUER_EXACT_TO_ICON.set(lower, resolved);
    }
    const spaced = normalizeIssuerSpacing(issuer);
    if (spaced) {
      ISSUER_EXACT_TO_ICON.set(spaced, resolved);
    }
    const compact = normalizeIssuerCompact(issuer);
    if (compact) {
      ISSUER_COMPACT_TO_ICON.set(compact, resolved);
    }
  }
}

const DOMAIN_LIKE_RE =
  /^[a-z0-9](?:[a-z0-9-]*[a-z0-9])?(?:\.[a-z0-9](?:[a-z0-9-]*[a-z0-9])?)+$/;
const INVALID_HOST_CHARS_RE = /[/?#@\s]/;

function normalizeHostDomain(raw: string): string {
  let cleaned = raw.trim().toLowerCase();
  if (!cleaned || INVALID_HOST_CHARS_RE.test(cleaned)) {
    return '';
  }

  // Strip only a valid trailing numeric port (e.g. dev RP IDs like example.com:8443)
  cleaned = cleaned.replace(/:\d+$/, '');
  if (cleaned.includes(':')) {
    return '';
  }

  // Strip at most one optional trailing DNS root dot
  cleaned = cleaned.replace(/\.?$/, '');
  return DOMAIN_LIKE_RE.test(cleaned) ? cleaned : '';
}

function extractIssuerUrlHost(raw: string, rejectUserinfo: boolean): string {
  try {
    const parsed = new URL(raw);
    if (parsed.protocol !== 'http:' && parsed.protocol !== 'https:') {
      return '';
    }
    if (rejectUserinfo && (parsed.username || parsed.password)) {
      return '';
    }
    return parsed.hostname;
  } catch {
    return '';
  }
}

/**
 * Resolves a curated service icon from a FIDO2 Relying Party ID (domain).
 * Uses strict right-to-left dot-delimited suffix matching (never substring matching).
 */
export function resolveByRpId(rpId: string): ResolvedServiceIcon | null {
  const host = normalizeHostDomain(rpId);
  if (!host) {
    return null;
  }

  const labels = host.split('.');
  // Walk from full hostname down to 2-label suffix so more specific entries
  // (e.g. aws.amazon.com) match before broader parent domains (amazon.com).
  for (let i = 0; i <= labels.length - 2; i += 1) {
    const candidate = labels.slice(i).join('.');
    const match = DOMAIN_TO_ICON.get(candidate);
    if (match) return match;
  }
  return null;
}

/**
 * Resolves a curated service icon from an OATH 2FA issuer label.
 * Supports NFC-normalized exact aliases (benign whitespace/hyphen/underscore
 * separators only) and valid userinfo-free domain/URL issuers.
 */
export function resolveByIssuer(issuer: string): ResolvedServiceIcon | null {
  const trimmed = issuer.normalize('NFC').trim();
  if (!trimmed) return null;

  const lower = trimmed.toLowerCase();
  const direct = ISSUER_EXACT_TO_ICON.get(lower);
  if (direct) return direct;

  if (/^https?:\/\//i.test(trimmed)) {
    const host = extractIssuerUrlHost(trimmed, true);
    return host ? resolveByRpId(host) : null;
  }

  const byDomain = resolveByRpId(lower);
  if (byDomain) return byDomain;

  const spaced = normalizeIssuerSpacing(lower);
  if (spaced) {
    const spacedMatch = ISSUER_EXACT_TO_ICON.get(spaced);
    if (spacedMatch) return spacedMatch;
  }

  const compact = normalizeIssuerCompact(lower);
  if (compact) {
    const compactMatch = ISSUER_COMPACT_TO_ICON.get(compact);
    if (compactMatch) return compactMatch;
  }

  return null;
}

export function resolveServiceIcon(target: ServiceIconTarget): ResolvedServiceIcon | null {
  return target.kind === 'rpId'
    ? resolveByRpId(target.value)
    : resolveByIssuer(target.value);
}

/**
 * Generates a clean 2-character uppercase monogram fallback for unrecognized
 * domains or issuers, normalizing NFC before stripping URL schemes/userinfo,
 * leading "www.", numeric ports, and punctuation, while capping output at 2 code points.
 */
export function getMonogramFallback(value: string): string {
  let candidate = value.normalize('NFC').trim();
  if (!candidate) return '?';

  if (/^https?:\/\//i.test(candidate)) {
    const host = extractIssuerUrlHost(candidate, false);
    candidate = host || candidate.replace(/^https?:\/\//i, '');
  }

  // Strip trailing numeric port before removing punctuation so port digits never become the monogram
  candidate = candidate.replace(/:\d+$/, '').replace(/^www\./i, '');

  const alnumOnly = candidate.replace(/[^\p{L}\p{N}]+/gu, '');
  if (!alnumOnly) return '?';

  const upper = alnumOnly.toUpperCase();
  return Array.from(upper).slice(0, 2).join('') || '?';
}
