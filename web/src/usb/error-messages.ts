export type RecoveryActionType =
  | 'retry'
  | 'unlock-session'
  | 'troubleshooting'
  | 'firmware'
  | 'replug'
  | 'none';

export interface ErrorRecovery {
  code: string;
  title: string;
  message: string;
  actionLabel?: string;
  actionType: RecoveryActionType;
}

export class VeriKeyError extends Error {
  readonly code: string;
  readonly statusByte?: number;

  constructor(code: string, message: string, statusByte?: number) {
    super(message);
    this.name = 'VeriKeyError';
    this.code = code;
    this.statusByte = statusByte;
  }
}

export const CTAP2_ERR_NAMES: Record<number, string> = {
  0x01: 'CTAP1_ERR_INVALID_COMMAND',
  0x02: 'CTAP1_ERR_INVALID_PARAMETER',
  0x12: 'CTAP2_ERR_CBOR_UNEXPECTED_TYPE',
  0x14: 'CTAP2_ERR_INVALID_CBOR',
  0x16: 'CTAP2_ERR_MISSING_PARAMETER',
  0x17: 'CTAP2_ERR_LIMIT_EXCEEDED',
  0x27: 'CTAP2_ERR_OPERATION_DENIED',
  0x2d: 'CTAP2_ERR_USER_ACTION_TIMEOUT',
  0x2e: 'CTAP2_ERR_NO_CREDENTIALS',
  0x30: 'CTAP2_ERR_NOT_ALLOWED',
  0x31: 'CTAP2_ERR_PIN_INVALID',
  0x32: 'CTAP2_ERR_PIN_BLOCKED',
  0x33: 'CTAP2_ERR_PIN_AUTH_INVALID',
  0x34: 'CTAP2_ERR_PIN_AUTH_BLOCKED',
  0x35: 'CTAP2_ERR_PIN_NOT_SET',
  0x36: 'CTAP2_ERR_PIN_REQUIRED',
  0x37: 'CTAP2_ERR_PIN_POLICY_VIOLATION',
  0x38: 'CTAP2_ERR_PIN_TOKEN_EXPIRED',
};

export function ctap2ErrorFromCode(status: number): VeriKeyError {
  const code = CTAP2_ERR_NAMES[status] ?? `CTAP2_ERR_0x${status.toString(16).toUpperCase().padStart(2, '0')}`;
  const mapped = mapErrorToRecovery(code);
  return new VeriKeyError(code, mapped.message, status);
}

