import { VeriKeyError } from '../usb/error-messages';
import type { VeriKeyTransport } from '../usb/transport';
import { zeroize } from './ctap2-crypto';

export const OATH_AID = new Uint8Array([0xa0, 0x00, 0x00, 0x05, 0x27, 0x21, 0x01]);

export const OATH_INS = {
  PUT: 0x01,
  DELETE: 0x02,
  SET_CODE: 0x03,
  RESET: 0x04,
  LIST: 0xa1,
  CALCULATE: 0xa2,
  VALIDATE: 0xa3,
  CALCULATE_ALL: 0xa4,
  SEND_REMAINING: 0xa5,
} as const;

export const OATH_TAG = {
  NAME: 0x71,
  NAME_LIST: 0x72,
  KEY: 0x73,
  CHALLENGE: 0x74,
  RESPONSE: 0x75,
  T_RESPONSE: 0x76,
  NO_RESPONSE: 0x77,
  PROPERTY: 0x78,
  VERSION: 0x79,
  IMF: 0x7a,
  ALGORITHM: 0x7b,
  TOUCH: 0x7c,
} as const;

export type OathType = 'totp' | 'hotp';
export type OathAlgorithm = 'SHA1' | 'SHA256' | 'SHA512';

export interface OathSelectInfo {
  version: string;
  deviceId: Uint8Array;
  challenge: Uint8Array | null;
  algorithm: number;
  passwordProtected: boolean;
}

export interface OathAccountCode {
  name: string;
  issuer: string;
  account: string;
  type: OathType;
  code: string | null;
  digits: number;
  touchRequired: boolean;
}

export interface ParsedOtpAuth {
  type: OathType;
  issuer: string;
  account: string;
  name: string;
  secret: Uint8Array;
  algorithm: OathAlgorithm;
  digits: 6 | 8;
  period: number;
  counter: number;
}

export interface TlvItem {
  tag: number;
  value: Uint8Array;
}

function toBufferSource(bytes: Uint8Array): ArrayBuffer {
  const copy = new Uint8Array(bytes.byteLength);
  copy.set(bytes);
  return copy.buffer;
}

export function encodeTlv(tag: number, value: Uint8Array): Uint8Array {
  const out = new Uint8Array(2 + value.length);
  out[0] = tag;
  out[1] = value.length;
  out.set(value, 2);
  return out;
}

export function parseTlvs(data: Uint8Array): TlvItem[] {
  const items: TlvItem[] = [];
  let pos = 0;
  while (pos + 2 <= data.length) {
    const tag = data[pos++];
    const len = data[pos++];
    if (pos + len > data.length) break;
    items.push({ tag, value: data.slice(pos, pos + len) });
    pos += len;
  }
  return items;
}

export function concatBytes(...parts: Uint8Array[]): Uint8Array {
  const total = parts.reduce((sum, p) => sum + p.length, 0);
  const out = new Uint8Array(total);
  let offset = 0;
  for (const p of parts) {
    out.set(p, offset);
    offset += p.length;
  }
  return out;
}

export function buildApdu(cla: number, ins: number, p1: number, p2: number, data?: Uint8Array): Uint8Array {
  if (!data || data.length === 0) {
    return new Uint8Array([cla, ins, p1, p2]);
  }
  const out = new Uint8Array(5 + data.length);
  out[0] = cla;
  out[1] = ins;
  out[2] = p1;
  out[3] = p2;
  out[4] = data.length;
  out.set(data, 5);
  return out;
}

export function splitOathLabel(rawName: string): { issuer: string; account: string } {
  const idx = rawName.indexOf(':');
  if (idx > 0) {
    return {
      issuer: rawName.slice(0, idx).trim(),
      account: rawName.slice(idx + 1).trim(),
    };
  }
  return { issuer: rawName, account: '' };
}

export function encodeTotpChallenge(timestampMs = Date.now(), periodSec = 30): Uint8Array {
  const step = BigInt(Math.floor(timestampMs / 1000 / periodSec));
  const buf = new Uint8Array(8);
  new DataView(buf.buffer).setBigUint64(0, step, false);
  return buf;
}

