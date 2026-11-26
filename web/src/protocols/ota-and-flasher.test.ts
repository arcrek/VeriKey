import { afterEach, describe, expect, it, vi } from 'vitest';
import {
  buildCustomAppSegments,
  buildDiscreteRecoverySegments,
  buildMergedWipeSegment,
  DISCRETE_RECOVERY_OFFSETS,
  flashViaWebSerial,
} from '../flasher/webserial-flasher';
import { mapErrorToRecovery } from '../usb/error-messages';
import { MockTransport } from '../usb/mock-transport';
import {
  ESP_APP_DESC_MAGIC,
  fetchFirmwareManifest,
  performOtaUpdate,
  validateAppImage,
} from './ota-client';

function makeValidAppImage(size = 5000, version = 'v1.3.0'): Uint8Array {
  const buf = new Uint8Array(size);
  new DataView(buf.buffer).setUint32(0x20, ESP_APP_DESC_MAGIC, true);
  buf.set(new TextEncoder().encode(version), 0x30);
  return buf;
}

describe('OTA Client, WebSerial Flasher & Error Recovery Matrix', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });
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

  it('rejects oversized images, wrong signature lengths, and maps device OTA error codes with abort cleanup', async () => {
    const transport = new MockTransport({ startUnlocked: true, touchDelayMs: 5 });
    await transport.connect();

    const smallApp = makeValidAppImage(512);
    // Reject wrong signature length before OTA_BEGIN
    await expect(
      performOtaUpdate(transport, smallApp, new Uint8Array(32)),
    ).rejects.toMatchObject({ code: 'AUTH_REQUIRED' });

    // Reject image exceeding partition size
    vi.spyOn(transport, 'otaInfo').mockResolvedValueOnce({
      runningSlot: 0,
      version: 'v1.0.0',
      maxChunk: 2048,
      partSize: 256,
      sigRequired: true,
    });
    await expect(
      performOtaUpdate(transport, smallApp, new Uint8Array(64).fill(0x11)),
    ).rejects.toMatchObject({ code: 'IMAGE_TOO_LARGE' });

    // Map device otaStat error codes (0x6A BAD_SIGNATURE, 0x6D DOWNGRADE, 0x70 SEQ_MISMATCH)
    const sig = new Uint8Array(64).fill(0x22);
    for (const [errCode, expectedCode] of [
      [0x6a, 'BAD_SIGNATURE'],
      [0x6d, 'DOWNGRADE'],
      [0x70, 'SEQ_MISMATCH'],
    ] as const) {
      const abortBefore = transport.otaAbortCalls;
      vi.spyOn(transport, 'otaData').mockRejectedValueOnce(new Error('device err'));
      vi.spyOn(transport, 'otaStat').mockResolvedValueOnce({
        state: 0,
        errCode: 0,
        lastChunkIdx: 0,
      });
      vi.spyOn(transport, 'otaStat').mockResolvedValueOnce({
        state: 0,
        errCode,
        lastChunkIdx: 0,
      });
      await expect(performOtaUpdate(transport, smallApp, sig)).rejects.toMatchObject({
        code: expectedCode,
      });
      expect(transport.otaAbortCalls).toBe(abortBefore + 1);
    }
  });

  it('handles firmware manifest HTTP failures and WebSerial unsupported environments cleanly', async () => {
    const fetchSpy = vi
      .spyOn(globalThis, 'fetch')
      .mockResolvedValueOnce(new Response('Not Found', { status: 404 }))
      .mockResolvedValueOnce(new Response(JSON.stringify({}), { status: 200 }));

    await expect(fetchFirmwareManifest('./firmware/manifest.json')).rejects.toMatchObject({
      code: 'MANIFEST_FETCH_FAILED',
    });

    const normalized = await fetchFirmwareManifest('./firmware/manifest.json');
    expect(normalized).toEqual({
      schemaVersion: 1,
      generatedAt: null,
      releases: [],
    });
    fetchSpy.mockRestore();

    const origSerial = Object.getOwnPropertyDescriptor(navigator, 'serial');
    Object.defineProperty(navigator, 'serial', { configurable: true, value: undefined });
    try {
      await expect(flashViaWebSerial([])).rejects.toMatchObject({
        code: 'WEBSERIAL_UNSUPPORTED',
      });
    } finally {
      if (origSerial) {
        Object.defineProperty(navigator, 'serial', origSerial);
      }
    }
  });
});