export function mapErrorToRecovery(error: unknown): ErrorRecovery {
  const rawCode =
    error instanceof VeriKeyError
      ? error.code
      : error instanceof DOMException
        ? error.name
        : typeof error === 'string'
          ? error
          : error instanceof Error
            ? error.name === 'Error'
              ? error.message
              : error.name
            : 'UNKNOWN_ERROR';

  const rawMessage = error instanceof Error ? error.message : String(error ?? '');
  const upper = `${rawCode} ${rawMessage}`.toUpperCase();

  if (upper.includes('CTAP2_ERR_PIN_INVALID')) {
    return {
      code: 'CTAP2_ERR_PIN_INVALID',
      title: 'Incorrect FIDO2 PIN',
      message: 'The PIN you entered did not match. Check the remaining retry count and try again.',
      actionLabel: 'Try Again',
      actionType: 'retry',
    };
  }

  if (upper.includes('CTAP2_ERR_PIN_BLOCKED')) {
    return {
      code: 'CTAP2_ERR_PIN_BLOCKED',
      title: 'FIDO2 PIN Blocked',
      message:
        'Too many incorrect PIN attempts have locked FIDO2 permanently. You must perform a FIDO2 Factory Reset in PIN & Reset.',
      actionType: 'none',
    };
  }

  if (upper.includes('CTAP2_ERR_PIN_AUTH_BLOCKED')) {
    return {
      code: 'CTAP2_ERR_PIN_AUTH_BLOCKED',
      title: 'PIN Temporarily Locked',
      message: 'Too many consecutive failed attempts. Unplug and replug VeriKey to reset the temporary lockout.',
      actionLabel: 'Replug Device',
      actionType: 'replug',
    };
  }

  if (upper.includes('CTAP2_ERR_PIN_AUTH_INVALID') || upper.includes('CTAP2_ERR_PIN_TOKEN_EXPIRED')) {
    return {
      code: upper.includes('CTAP2_ERR_PIN_TOKEN_EXPIRED')
        ? 'CTAP2_ERR_PIN_TOKEN_EXPIRED'
        : 'CTAP2_ERR_PIN_AUTH_INVALID',
      title: 'FIDO2 PIN Session Expired',
      message:
        'Your temporary FIDO2 PIN token expired after 30 seconds of inactivity. Re-enter your FIDO2 PIN to continue.',
      actionLabel: 'Re-enter PIN',
      actionType: 'retry',
    };
  }

  if (upper.includes('CTAP2_ERR_PIN_NOT_SET')) {
    return {
      code: 'CTAP2_ERR_PIN_NOT_SET',
      title: 'FIDO2 PIN Not Set',
      message: 'Set a FIDO2 PIN in the PIN & Reset tab before managing discoverable passkeys.',
      actionType: 'none',
    };
  }

  if (upper.includes('CTAP2_ERR_NOT_ALLOWED')) {
    return {
      code: 'CTAP2_ERR_NOT_ALLOWED',
      title: '10-Second Boot Window Expired',
      message:
        'FIDO2 Factory Reset is only allowed within 10 seconds of plugging in VeriKey. Unplug, replug, and confirm within 10 seconds.',
      actionLabel: 'Replug & Retry',
      actionType: 'replug',
    };
  }

  if (upper.includes('CTAP2_ERR_OPERATION_DENIED') || upper.includes('CANCELLED')) {
    return {
      code: 'CTAP2_ERR_OPERATION_DENIED',
      title: 'Action Cancelled or Denied',
      message: 'The operation was cancelled or denied on the hardware key.',
      actionLabel: 'Retry',
      actionType: 'retry',
    };
  }

  if (upper.includes('0X6982') || upper.includes('OATH_AUTH_REQUIRED')) {
    return {
      code: '0x6982',
      title: 'OATH Password Required',
      message: 'Enter your OATH password to unlock 2FA accounts on this VeriKey.',
      actionLabel: 'Retry',
      actionType: 'retry',
    };
  }

  if (upper.includes('SESSION_LOCKED')) {
    return {
      code: 'SESSION_LOCKED',
      title: 'Management Session Locked',
      message: 'Physical confirmation is required to unlock the WebUSB management session.',
      actionLabel: 'Unlock Session',
      actionType: 'unlock-session',
    };
  }

  if (upper.includes('BUSY')) {
    return {
      code: 'BUSY',
      title: 'VeriKey Is Busy',
      message:
        'Another interface (such as pcscd, Yubico Authenticator, or an active FIDO sign-in) is currently using VeriKey. Close competing apps and retry.',
      actionLabel: 'Open Troubleshooting',
      actionType: 'troubleshooting',
    };
  }

  if (upper.includes('AUTH_REQUIRED') || upper.includes('SIGNATURE')) {
    return {
      code: 'AUTH_REQUIRED',
      title: 'Signed Firmware Required',
      message:
        'VeriKey rejected this firmware update because a valid Ed25519 release signature is required.',
      actionType: 'none',
    };
  }

  if (upper.includes('WEBUSB_INTERFACE_MISSING')) {
    return {
      code: 'WEBUSB_INTERFACE_MISSING',
      title: 'WebUSB Interface Not Found',
      message:
        'VeriKey was detected, but Interface 2 (WebUSB management) is unavailable. Flash the latest firmware via Firmware → WebSerial Recovery, or unplug and replug VeriKey.',
      actionLabel: 'Open Firmware',
      actionType: 'firmware',
    };
  }

  if (upper.includes('USB_CONFIG_MISSING')) {
    return {
      code: 'USB_CONFIG_MISSING',
      title: 'USB Configuration Unavailable',
      message:
        'VeriKey could not activate USB configuration 1. Unplug, replug, and try connecting again.',
      actionLabel: 'Replug Device',
      actionType: 'replug',
    };
  }

  if (upper.includes('DEVICE_DISCONNECTED')) {
    return {
      code: 'DEVICE_DISCONNECTED',
      title: 'VeriKey Disconnected',
      message:
        'VeriKey was disconnected before the browser could open it. Replug the device and try connecting again.',
      actionLabel: 'Retry',
      actionType: 'retry',
    };
  }

  if (upper.includes('DEVICE_NOT_SELECTED') || upper.includes('NOTFOUNDERROR')) {
    return {
      code: 'NotFoundError',
      title: 'No Device Selected',
      message: 'No VeriKey device was selected in the browser USB picker. Plug in VeriKey and try connecting again.',
      actionLabel: 'Retry',
      actionType: 'retry',
    };
  }

  if (upper.includes('SECURITYERROR') || upper.includes('ACCESS DENIED') || upper.includes('CLAIM')) {
    return {
      code: 'SecurityError',
      title: 'USB Permission Blocked',
      message:
        'The browser could not access VeriKey Interface 2. On Linux, install the udev rule; on Windows, check WinUSB or close competing smart-card apps.',
      actionLabel: 'Open Troubleshooting',
      actionType: 'troubleshooting',
    };
  }

  return {
    code: rawCode || 'UNKNOWN_ERROR',
    title: 'Hardware Communication Error',
    message: rawMessage || 'An unexpected error occurred while communicating with VeriKey.',
    actionLabel: 'Retry',
    actionType: 'retry',
  };
}