export function formatTruncatedCode(digits: number, value: Uint8Array): string {
  if (value.length < 4) return ''.padStart(digits, '0');
  const num = new DataView(value.buffer, value.byteOffset, 4).getUint32(0, false);
  const mod = 10 ** digits;
  return String(num % mod).padStart(digits, '0');
}

export function decodeBase32(input: string): Uint8Array {
  const alphabet = 'ABCDEFGHIJKLMNOPQRSTUVWXYZ234567';
  const cleaned = input.toUpperCase().replace(/[\s=-]/g, '');
  if (cleaned.length === 0) {
    throw new Error('Base32 secret cannot be empty');
  }
  let bits = 0;
  let value = 0;
  const out: number[] = [];
  for (let i = 0; i < cleaned.length; i += 1) {
    const idx = alphabet.indexOf(cleaned[i]);
    if (idx === -1) {
      throw new Error(`Invalid Base32 character: ${cleaned[i]}`);
    }
    value = (value << 5) | idx;
    bits += 5;
    if (bits >= 8) {
      out.push((value >>> (bits - 8)) & 0xff);
      bits -= 8;
    }
  }
  return new Uint8Array(out);
}

export function parseOtpAuthUri(uri: string): ParsedOtpAuth {
  const trimmed = uri.trim();
  let url: URL;
  try {
    url = new URL(trimmed);
  } catch {
    throw new Error('Invalid otpauth:// URI');
  }
  if (url.protocol !== 'otpauth:') {
    throw new Error('URI must start with otpauth://');
  }
  const type = url.hostname.toLowerCase();
  if (type !== 'totp' && type !== 'hotp') {
    throw new Error(`Unsupported OATH type: ${type}`);
  }
  const rawLabel = decodeURIComponent(url.pathname.replace(/^\/+/, ''));
  const secretParam = url.searchParams.get('secret');
  if (!secretParam) {
    throw new Error('otpauth:// URI is missing secret parameter');
  }
  const secret = decodeBase32(secretParam);
  const labelParts = splitOathLabel(rawLabel);
  const issuer = url.searchParams.get('issuer')?.trim() || labelParts.issuer || 'Account';
  const account = labelParts.account || (labelParts.issuer !== issuer ? labelParts.issuer : '');
  const name = account ? `${issuer}:${account}` : issuer;

  const algRaw = (url.searchParams.get('algorithm') || 'SHA1').toUpperCase();
  const algorithm: OathAlgorithm =
    algRaw === 'SHA256' || algRaw === 'SHA512' ? algRaw : 'SHA1';
  const digitsParam = Number(url.searchParams.get('digits') || '6');
  const digits: 6 | 8 = digitsParam === 8 ? 8 : 6;
  const period = Number(url.searchParams.get('period') || '30') || 30;
  const counter = Number(url.searchParams.get('counter') || '0') || 0;

  return { type, issuer, account, name, secret, algorithm, digits, period, counter };
}

export async function deriveOathKey(password: string, deviceId: Uint8Array): Promise<Uint8Array> {
  const pwBytes = new TextEncoder().encode(password);
  try {
    const baseKey = await crypto.subtle.importKey(
      'raw',
      toBufferSource(pwBytes),
      'PBKDF2',
      false,
      ['deriveBits'],
    );
    const bits = await crypto.subtle.deriveBits(
      {
        name: 'PBKDF2',
        salt: toBufferSource(deviceId),
        iterations: 1000,
        hash: 'SHA-1',
      },
      baseKey,
      16 * 8,
    );
    return new Uint8Array(bits);
  } finally {
    zeroize(pwBytes);
  }
}

async function hmacSha1(keyBytes: Uint8Array, message: Uint8Array): Promise<Uint8Array> {
  const key = await crypto.subtle.importKey(
    'raw',
    toBufferSource(keyBytes),
    { name: 'HMAC', hash: 'SHA-1' },
    false,
    ['sign'],
  );
  return new Uint8Array(await crypto.subtle.sign('HMAC', key, toBufferSource(message)));
}

export class OathClient {
  private readonly transport: VeriKeyTransport;

  constructor(transport: VeriKeyTransport) {
    this.transport = transport;
  }

