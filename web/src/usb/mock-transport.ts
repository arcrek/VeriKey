import { decode, encode } from 'cbor2';
import { VeriKeyError } from './error-messages';
import {
  OTA_MAX_CHUNK_BYTES,
  WEBUSB_STAT,
  type DisconnectListener,
  type OtaInfo,
  type OtaStatus,
  type StatusListener,
  type VeriKeyTransport,
  type WebUsbStatCode,
} from './transport';

export interface MockCredential {
  rpId: string;
  rpName: string;
  credentialId: Uint8Array;
  userId: Uint8Array;
  userName: string;
  userDisplayName: string;
}

export interface MockOathAccount {
  name: string;
  type: 'totp' | 'hotp';
  digits: number;
  touchRequired: boolean;
  counter: number;
  secret: Uint8Array;
}

export interface MockTransportOptions {
  initialPin?: string | null;
  pinRetries?: number;
  touchDelayMs?: number;
  requireOathPassword?: boolean;
  oathPassword?: string | null;
  resetWindowExpired?: boolean;
  startUnlocked?: boolean;
}

export class MockTransport implements VeriKeyTransport {
  readonly isMock = true;
  readonly deviceLabel = 'VeriKey Mock (DEV)';

  private connected = false;
  private sessionUnlocked: boolean;
  private stat: WebUsbStatCode = WEBUSB_STAT.SESSION_LOCKED;
  private readonly statusListeners = new Set<StatusListener>();
  private readonly disconnectListeners = new Set<DisconnectListener>();
  private cancelCurrentTouch: (() => void) | null = null;

  // Recorded calls for tests
  public cancelCalls = 0;
  public otaAbortCalls = 0;
  public otaChunksReceived: number[] = [];

  // Simulated device state
  private pin: string | null;
  private pinRetries: number;
  private readonly touchDelayMs: number;
  private resetWindowExpired: boolean;
  private runningSlot: 0 | 1 = 0;
  private firmwareVersion = 'v1.2.0';
  private otaInProgress = false;
  private otaExpectedSize = 0;
  private otaBytesReceived = 0;
  private otaLastChunkIdx = 0;
  private oathPassword: string | null;
  private oathValidated = false;

  public credentials: MockCredential[] = [
    {
      rpId: 'github.com',
      rpName: 'GitHub',
      credentialId: new Uint8Array([0xaa, 0xbb, 0xcc, 0x01]),
      userId: new Uint8Array([0x01, 0x02]),
      userName: 'alice@example.com',
      userDisplayName: 'Alice Developer',
    },
    {
      rpId: 'github.com',
      rpName: 'GitHub',
      credentialId: new Uint8Array([0xaa, 0xbb, 0xcc, 0x02]),
      userId: new Uint8Array([0x01, 0x03]),
      userName: 'ops@example.com',
      userDisplayName: 'Ops Bot',
    },
    {
      rpId: 'cloudflare.com',
      rpName: 'Cloudflare',
      credentialId: new Uint8Array([0xdd, 0xee, 0xff, 0x03]),
      userId: new Uint8Array([0x04, 0x05]),
      userName: 'admin@verikey.dev',
      userDisplayName: 'VeriKey Admin',
    },
  ];

  public oathAccounts: MockOathAccount[] = [
    {
      name: 'GitHub:alice@example.com',
      type: 'totp',
      digits: 6,
      touchRequired: false,
      counter: 0,
      secret: new TextEncoder().encode('12345678901234567890'),
    },
    {
      name: 'AWS:root-account',
      type: 'totp',
      digits: 6,
      touchRequired: true,
      counter: 0,
      secret: new TextEncoder().encode('ABCDEFGHIJKLMNOPQRST'),
    },
    {
      name: 'CorpVPN:hotp-token',
      type: 'hotp',
      digits: 6,
      touchRequired: false,
      counter: 1,
      secret: new TextEncoder().encode('HOTPSECRETKEY1234567'),
    },
  ];

