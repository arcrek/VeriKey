export const VERIKEY_VID = 0x20a0;
export const VERIKEY_PID = 0x42d4;
export const WEBUSB_INTERFACE = 2;
export const OTA_MAX_CHUNK_BYTES = 2048;

/** Canonical Phase 2 WebUSB Wire Protocol (`TUSB_REQ_RCPT_INTERFACE`, `wIndex = 2`). */
export const WEBUSB_REQ = {
  APDU_CMD: 0x00,
  APDU_RESP: 0x01,
  STAT: 0x02,
  SESSION_UNLOCK: 0x03,
  CTAP_MGMT_CMD: 0x10,
  CTAP_MGMT_RESP: 0x11,
  CANCEL: 0x20,
  OTA_INFO: 0x30,
  OTA_BEGIN: 0x31,
  OTA_DATA: 0x32,
  OTA_STAT: 0x33,
  OTA_COMMIT: 0x34,
  OTA_ABORT: 0x35,
} as const;

export const WEBUSB_STAT = {
  IDLE: 0x00,
  BUSY: 0x01,
  UP_NEEDED: 0x02,
  SESSION_LOCKED: 0x03,
  ERROR: 0x04,
} as const;

export type WebUsbStatCode = (typeof WEBUSB_STAT)[keyof typeof WEBUSB_STAT];

export interface OtaInfo {
  runningSlot: 0 | 1;
  version: string;
  maxChunk: number;
  partSize: number;
  sigRequired: boolean;
}

export interface OtaStatus {
  state: number;
  errCode: number;
  lastChunkIdx: number;
}

export interface TransportStatusEvent {
  stat: WebUsbStatCode;
  operation?: string;
}

export type StatusListener = (event: TransportStatusEvent) => void;
export type DisconnectListener = () => void;

export interface VeriKeyTransport {
  readonly isMock: boolean;
  readonly deviceLabel: string;
  isConnected(): boolean;
  connect(): Promise<void>;
  disconnect(): Promise<void>;
  getStatus(): Promise<WebUsbStatCode>;
  unlockSession(): Promise<void>;
  cancelPending(): Promise<void>;
  transmitApdu(apdu: Uint8Array, operationLabel?: string): Promise<Uint8Array>;
  transmitCtapMgmt(cmdAndCbor: Uint8Array, operationLabel?: string): Promise<Uint8Array>;
  otaInfo(): Promise<OtaInfo>;
  otaBegin(totalSize: number, sha256: Uint8Array, ed25519Sig: Uint8Array): Promise<void>;
  otaData(chunkIdx: number, chunk: Uint8Array): Promise<void>;
  otaStat(): Promise<OtaStatus>;
  otaCommit(): Promise<void>;
  otaAbort(): Promise<void>;
  onStatusChange(listener: StatusListener): () => void;
  onDisconnect(listener: DisconnectListener): () => void;
}
