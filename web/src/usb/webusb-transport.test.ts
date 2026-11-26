import { afterEach, describe, expect, it, vi } from 'vitest';
import { mapErrorToRecovery, VeriKeyError } from './error-messages';
import {
  OTA_MAX_CHUNK_BYTES,
  VERIKEY_PID,
  VERIKEY_VID,
  WEBUSB_INTERFACE,
  WEBUSB_REQ,
  WEBUSB_STAT,
} from './transport';
import { WebUsbTransport } from './webusb-transport';

interface FakeUsbDeviceOptions {
  vendorId?: number;
  productId?: number;
  interfaces?: number[];
  hasConfiguration?: boolean;
  openImpl?: () => Promise<void>;
  selectConfigurationImpl?: (value: number) => Promise<void>;
  claimInterfaceImpl?: (itf: number) => Promise<void>;
  controlTransferOutImpl?: (
    setup: USBControlTransferParameters,
    data?: BufferSource,
  ) => Promise<USBOutTransferResult>;
  controlTransferInImpl?: (
    setup: USBControlTransferParameters,
    length: number,
  ) => Promise<USBInTransferResult>;
}

function makeFakeUsbDevice(opts: FakeUsbDeviceOptions = {}) {
  let opened = false;
  const interfaces = (opts.interfaces ?? [0, 1, WEBUSB_INTERFACE]).map((interfaceNumber) => ({
    interfaceNumber,
  }));
  const device = {
    vendorId: opts.vendorId ?? VERIKEY_VID,
    productId: opts.productId ?? VERIKEY_PID,
    productName: 'VeriKey Security Key',
    get opened() {
      return opened;
    },
    configuration:
      opts.hasConfiguration === false
        ? null
        : {
            configurationValue: 1,
            interfaces,
          },
    open: vi.fn(async () => {
      if (opts.openImpl) {
        await opts.openImpl();
      }
      opened = true;
    }),
    close: vi.fn(async () => {
      opened = false;
    }),
    selectConfiguration: vi.fn(async (value: number) => {
      if (opts.selectConfigurationImpl) {
        await opts.selectConfigurationImpl(value);
      }
      device.configuration = { configurationValue: value, interfaces };
    }),
    claimInterface: vi.fn(async (itf: number) => {
      if (opts.claimInterfaceImpl) {
        await opts.claimInterfaceImpl(itf);
      }
    }),
    releaseInterface: vi.fn(async () => {}),
    controlTransferOut: vi.fn(
      async (setup: USBControlTransferParameters, data?: BufferSource): Promise<USBOutTransferResult> => {
        if (opts.controlTransferOutImpl) {
          return opts.controlTransferOutImpl(setup, data);
        }
        return { bytesWritten: data ? data.byteLength : 0, status: 'ok' };
      },
    ),
    controlTransferIn: vi.fn(
      async (setup: USBControlTransferParameters, length: number): Promise<USBInTransferResult> => {
        if (opts.controlTransferInImpl) {
          return opts.controlTransferInImpl(setup, length);
        }
        return {
          status: 'ok',
          data: new DataView(new Uint8Array([WEBUSB_STAT.IDLE]).buffer),
        };
      },
    ),
  };
  return device;
}

function stubNavigatorUsb(usb: Record<string, unknown> | undefined) {
  Object.defineProperty(navigator, 'usb', {
    configurable: true,
    value: usb,
  });
}