  private readonly mockDeviceId = new Uint8Array([0x56, 0x4b, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06]);
  private mockKeyPair: CryptoKeyPair | null = null;
  private lastRpList: string[] = [];
  private lastCredList: MockCredential[] = [];

  constructor(options: MockTransportOptions = {}) {
    this.pin = options.initialPin === undefined ? '1234' : options.initialPin;
    this.pinRetries = options.pinRetries ?? 8;
    this.touchDelayMs = options.touchDelayMs ?? 120;
    this.oathPassword = options.oathPassword ?? null;
    this.oathValidated = !options.requireOathPassword && this.oathPassword === null;
    this.resetWindowExpired = options.resetWindowExpired ?? false;
    this.sessionUnlocked = options.startUnlocked ?? false;
    this.stat = this.sessionUnlocked ? WEBUSB_STAT.IDLE : WEBUSB_STAT.SESSION_LOCKED;
  }

  setResetWindowExpired(expired: boolean): void {
    this.resetWindowExpired = expired;
  }

  isConnected(): boolean {
    return this.connected;
  }

  onStatusChange(listener: StatusListener): () => void {
    this.statusListeners.add(listener);
    return () => {
      this.statusListeners.delete(listener);
    };
  }

  onDisconnect(listener: DisconnectListener): () => void {
    this.disconnectListeners.add(listener);
    return () => {
      this.disconnectListeners.delete(listener);
    };
  }

  private emitStatus(stat: WebUsbStatCode, operation?: string): void {
    this.stat = stat;
    this.statusListeners.forEach((fn) => fn({ stat, operation }));
  }

  async connect(): Promise<void> {
    this.connected = true;
    this.emitStatus(this.sessionUnlocked ? WEBUSB_STAT.IDLE : WEBUSB_STAT.SESSION_LOCKED);
  }

  async disconnect(): Promise<void> {
    this.connected = false;
    this.sessionUnlocked = false;
    this.stat = WEBUSB_STAT.SESSION_LOCKED;
    this.disconnectListeners.forEach((fn) => fn());
  }

  async getStatus(): Promise<WebUsbStatCode> {
    return this.stat;
  }

  private async simulateTouch(operation: string): Promise<void> {
    this.emitStatus(WEBUSB_STAT.UP_NEEDED, operation);
    await new Promise<void>((resolve, reject) => {
      const timer = setTimeout(() => {
        this.cancelCurrentTouch = null;
        this.emitStatus(WEBUSB_STAT.IDLE);
        resolve();
      }, this.touchDelayMs);

      this.cancelCurrentTouch = () => {
        clearTimeout(timer);
        this.cancelCurrentTouch = null;
        this.emitStatus(WEBUSB_STAT.IDLE);
        reject(new VeriKeyError('CTAP2_ERR_OPERATION_DENIED', 'Touch cancelled by user.'));
      };
    });
  }

  async unlockSession(): Promise<void> {
    await this.simulateTouch('Touch VeriKey button to unlock management session');
    this.sessionUnlocked = true;
    this.emitStatus(WEBUSB_STAT.IDLE);
  }

  async cancelPending(): Promise<void> {
    this.cancelCalls += 1;
    if (this.cancelCurrentTouch) {
      this.cancelCurrentTouch();
    } else {
      this.emitStatus(this.sessionUnlocked ? WEBUSB_STAT.IDLE : WEBUSB_STAT.SESSION_LOCKED);
    }
  }

  private ensureUnlocked(): void {
    if (!this.connected) {
      throw new VeriKeyError('DISCONNECTED', 'Mock device is not connected.');
    }
    if (!this.sessionUnlocked) {
      throw new VeriKeyError('SESSION_LOCKED', 'WebUSB management session is locked.');
    }
  }

  private encodeTlv(tag: number, value: Uint8Array): Uint8Array {
    const out = new Uint8Array(2 + value.length);
    out[0] = tag;
    out[1] = value.length;
    out.set(value, 2);
    return out;
  }

