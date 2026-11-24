import { VeriKeyError } from './error-messages';
import {
  OTA_MAX_CHUNK_BYTES,
  VERIKEY_PID,
  VERIKEY_VID,
  WEBUSB_INTERFACE,
  WEBUSB_REQ,
  WEBUSB_STAT,
  type DisconnectListener,
  type OtaInfo,
  type OtaStatus,
  type StatusListener,
  type VeriKeyTransport,
  type WebUsbStatCode,
} from './transport';

const POLL_INTERVAL_MS = 60;
const MAX_CONTROL_RESPONSE = 4096;

class AsyncMutex {
  private tail: Promise<void> = Promise.resolve();

  async run<T>(fn: () => Promise<T>): Promise<T> {
    const prev = this.tail;
    let release!: () => void;
    this.tail = new Promise<void>((resolve) => {
      release = resolve;
    });
    await prev;
    try {
      return await fn();
    } finally {
      release();
    }
  }
}

function toArrayBuffer(bytes: Uint8Array): ArrayBuffer {
  const copy = new Uint8Array(bytes.byteLength);
  copy.set(bytes);
  return copy.buffer;
}

function isNotFoundError(err: unknown): boolean {
  return (err instanceof DOMException || err instanceof Error) && err.name === 'NotFoundError';
}

export class WebUsbTransport implements VeriKeyTransport {
  readonly isMock = false;
  private device: USBDevice | null = null;
  private connectPromise: Promise<void> | null = null;
  private readonly mutex = new AsyncMutex();
  private readonly statusListeners = new Set<StatusListener>();
  private readonly disconnectListeners = new Set<DisconnectListener>();
  private readonly handleUsbDisconnect = (ev: USBConnectionEvent) => {
    if (this.device && ev.device === this.device) {
      this.device = null;
      this.disconnectListeners.forEach((fn) => fn());
    }
  };

  get deviceLabel(): string {
    if (!this.device) return 'VeriKey';
    return this.device.productName || 'VeriKey ESP32-S3';
  }

  isConnected(): boolean {
    return this.device !== null && this.device.opened;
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
    this.statusListeners.forEach((fn) => fn({ stat, operation }));
  }

  private requireDevice(): USBDevice {
    if (!this.device || !this.device.opened) {
      throw new VeriKeyError('DISCONNECTED', 'VeriKey is not connected.');
    }
    return this.device;
  }

  async connect(): Promise<void> {
    if (this.connectPromise) {
      return this.connectPromise;
    }
    this.connectPromise = this.connectInternal().finally(() => {
      this.connectPromise = null;
    });
    return this.connectPromise;
  }

  private async connectInternal(): Promise<void> {
    if (typeof navigator === 'undefined' || !('usb' in navigator) || !navigator.usb) {
      throw new VeriKeyError('WEBUSB_UNSUPPORTED', 'WebUSB is not supported in this browser.');
    }

    let dev: USBDevice | null = null;
    if (typeof navigator.usb.getDevices === 'function') {
      const paired = (await navigator.usb.getDevices()).filter(
        (d) => d.vendorId === VERIKEY_VID && d.productId === VERIKEY_PID,
      );
      if (paired.length === 1) {
        dev = paired[0];
      }
    }

    if (!dev) {
      try {
        dev = await navigator.usb.requestDevice({
          filters: [{ vendorId: VERIKEY_VID, productId: VERIKEY_PID }],
        });
      } catch (err) {
        if (isNotFoundError(err)) {
          throw new VeriKeyError(
            'DEVICE_NOT_SELECTED',
            'No VeriKey device was selected in the browser USB picker.',
          );
        }
        throw err;
      }
    }

    const openedByUs = !dev.opened;
    try {
      if (!dev.opened) {
        try {
          await dev.open();
        } catch (err) {
          if (isNotFoundError(err)) {
            throw new VeriKeyError(
              'DEVICE_DISCONNECTED',
              'VeriKey was disconnected before the browser could open it.',
            );
          }
          throw err;
        }
      }

      if (dev.configuration === null) {
        try {
          await dev.selectConfiguration(1);
        } catch (err) {
          if (isNotFoundError(err)) {
            throw new VeriKeyError(
              'USB_CONFIG_MISSING',
              'VeriKey USB configuration 1 is not available.',
            );
          }
          throw err;
        }
      }

      const interfaces = dev.configuration?.interfaces;
      if (
        Array.isArray(interfaces) &&
        !interfaces.some((itf) => itf.interfaceNumber === WEBUSB_INTERFACE)
      ) {
        throw new VeriKeyError(
          'WEBUSB_INTERFACE_MISSING',
          `VeriKey does not expose WebUSB Interface ${WEBUSB_INTERFACE} in its active USB configuration.`,
        );
      }

      try {
        await dev.claimInterface(WEBUSB_INTERFACE);
      } catch (err) {
        if (isNotFoundError(err)) {
          throw new VeriKeyError(
            'WEBUSB_INTERFACE_MISSING',
            `VeriKey does not expose WebUSB Interface ${WEBUSB_INTERFACE} in its active USB configuration.`,
          );
        }
        throw err;
      }
    } catch (err) {
      if (openedByUs && dev.opened) {
        await dev.close().catch(() => {});
      }
      throw err;
    }

    this.device = dev;
    navigator.usb.removeEventListener('disconnect', this.handleUsbDisconnect);
    navigator.usb.addEventListener('disconnect', this.handleUsbDisconnect);
  }

