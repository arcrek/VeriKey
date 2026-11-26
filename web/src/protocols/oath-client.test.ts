import { describe, expect, it } from 'vitest';
import { MockTransport } from '../usb/mock-transport';
import {
  decodeBase32,
  deriveOathKey,
  encodeTotpChallenge,
  OATH_TAG,
  OathClient,
  parseOtpAuthUri,
  parseTlvs,
} from './oath-client';
import { zeroize } from './ctap2-crypto';

describe('OATH Client & APDU Chaining', () => {
  it('chains 0x61 XX SEND REMAINING responses transparently', async () => {
    const transport = new MockTransport({ startUnlocked: true });
    await transport.connect();

    let call = 0;
    const orig = transport.transmitApdu.bind(transport);
    transport.transmitApdu = async (apdu: Uint8Array) => {
      call += 1;
      if (call === 1) {
        // First chunk + SW=61 04
        return new Uint8Array([0x79, 0x03, 0x05, 0x02, 0x00, 0x61, 0x04]);
      }
      if (call === 2) {
        // Verify SEND REMAINING Case 2S APDU (00 A5 00 00 00, Le = 256)
        expect(Array.from(apdu)).toEqual([0x00, 0xa5, 0x00, 0x00, 0x00]);
        return new Uint8Array([0x71, 0x02, 0xaa, 0xbb, 0x90, 0x00]);
      }
      return orig(apdu);
    };

    const client = new OathClient(transport);
    const info = await client.select();
    expect(info.version).toBe('5.2.0');
    expect(Array.from(info.deviceId)).toEqual([0xaa, 0xbb]);
    expect(call).toBe(2);
  });

  it('parses otpauth:// URI, decodes Base32, and derives 16-byte PBKDF2-HMAC-SHA1 key', async () => {
    const parsed = parseOtpAuthUri(
      'otpauth://totp/GitHub:alice@example.com?secret=JBSWY3DPEHPK3PXP&issuer=GitHub&algorithm=SHA256&digits=8',
    );
    expect(parsed.type).toBe('totp');
    expect(parsed.issuer).toBe('GitHub');
    expect(parsed.account).toBe('alice@example.com');
    expect(parsed.algorithm).toBe('SHA256');
    expect(parsed.digits).toBe(8);
    expect(Array.from(parsed.secret)).toEqual([
      0x48, 0x65, 0x6c, 0x6c, 0x6f, 0x21, 0xde, 0xad, 0xbe, 0xef,
    ]);

    expect(new TextDecoder().decode(decodeBase32('MZXW6YTBOI======'))).toBe('foobar');

    const challenge = encodeTotpChallenge(60_000, 30);
    expect(challenge.length).toBe(8);
    expect(new DataView(challenge.buffer).getBigUint64(0, false)).toBe(2n);

    const derived = await deriveOathKey('my-oath-pass', new Uint8Array([1, 2, 3, 4, 5, 6, 7, 8]));
    expect(derived.length).toBe(16);
    zeroize(parsed.secret, derived);
    expect(parsed.secret.every((b) => b === 0)).toBe(true);
    expect(derived.every((b) => b === 0)).toBe(true);
  });

  it('lists TOTP, touch-to-reveal (0x7C), and HOTP (0x77) accounts and puts/deletes', async () => {
    const transport = new MockTransport({ startUnlocked: true, touchDelayMs: 5 });
    await transport.connect();
    const client = new OathClient(transport);

    const accounts = await client.calculateAll();
    expect(accounts.length).toBe(3);
    expect(accounts[0].code).toMatch(/^\d{6}$/);
    expect(accounts[1].touchRequired).toBe(true);
    expect(accounts[1].code).toBeNull();
    expect(accounts[2].type).toBe('hotp');

    const revealed = await client.calculateOne(accounts[1].name);
    expect(revealed).toMatch(/^\d{6}$/);

    const secret = decodeBase32('JBSWY3DPEHPK3PXP');
    await client.putAccount({
      name: 'Stripe:dev@verikey.dev',
      secret,
      type: 'totp',
      algorithm: 'SHA1',
      digits: 6,
      touchRequired: false,
    });
    zeroize(secret);

    const afterAdd = await client.calculateAll();
    expect(afterAdd.some((a) => a.name === 'Stripe:dev@verikey.dev')).toBe(true);

    await client.deleteAccount('Stripe:dev@verikey.dev');
    const afterDel = await client.calculateAll();
    expect(afterDel.some((a) => a.name === 'Stripe:dev@verikey.dev')).toBe(false);
  });

  it('supports OATH password validation, setting, and clearing', async () => {
    const transport = new MockTransport({
      startUnlocked: true,
      requireOathPassword: true,
      oathPassword: 'secret',
    });
    await transport.connect();
    const client = new OathClient(transport);

    const sel = await client.select();
    expect(sel.passwordProtected).toBe(true);
    expect(sel.challenge).not.toBeNull();

    // Unauthenticated CALCULATE_ALL returns 0x6982
    await expect(client.calculateAll()).rejects.toMatchObject({ code: '0x6982' });

    await client.validate('secret', sel.deviceId, sel.challenge!);
    const accounts = await client.calculateAll();
    expect(accounts.length).toBeGreaterThan(0);

    // Clear password via empty SET_CODE APDU
    await client.setPassword(null, sel.deviceId);
    expect((await client.select()).passwordProtected).toBe(false);

    // Re-enable password via SET_CODE with KEY+CHALLENGE+RESPONSE TLVs
    let setCodeApdu: Uint8Array | null = null;
    const origTransmit = transport.transmitApdu.bind(transport);
    transport.transmitApdu = async (apdu: Uint8Array) => {
      if (apdu[1] === 0x03) setCodeApdu = apdu;
      return origTransmit(apdu);
    };
    await client.setPassword('new-oath-pass', sel.deviceId);
    expect(setCodeApdu).not.toBeNull();
    const setCodeTags = parseTlvs(setCodeApdu!.slice(5)).map((t) => t.tag);
    expect(setCodeTags).toEqual([OATH_TAG.KEY, OATH_TAG.CHALLENGE, OATH_TAG.RESPONSE]);
  });

  it('encodes HOTP counter (IMF 0x7A), touch property (0x78), and SHA256/SHA512 nibbles in PUT', async () => {
    const transport = new MockTransport({ startUnlocked: true });
    await transport.connect();
    const capturedApdus: Uint8Array[] = [];
    const orig = transport.transmitApdu.bind(transport);
    transport.transmitApdu = async (apdu: Uint8Array) => {
      capturedApdus.push(apdu);
      return orig(apdu);
    };

    const client = new OathClient(transport);
    await client.putAccount({
      name: 'Corp:hotp',
      secret: new Uint8Array([0x01, 0x02, 0x03, 0x04]),
      type: 'hotp',
      algorithm: 'SHA256',
      digits: 8,
      touchRequired: true,
      counter: 42,
    });
    await client.putAccount({
      name: 'Corp:sha512',
      secret: new Uint8Array([0x05, 0x06, 0x07, 0x08]),
      type: 'totp',
      algorithm: 'SHA512',
      digits: 6,
      touchRequired: false,
    });

    expect(capturedApdus.length).toBe(2);
    // PUT #1: HOTP | SHA256 (0x12), 8 digits, PROPERTY 0x78=0x02 (2-byte non-TLV), IMF 0x7A=42
    const body1 = capturedApdus[0].slice(5);
    const keyIdx = body1.indexOf(OATH_TAG.KEY);
    expect(body1[keyIdx + 2]).toBe(0x12);
    expect(body1[keyIdx + 3]).toBe(8);
    // Verify PROPERTY [0x78, 0x02] and IMF [0x7A, 0x04, 0, 0, 0, 42] after KEY TLV
    const afterKey = body1.slice(keyIdx + 2 + body1[keyIdx + 1]);
    expect(Array.from(afterKey.slice(0, 2))).toEqual([OATH_TAG.PROPERTY, 0x02]);
    expect(Array.from(afterKey.slice(2, 8))).toEqual([OATH_TAG.IMF, 0x04, 0x00, 0x00, 0x00, 42]);

    // PUT #2: TOTP | SHA512 (0x23), 6 digits via parseTlvs
    const tlvs2 = parseTlvs(capturedApdus[1].slice(5));
    const keyTlv2 = tlvs2.find((t) => t.tag === OATH_TAG.KEY);
    expect(keyTlv2).toBeDefined();
    expect(keyTlv2!.value[0]).toBe(0x23);
    expect(keyTlv2!.value[1]).toBe(6);
  });

  it('rejects malformed R-APDU, infinite 0x61 chaining, and invalid otpauth:// or Base32 inputs', async () => {
    const transport = new MockTransport({ startUnlocked: true });
    await transport.connect();
    const client = new OathClient(transport);

    transport.transmitApdu = async () => new Uint8Array([0x90]); // < 2 bytes
    await expect(client.select()).rejects.toMatchObject({ code: 'APDU_MALFORMED' });

    transport.transmitApdu = async () => new Uint8Array([0x61, 0x01]); // infinite chain
    await expect(client.select()).rejects.toMatchObject({ code: 'APDU_CHAIN_LIMIT' });

    expect(() => parseOtpAuthUri('not-a-url')).toThrow(/Invalid otpauth/);
    expect(() => parseOtpAuthUri('https://example.com/totp/a?secret=JBSWY3DP')).toThrow(/otpauth:\/\//);
    expect(() => parseOtpAuthUri('otpauth://steam/a?secret=JBSWY3DP')).toThrow(/Unsupported OATH type/);
    expect(() => parseOtpAuthUri('otpauth://totp/GitHub:alice')).toThrow(/missing secret/);
    expect(() => decodeBase32('   ===  ')).toThrow(/cannot be empty/);
    expect(() => decodeBase32('INVALID0189')).toThrow(/Invalid Base32 character/);
  });
});