  private concat(...parts: Uint8Array[]): Uint8Array {
    const len = parts.reduce((sum, p) => sum + p.length, 0);
    const out = new Uint8Array(len);
    let offset = 0;
    for (const p of parts) {
      out.set(p, offset);
      offset += p.length;
    }
    return out;
  }

  async transmitApdu(apdu: Uint8Array, operationLabel?: string): Promise<Uint8Array> {
    this.ensureUnlocked();
    const ins = apdu[1];

    // SELECT OATH AID
    if (ins === 0xa4 && apdu[2] === 0x04) {
      const ver = this.encodeTlv(0x79, new Uint8Array([0x05, 0x02, 0x00]));
      const name = this.encodeTlv(0x71, this.mockDeviceId);
      if (this.oathPassword && !this.oathValidated) {
        const challenge = this.encodeTlv(0x74, new Uint8Array([1, 2, 3, 4, 5, 6, 7, 8]));
        const alg = this.encodeTlv(0x7b, new Uint8Array([0x01]));
        return this.concat(ver, name, challenge, alg, new Uint8Array([0x90, 0x00]));
      }
      return this.concat(ver, name, new Uint8Array([0x90, 0x00]));
    }

    // VALIDATE (0xA3)
    if (ins === 0xa3) {
      this.oathValidated = true;
      const resp = this.encodeTlv(0x75, new Uint8Array(20));
      return this.concat(resp, new Uint8Array([0x90, 0x00]));
    }

    // SET CODE (0x03)
    if (ins === 0x03) {
      const lc = apdu[4] ?? 0;
      if (lc === 0) {
        this.oathPassword = null;
        this.oathValidated = true;
      } else {
        this.oathPassword = 'set';
        this.oathValidated = true;
      }
      return new Uint8Array([0x90, 0x00]);
    }

    if (this.oathPassword && !this.oathValidated) {
      return new Uint8Array([0x69, 0x82]);
    }

    // CALCULATE ALL (0xA4 with P1=0x00, P2=0x01)
    if (ins === 0xa4 && apdu[2] === 0x00) {
      const parts: Uint8Array[] = [];
      for (const acc of this.oathAccounts) {
        parts.push(this.encodeTlv(0x71, new TextEncoder().encode(acc.name)));
        if (acc.touchRequired) {
          parts.push(this.encodeTlv(0x7c, new Uint8Array([])));
        } else if (acc.type === 'hotp') {
          parts.push(this.encodeTlv(0x77, new Uint8Array([])));
        } else {
          const code = this.computeMockCode(acc.name, Math.floor(Date.now() / 30000));
          const val = new Uint8Array(5);
          val[0] = acc.digits;
          new DataView(val.buffer).setUint32(1, code, false);
          parts.push(this.encodeTlv(0x76, val));
        }
      }
      parts.push(new Uint8Array([0x90, 0x00]));
      return this.concat(...parts);
    }

    // CALCULATE single (0xA2)
    if (ins === 0xa2) {
      const lc = apdu[4] ?? 0;
      const body = apdu.slice(5, 5 + lc);
      const nameLen = body[1] ?? 0;
      const name = new TextDecoder().decode(body.slice(2, 2 + nameLen));
      const acc = this.oathAccounts.find((a) => a.name === name);
      if (!acc) return new Uint8Array([0x6a, 0x82]);
      if (acc.touchRequired) {
        await this.simulateTouch(operationLabel ?? `Touch VeriKey to reveal 2FA code for ${acc.name}`);
      }
      if (acc.type === 'hotp') acc.counter += 1;
      const code = this.computeMockCode(acc.name, acc.type === 'hotp' ? acc.counter : Math.floor(Date.now() / 30000));
      const val = new Uint8Array(5);
      val[0] = acc.digits;
      new DataView(val.buffer).setUint32(1, code, false);
      return this.concat(this.encodeTlv(0x76, val), new Uint8Array([0x90, 0x00]));
    }

    // PUT (0x01)
    if (ins === 0x01) {
      const lc = apdu[4] ?? 0;
      const body = apdu.slice(5, 5 + lc);
      let pos = 0;
      let name = '';
      let type: 'totp' | 'hotp' = 'totp';
      let digits = 6;
      let touchRequired = false;
      let secret = new Uint8Array(0);
      while (pos + 2 <= body.length) {
        const tag = body[pos++];
        const len = body[pos++];
        const val = body.slice(pos, pos + len);
        pos += len;
        if (tag === 0x71) name = new TextDecoder().decode(val);
        if (tag === 0x73 && val.length >= 2) {
          type = (val[0] & 0xf0) === 0x10 ? 'hotp' : 'totp';
          digits = val[1];
          secret = val.slice(2);
        }
        if (tag === 0x78 && val.length >= 1) {
          touchRequired = (val[0] & 0x02) !== 0;
        }
      }
      this.oathAccounts = this.oathAccounts.filter((a) => a.name !== name);
      this.oathAccounts.push({ name, type, digits, touchRequired, counter: 0, secret });
      return new Uint8Array([0x90, 0x00]);
    }

    // DELETE (0x02)
    if (ins === 0x02) {
      const lc = apdu[4] ?? 0;
      const body = apdu.slice(5, 5 + lc);
      const nameLen = body[1] ?? 0;
      const name = new TextDecoder().decode(body.slice(2, 2 + nameLen));
      this.oathAccounts = this.oathAccounts.filter((a) => a.name !== name);
      return new Uint8Array([0x90, 0x00]);
    }

    return new Uint8Array([0x6d, 0x00]);
  }

