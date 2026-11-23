import { describe, expect, it } from 'vitest';
import { MockTransport } from '../usb/mock-transport';
import {
  decodeBase32,
  deriveOathKey,
  encodeTotpChallenge,
  OathClient,
  parseOtpAuthUri,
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
});
