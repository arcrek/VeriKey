import { VeriKeyError } from '../usb/error-messages';
import { OTA_MAX_CHUNK_BYTES, type OtaInfo, type VeriKeyTransport } from '../usb/transport';
import { sha256 } from './ctap2-crypto';

export const ESP_APP_DESC_MAGIC = 0xabcd5432;
export const ESP_APP_DESC_MAGIC_OFFSET = 0x20;
export const ESP_APP_DESC_VERSION_OFFSET = 0x30;

export interface FirmwareReleaseAsset {
  file: string;
  sha256?: string;
  size?: number;
}

export interface FirmwareRelease {
  version: string;
  date: string;
  notesUrl?: string;
  app: FirmwareReleaseAsset;
  signature?: FirmwareReleaseAsset;
  bootloader?: FirmwareReleaseAsset;
  partitionTable?: FirmwareReleaseAsset;
  otaDataInitial?: FirmwareReleaseAsset;
  merged?: FirmwareReleaseAsset;
}

export interface FirmwareManifest {
  schemaVersion: number;
  generatedAt: string | null;
  releases: FirmwareRelease[];
}

export interface AppImageValidation {
  valid: boolean;
  version: string | null;
  reason?: string;
}

export function validateAppImage(bytes: Uint8Array): AppImageValidation {
  if (bytes.byteLength < 0x60) {
    return { valid: false, version: null, reason: 'Binary is too small to be a valid ESP-IDF app image.' };
  }
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const magic = view.getUint32(ESP_APP_DESC_MAGIC_OFFSET, true);
  if (magic !== ESP_APP_DESC_MAGIC) {
    return {
      valid: false,
      version: null,
      reason: `Invalid ESP-IDF app magic at 0x20 (got 0x${magic.toString(16).toUpperCase()}, expected 0xABCD5432).`,
    };
  }
  const verSlice = bytes.slice(ESP_APP_DESC_VERSION_OFFSET, ESP_APP_DESC_VERSION_OFFSET + 32);
  const nul = verSlice.indexOf(0);
  const version = new TextDecoder().decode(nul >= 0 ? verSlice.slice(0, nul) : verSlice).trim() || 'unknown';
  return { valid: true, version };
}

export async function fetchFirmwareManifest(url = './firmware/manifest.json'): Promise<FirmwareManifest> {
  const res = await fetch(url, { cache: 'no-store' });
  if (!res.ok) {
    throw new VeriKeyError('MANIFEST_FETCH_FAILED', `Failed to fetch firmware manifest (${res.status}).`);
  }
  const parsed = (await res.json()) as Partial<FirmwareManifest>;
  return {
    schemaVersion: parsed.schemaVersion ?? 1,
    generatedAt: parsed.generatedAt ?? null,
    releases: Array.isArray(parsed.releases) ? parsed.releases : [],
  };
}

export interface OtaProgress {
  bytesSent: number;
  totalBytes: number;
  chunkIdx: number;
  totalChunks: number;
  percent: number;
}

export interface OtaUpdateOptions {
  signal?: AbortSignal;
  onProgress?: (progress: OtaProgress) => void;
}

function mapOtaErrCode(errCode: number): VeriKeyError {
  switch (errCode) {
    case 0x04:
      return new VeriKeyError('USER_DENIED', 'Firmware update was cancelled or not confirmed on VeriKey.');
    case 0x69:
      return new VeriKeyError('AUTH_REQUIRED', 'VeriKey rejected unsigned OTA image (AUTH_REQUIRED 0x69).');
    case 0x6a:
      return new VeriKeyError('BAD_SIGNATURE', 'Ed25519 firmware signature verification failed (0x6A).');
    case 0x6b:
      return new VeriKeyError('BAD_HASH', 'Firmware SHA-256 checksum mismatch on device (0x6B).');
    case 0x6c:
      return new VeriKeyError('BAD_MAGIC', 'Firmware header magic check failed on device (0x6C).');
    case 0x6d:
      return new VeriKeyError('DOWNGRADE', 'Firmware anti-downgrade check rejected older version (0x6D).');
    case 0x6e:
      return new VeriKeyError('FLASH_ERR', 'Flash write error during OTA update (0x6E).');
    case 0x70:
      return new VeriKeyError('SEQ_MISMATCH', 'OTA chunk sequence mismatch (0x70).');
    default:
      return new VeriKeyError(
        `OTA_ERR_0x${errCode.toString(16).toUpperCase().padStart(2, '0')}`,
        `Device reported OTA error 0x${errCode.toString(16).toUpperCase().padStart(2, '0')}.`,
      );
  }
}

async function assertOtaStatOk(transport: VeriKeyTransport): Promise<void> {
  const stat = await transport.otaStat();
  if (stat.errCode !== 0) {
    throw mapOtaErrCode(stat.errCode);
  }
}

export async function performOtaUpdate(
  transport: VeriKeyTransport,
  appBytes: Uint8Array,
  signatureBytes: Uint8Array,
  options: OtaUpdateOptions = {},
): Promise<OtaInfo> {
  const check = validateAppImage(appBytes);
  if (!check.valid) {
    throw new VeriKeyError('INVALID_APP_IMAGE', check.reason ?? 'Invalid app binary.');
  }

  const info = await transport.otaInfo();
  if (appBytes.byteLength > info.partSize) {
    throw new VeriKeyError(
      'IMAGE_TOO_LARGE',
      `Firmware image (${appBytes.byteLength} B) exceeds OTA partition size (${info.partSize} B).`,
    );
  }
  if (signatureBytes.byteLength !== 64) {
    throw new VeriKeyError('AUTH_REQUIRED', 'A 64-byte Ed25519 release signature (.sig) is required.');
  }

  const digest = await sha256(appBytes);
  const chunkSize = Math.min(info.maxChunk || OTA_MAX_CHUNK_BYTES, OTA_MAX_CHUNK_BYTES);
  const totalChunks = Math.ceil(appBytes.byteLength / chunkSize);

  try {
    await transport.otaBegin(appBytes.byteLength, digest, signatureBytes);
  } catch (err) {
    await assertOtaStatOk(transport);
    throw err;
  }
  await assertOtaStatOk(transport);

  try {
    for (let chunkIdx = 0; chunkIdx < totalChunks; chunkIdx += 1) {
      if (options.signal?.aborted) {
        await transport.otaAbort();
        throw new VeriKeyError('OTA_ABORTED', 'Firmware update aborted by user.');
      }
      const start = chunkIdx * chunkSize;
      const end = Math.min(start + chunkSize, appBytes.byteLength);
      const chunk = appBytes.subarray(start, end);
      try {
        await transport.otaData(chunkIdx, chunk);
      } catch (err) {
        await assertOtaStatOk(transport);
        throw err;
      }
      options.onProgress?.({
        bytesSent: end,
        totalBytes: appBytes.byteLength,
        chunkIdx: chunkIdx + 1,
        totalChunks,
        percent: Math.round((end / appBytes.byteLength) * 100),
      });
    }

    if (options.signal?.aborted) {
      await transport.otaAbort();
      throw new VeriKeyError('OTA_ABORTED', 'Firmware update aborted before commit.');
    }

    try {
      await transport.otaCommit();
    } catch (err) {
      await assertOtaStatOk(transport);
      throw err;
    }
    await assertOtaStatOk(transport);
    return info;
  } catch (err) {
    if (!(err instanceof VeriKeyError && err.code === 'OTA_ABORTED')) {
      await transport.otaAbort().catch(() => {});
    }
    throw err;
  }
}