  private computeMockCode(name: string, step: number): number {
    let hash = 2166136261 ^ step;
    for (let i = 0; i < name.length; i += 1) {
      hash ^= name.charCodeAt(i);
      hash = Math.imul(hash, 16777619);
    }
    return Math.abs(hash) % 1_000_000;
  }

  private async ensureMockKeyPair(): Promise<CryptoKeyPair> {
    if (!this.mockKeyPair) {
      this.mockKeyPair = await crypto.subtle.generateKey(
        { name: 'ECDH', namedCurve: 'P-256' },
        true,
        ['deriveBits'],
      );
    }
    return this.mockKeyPair;
  }

  private ctapResp(status: number, map?: Map<number, unknown>): Uint8Array {
    if (!map) return new Uint8Array([status]);
    const body = encode(map);
    const out = new Uint8Array(1 + body.length);
    out[0] = status;
    out.set(body, 1);
    return out;
  }

  async transmitCtapMgmt(cmdAndCbor: Uint8Array, operationLabel?: string): Promise<Uint8Array> {
    this.ensureUnlocked();
    const cmd = cmdAndCbor[0];
    const params =
      cmdAndCbor.length > 1
        ? (decode(cmdAndCbor.slice(1)) as Map<number, unknown>)
        : new Map<number, unknown>();

    // GetInfo (0x04)
    if (cmd === 0x04) {
      const info = new Map<number, unknown>([
        [1, ['U2F_V2', 'FIDO_2_0', 'FIDO_2_1_PRE', 'FIDO_2_1']],
        [3, new Uint8Array(16).fill(0x42)],
        [
          4,
          new Map<string, boolean>([
            ['rk', true],
            ['up', true],
            ['clientPin', this.pin !== null],
            ['credMgmt', true],
            ['credentialMgmtPreview', true],
          ]),
        ],
        [6, [2, 1]],
      ]);
      return this.ctapResp(0x00, info);
    }

    // Reset (0x07)
    if (cmd === 0x07) {
      if (this.resetWindowExpired) {
        return this.ctapResp(0x30); // CTAP2_ERR_NOT_ALLOWED
      }
      await this.simulateTouch(
        operationLabel ?? 'Press and hold VeriKey button to confirm FIDO2 Factory Reset',
      );
      this.pin = null;
      this.pinRetries = 8;
      this.credentials = [];
      return this.ctapResp(0x00);
    }

    // ClientPIN (0x06)
    if (cmd === 0x06) {
      const sub = params.get(2) as number;
      // getPinRetries
      if (sub === 0x01) {
        return this.ctapResp(0x00, new Map<number, unknown>([[3, this.pinRetries]]));
      }
      // getKeyAgreement
      if (sub === 0x02) {
        const kp = await this.ensureMockKeyPair();
        const raw = new Uint8Array(await crypto.subtle.exportKey('raw', kp.publicKey));
        const cose = new Map<number, unknown>([
          [1, 2],
          [3, -25],
          [-1, 1],
          [-2, raw.slice(1, 33)],
          [-3, raw.slice(33, 65)],
        ]);
        return this.ctapResp(0x00, new Map<number, unknown>([[1, cose]]));
      }
      // setPin (0x03)
      if (sub === 0x03) {
        this.pin = 'updated';
        this.pinRetries = 8;
        return this.ctapResp(0x00);
      }
      // changePin (0x04)
      if (sub === 0x04) {
        this.pin = 'updated';
        this.pinRetries = 8;
        return this.ctapResp(0x00);
      }
      // getPinToken (0x05) or getPinUvAuthTokenUsingPinWithPermissions (0x09)
      if (sub === 0x05 || sub === 0x09) {
        if (this.pin === null) return this.ctapResp(0x35);
        if (this.pinRetries <= 0) return this.ctapResp(0x32);
        // Encrypt a 32-byte dummy pinToken using simple placeholder or return valid 32 bytes
        // Note: in mock mode, we also verify pinHashEnc if real crypto was used; accept any non-empty encrypted hash
        const token = new Uint8Array(32).fill(0x5a);
        const enc = new Uint8Array(48); // IV(16) + 32B for v2
        enc.set(token, 16);
        return this.ctapResp(0x00, new Map<number, unknown>([[2, enc]]));
      }
    }

    // CredentialManagement (0x0A or 0x41)
    if (cmd === 0x0a || cmd === 0x41) {
      const sub = params.get(1) as number;
      // getCredsMetadata (0x01)
      if (sub === 0x01) {
        return this.ctapResp(
          0x00,
          new Map<number, unknown>([
            [1, this.credentials.length],
            [2, Math.max(0, 64 - this.credentials.length)],
          ]),
        );
      }
      // enumerateRPsBegin (0x02)
      if (sub === 0x02) {
        this.lastRpList = [...new Set(this.credentials.map((c) => c.rpId))];
        if (this.lastRpList.length === 0) return this.ctapResp(0x2e);
        const rpId = this.lastRpList[0];
        const rpHash = new Uint8Array(await crypto.subtle.digest('SHA-256', new TextEncoder().encode(rpId)));
        return this.ctapResp(
          0x00,
          new Map<number, unknown>([
            [3, new Map<string, string>([['id', rpId], ['name', rpId]])],
            [4, rpHash],
            [5, this.lastRpList.length],
          ]),
        );
      }
      // enumerateRPsGetNextRP (0x03)
      if (sub === 0x03) {
        this.lastRpList.shift();
        if (this.lastRpList.length === 0) return this.ctapResp(0x2e);
        const rpId = this.lastRpList[0];
        const rpHash = new Uint8Array(await crypto.subtle.digest('SHA-256', new TextEncoder().encode(rpId)));
        return this.ctapResp(
          0x00,
          new Map<number, unknown>([
            [3, new Map<string, string>([['id', rpId], ['name', rpId]])],
            [4, rpHash],
          ]),
        );
      }
      // enumerateCredentialsBegin (0x04)
      if (sub === 0x04) {
        const subParams = params.get(2) as Map<number, unknown> | undefined;
        const targetHash = subParams?.get(1) as Uint8Array | undefined;
        this.lastCredList = [];
        for (const c of this.credentials) {
          const h = new Uint8Array(await crypto.subtle.digest('SHA-256', new TextEncoder().encode(c.rpId)));
          if (!targetHash || h.every((b, idx) => b === targetHash[idx])) {
            this.lastCredList.push(c);
          }
        }
        if (this.lastCredList.length === 0) return this.ctapResp(0x2e);
        return this.encodeMockCred(this.lastCredList[0], this.lastCredList.length);
      }
      // enumerateCredentialsGetNextCredential (0x05)
      if (sub === 0x05) {
        this.lastCredList.shift();
        if (this.lastCredList.length === 0) return this.ctapResp(0x2e);
        return this.encodeMockCred(this.lastCredList[0]);
      }
      // deleteCredential (0x06)
      if (sub === 0x06) {
        const subParams = params.get(2) as Map<number, unknown> | undefined;
        const desc = subParams?.get(2) as Map<string, unknown> | Record<string, unknown> | undefined;
        const id = (desc instanceof Map ? desc.get('id') : desc?.id) as Uint8Array | undefined;
        if (id) {
          this.credentials = this.credentials.filter(
            (c) => c.credentialId.length !== id.length || c.credentialId.some((b, i) => b !== id[i]),
          );
        }
        return this.ctapResp(0x00);
      }
    }

    return this.ctapResp(0x27); // CTAP2_ERR_OPERATION_DENIED
  }