  async disconnect(): Promise<void> {
    if (typeof navigator !== 'undefined' && 'usb' in navigator && navigator.usb) {
      navigator.usb.removeEventListener('disconnect', this.handleUsbDisconnect);
    }
    const dev = this.device;
    this.device = null;
    if (dev) {
      try {
        if (dev.opened) {
          await dev.releaseInterface(WEBUSB_INTERFACE).catch(() => {});
          await dev.close().catch(() => {});
        }
      } finally {
        this.disconnectListeners.forEach((fn) => fn());
      }
    }
  }

  private async controlOut(request: number, value = 0, data?: Uint8Array): Promise<void> {
    const dev = this.requireDevice();
    const res = await dev.controlTransferOut(
      {
        requestType: 'vendor',
        recipient: 'interface',
        request,
        value,
        index: WEBUSB_INTERFACE,
      },
      data ? toArrayBuffer(data) : undefined,
    );
    if (res.status === 'stall') {
      throw new VeriKeyError('BUSY', 'Device stalled control transfer (transport busy or locked).');
    }
    if (res.status !== 'ok') {
      throw new VeriKeyError('USB_TRANSFER_ERROR', `USB OUT transfer failed (${res.status}).`);
    }
  }

  private async controlIn(request: number, length: number, value = 0): Promise<Uint8Array> {
    const dev = this.requireDevice();
    const res = await dev.controlTransferIn(
      {
        requestType: 'vendor',
        recipient: 'interface',
        request,
        value,
        index: WEBUSB_INTERFACE,
      },
      length,
    );
    if (res.status === 'stall') {
      throw new VeriKeyError('BUSY', 'Device stalled control IN transfer.');
    }
    if (res.status !== 'ok' || !res.data) {
      throw new VeriKeyError('USB_TRANSFER_ERROR', `USB IN transfer failed (${res.status}).`);
    }
    return new Uint8Array(res.data.buffer, res.data.byteOffset, res.data.byteLength);
  }

  async getStatus(): Promise<WebUsbStatCode> {
    const data = await this.controlIn(WEBUSB_REQ.STAT, 1);
    return (data[0] ?? WEBUSB_STAT.ERROR) as WebUsbStatCode;
  }

  private async waitUntilIdle(operation?: string): Promise<void> {
    let lastStat: WebUsbStatCode | null = null;
    while (true) {
      const stat = await this.getStatus();
      if (stat !== lastStat) {
        this.emitStatus(stat, operation);
        lastStat = stat;
      }
      if (stat === WEBUSB_STAT.IDLE) {
        return;
      }
      if (stat === WEBUSB_STAT.SESSION_LOCKED) {
        throw new VeriKeyError('SESSION_LOCKED', 'WebUSB management session is locked.');
      }
      if (stat === WEBUSB_STAT.ERROR) {
        throw new VeriKeyError('DEVICE_ERROR', 'VeriKey reported an error executing the command.');
      }
      await new Promise((r) => setTimeout(r, POLL_INTERVAL_MS));
    }
  }

  async unlockSession(): Promise<void> {
    return this.mutex.run(async () => {
      await this.controlOut(WEBUSB_REQ.SESSION_UNLOCK, 0);
      await this.waitUntilIdle('Touch VeriKey button to unlock management session');
    });
  }

  /** Bypasses mutex intentionally so an active UP_NEEDED wait can be aborted immediately. */
  async cancelPending(): Promise<void> {
    if (!this.isConnected()) return;
    await this.controlOut(WEBUSB_REQ.CANCEL, 0);
    // Poll until device exits UP_NEEDED
    for (let i = 0; i < 30; i += 1) {
      const stat = await this.getStatus().catch(() => WEBUSB_STAT.IDLE);
      this.emitStatus(stat);
      if (stat === WEBUSB_STAT.IDLE || stat === WEBUSB_STAT.SESSION_LOCKED) {
        return;
      }
      await new Promise((r) => setTimeout(r, POLL_INTERVAL_MS));
    }
  }