  /** Sends an APDU and transparently chains all `0x61 XX` (`SEND REMAINING`) frames. */
  async sendChainedApdu(apdu: Uint8Array, operationLabel?: string): Promise<Uint8Array> {
    const chunks: Uint8Array[] = [];
    let current = apdu;
    for (let hop = 0; hop < 32; hop += 1) {
      const resp = await this.transport.transmitApdu(current, operationLabel);
      if (resp.length < 2) {
        throw new VeriKeyError('APDU_MALFORMED', 'Truncated R-APDU response.');
      }
      const sw1 = resp[resp.length - 2];
      const sw2 = resp[resp.length - 1];
      const body = resp.slice(0, resp.length - 2);
      if (body.length > 0) chunks.push(body);

      if (sw1 === 0x90 && sw2 === 0x00) {
        return concatBytes(...chunks);
      }
      if (sw1 === 0x61) {
        /* Case 2S APDU (5 bytes, Le = 0x00 -> 256 bytes) required by canokey-core build_capdu() */
        current = new Uint8Array([0x00, OATH_INS.SEND_REMAINING, 0x00, 0x00, 0x00]);
        continue;
      }
      const swHex = `0x${((sw1 << 8) | sw2).toString(16).toUpperCase().padStart(4, '0')}`;
      throw new VeriKeyError(swHex, `OATH applet returned status ${swHex}`);
    }
    throw new VeriKeyError('APDU_CHAIN_LIMIT', 'Exceeded maximum 0x61 APDU chaining depth.');
  }

  async select(): Promise<OathSelectInfo> {
    const data = await this.sendChainedApdu(buildApdu(0x00, 0xa4, 0x04, 0x00, OATH_AID));
    const tlvs = parseTlvs(data);
    let version = '0.0.0';
    let deviceId: Uint8Array = new Uint8Array(0);
    let challenge: Uint8Array | null = null;
    let algorithm = 0x01;
    for (const item of tlvs) {
      if (item.tag === OATH_TAG.VERSION && item.value.length >= 3) {
        version = `${item.value[0]}.${item.value[1]}.${item.value[2]}`;
      } else if (item.tag === OATH_TAG.NAME) {
        deviceId = item.value;
      } else if (item.tag === OATH_TAG.CHALLENGE) {
        challenge = item.value;
      } else if (item.tag === OATH_TAG.ALGORITHM && item.value.length >= 1) {
        algorithm = item.value[0];
      }
    }
    return {
      version,
      deviceId,
      challenge,
      algorithm,
      passwordProtected: challenge !== null,
    };
  }

  async validate(password: string, deviceId: Uint8Array, deviceChallenge: Uint8Array): Promise<void> {
    let key: Uint8Array | null = null;
    try {
      key = await deriveOathKey(password, deviceId);
      const response = await hmacSha1(key, deviceChallenge);
      const hostChallenge = crypto.getRandomValues(new Uint8Array(8));
      const payload = concatBytes(
        encodeTlv(OATH_TAG.RESPONSE, response),
        encodeTlv(OATH_TAG.CHALLENGE, hostChallenge),
      );
      await this.sendChainedApdu(buildApdu(0x00, OATH_INS.VALIDATE, 0x00, 0x00, payload));
    } finally {
      zeroize(key);
    }
  }

  async setPassword(password: string | null, deviceId: Uint8Array): Promise<void> {
    if (!password) {
      await this.sendChainedApdu(buildApdu(0x00, OATH_INS.SET_CODE, 0x00, 0x00));
      return;
    }
    let key: Uint8Array | null = null;
    try {
      key = await deriveOathKey(password, deviceId);
      const keyTlvVal = new Uint8Array(1 + key.length);
      keyTlvVal[0] = 0x21; // TOTP | SHA1
      keyTlvVal.set(key, 1);
      const challenge = crypto.getRandomValues(new Uint8Array(8));
      const response = await hmacSha1(key, challenge);
      const payload = concatBytes(
        encodeTlv(OATH_TAG.KEY, keyTlvVal),
        encodeTlv(OATH_TAG.CHALLENGE, challenge),
        encodeTlv(OATH_TAG.RESPONSE, response),
      );
      await this.sendChainedApdu(buildApdu(0x00, OATH_INS.SET_CODE, 0x00, 0x00, payload));
      zeroize(keyTlvVal);
    } finally {
      zeroize(key);
    }
  }

