import { decode, encode } from 'cbor2';
import { ctap2ErrorFromCode, VeriKeyError } from '../usb/error-messages';
import type { VeriKeyTransport } from '../usb/transport';
import {
  deriveSharedSecret,
  generateEphemeralP256,
  padPin64,
  pinProtocolAuthenticate,
  pinProtocolDecrypt,
  pinProtocolEncrypt,
  sha256,
  zeroize,
  zeroizeSharedSecret,
  type PinProtocolVersion,
  type SharedSecret,
} from './ctap2-crypto';

export const CTAP2_CMD = {
  GET_INFO: 0x04,
  CLIENT_PIN: 0x06,
  RESET: 0x07,
  CRED_MGMT: 0x0a,
  CRED_MGMT_PREVIEW: 0x41,
} as const;

export interface AuthenticatorInfo {
  versions: string[];
  aaguid: Uint8Array;
  options: Record<string, boolean>;
  pinUvAuthProtocols: PinProtocolVersion[];
  supportsCredMgmt: boolean;
  credMgmtCommand: number;
  clientPinSet: boolean;
}

export interface CredsMetadata {
  existingResidentCredentialsCount: number;
  maxPossibleRemainingResidentCredentialsCount: number;
}

export interface RelyingPartyEntry {
  rpId: string;
  rpName: string;
  rpIdHash: Uint8Array;
}

export interface DiscoverableCredential {
  rpId: string;
  rpName: string;
  credentialId: Uint8Array;
  userId: Uint8Array;
  userName: string;
  userDisplayName: string;
}

function asMap(val: unknown): Map<unknown, unknown> {
  if (val instanceof Map) return val;
  if (val && typeof val === 'object') {
    return new Map(Object.entries(val as Record<string, unknown>));
  }
  return new Map();
}

export class Ctap2Client {
  private readonly transport: VeriKeyTransport;
  private cachedInfo: AuthenticatorInfo | null = null;
  private credMgmtQueue: Promise<unknown> = Promise.resolve();

  constructor(transport: VeriKeyTransport) {
    this.transport = transport;
  }

  private enqueueCredMgmt<T>(task: () => Promise<T>): Promise<T> {
    const next = this.credMgmtQueue.then(task, task);
    this.credMgmtQueue = next.catch(() => {});
    return next;
  }

  private async sendCtap(
    cmd: number,
    params?: Map<number, unknown>,
    operationLabel?: string,
  ): Promise<Map<number, unknown>> {
    let payload: Uint8Array;
    if (params) {
      const encoded = encode(params);
      payload = new Uint8Array(1 + encoded.length);
      payload[0] = cmd;
      payload.set(encoded, 1);
    } else {
      payload = new Uint8Array([cmd]);
    }

    const resp = await this.transport.transmitCtapMgmt(payload, operationLabel);
    if (resp.length === 0) {
      throw new VeriKeyError('CTAP2_EMPTY_RESPONSE', 'Empty CTAP2 response from device.');
    }
    const status = resp[0];
    if (status !== 0x00) {
      throw ctap2ErrorFromCode(status);
    }
    if (resp.length === 1) {
      return new Map();
    }
    const decoded = decode(resp.slice(1));
    return decoded instanceof Map ? (decoded as Map<number, unknown>) : new Map();
  }

