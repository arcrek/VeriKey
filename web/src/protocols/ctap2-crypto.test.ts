import { describe, expect, it } from 'vitest';
import {
  aes256CbcDecryptUnpadded,
  aes256CbcEncryptUnpadded,
  deriveSharedSecretFromZ,
  padPin64,
  pinProtocolAuthenticate,
  pinProtocolDecrypt,
  pinProtocolEncrypt,
  zeroize,
  zeroizeSharedSecret,
} from './ctap2-crypto';
import { Ctap2Client } from './ctap2-client';
import { MockTransport } from '../usb/mock-transport';

function hexToBytes(hex: string): Uint8Array {
  const clean = hex.replace(/\s+/g, '');
  const out = new Uint8Array(clean.length / 2);
  for (let i = 0; i < out.length; i += 1) {
    out[i] = parseInt(clean.slice(i * 2, i * 2 + 2), 16);
  }
  return out;
}

function bytesToHex(bytes: Uint8Array): string {
  return Array.from(bytes)
    .map((b) => b.toString(16).padStart(2, '0'))
    .join('');
}

describe('CTAP2 Crypto & Client', () => {
  it('passes NIST SP 800-38A AES-256-CBC unpadded KAT', async () => {
    // NIST SP 800-38A F.2.5 CBC-AES256.Encrypt first 2 blocks (32 bytes)
    const key = hexToBytes('603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4');
    const iv = hexToBytes('000102030405060708090a0b0c0d0e0f');
    const pt = hexToBytes(
      '6bc1bee22e409f96e93d7e117393172a' + 'ae2d8a571e03ac9c9eb76fac45af8e51',
    );
    const expectedCt =
      'f58c4c04d6e5f1ba779eabfb5f7bfbd6' + '9cfc4e967edb808d679f777bc6702c7d';

    const ct = await aes256CbcEncryptUnpadded(key, iv, pt);
    expect(bytesToHex(ct)).toBe(expectedCt);

    const decrypted = await aes256CbcDecryptUnpadded(key, iv, ct);
    expect(bytesToHex(decrypted)).toBe(bytesToHex(pt));
  });

  it('supports PIN Protocol v1 and v2 encrypt/decrypt and HMAC lengths', async () => {
    const z = new Uint8Array(32).fill(0x42);
    const secretV1 = await deriveSharedSecretFromZ(z, 1);
    const secretV2 = await deriveSharedSecretFromZ(z, 2);

    const padded = padPin64(new TextEncoder().encode('123456'));
    const encV1 = await pinProtocolEncrypt(secretV1, padded);
    expect(encV1.length).toBe(64);
    expect(await pinProtocolDecrypt(secretV1, encV1)).toEqual(padded);
    expect((await pinProtocolAuthenticate(secretV1.hmacKey, encV1, 1)).length).toBe(16);

    const encV2 = await pinProtocolEncrypt(secretV2, padded);
    expect(encV2.length).toBe(80); // 16-byte IV + 64-byte CT
    expect(await pinProtocolDecrypt(secretV2, encV2)).toEqual(padded);
    expect((await pinProtocolAuthenticate(secretV2.hmacKey, encV2, 2)).length).toBe(32);

    zeroize(padded);
    zeroizeSharedSecret(secretV1);
    zeroizeSharedSecret(secretV2);
    expect(padded.every((b) => b === 0)).toBe(true);
    expect(secretV2.aesKey.every((b) => b === 0)).toBe(true);
    expect(secretV2.hmacKey.every((b) => b === 0)).toBe(true);
  });

  it('enumerates and deletes passkeys via Ctap2Client against MockTransport', async () => {
    const transport = new MockTransport({ startUnlocked: true, touchDelayMs: 5 });
    await transport.connect();
    const client = new Ctap2Client(transport);

    const info = await client.getInfo();
    expect(info.clientPinSet).toBe(true);
    expect(info.supportsCredMgmt).toBe(true);

    const retries = await client.getPinRetries();
    expect(retries).toBe(8);

    const { token, protocol } = await client.getPinToken('1234');
    expect(token.length).toBe(32);

    const rps = await client.enumerateRPs(token, protocol);
    expect(rps.map((r) => r.rpId)).toEqual(['github.com', 'cloudflare.com']);

    const ghCreds = await client.enumerateCredentials(token, protocol, rps[0]);
    expect(ghCreds.length).toBe(2);

    await client.deleteCredential(token, protocol, ghCreds[0].credentialId);
    const afterCreds = await client.enumerateCredentials(token, protocol, rps[0]);
    expect(afterCreds.length).toBe(1);

    zeroize(token);
    expect(token.every((b) => b === 0)).toBe(true);
  });
});
