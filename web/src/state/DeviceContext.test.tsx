import React from 'react';
import { act, render, waitFor } from '@testing-library/react';
import { afterEach, describe, expect, it } from 'vitest';
import { VeriKeyError } from '../usb/error-messages';
import { MockTransport } from '../usb/mock-transport';
import { WEBUSB_STAT } from '../usb/transport';
import { DeviceProvider, useDevice, type DeviceContextValue } from './DeviceContext';

function mountWithHarness(transport: MockTransport) {
  let latest!: DeviceContextValue;
  const Harness: React.FC = () => {
    latest = useDevice();
    return null;
  };
  const utils = render(
    <DeviceProvider initialTransport={transport}>
      <Harness />
    </DeviceProvider>,
  );
  return {
    getCtx: () => latest,
    ...utils,
  };
}

describe('DeviceContext secret zeroization & recovery routing', () => {
  afterEach(() => {
    window.location.hash = '';
  });
  it('zeroizes pinToken on replacement, local lock, disconnect, and unmount', async () => {
    const transport = new MockTransport({ startUnlocked: true, touchDelayMs: 5 });
    await transport.connect();
    const { getCtx, unmount } = mountWithHarness(transport);

    await waitFor(() => expect(getCtx().sessionUnlocked).toBe(true));

    // 1. Replacing pinToken zeroizes the previous buffer
    const tokenA = new Uint8Array(32).fill(0xaa);
    const tokenB = new Uint8Array(32).fill(0xbb);
    act(() => getCtx().setPinToken(tokenA, 2));
    act(() => getCtx().setPinToken(tokenB, 2));
    expect(tokenA.every((b) => b === 0)).toBe(true);
    expect(tokenB.every((b) => b === 0xbb)).toBe(true);

    // 2. lockSessionLocal zeroizes active pinToken and clears oathUnlocked
    act(() => getCtx().setOathUnlocked(true));
    act(() => getCtx().lockSessionLocal('Manual lock'));
    expect(tokenB.every((b) => b === 0)).toBe(true);
    expect(getCtx().pinToken).toBeNull();
    expect(getCtx().oathUnlocked).toBe(false);
    expect(getCtx().sessionUnlocked).toBe(false);

    // 3. disconnectDevice zeroizes active pinToken
    const tokenC = new Uint8Array(32).fill(0xcc);
    act(() => getCtx().setPinToken(tokenC, 2));
    await act(async () => {
      await getCtx().disconnectDevice();
    });
    expect(tokenC.every((b) => b === 0)).toBe(true);
    expect(getCtx().connected).toBe(false);

    // 4. Unmounting DeviceProvider zeroizes active pinToken
    const tokenD = new Uint8Array(32).fill(0xdd);
    act(() => getCtx().setPinToken(tokenD, 2));
    unmount();
    expect(tokenD.every((b) => b === 0)).toBe(true);
  });

  it('zeroizes pinToken when transport emits SESSION_LOCKED status', async () => {
    const transport = new MockTransport({ startUnlocked: true, touchDelayMs: 5 });
    await transport.connect();
    const { getCtx } = mountWithHarness(transport);

    await waitFor(() => expect(getCtx().sessionUnlocked).toBe(true));

    const token = new Uint8Array(32).fill(0xef);
    act(() => getCtx().setPinToken(token, 2));

    // Simulate device locking management session via transport status event
    await act(async () => {
      (transport as unknown as { emitStatus: (s: number) => void }).emitStatus(
        WEBUSB_STAT.SESSION_LOCKED,
      );
    });

    expect(token.every((b) => b === 0)).toBe(true);
    expect(getCtx().pinToken).toBeNull();
    expect(getCtx().sessionUnlocked).toBe(false);
  });

  it('wires reportError snackbar actions to troubleshooting, firmware destination, and session unlock', async () => {
    const transport = new MockTransport({ startUnlocked: false, touchDelayMs: 5 });
    await transport.connect();
    const { getCtx } = mountWithHarness(transport);

    // BUSY -> opens troubleshooting drawer
    act(() => {
      getCtx().reportError(new VeriKeyError('BUSY', 'Device busy'));
    });
    expect(getCtx().snackbar.open).toBe(true);
    expect(getCtx().snackbar.action?.label).toBe('Open Troubleshooting');
    act(() => {
      getCtx().snackbar.action?.onAction();
    });
    expect(getCtx().troubleshootingOpen).toBe(true);

    // WEBUSB_INTERFACE_MISSING -> navigates to firmware destination
    act(() => {
      getCtx().reportError(new VeriKeyError('WEBUSB_INTERFACE_MISSING', 'Missing IF2'));
    });
    expect(getCtx().snackbar.action?.label).toBe('Open Firmware');
    act(() => {
      getCtx().snackbar.action?.onAction();
    });
    expect(getCtx().activeDestination).toBe('firmware');

    // SESSION_LOCKED -> triggers unlockSession
    act(() => {
      getCtx().reportError(new VeriKeyError('SESSION_LOCKED', 'Locked'));
    });
    expect(getCtx().snackbar.action?.label).toBe('Unlock Session');
    act(() => {
      getCtx().snackbar.action?.onAction();
    });
    await waitFor(() => expect(getCtx().sessionUnlocked).toBe(true));
  });
});