  async calculateAll(timestampMs = Date.now()): Promise<OathAccountCode[]> {
    const challenge = encodeTlv(OATH_TAG.CHALLENGE, encodeTotpChallenge(timestampMs));
    const data = await this.sendChainedApdu(
      buildApdu(0x00, OATH_INS.CALCULATE_ALL, 0x00, 0x01, challenge),
    );
    const tlvs = parseTlvs(data);
    const results: OathAccountCode[] = [];
    for (let i = 0; i < tlvs.length; i += 2) {
      const nameItem = tlvs[i];
      const respItem = tlvs[i + 1];
      if (!nameItem || nameItem.tag !== OATH_TAG.NAME || !respItem) continue;
      const name = new TextDecoder().decode(nameItem.value);
      const { issuer, account } = splitOathLabel(name);

      if (respItem.tag === OATH_TAG.TOUCH) {
        results.push({ name, issuer, account, type: 'totp', code: null, digits: 6, touchRequired: true });
      } else if (respItem.tag === OATH_TAG.NO_RESPONSE) {
        results.push({ name, issuer, account, type: 'hotp', code: null, digits: 6, touchRequired: false });
      } else if (respItem.tag === OATH_TAG.T_RESPONSE && respItem.value.length >= 5) {
        const digits = respItem.value[0];
        const code = formatTruncatedCode(digits, respItem.value.slice(1, 5));
        results.push({ name, issuer, account, type: 'totp', code, digits, touchRequired: false });
      }
    }
    return results;
  }

  async calculateOne(name: string, timestampMs = Date.now()): Promise<string> {
    const nameBytes = new TextEncoder().encode(name);
    const payload = concatBytes(
      encodeTlv(OATH_TAG.NAME, nameBytes),
      encodeTlv(OATH_TAG.CHALLENGE, encodeTotpChallenge(timestampMs)),
    );
    const data = await this.sendChainedApdu(
      buildApdu(0x00, OATH_INS.CALCULATE, 0x00, 0x01, payload),
      `Touch VeriKey button to reveal 2FA code for ${name}`,
    );
    const tlvs = parseTlvs(data);
    const resp = tlvs.find((t) => t.tag === OATH_TAG.T_RESPONSE);
    if (!resp || resp.value.length < 5) {
      throw new VeriKeyError('OATH_INVALID_RESPONSE', 'Missing truncated code in CALCULATE response.');
    }
    return formatTruncatedCode(resp.value[0], resp.value.slice(1, 5));
  }

  async putAccount(params: {
    name: string;
    secret: Uint8Array;
    type: OathType;
    algorithm: OathAlgorithm;
    digits: 6 | 8;
    touchRequired: boolean;
    counter?: number;
  }): Promise<void> {
    const typeNibble = params.type === 'hotp' ? 0x10 : 0x20;
    const algNibble =
      params.algorithm === 'SHA256' ? 0x02 : params.algorithm === 'SHA512' ? 0x03 : 0x01;
    const keyPayload = new Uint8Array(2 + params.secret.length);
    keyPayload[0] = typeNibble | algNibble;
    keyPayload[1] = params.digits;
    keyPayload.set(params.secret, 2);

    const parts: Uint8Array[] = [
      encodeTlv(OATH_TAG.NAME, new TextEncoder().encode(params.name)),
      encodeTlv(OATH_TAG.KEY, keyPayload),
    ];
    if (params.touchRequired) {
      parts.push(new Uint8Array([OATH_TAG.PROPERTY, 0x02]));
    }
    if (params.type === 'hotp' && params.counter && params.counter > 0) {
      const imf = new Uint8Array(4);
      new DataView(imf.buffer).setUint32(0, params.counter, false);
      parts.push(encodeTlv(OATH_TAG.IMF, imf));
    }

    const apduData = concatBytes(...parts);
    try {
      await this.sendChainedApdu(buildApdu(0x00, OATH_INS.PUT, 0x00, 0x00, apduData));
    } finally {
      zeroize(keyPayload, apduData);
    }
  }

  async deleteAccount(name: string): Promise<void> {
    const payload = encodeTlv(OATH_TAG.NAME, new TextEncoder().encode(name));
    await this.sendChainedApdu(buildApdu(0x00, OATH_INS.DELETE, 0x00, 0x00, payload));
  }
}