  private encodeMockCred(cred: MockCredential, total?: number): Uint8Array {
    const map = new Map<number, unknown>([
      [
        6,
        new Map<string, unknown>([
          ['id', cred.userId],
          ['name', cred.userName],
          ['displayName', cred.userDisplayName],
        ]),
      ],
      [
        7,
        new Map<string, unknown>([
          ['type', 'public-key'],
          ['id', cred.credentialId],
        ]),
      ],
    ]);
    if (total !== undefined) map.set(9, total);
    return this.ctapResp(0x00, map);
  }

  async otaInfo(): Promise<OtaInfo> {
    return {
      runningSlot: this.runningSlot,
      version: this.firmwareVersion,
      maxChunk: OTA_MAX_CHUNK_BYTES,
      partSize: 0x200000,
      sigRequired: true,
    };
  }

  async otaBegin(totalSize: number, _sha256: Uint8Array, _ed25519Sig: Uint8Array): Promise<void> {
    await this.simulateTouch('Touch VeriKey button to authorize firmware update');
    this.otaInProgress = true;
    this.otaExpectedSize = totalSize;
    this.otaBytesReceived = 0;
    this.otaLastChunkIdx = 0;
    this.otaChunksReceived = [];
  }

  async otaData(chunkIdx: number, chunk: Uint8Array): Promise<void> {
    if (!this.otaInProgress) {
      throw new VeriKeyError('OTA_STATE', 'OTA has not been started.');
    }
    if (chunk.byteLength > OTA_MAX_CHUNK_BYTES) {
      throw new VeriKeyError('INVALID_PARAM', 'Chunk exceeds 2048 bytes.');
    }
    this.otaChunksReceived.push(chunkIdx);
    this.otaLastChunkIdx = chunkIdx;
    this.otaBytesReceived += chunk.byteLength;
  }

  async otaStat(): Promise<OtaStatus> {
    return {
      state: this.otaInProgress ? 1 : 0,
      errCode: 0,
      lastChunkIdx: this.otaLastChunkIdx,
    };
  }

  async otaCommit(): Promise<void> {
    if (!this.otaInProgress || this.otaBytesReceived < this.otaExpectedSize) {
      throw new VeriKeyError('OTA_INCOMPLETE', 'Incomplete OTA payload.');
    }
    this.otaInProgress = false;
    this.runningSlot = this.runningSlot === 0 ? 1 : 0;
    this.firmwareVersion = 'v1.3.0';
  }

  async otaAbort(): Promise<void> {
    this.otaAbortCalls += 1;
    this.otaInProgress = false;
    this.otaBytesReceived = 0;
    this.emitStatus(WEBUSB_STAT.IDLE);
  }
}
