import { decode, encode } from 'cbor2';
import { describe, expect, it, vi } from 'vitest';
import { VeriKeyError } from '../usb/error-messages';
import { MockTransport } from '../usb/mock-transport';
import type { VeriKeyTransport } from '../usb/transport';
import { Ctap2Client, CTAP2_CMD } from './ctap2-client';
import {
  deriveSharedSecret,
  generateEphemeralP256,
  pinProtocolEncrypt,
  type PinProtocolVersion,
} from './ctap2-crypto';

function ctapResp(status: number, map?: Map<number, unknown>): Uint8Array {
  if (!map) return new Uint8Array([status]);
  const body = encode(map);
  const out = new Uint8Array(1 + body.length);
  out[0] = status;
  out.set(body, 1);
  return out;
}

describe('Ctap2Client protocol contracts', () => {
  it('caches getInfo(), refreshes on forceRefresh, and falls back to CRED_MGMT_PREVIEW (0x41) + PIN v1', async () => {
    const calls: number[] = [];
    const transport = {
      isMock: false,
      transmitCtapMgmt: vi.fn(async (payload: Uint8Array) => {
        calls.push(payload[0]);
        if (payload[0] === CTAP2_CMD.GET_INFO) {
          return ctapResp(
            0x00,
            new Map<number, unknown>([
              [1, ['FIDO_2_0', 'FIDO_2_1_PRE']],
              [3, new Uint8Array(16).fill(0x11)],
              [
                4,
                new Map<string, boolean>([
                  ['clientPin', false],
                  ['credMgmt', false],
                  ['credentialMgmtPreview', true],
                ]),
              ],
              [6, [1]],
            ]),
          );
        }
        if (payload[0] === CTAP2_CMD.CRED_MGMT_PREVIEW) {
          return ctapResp(
            0x00,
            new Map<number, unknown>([
              [1, 2],
              [2, 62],
            ]),
          );
        }
        return ctapResp(0x01);
      }),
    } as unknown as VeriKeyTransport;

    const client = new Ctap2Client(transport);
    const info1 = await client.getInfo();
    const info2 = await client.getInfo();
    expect(info1).toBe(info2);
    expect(info1.supportsCredMgmt).toBe(true);
    expect(info1.credMgmtCommand).toBe(CTAP2_CMD.CRED_MGMT_PREVIEW);
    expect(await client.preferredPinProtocol()).toBe(1);
    expect(calls).toEqual([CTAP2_CMD.GET_INFO]);

    await client.getInfo(true);
    expect(calls).toEqual([CTAP2_CMD.GET_INFO, CTAP2_CMD.GET_INFO]);

    const meta = await client.getCredsMetadata(new Uint8Array(32).fill(0x77), 1);
    expect(meta).toEqual({
      existingResidentCredentialsCount: 2,
      maxPossibleRemainingResidentCredentialsCount: 62,
    });
    expect(calls[calls.length - 1]).toBe(CTAP2_CMD.CRED_MGMT_PREVIEW);
  });

  it.each([1, 2] as PinProtocolVersion[])(
    'decrypts real ECDH-encrypted PIN token on non-mock transport for PIN protocol v%i',
    async (protocol) => {
      const deviceKp = await generateEphemeralP256();
      const expectedToken = new Uint8Array(32);
      for (let i = 0; i < 32; i += 1) expectedToken[i] = 0xa0 + i;

      let observedSubCmd = -1;
      let observedPerm: unknown;

      const transport = {
        isMock: false,
        transmitCtapMgmt: vi.fn(async (payload: Uint8Array) => {
          const cmd = payload[0];
          if (cmd === CTAP2_CMD.GET_INFO) {
            return ctapResp(
              0x00,
              new Map<number, unknown>([
                [1, ['FIDO_2_1']],
                [4, new Map<string, boolean>([['clientPin', true], ['credMgmt', true]])],
                [6, [protocol]],
              ]),
            );
          }
          if (cmd === CTAP2_CMD.CLIENT_PIN) {
            const params = decode(payload.slice(1)) as Map<number, unknown>;
            const sub = params.get(2) as number;
            if (sub === 0x02) {
              return ctapResp(0x00, new Map<number, unknown>([[1, deviceKp.cosePublicKey]]));
            }
            if (sub === 0x05 || sub === 0x09) {
              observedSubCmd = sub;
              observedPerm = params.get(9);
              const hostCose = params.get(3) as Map<number, unknown>;
              const shared = await deriveSharedSecret(deviceKp.keyPair.privateKey, hostCose, protocol);
              const encToken = await pinProtocolEncrypt(shared, expectedToken);
              return ctapResp(0x00, new Map<number, unknown>([[2, encToken]]));
            }
          }
          return ctapResp(0x01);
        }),
      } as unknown as VeriKeyTransport;

      const client = new Ctap2Client(transport);
      const result = await client.getPinToken('123456');

      expect(result.protocol).toBe(protocol);
      expect(result.token).toEqual(expectedToken);
      expect(observedSubCmd).toBe(protocol === 2 ? 0x09 : 0x05);
      expect(observedPerm).toBe(protocol === 2 ? 0x04 : undefined);
    },
  );

  it('sends setPin (0x03), changePin (0x04), and reset (0x07) and invalidates cachedInfo', async () => {
    const transport = new MockTransport({ initialPin: null, startUnlocked: true, touchDelayMs: 5 });
    await transport.connect();
    const spy = vi.spyOn(transport, 'transmitCtapMgmt');
    const client = new Ctap2Client(transport);

    const countGetInfo = () =>
      spy.mock.calls.filter(([payload]) => payload[0] === CTAP2_CMD.GET_INFO).length;

    expect((await client.getInfo()).clientPinSet).toBe(false);
    expect(countGetInfo()).toBe(1);

    await client.setPin('123456');
    expect((await client.getInfo()).clientPinSet).toBe(true);
    expect(countGetInfo()).toBe(2);

    await client.changePin('123456', '654321');
    expect((await client.getInfo()).clientPinSet).toBe(true);
    expect(countGetInfo()).toBe(3);

    await client.reset();
    expect((await client.getInfo()).clientPinSet).toBe(false);
    expect(countGetInfo()).toBe(4);
    expect(transport.credentials).toEqual([]);
  });

  it('returns [] on CTAP2_ERR_NO_CREDENTIALS, propagates auth errors, and rejects empty responses', async () => {
    const transport = new MockTransport({ startUnlocked: true, touchDelayMs: 5 });
    transport.credentials = [];
    await transport.connect();
    const client = new Ctap2Client(transport);
    const { token, protocol } = await client.getPinToken('1234');

    expect(await client.enumerateRPs(token, protocol)).toEqual([]);
    expect(
      await client.enumerateCredentials(token, protocol, {
        rpId: 'example.com',
        rpName: 'Example',
        rpIdHash: new Uint8Array(32),
      }),
    ).toEqual([]);

    // Non-NO_CREDENTIALS CTAP2 error must propagate
    vi.spyOn(transport, 'transmitCtapMgmt').mockResolvedValueOnce(new Uint8Array([0x33]));
    await expect(client.enumerateRPs(token, protocol)).rejects.toMatchObject({
      code: 'CTAP2_ERR_PIN_AUTH_INVALID',
    });

    // Empty response must throw CTAP2_EMPTY_RESPONSE
    vi.spyOn(transport, 'transmitCtapMgmt').mockResolvedValueOnce(new Uint8Array([]));
    await expect(client.getInfo(true)).rejects.toMatchObject({ code: 'CTAP2_EMPTY_RESPONSE' });
    expect(new VeriKeyError('CTAP2_EMPTY_RESPONSE', 'empty')).toBeInstanceOf(VeriKeyError);
  });
});