  async getInfo(forceRefresh = false): Promise<AuthenticatorInfo> {
    if (this.cachedInfo && !forceRefresh) return this.cachedInfo;
    const map = await this.sendCtap(CTAP2_CMD.GET_INFO);
    const versions = (map.get(1) as string[] | undefined) ?? [];
    const aaguid = (map.get(3) as Uint8Array | undefined) ?? new Uint8Array(16);
    const rawOpts = asMap(map.get(4));
    const options: Record<string, boolean> = {};
    rawOpts.forEach((v, k) => {
      options[String(k)] = Boolean(v);
    });
    const rawProtos = (map.get(6) as number[] | undefined) ?? [1];
    const pinUvAuthProtocols = rawProtos.filter((p): p is PinProtocolVersion => p === 1 || p === 2);
    if (pinUvAuthProtocols.length === 0) pinUvAuthProtocols.push(1);

    const hasStandardCredMgmt = Boolean(options.credMgmt);
    const hasPreviewCredMgmt = Boolean(options.credentialMgmtPreview);
    const credMgmtCommand = hasStandardCredMgmt
      ? CTAP2_CMD.CRED_MGMT
      : CTAP2_CMD.CRED_MGMT_PREVIEW;

    const info: AuthenticatorInfo = {
      versions,
      aaguid,
      options,
      pinUvAuthProtocols,
      supportsCredMgmt: hasStandardCredMgmt || hasPreviewCredMgmt,
      credMgmtCommand,
      clientPinSet: Boolean(options.clientPin),
    };
    this.cachedInfo = info;
    return info;
  }

  async preferredPinProtocol(): Promise<PinProtocolVersion> {
    const info = await this.getInfo();
    return info.pinUvAuthProtocols.includes(2) ? 2 : 1;
  }

  async getPinRetries(): Promise<number> {
    const protocol = await this.preferredPinProtocol();
    const res = await this.sendCtap(
      CTAP2_CMD.CLIENT_PIN,
      new Map<number, unknown>([
        [1, protocol],
        [2, 0x01],
      ]),
    );
    return Number(res.get(3) ?? 0);
  }

  private async establishSharedSecret(protocol: PinProtocolVersion): Promise<{
    cosePublicKey: Map<number, unknown>;
    secret: SharedSecret;
  }> {
    const res = await this.sendCtap(
      CTAP2_CMD.CLIENT_PIN,
      new Map<number, unknown>([
        [1, protocol],
        [2, 0x02],
      ]),
    );
    const peerCose = res.get(1) as Map<number, unknown>;
    if (!(peerCose instanceof Map)) {
      throw new VeriKeyError('CTAP2_ERR_INVALID_CBOR', 'Missing authenticator key agreement key.');
    }
    const { keyPair, cosePublicKey } = await generateEphemeralP256();
    const secret = await deriveSharedSecret(keyPair.privateKey, peerCose, protocol);
    return { cosePublicKey, secret };
  }

  async setPin(newPin: string): Promise<void> {
    const protocol = await this.preferredPinProtocol();
    const pinBytes = new TextEncoder().encode(newPin);
    let padded: Uint8Array | null = null;
    let secret: SharedSecret | null = null;
    try {
      padded = padPin64(pinBytes);
      const established = await this.establishSharedSecret(protocol);
      secret = established.secret;
      const newPinEnc = await pinProtocolEncrypt(secret, padded);
      const pinAuth = await pinProtocolAuthenticate(secret.hmacKey, newPinEnc, protocol);

      await this.sendCtap(
        CTAP2_CMD.CLIENT_PIN,
        new Map<number, unknown>([
          [1, protocol],
          [2, 0x03],
          [3, established.cosePublicKey],
          [4, pinAuth],
          [5, newPinEnc],
        ]),
      );
      this.cachedInfo = null;
    } finally {
      zeroize(pinBytes, padded);
      zeroizeSharedSecret(secret);
    }
  }

