import { ESPLoader, Transport } from 'esptool-js';
import { md5 } from 'js-md5';
import { validateAppImage } from '../protocols/ota-client';
import { VeriKeyError } from '../usb/error-messages';
import { decodeHwConfig, HW_CFG_PARTITION_OFFSET, HW_CFG_PARTITION_SIZE } from './hw-config';

export const DISCRETE_RECOVERY_OFFSETS = {
  bootloader: 0x0,
  partitionTable: 0x10000,
  otaDataInitial: 0x18000,
  app: 0x20000,
  hwConfig: HW_CFG_PARTITION_OFFSET,
} as const;

export const OTA_DATA_PARTITION_SIZE = 0x2000;
export const DISCRETE_PARTITION_MAX_SIZES = {
  bootloader: 0x10000,
  partitionTable: 0x1000,
  otaDataInitial: OTA_DATA_PARTITION_SIZE,
  app: 0x200000,
} as const;

export interface FlashSegment {
  address: number;
  data: Uint8Array;
  label: string;
}

export function createErasedOtaDataInitial(): Uint8Array {
  return new Uint8Array(OTA_DATA_PARTITION_SIZE).fill(0xff);
}

function assertValidHwConfigPartition(hwConfigBytes: Uint8Array): void {
  if (hwConfigBytes.byteLength !== HW_CFG_PARTITION_SIZE) {
    throw new VeriKeyError(
      'INVALID_HW_CONFIG',
      `Hardware config partition must be exactly ${HW_CFG_PARTITION_SIZE} bytes (got ${hwConfigBytes.byteLength} B).`,
    );
  }
  decodeHwConfig(hwConfigBytes);
}

/**
 * Default NVS-preserving discrete recovery segments:
 * 0x0 bootloader, 0x10000 partition-table, 0x18000 ota_data_initial, 0x20000 app,
 * and optional 0x460000 hw_cfg (4096 B).
 * Explicitly skips 0x11000..0x17FFF (nvs / nvs_keys) and 0x420000 (canokey_lfs).
 */
export function buildDiscreteRecoverySegments(files: {
  bootloader: Uint8Array;
  partitionTable: Uint8Array;
  otaDataInitial?: Uint8Array;
  app: Uint8Array;
  hwConfig?: Uint8Array;
}): FlashSegment[] {
  const check = validateAppImage(files.app);
  if (!check.valid) {
    throw new VeriKeyError('INVALID_APP_IMAGE', check.reason ?? 'Invalid ESP-IDF app binary.');
  }
  if (files.bootloader.byteLength === 0 || files.bootloader.byteLength > DISCRETE_PARTITION_MAX_SIZES.bootloader) {
    throw new VeriKeyError(
      'IMAGE_TOO_LARGE',
      `Bootloader (${files.bootloader.byteLength} B) exceeds 0x10000 bootloader window.`,
    );
  }
  if (files.partitionTable.byteLength === 0 || files.partitionTable.byteLength > DISCRETE_PARTITION_MAX_SIZES.partitionTable) {
    throw new VeriKeyError(
      'IMAGE_TOO_LARGE',
      `Partition table (${files.partitionTable.byteLength} B) exceeds 0x1000 limit (would overlap NVS at 0x11000).`,
    );
  }
  const otaData = files.otaDataInitial ?? createErasedOtaDataInitial();
  if (otaData.byteLength !== DISCRETE_PARTITION_MAX_SIZES.otaDataInitial) {
    throw new VeriKeyError(
      'INVALID_PARAM',
      `ota_data_initial (${otaData.byteLength} B) must be exactly 0x2000 bytes.`,
    );
  }
  if (files.app.byteLength > DISCRETE_PARTITION_MAX_SIZES.app) {
    throw new VeriKeyError(
      'IMAGE_TOO_LARGE',
      `App binary (${files.app.byteLength} B) exceeds ota_0 capacity (0x200000 B).`,
    );
  }
  const segments: FlashSegment[] = [
    {
      address: DISCRETE_RECOVERY_OFFSETS.bootloader,
      data: files.bootloader,
      label: 'bootloader',
    },
    {
      address: DISCRETE_RECOVERY_OFFSETS.partitionTable,
      data: files.partitionTable,
      label: 'partition-table',
    },
    {
      address: DISCRETE_RECOVERY_OFFSETS.otaDataInitial,
      data: otaData,
      label: 'ota_data_initial',
    },
    {
      address: DISCRETE_RECOVERY_OFFSETS.app,
      data: files.app,
      label: 'app',
    },
  ];
  if (files.hwConfig) {
    assertValidHwConfigPartition(files.hwConfig);
    segments.push({
      address: DISCRETE_RECOVERY_OFFSETS.hwConfig,
      data: files.hwConfig,
      label: 'hw_cfg',
    });
  }
  return segments;
}

/**
 * Fast hardware-config-only flash (~1s): writes ONLY the 4 KB hw_cfg partition
 * at 0x460000, preserving bootloader, app slots, NVS, and canokey_lfs.
 */