describe('WebUsbTransport.connect() paired-device reuse & NotFoundError classification', () => {
  afterEach(() => {
    stubNavigatorUsb(undefined);
    vi.restoreAllMocks();
  });

  it('reuses a single already-paired VeriKey from getDevices() without opening the USB picker', async () => {
    const dev = makeFakeUsbDevice();
    const requestDevice = vi.fn();
    stubNavigatorUsb({
      getDevices: vi.fn(async () => [dev]),
      requestDevice,
      addEventListener: vi.fn(),
      removeEventListener: vi.fn(),
    });

    const transport = new WebUsbTransport();
    await transport.connect();

    expect(requestDevice).not.toHaveBeenCalled();
    expect(dev.open).toHaveBeenCalledTimes(1);
    expect(dev.claimInterface).toHaveBeenCalledWith(WEBUSB_INTERFACE);
    expect(transport.isConnected()).toBe(true);
  });

  it('falls back to requestDevice() when no paired VeriKey is present and maps picker cancel to No Device Selected', async () => {
    const requestDevice = vi.fn(async () => {
      throw new DOMException('No device selected.', 'NotFoundError');
    });
    stubNavigatorUsb({
      getDevices: vi.fn(async () => []),
      requestDevice,
      addEventListener: vi.fn(),
      removeEventListener: vi.fn(),
    });

    const transport = new WebUsbTransport();
    let caught: unknown;
    try {
      await transport.connect();
    } catch (err) {
      caught = err;
    }

    expect(requestDevice).toHaveBeenCalledTimes(1);
    expect(caught).toBeInstanceOf(VeriKeyError);
    expect((caught as VeriKeyError).code).toBe('DEVICE_NOT_SELECTED');

    const recovery = mapErrorToRecovery(caught);
    expect(recovery.title).toBe('No Device Selected');
  });

  it('reports WEBUSB_INTERFACE_MISSING and closes device when Interface 2 is absent from configuration', async () => {
    // Simulates Phase 1 firmware (CTAPHID 0 + CCID 1, no WebUSB Interface 2)
    const dev = makeFakeUsbDevice({ interfaces: [0, 1] });
    stubNavigatorUsb({
      getDevices: vi.fn(async () => [dev]),
      requestDevice: vi.fn(),
      addEventListener: vi.fn(),
      removeEventListener: vi.fn(),
    });

    const transport = new WebUsbTransport();
    let caught: unknown;
    try {
      await transport.connect();
    } catch (err) {
      caught = err;
    }

    expect(caught).toBeInstanceOf(VeriKeyError);
    expect((caught as VeriKeyError).code).toBe('WEBUSB_INTERFACE_MISSING');
    expect(dev.close).toHaveBeenCalledTimes(1);

    const recovery = mapErrorToRecovery(caught);
    expect(recovery.title).toBe('WebUSB Interface Not Found');
    expect(recovery.actionType).toBe('firmware');
  });

  it('maps claimInterface(2) NotFoundError to WEBUSB_INTERFACE_MISSING rather than No Device Selected', async () => {
    const dev = makeFakeUsbDevice({
      claimInterfaceImpl: async () => {
        throw new DOMException(
          'The interface number provided is not supported by the device in its current configuration.',
          'NotFoundError',
        );
      },
    });
    stubNavigatorUsb({
      getDevices: vi.fn(async () => []),
      requestDevice: vi.fn(async () => dev),
      addEventListener: vi.fn(),
      removeEventListener: vi.fn(),
    });

    const transport = new WebUsbTransport();
    let caught: unknown;
    try {
      await transport.connect();
    } catch (err) {
      caught = err;
    }

    expect(caught).toBeInstanceOf(VeriKeyError);
    expect((caught as VeriKeyError).code).toBe('WEBUSB_INTERFACE_MISSING');
    expect(dev.close).toHaveBeenCalledTimes(1);

    const recovery = mapErrorToRecovery(caught);
    expect(recovery.title).toBe('WebUSB Interface Not Found');
    expect(recovery.title).not.toBe('No Device Selected');
  });

  it('maps open() and selectConfiguration(1) NotFoundError distinctly instead of No Device Selected', async () => {
    const disconnectedDev = makeFakeUsbDevice({
      openImpl: async () => {
        throw new DOMException('Device disconnected.', 'NotFoundError');
      },
    });
    stubNavigatorUsb({
      getDevices: vi.fn(async () => [disconnectedDev]),
      requestDevice: vi.fn(),
      addEventListener: vi.fn(),
      removeEventListener: vi.fn(),
    });

    const transport = new WebUsbTransport();
    await expect(transport.connect()).rejects.toMatchObject({ code: 'DEVICE_DISCONNECTED' });

    const noConfigDev = makeFakeUsbDevice({
      hasConfiguration: false,
      selectConfigurationImpl: async () => {
        throw new DOMException('Configuration not found.', 'NotFoundError');
      },
    });
    stubNavigatorUsb({
      getDevices: vi.fn(async () => [noConfigDev]),
      requestDevice: vi.fn(),
      addEventListener: vi.fn(),
      removeEventListener: vi.fn(),
    });

    await expect(transport.connect()).rejects.toMatchObject({ code: 'USB_CONFIG_MISSING' });
    expect(noConfigDev.close).toHaveBeenCalledTimes(1);
  });
});

