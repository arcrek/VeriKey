import { describe, expect, it } from 'vitest';
import {
  buildCustomAppSegments,
  buildDiscreteRecoverySegments,
  buildMergedWipeSegment,
  DISCRETE_RECOVERY_OFFSETS,
} from '../flasher/webserial-flasher';
import { mapErrorToRecovery } from '../usb/error-messages';
import { MockTransport } from '../usb/mock-transport';
import { ESP_APP_DESC_MAGIC, performOtaUpdate, validateAppImage } from './ota-client';

function makeValidAppImage(size = 5000, version = 'v1.3.0'): Uint8Array {
  const buf = new Uint8Array(size);
  new DataView(buf.buffer).setUint32(0x20, ESP_APP_DESC_MAGIC, true);
  buf.set(new TextEncoder().encode(version), 0x30);
  return buf;
}

describe('OTA Client, WebSerial Flasher & Error Recovery Matrix', () => {
  it('validates esp_app_desc_t magic 0xABCD5432 at offset 0x20', () => {
    const valid = makeValidAppImage(256, 'v2.0.1');
    const res = validateAppImage(valid);
    expect(res.valid).toBe(true);
    expect(res.version).toBe('v2.0.1');

    const invalid = new Uint8Array(256);
    const badRes = validateAppImage(invalid);
    expect(badRes.valid).toBe(false);
  });

  it('chunks WebUSB OTA <= 2048 B with monotonic chunk_idx and aborts cleanly on AbortSignal', async () => {
    const transport = new MockTransport({ startUnlocked: true, touchDelayMs: 5 });
    await transport.connect();

    const app = makeValidAppImage(5000);
    const sig = new Uint8Array(64).fill(0xab);
    await performOtaUpdate(transport, app, sig);
    expect(transport.otaChunksReceived).toEqual([0, 1, 2]);
    expect((await transport.otaInfo()).runningSlot).toBe(1);

    // Abort mid-flight
    const controller = new AbortController();
    const bigApp = makeValidAppImage(6144);
    await expect(
      performOtaUpdate(transport, bigApp, sig, {
        signal: controller.signal,
        onProgress: (p) => {
          if (p.chunkIdx === 1) controller.abort();
        },
      }),
    ).rejects.toThrow(/aborted/i);
    expect(transport.otaAbortCalls).toBeGreaterThanOrEqual(1);
  });

  it('builds NVS-preserving discrete recovery segments (0x0, 0x10000, 0x18000, 0x20000)', () => {
    const app = makeValidAppImage(256);
    const segs = buildDiscreteRecoverySegments({
      bootloader: new Uint8Array(32),
      partitionTable: new Uint8Array(32),
      app,
    });
    expect(segs.map((s) => s.address)).toEqual([
      DISCRETE_RECOVERY_OFFSETS.bootloader,
      DISCRETE_RECOVERY_OFFSETS.partitionTable,
      DISCRETE_RECOVERY_OFFSETS.otaDataInitial,
      DISCRETE_RECOVERY_OFFSETS.app,
    ]);
    expect(segs.map((s) => s.address)).toEqual([0x0, 0x10000, 0x18000, 0x20000]);

    const customSegs = buildCustomAppSegments(app);
    expect(customSegs.map((s) => s.address)).toEqual([0x18000, 0x20000]);

    expect(() => buildMergedWipeSegment(new Uint8Array(64), 'nope')).toThrow(/WIPE/);
    const wiped = buildMergedWipeSegment(new Uint8Array(64), 'WIPE');
    expect(wiped[0].address).toBe(0x0);
  });

  it('maps all required protocol & USB error codes to plain-English recovery guidance', () => {
    const codes = [
      'CTAP2_ERR_PIN_INVALID',
      'CTAP2_ERR_PIN_BLOCKED',
      'CTAP2_ERR_NOT_ALLOWED',
      '0x6982',
      'SESSION_LOCKED',
      'BUSY',
      'AUTH_REQUIRED',
      'NotFoundError',
    ];
    for (const code of codes) {
      const recovery = mapErrorToRecovery(code);
      expect(recovery.title.length).toBeGreaterThan(3);
      expect(recovery.message.length).toBeGreaterThan(10);
      expect(recovery.title).not.toBe('Hardware Communication Error');
    }
  });
});