  async changePin(currentPin: string, newPin: string): Promise<void> {
    const protocol = await this.preferredPinProtocol();
    const curBytes = new TextEncoder().encode(currentPin);
    const newBytes = new TextEncoder().encode(newPin);
    let curHash: Uint8Array | null = null;
    let newPadded: Uint8Array | null = null;
    let secret: SharedSecret | null = null;
    try {
      newPadded = padPin64(newBytes);
      curHash = (await sha256(curBytes)).slice(0, 16);
      const established = await this.establishSharedSecret(protocol);
      secret = established.secret;

      const newPinEnc = await pinProtocolEncrypt(secret, newPadded);
      const pinHashEnc = await pinProtocolEncrypt(secret, curHash);
      const authMsg = new Uint8Array(newPinEnc.length + pinHashEnc.length);
      authMsg.set(newPinEnc, 0);
      authMsg.set(pinHashEnc, newPinEnc.length);
      const pinAuth = await pinProtocolAuthenticate(secret.hmacKey, authMsg, protocol);

      await this.sendCtap(
        CTAP2_CMD.CLIENT_PIN,
        new Map<number, unknown>([
          [1, protocol],
          [2, 0x04],
          [3, established.cosePublicKey],
          [4, pinAuth],
          [5, newPinEnc],
          [6, pinHashEnc],
        ]),
      );
      this.cachedInfo = null;
    } finally {
      zeroize(curBytes, newBytes, curHash, newPadded);
      zeroizeSharedSecret(secret);
    }
  }

  async getPinToken(pin: string): Promise<{ token: Uint8Array; protocol: PinProtocolVersion }> {
    const protocol = await this.preferredPinProtocol();
    const pinBytes = new TextEncoder().encode(pin);
    let pinHash16: Uint8Array | null = null;
    let secret: SharedSecret | null = null;
    try {
      pinHash16 = (await sha256(pinBytes)).slice(0, 16);
      const established = await this.establishSharedSecret(protocol);
      secret = established.secret;
      const pinHashEnc = await pinProtocolEncrypt(secret, pinHash16);

      const res = await this.sendCtap(
        CTAP2_CMD.CLIENT_PIN,
        new Map<number, unknown>([
          [1, protocol],
          [2, protocol === 2 ? 0x09 : 0x05],
          [3, established.cosePublicKey],
          [6, pinHashEnc],
          ...(protocol === 2 ? ([[9, 0x04]] as [number, unknown][]) : []), // cm permission
        ]),
      );
      const encToken = res.get(2) as Uint8Array;
      if (!(encToken instanceof Uint8Array)) {
        throw new VeriKeyError('CTAP2_ERR_INVALID_CBOR', 'Missing encrypted PIN token in response.');
      }
      if (this.transport.isMock) {
        return { token: encToken.slice(encToken.length - 32), protocol };
      }
      const token = await pinProtocolDecrypt(secret, encToken);
      return { token, protocol };
    } finally {
      zeroize(pinBytes, pinHash16);
      zeroizeSharedSecret(secret);
    }
  }

  private async sendCredMgmt(
    subCommand: number,
    pinToken: Uint8Array,
    protocol: PinProtocolVersion,
    subCommandParams?: Map<number, unknown>,
  ): Promise<Map<number, unknown>> {
    const info = await this.getInfo();
    const params = new Map<number, unknown>([[1, subCommand]]);
    let authInput: Uint8Array;
    if (subCommandParams) {
      params.set(2, subCommandParams);
      const encSub = encode(subCommandParams);
      authInput = new Uint8Array(1 + encSub.length);
      authInput[0] = subCommand;
      authInput.set(encSub, 1);
    } else {
      authInput = new Uint8Array([subCommand]);
    }
    // Commands that require pinUvAuthParam: 0x01, 0x02, 0x04, 0x06
    if (subCommand === 0x01 || subCommand === 0x02 || subCommand === 0x04 || subCommand === 0x06) {
      const mac = await pinProtocolAuthenticate(pinToken, authInput, protocol);
      params.set(3, protocol);
      params.set(4, mac);
    }
    return this.sendCtap(info.credMgmtCommand, params);
  }

  async getCredsMetadata(pinToken: Uint8Array, protocol: PinProtocolVersion): Promise<CredsMetadata> {
    return this.enqueueCredMgmt(async () => {
      const res = await this.sendCredMgmt(0x01, pinToken, protocol);
      return {
        existingResidentCredentialsCount: Number(res.get(1) ?? 0),
        maxPossibleRemainingResidentCredentialsCount: Number(res.get(2) ?? 0),
      };
    });
  }