export function buildHwConfigOnlySegments(hwConfigBytes: Uint8Array): FlashSegment[] {
  assertValidHwConfigPartition(hwConfigBytes);
  return [
    {
      address: DISCRETE_RECOVERY_OFFSETS.hwConfig,
      data: hwConfigBytes,
      label: 'hw_cfg',
    },
  ];
}

/**
 * Custom app .bin recovery: validates esp_app_desc_t 0xABCD5432 at 0x20,
 * resets otadata (0x18000) so ota_0 boots, flashes app at 0x20000,
 * and optionally writes hw_cfg at 0x460000.
 */
export function buildCustomAppSegments(
  appBytes: Uint8Array,
  otaDataInitial?: Uint8Array,
  hwConfig?: Uint8Array,
): FlashSegment[] {
  const check = validateAppImage(appBytes);
  if (!check.valid) {
    throw new VeriKeyError('INVALID_APP_IMAGE', check.reason ?? 'Invalid ESP-IDF app binary.');
  }
  if (appBytes.byteLength > DISCRETE_PARTITION_MAX_SIZES.app) {
    throw new VeriKeyError(
      'IMAGE_TOO_LARGE',
      `App binary (${appBytes.byteLength} B) exceeds ota_0 capacity (0x200000 B).`,
    );
  }
  const otaData = otaDataInitial ?? createErasedOtaDataInitial();
  if (otaData.byteLength !== DISCRETE_PARTITION_MAX_SIZES.otaDataInitial) {
    throw new VeriKeyError(
      'INVALID_PARAM',
      `ota_data_initial (${otaData.byteLength} B) must be exactly 0x2000 bytes.`,
    );
  }
  const segments: FlashSegment[] = [
    {
      address: DISCRETE_RECOVERY_OFFSETS.otaDataInitial,
      data: otaData,
      label: 'ota_data_initial',
    },
    {
      address: DISCRETE_RECOVERY_OFFSETS.app,
      data: appBytes,
      label: 'app',
    },
  ];
  if (hwConfig) {
    assertValidHwConfigPartition(hwConfig);
    segments.push({
      address: DISCRETE_RECOVERY_OFFSETS.hwConfig,
      data: hwConfig,
      label: 'hw_cfg',
    });
  }
  return segments;
}

/**
 * Destructive merged 0x0 factory wipe — requires explicit 'WIPE' confirmation token.
 */
export function buildMergedWipeSegment(
  mergedBytes: Uint8Array,
  confirmationText: string,
): FlashSegment[] {
  if (confirmationText !== 'WIPE') {
    throw new VeriKeyError(
      'WIPE_CONFIRMATION_REQUIRED',
      'Type WIPE to authorize destructive merged 0x0 flashing.',
    );
  }
  if (mergedBytes.byteLength === 0) {
    throw new VeriKeyError('INVALID_PARAM', 'Merged binary is empty.');
  }
  return [
    {
      address: 0x0,
      data: mergedBytes,
      label: 'merged-factory-wipe',
    },
  ];
}

export interface WebSerialFlashProgress {
  fileIndex: number;
  segmentLabel: string;
  written: number;
  total: number;
  percent: number;
}

export interface WebSerialFlashOptions {
  baudrate?: number;
  onLog?: (line: string) => void;
  onProgress?: (progress: WebSerialFlashProgress) => void;
}

export async function flashViaWebSerial(
  segments: FlashSegment[],
  options: WebSerialFlashOptions = {},
): Promise<void> {
  if (typeof navigator === 'undefined' || !('serial' in navigator) || !navigator.serial) {
    throw new VeriKeyError('WEBSERIAL_UNSUPPORTED', 'WebSerial is not supported in this browser.');
  }
  const port = await navigator.serial.requestPort();
  const transport = new Transport(port, true);
  const terminal = {
    clean: () => {},
    writeLine: (data: string) => options.onLog?.(data),
    write: (data: string) => options.onLog?.(data),
  };

  try {
    const loader = new ESPLoader({
      transport,
      baudrate: options.baudrate ?? 460800,
      terminal,
    });
    const chipName = await loader.main();
    if (!chipName.toUpperCase().includes('ESP32-S3')) {
      throw new VeriKeyError(
        'WRONG_CHIP',
        `Expected ESP32-S3 chip, but detected "${chipName}". Aborting flash.`,
      );
    }

    const fileArray = segments.map((seg) => ({
      address: seg.address,
      data: seg.data,
    }));

    await loader.writeFlash({
      fileArray,
      flashSize: 'keep',
      flashMode: 'keep',
      flashFreq: 'keep',
      eraseAll: false,
      compress: true,
      reportProgress: (fileIndex: number, written: number, total: number) => {
        const seg = segments[fileIndex];
        options.onProgress?.({
          fileIndex,
          segmentLabel: seg?.label ?? `segment-${fileIndex}`,
          written,
          total,
          percent: total > 0 ? Math.round((written / total) * 100) : 0,
        });
      },
      calculateMD5Hash: (image: Uint8Array) => md5(image),
    });

    await loader.after('hard_reset');
  } finally {
    await transport.disconnect().catch(() => {});
    await port.close().catch(() => {});
  }
}