  async transmitApdu(apdu: Uint8Array, operationLabel?: string): Promise<Uint8Array> {
    return this.mutex.run(async () => {
      await this.controlOut(WEBUSB_REQ.APDU_CMD, 0, apdu);
      await this.waitUntilIdle(operationLabel ?? 'Touch VeriKey button to confirm 2FA operation');
      return this.controlIn(WEBUSB_REQ.APDU_RESP, MAX_CONTROL_RESPONSE);
    });
  }

  async transmitCtapMgmt(cmdAndCbor: Uint8Array, operationLabel?: string): Promise<Uint8Array> {
    return this.mutex.run(async () => {
      await this.controlOut(WEBUSB_REQ.CTAP_MGMT_CMD, 0, cmdAndCbor);
      await this.waitUntilIdle(operationLabel ?? 'Touch VeriKey button to confirm FIDO2 operation');
      return this.controlIn(WEBUSB_REQ.CTAP_MGMT_RESP, MAX_CONTROL_RESPONSE);
    });
  }

  async otaInfo(): Promise<OtaInfo> {
    return this.mutex.run(async () => {
      const buf = await this.controlIn(WEBUSB_REQ.OTA_INFO, 64);
      const view = new DataView(buf.buffer, buf.byteOffset, buf.byteLength);
      const runningSlot = (buf[0] === 1 ? 1 : 0) as 0 | 1;
      const sigRequired = buf[1] !== 0;
      const maxChunk = Math.min(view.getUint16(2, true) || OTA_MAX_CHUNK_BYTES, OTA_MAX_CHUNK_BYTES);
      const partSize = view.getUint32(4, true) || 0x200000;
      const verBytes = buf.slice(8, Math.min(buf.length, 40));
      const nulIdx = verBytes.indexOf(0);
      const version = new TextDecoder().decode(nulIdx >= 0 ? verBytes.slice(0, nulIdx) : verBytes) || 'unknown';
      return { runningSlot, sigRequired, maxChunk, partSize, version };
    });
  }

  async otaBegin(totalSize: number, sha256: Uint8Array, ed25519Sig: Uint8Array): Promise<void> {
    if (sha256.length !== 32) {
      throw new VeriKeyError('INVALID_PARAM', 'OTA SHA-256 digest must be 32 bytes.');
    }
    if (ed25519Sig.length !== 64) {
      throw new VeriKeyError('INVALID_PARAM', 'OTA Ed25519 signature must be 64 bytes.');
    }
    return this.mutex.run(async () => {
      const payload = new Uint8Array(4 + 32 + 64);
      new DataView(payload.buffer).setUint32(0, totalSize, true);
      payload.set(sha256, 4);
      payload.set(ed25519Sig, 36);
      await this.controlOut(WEBUSB_REQ.OTA_BEGIN, 0, payload);
      await this.waitUntilIdle('Touch VeriKey button to authorize firmware update');
    });
  }

  async otaData(chunkIdx: number, chunk: Uint8Array): Promise<void> {
    if (chunk.byteLength > OTA_MAX_CHUNK_BYTES) {
      throw new VeriKeyError('INVALID_PARAM', `OTA chunk exceeds ${OTA_MAX_CHUNK_BYTES} bytes.`);
    }
    return this.mutex.run(async () => {
      await this.controlOut(WEBUSB_REQ.OTA_DATA, chunkIdx & 0xffff, chunk);
      await this.waitUntilIdle();
    });
  }

  async otaStat(): Promise<OtaStatus> {
    const buf = await this.controlIn(WEBUSB_REQ.OTA_STAT, 4);
    const view = new DataView(buf.buffer, buf.byteOffset, buf.byteLength);
    return {
      state: buf[0] ?? 0,
      errCode: buf[1] ?? 0,
      lastChunkIdx: buf.byteLength >= 4 ? view.getUint16(2, true) : 0,
    };
  }

  async otaCommit(): Promise<void> {
    return this.mutex.run(async () => {
      await this.controlOut(WEBUSB_REQ.OTA_COMMIT, 0);
      await this.waitUntilIdle();
    });
  }

  /** Bypasses mutex so an in-flight OTA can be aborted immediately. */
  async otaAbort(): Promise<void> {
    if (!this.isConnected()) return;
    await this.controlOut(WEBUSB_REQ.OTA_ABORT, 0);
    this.emitStatus(WEBUSB_STAT.IDLE);
  }
}