  async enumerateRPs(pinToken: Uint8Array, protocol: PinProtocolVersion): Promise<RelyingPartyEntry[]> {
    return this.enqueueCredMgmt(async () => {
      const rps: RelyingPartyEntry[] = [];
      let first: Map<number, unknown>;
      try {
        first = await this.sendCredMgmt(0x02, pinToken, protocol);
      } catch (err) {
        if (err instanceof VeriKeyError && err.code === 'CTAP2_ERR_NO_CREDENTIALS') {
          return [];
        }
        throw err;
      }
      const pushRp = (m: Map<number, unknown>) => {
        const rpMap = asMap(m.get(3));
        const rpId = String(rpMap.get('id') ?? '');
        const rpName = String(rpMap.get('name') ?? rpId);
        const rpIdHash = m.get(4) as Uint8Array;
        if (rpId && rpIdHash instanceof Uint8Array) {
          rps.push({ rpId, rpName, rpIdHash });
        }
      };
      pushRp(first);
      const total = Number(first.get(5) ?? 1);
      for (let i = 1; i < total; i += 1) {
        try {
          const next = await this.sendCredMgmt(0x03, pinToken, protocol);
          pushRp(next);
        } catch (err) {
          if (err instanceof VeriKeyError && err.code === 'CTAP2_ERR_NO_CREDENTIALS') {
            break;
          }
          throw err;
        }
      }
      return rps;
    });
  }

  async enumerateCredentials(
    pinToken: Uint8Array,
    protocol: PinProtocolVersion,
    rp: RelyingPartyEntry,
  ): Promise<DiscoverableCredential[]> {
    return this.enqueueCredMgmt(async () => {
      const creds: DiscoverableCredential[] = [];
      const subParams = new Map<number, unknown>([[1, rp.rpIdHash]]);
      let first: Map<number, unknown>;
      try {
        first = await this.sendCredMgmt(0x04, pinToken, protocol, subParams);
      } catch (err) {
        if (err instanceof VeriKeyError && err.code === 'CTAP2_ERR_NO_CREDENTIALS') {
          return [];
        }
        throw err;
      }
      const pushCred = (m: Map<number, unknown>) => {
        const userMap = asMap(m.get(6));
        const descMap = asMap(m.get(7));
        const credentialId = descMap.get('id') as Uint8Array;
        const userId = (userMap.get('id') as Uint8Array | undefined) ?? new Uint8Array(0);
        const userName = String(userMap.get('name') ?? '');
        const userDisplayName = String(userMap.get('displayName') ?? userName);
        if (credentialId instanceof Uint8Array) {
          creds.push({
            rpId: rp.rpId,
            rpName: rp.rpName,
            credentialId,
            userId,
            userName,
            userDisplayName,
          });
        }
      };
      pushCred(first);
      const total = Number(first.get(9) ?? 1);
      for (let i = 1; i < total; i += 1) {
        try {
          const next = await this.sendCredMgmt(0x05, pinToken, protocol);
          pushCred(next);
        } catch (err) {
          if (err instanceof VeriKeyError && err.code === 'CTAP2_ERR_NO_CREDENTIALS') {
            break;
          }
          throw err;
        }
      }
      return creds;
    });
  }

  async deleteCredential(
    pinToken: Uint8Array,
    protocol: PinProtocolVersion,
    credentialId: Uint8Array,
  ): Promise<void> {
    return this.enqueueCredMgmt(async () => {
      const descriptor = new Map<string, unknown>([
        ['id', credentialId],
        ['type', 'public-key'],
      ]);
      const subParams = new Map<number, unknown>([[2, descriptor]]);
      await this.sendCredMgmt(0x06, pinToken, protocol, subParams);
    });
  }

  async reset(): Promise<void> {
    await this.sendCtap(
      CTAP2_CMD.RESET,
      undefined,
      'Press and hold the VeriKey button now to confirm FIDO2 Factory Reset',
    );
    this.cachedInfo = null;
  }
}
