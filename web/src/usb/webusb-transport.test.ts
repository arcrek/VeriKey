import { afterEach, describe, expect, it, vi } from 'vitest';
import { mapErrorToRecovery, VeriKeyError } from './error-messages';
import { VERIKEY_PID, VERIKEY_VID, WEBUSB_INTERFACE } from './transport';
import { WebUsbTransport } from './webusb-transport';

interface FakeUsbDeviceOptions {
  vendorId?: number;
  productId?: number;
  interfaces?: number[];
  hasConfiguration?: boolean;
  openImpl?: () => Promise<void>;
  selectConfigurationImpl?: (value: number) => Promise<void>;
  claimInterfaceImpl?: (itf: number) => Promise<void>;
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