describe('WebUsbTransport EP0 mutex, polling, cancel, and OTA framing', () => {
  afterEach(() => {
    stubNavigatorUsb(undefined);
    vi.restoreAllMocks();
  });

  it('serializes concurrent APDU calls behind AsyncMutex without interleaving EP0 transfers', async () => {
    const events: string[] = [];
    let activeTag = '';
    const dev = makeFakeUsbDevice({
      controlTransferOutImpl: async (setup, data) => {
        if (setup.request === WEBUSB_REQ.APDU_CMD && data) {
          const bytes = new Uint8Array(data as ArrayBuffer);
          activeTag = `cmd-${bytes[0]}`;
          events.push(`out:${activeTag}`);
        }
        return { bytesWritten: data ? data.byteLength : 0, status: 'ok' };
      },
      controlTransferInImpl: async (setup) => {
        if (setup.request === WEBUSB_REQ.STAT) {
          await new Promise((r) => setTimeout(r, 10));
          return { status: 'ok', data: new DataView(new Uint8Array([WEBUSB_STAT.IDLE]).buffer) };
        }
        events.push(`in:${activeTag}`);
        return { status: 'ok', data: new DataView(new Uint8Array([0x90, 0x00]).buffer) };
      },
    });
    stubNavigatorUsb({
      getDevices: vi.fn(async () => [dev]),
      requestDevice: vi.fn(),
      addEventListener: vi.fn(),
      removeEventListener: vi.fn(),
    });

    const transport = new WebUsbTransport();
    await transport.connect();

    await Promise.all([
      transport.transmitApdu(new Uint8Array([1, 0xa4, 0x04, 0x00])),
      transport.transmitApdu(new Uint8Array([2, 0xa4, 0x04, 0x00])),
    ]);

    expect(events).toEqual(['out:cmd-1', 'in:cmd-1', 'out:cmd-2', 'in:cmd-2']);
  });

  it('allows cancelPending() to bypass the mutex while unlockSession() is waiting on UP_NEEDED', async () => {
    let statValue: number = WEBUSB_STAT.UP_NEEDED;
    const seenRequests: number[] = [];
    const observedStatuses: number[] = [];

    const dev = makeFakeUsbDevice({
      controlTransferOutImpl: async (setup) => {
        seenRequests.push(setup.request);
        if (setup.request === WEBUSB_REQ.CANCEL) {
          statValue = WEBUSB_STAT.SESSION_LOCKED;
        }
        return { bytesWritten: 0, status: 'ok' };
      },
      controlTransferInImpl: async (setup) => {
        if (setup.request === WEBUSB_REQ.STAT) {
          return { status: 'ok', data: new DataView(new Uint8Array([statValue]).buffer) };
        }
        return { status: 'ok', data: new DataView(new Uint8Array(0).buffer) };
      },
    });
    stubNavigatorUsb({
      getDevices: vi.fn(async () => [dev]),
      requestDevice: vi.fn(),
      addEventListener: vi.fn(),
      removeEventListener: vi.fn(),
    });

    const transport = new WebUsbTransport();
    await transport.connect();
    transport.onStatusChange(({ stat }) => observedStatuses.push(stat));

    const unlockResult = transport.unlockSession().catch((err) => err);
    // Wait until UP_NEEDED has been observed, then fire cancelPending()
    await vi.waitFor(() => expect(observedStatuses).toContain(WEBUSB_STAT.UP_NEEDED), {
      interval: 5,
    });
    await transport.cancelPending();

    expect(await unlockResult).toMatchObject({ code: 'SESSION_LOCKED' });
    expect(seenRequests).toContain(WEBUSB_REQ.SESSION_UNLOCK);
    expect(seenRequests).toContain(WEBUSB_REQ.CANCEL);
  });

  it('maps USB stall to BUSY and STAT=ERROR to DEVICE_ERROR', async () => {
    let mode: 'stall' | 'error' = 'stall';
    const dev = makeFakeUsbDevice({
      controlTransferOutImpl: async () =>
        mode === 'stall'
          ? { bytesWritten: 0, status: 'stall' }
          : { bytesWritten: 0, status: 'ok' },
      controlTransferInImpl: async () => ({
        status: 'ok',
        data: new DataView(new Uint8Array([WEBUSB_STAT.ERROR]).buffer),
      }),
    });
    stubNavigatorUsb({
      getDevices: vi.fn(async () => [dev]),
      requestDevice: vi.fn(),
      addEventListener: vi.fn(),
      removeEventListener: vi.fn(),
    });

    const transport = new WebUsbTransport();
    await transport.connect();

    await expect(transport.transmitApdu(new Uint8Array([0, 0xa4, 0, 0]))).rejects.toMatchObject({
      code: 'BUSY',
    });

    mode = 'error';
    await expect(transport.transmitApdu(new Uint8Array([0, 0xa4, 0, 0]))).rejects.toMatchObject({
      code: 'DEVICE_ERROR',
    });
  });

  it('parses otaInfo() with maxChunk clamped <= 2048, validates otaBegin/otaData bounds, and cleans up on disconnect', async () => {
    let beginPayload: Uint8Array | null = null;
    const otaInfoBuf = new Uint8Array(40);
    const dv = new DataView(otaInfoBuf.buffer);
    otaInfoBuf[0] = 1; // runningSlot = 1
    otaInfoBuf[1] = 1; // sigRequired = true
    dv.setUint16(2, 4096, true); // > 2048 -> must clamp to OTA_MAX_CHUNK_BYTES (2048)
    dv.setUint32(4, 0x200000, true); // partSize = 2 MiB
    otaInfoBuf.set(new TextEncoder().encode('v2.1.0\0ignored'), 8);

    const dev = makeFakeUsbDevice({
      controlTransferOutImpl: async (setup, data) => {
        if (setup.request === WEBUSB_REQ.OTA_BEGIN && data) {
          beginPayload = new Uint8Array(data as ArrayBuffer);
        }
        return { bytesWritten: data ? data.byteLength : 0, status: 'ok' };
      },
      controlTransferInImpl: async (setup) => {
        if (setup.request === WEBUSB_REQ.OTA_INFO) {
          return { status: 'ok', data: new DataView(otaInfoBuf.buffer) };
        }
        return { status: 'ok', data: new DataView(new Uint8Array([WEBUSB_STAT.IDLE]).buffer) };
      },
    });
    const removeEventListener = vi.fn();
    stubNavigatorUsb({
      getDevices: vi.fn(async () => [dev]),
      requestDevice: vi.fn(),
      addEventListener: vi.fn(),
      removeEventListener,
    });

    const transport = new WebUsbTransport();
    await transport.connect();

    const info = await transport.otaInfo();
    expect(info).toEqual({
      runningSlot: 1,
      sigRequired: true,
      maxChunk: OTA_MAX_CHUNK_BYTES,
      partSize: 0x200000,
      version: 'v2.1.0',
    });

    // Reject bad digest / signature lengths before touching USB
    await expect(
      transport.otaBegin(1024, new Uint8Array(16), new Uint8Array(64)),
    ).rejects.toMatchObject({ code: 'INVALID_PARAM' });
    await expect(
      transport.otaBegin(1024, new Uint8Array(32), new Uint8Array(32)),
    ).rejects.toMatchObject({ code: 'INVALID_PARAM' });

    // Valid otaBegin packs 100-byte payload: [size_le32 | sha256(32) | sig(64)]
    const digest = new Uint8Array(32).fill(0x11);
    const sig = new Uint8Array(64).fill(0x22);
    await transport.otaBegin(0x123456, digest, sig);
    expect(beginPayload).not.toBeNull();
    expect(beginPayload!.byteLength).toBe(100);
    expect(new DataView(beginPayload!.buffer).getUint32(0, true)).toBe(0x123456);
    expect(beginPayload!.slice(4, 36)).toEqual(digest);
    expect(beginPayload!.slice(36, 100)).toEqual(sig);

    // Reject oversized OTA chunk > 2048 B
    await expect(
      transport.otaData(0, new Uint8Array(OTA_MAX_CHUNK_BYTES + 1)),
    ).rejects.toMatchObject({ code: 'INVALID_PARAM' });

    // Disconnect releases interface 2, closes device, and fires disconnect listeners
    const onDisc = vi.fn();
    transport.onDisconnect(onDisc);
    await transport.disconnect();
    expect(dev.releaseInterface).toHaveBeenCalledWith(WEBUSB_INTERFACE);
    expect(dev.close).toHaveBeenCalledTimes(1);
    expect(removeEventListener).toHaveBeenCalledWith('disconnect', expect.any(Function));
    expect(onDisc).toHaveBeenCalledTimes(1);
    expect(transport.isConnected()).toBe(false);
  });
});
