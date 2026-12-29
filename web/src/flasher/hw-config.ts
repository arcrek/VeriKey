import { VeriKeyError } from '../usb/error-messages';

/**
 * VeriKey Universal ESP32-S3 Runtime Hardware Configuration (hw_cfg v1)
 *
 * Binary contract (64 bytes LE, padded with 0xFF to 4096 B at flash 0x460000):
 *   [0..3]   magic[4]       = 'VKHC' (0x56, 0x4B, 0x48, 0x43)
 *   [4..5]   version        = 1 (uint16 LE)
 *   [6..7]   struct_size    = 64 (uint16 LE)
 *   [8..11]  flags          = HW_FLAG_* bitmask (uint32 LE)
 *   [12]     oled_height    = 32 or 64 (32 when OLED disabled)
 *   [13]     oled_x_offset  = 0..4 (0 = SSD1306, 2 = SH1106)
 *   [14]     oled_i2c_addr  = 0x3C or 0x3D
 *   [15]     pin_oled_sda   = GPIO 1..48 or 0xFF
 *   [16]     pin_oled_scl   = GPIO 1..48 or 0xFF
 *   [17]     pin_btn_ok     = GPIO 0..48 (mandatory; 0 only when !batteryEnabled)
 *   [18]     pin_btn_up     = GPIO 1..48 or 0xFF
 *   [19]     pin_btn_down   = GPIO 1..48 or 0xFF
 *   [20]     pin_btn_back   = GPIO 1..48 or 0xFF
 *   [21]     pin_vbat_adc   = GPIO 1..10 (ADC1) or 0xFF
 *   [22]     pin_vbus_sense = GPIO 1..21 (RTC) or 0xFF
 *   [23]     pin_status_led = GPIO 1..48 or 0xFF
 *   [24..59] reserved[36]   = 0x00
 *   [60..63] crc32_le       = IEEE 802.3 CRC-32 over bytes [0..59] (uint32 LE)
 */

export const HW_CFG_MAGIC_STR = 'VKHC';
export const HW_CFG_MAGIC_BYTES = [0x56, 0x4b, 0x48, 0x43] as const;
export const HW_CFG_VERSION_V1 = 1;
export const HW_CFG_STRUCT_SIZE_V1 = 64;
export const HW_CFG_PARTITION_SIZE = 4096;
export const HW_CFG_PARTITION_OFFSET = 0x460000;
export const HW_CFG_PIN_NONE = 0xff;

export const HW_FLAG_OLED_EN = 1 << 0;
export const HW_FLAG_NAV_EN = 1 << 1;
export const HW_FLAG_BATTERY_EN = 1 << 2;
export const HW_FLAG_LED_EN = 1 << 3;
export const HW_FLAG_LED_ACTIVE_LOW = 1 << 4;
export const HW_FLAG_KNOWN_MASK =
  HW_FLAG_OLED_EN |
  HW_FLAG_NAV_EN |
  HW_FLAG_BATTERY_EN |
  HW_FLAG_LED_EN |
  HW_FLAG_LED_ACTIVE_LOW;

export type OledHeight = 32 | 64;
export type OledI2cAddr = 0x3c | 0x3d;

export interface HwConfig {
  oledEnabled: boolean;
  navEnabled: boolean;
  batteryEnabled: boolean;
  ledEnabled: boolean;
  ledActiveLow: boolean;
  oledHeight: number;
  oledXOffset: number;
  oledI2cAddr: number;
  pinOledSda: number;
  pinOledScl: number;
  pinBtnOk: number;
  pinBtnUp: number;
  pinBtnDown: number;
  pinBtnBack: number;
  pinVbatAdc: number;
  pinVbusSense: number;
  pinStatusLed: number;
}

export type HwPresetId =
  | 'bare-devkit'
  | 'breadboard-oled64'
  | 'full-lipo-oled32'
  | 'custom';

export interface HwPreset {
  id: Exclude<HwPresetId, 'custom'>;
  name: string;
  description: string;
  config: HwConfig;
}

export const HW_PRESETS: readonly HwPreset[] = [
  {
    id: 'bare-devkit',
    name: 'Bare Devkit (Headless)',
    description: 'ESP32-S3 DevKitC-1 with onboard BOOT button (GPIO0) only, zero external wiring.',
    config: {
      oledEnabled: false,
      navEnabled: false,
      batteryEnabled: false,
      ledEnabled: false,
      ledActiveLow: false,
      oledHeight: 32,
      oledXOffset: 0,
      oledI2cAddr: 0x3c,
      pinOledSda: HW_CFG_PIN_NONE,
      pinOledScl: HW_CFG_PIN_NONE,
      pinBtnOk: 0,
      pinBtnUp: HW_CFG_PIN_NONE,
      pinBtnDown: HW_CFG_PIN_NONE,
      pinBtnBack: HW_CFG_PIN_NONE,
      pinVbatAdc: HW_CFG_PIN_NONE,
      pinVbusSense: HW_CFG_PIN_NONE,
      pinStatusLed: HW_CFG_PIN_NONE,
    },
  },
  {
    id: 'breadboard-oled64',
    name: 'Breadboard OLED 0.96" (128x64, USB-C)',
    description: '0.96" 128x64 SSD1306 I2C OLED + 4 tactile navigation buttons over USB-C power.',
    config: {
      oledEnabled: true,
      navEnabled: true,
      batteryEnabled: false,
      ledEnabled: false,
      ledActiveLow: false,
      oledHeight: 64,
      oledXOffset: 0,
      oledI2cAddr: 0x3c,
      pinOledSda: 8,
      pinOledScl: 9,
      pinBtnOk: 1,
      pinBtnUp: 2,
      pinBtnDown: 4,
      pinBtnBack: 7,
      pinVbatAdc: HW_CFG_PIN_NONE,
      pinVbusSense: HW_CFG_PIN_NONE,
      pinStatusLed: HW_CFG_PIN_NONE,
    },
  },
  {
    id: 'full-lipo-oled32',
    name: 'Full Handheld (0.92" 128x32, LiPo)',
    description: '0.92" 128x32 OLED, 4 buttons, LiPo VBAT ADC1 monitor, and VBUS USB-wake sense.',
    config: {
      oledEnabled: true,
      navEnabled: true,
      batteryEnabled: true,
      ledEnabled: false,
      ledActiveLow: false,
      oledHeight: 32,
      oledXOffset: 0,
      oledI2cAddr: 0x3c,
      pinOledSda: 8,
      pinOledScl: 9,
      pinBtnOk: 1,
      pinBtnUp: 2,
      pinBtnDown: 4,
      pinBtnBack: 7,
      pinVbatAdc: 5,
      pinVbusSense: 6,
      pinStatusLed: HW_CFG_PIN_NONE,
    },
  },
] as const;

export function getPresetConfig(id: Exclude<HwPresetId, 'custom'>): HwConfig {
  const found = HW_PRESETS.find((preset) => preset.id === id);
  if (!found) {
    throw new VeriKeyError('INVALID_PARAM', `Unknown hardware preset: ${id}`);
  }
  return { ...found.config };
}

export function normalizeHwConfig(cfg: HwConfig): HwConfig {
  return {
    oledEnabled: cfg.oledEnabled,
    navEnabled: cfg.navEnabled,
    batteryEnabled: cfg.batteryEnabled,
    ledEnabled: cfg.ledEnabled,
    ledActiveLow: cfg.ledEnabled ? cfg.ledActiveLow : false,
    oledHeight: cfg.oledEnabled ? cfg.oledHeight : 32,
    oledXOffset: cfg.oledEnabled ? cfg.oledXOffset : 0,
    oledI2cAddr: cfg.oledEnabled ? cfg.oledI2cAddr : 0x3c,
    pinOledSda: cfg.oledEnabled ? cfg.pinOledSda : HW_CFG_PIN_NONE,
    pinOledScl: cfg.oledEnabled ? cfg.pinOledScl : HW_CFG_PIN_NONE,
    pinBtnOk: cfg.pinBtnOk,
    pinBtnUp: cfg.navEnabled ? cfg.pinBtnUp : HW_CFG_PIN_NONE,
    pinBtnDown: cfg.navEnabled ? cfg.pinBtnDown : HW_CFG_PIN_NONE,
    pinBtnBack: cfg.navEnabled ? cfg.pinBtnBack : HW_CFG_PIN_NONE,
    pinVbatAdc: cfg.batteryEnabled ? cfg.pinVbatAdc : HW_CFG_PIN_NONE,
    pinVbusSense: cfg.batteryEnabled ? cfg.pinVbusSense : HW_CFG_PIN_NONE,
    pinStatusLed: cfg.ledEnabled ? cfg.pinStatusLed : HW_CFG_PIN_NONE,
  };
}

export function detectPresetId(cfg: HwConfig): HwPresetId {
  const norm = normalizeHwConfig(cfg);
  for (const preset of HW_PRESETS) {
    const p = preset.config;
    if (
      norm.oledEnabled === p.oledEnabled &&
      norm.navEnabled === p.navEnabled &&
      norm.batteryEnabled === p.batteryEnabled &&
      norm.ledEnabled === p.ledEnabled &&
      norm.ledActiveLow === p.ledActiveLow &&
      norm.oledHeight === p.oledHeight &&
      norm.oledXOffset === p.oledXOffset &&
      norm.oledI2cAddr === p.oledI2cAddr &&
      norm.pinOledSda === p.pinOledSda &&
      norm.pinOledScl === p.pinOledScl &&
      norm.pinBtnOk === p.pinBtnOk &&
      norm.pinBtnUp === p.pinBtnUp &&
      norm.pinBtnDown === p.pinBtnDown &&
      norm.pinBtnBack === p.pinBtnBack &&
      norm.pinVbatAdc === p.pinVbatAdc &&
      norm.pinVbusSense === p.pinVbusSense &&
      norm.pinStatusLed === p.pinStatusLed
    ) {
      return preset.id;
    }
  }
  return 'custom';
}

export type HwPinRole =
  | 'pinOledSda'
  | 'pinOledScl'
  | 'pinBtnOk'
  | 'pinBtnUp'
  | 'pinBtnDown'
  | 'pinBtnBack'
  | 'pinVbatAdc'
  | 'pinVbusSense'
  | 'pinStatusLed';

export const HW_PIN_ROLE_LABELS: Record<HwPinRole, string> = {
  pinOledSda: 'OLED SDA',
  pinOledScl: 'OLED SCL',
  pinBtnOk: 'BTN_OK',
  pinBtnUp: 'BTN_UP',
  pinBtnDown: 'BTN_DOWN',
  pinBtnBack: 'BTN_BACK',
  pinVbatAdc: 'VBAT_ADC',
  pinVbusSense: 'VBUS_SENSE',
  pinStatusLed: 'STATUS_LED',
};

export type HwConfigValidationCode =
  | 'NAV_WITHOUT_OLED'
  | 'OLED_PARAMS'
  | 'FORBIDDEN_PIN'
  | 'PIN_ROLE'
  | 'PIN_CONFLICT'
  | 'UART0_CONSOLE_WARNING';

export interface HwConfigValidationIssue {
  severity: 'error' | 'warning';
  code: HwConfigValidationCode;
  field?: HwPinRole | 'oledHeight' | 'oledXOffset' | 'oledI2cAddr' | 'navEnabled';
  pin?: number;
  message: string;
}

export interface HwConfigValidationResult {
  valid: boolean;
  errors: HwConfigValidationIssue[];
  warnings: HwConfigValidationIssue[];
}

/**
 * ESP32-S3 forbidden pins (identical to C `vk_hw_cfg_validate_esp32s3` & Python CLI):
 *   3 (JTAG strapping), 19..20 (USB D-/D+), 26..37 (SPI Flash / Octal PSRAM),
 *   45..46 (ROM/VDD_SPI strapping), and any pin < 0 or > 48.
 */
export function isForbiddenEsp32S3Pin(pin: number): boolean {
  if (!Number.isInteger(pin) || pin < 0 || pin > 48) {
    return true;
  }
  return (
    pin === 3 ||
    pin === 19 ||
    pin === 20 ||
    (pin >= 26 && pin <= 37) ||
    pin === 45 ||
    pin === 46
  );
}

export function isValidAdc1Pin(pin: number): boolean {
  return !isForbiddenEsp32S3Pin(pin) && pin >= 1 && pin <= 10;
}

export function isValidRtcPin(pin: number): boolean {
  return !isForbiddenEsp32S3Pin(pin) && pin >= 1 && pin <= 21;
}

export function isValidGeneralPin(pin: number): boolean {
  return !isForbiddenEsp32S3Pin(pin) && pin >= 1 && pin <= 48;
}

export function isUart0ConsolePin(pin: number): boolean {
  return pin === 43 || pin === 44;
}

export function describeForbiddenPinReason(pin: number): string {
  if (!Number.isInteger(pin) || pin < 0 || pin > 48) {
    return `GPIO ${pin} is out of range for ESP32-S3 (valid range: 0–48).`;
  }
  if (pin === 3) {
    return 'GPIO 3 is a forbidden JTAG strapping pin.';
  }
  if (pin === 19 || pin === 20) {
    return `GPIO ${pin} is reserved for native USB OTG (${pin === 19 ? 'D-' : 'D+'}).`;
  }
  if (pin >= 26 && pin <= 32) {
    return `GPIO ${pin} is reserved for internal QIO SPI Flash.`;
  }
  if (pin >= 33 && pin <= 37) {
    return `GPIO ${pin} is reserved for Octal PSRAM package pins.`;
  }
  if (pin === 45 || pin === 46) {
    return `GPIO ${pin} is a forbidden boot / VDD_SPI strapping pin.`;
  }
  return `GPIO ${pin} is forbidden on ESP32-S3.`;
}

export function getAllowedPinsForRole(
  role: HwPinRole,
  cfg?: Pick<HwConfig, 'batteryEnabled'>,
): number[] {
  const pins: number[] = [];
  if (role === 'pinBtnOk') {
    if (cfg?.batteryEnabled) {
      for (let p = 1; p <= 21; p++) {
        if (isValidRtcPin(p)) pins.push(p);
      }
      return pins;
    }
    pins.push(0);
    for (let p = 1; p <= 48; p++) {
      if (isValidGeneralPin(p)) pins.push(p);
    }
    return pins;
  }

  if (role === 'pinVbatAdc') {
    for (let p = 1; p <= 10; p++) {
      if (isValidAdc1Pin(p)) pins.push(p);
    }
    return pins;
  }

  if (role === 'pinVbusSense') {
    for (let p = 1; p <= 21; p++) {
      if (isValidRtcPin(p)) pins.push(p);
    }
    return pins;
  }

  for (let p = 1; p <= 48; p++) {
    if (isValidGeneralPin(p)) pins.push(p);
  }
  return pins;
}

export function formatPinOptionLabel(pin: number, role: HwPinRole): string {
  if (pin === HW_CFG_PIN_NONE) {
    return 'Unassigned (0xFF)';
  }
  if (pin === 0) {
    return 'GPIO 0 (BOOT — headless only)';
  }
  if (pin === 43) {
    return 'GPIO 43 (UART0 TX — debug console)';
  }
  if (pin === 44) {
    return 'GPIO 44 (UART0 RX — debug console)';
  }
  if (role === 'pinVbatAdc' && isValidAdc1Pin(pin)) {
    return `GPIO ${pin} (ADC1_CH${pin - 1})`;
  }
  if ((role === 'pinVbusSense' || role === 'pinBtnOk') && isValidRtcPin(pin)) {
    return `GPIO ${pin} (RTC)`;
  }
  return `GPIO ${pin}`;
}

export function validateHwConfig(cfg: HwConfig): HwConfigValidationResult {
  const errors: HwConfigValidationIssue[] = [];
  const warnings: HwConfigValidationIssue[] = [];

  const checkGeneralPin = (field: HwPinRole, pin: number) => {
    const label = HW_PIN_ROLE_LABELS[field];
    if (pin === HW_CFG_PIN_NONE) {
      errors.push({
        severity: 'error',
        code: 'PIN_ROLE',
        field,
        pin,
        message: `${label} must be assigned a valid GPIO (1–48).`,
      });
      return;
    }
    if (isForbiddenEsp32S3Pin(pin)) {
      errors.push({
        severity: 'error',
        code: 'FORBIDDEN_PIN',
        field,
        pin,
        message: `${label}: ${describeForbiddenPinReason(pin)}`,
      });
      return;
    }
    if (pin === 0) {
      errors.push({
        severity: 'error',
        code: 'PIN_ROLE',
        field,
        pin,
        message: `${label}: GPIO 0 is only permitted for BTN_OK when Battery Sense is disabled.`,
      });
    }
  };

  // 1. BTN_OK (mandatory)
  if (cfg.pinBtnOk === HW_CFG_PIN_NONE) {
    errors.push({
      severity: 'error',
      code: 'PIN_ROLE',
      field: 'pinBtnOk',
      pin: cfg.pinBtnOk,
      message: 'BTN_OK is mandatory and cannot be unassigned (0xFF).',
    });
  } else if (isForbiddenEsp32S3Pin(cfg.pinBtnOk)) {
    errors.push({
      severity: 'error',
      code: 'FORBIDDEN_PIN',
      field: 'pinBtnOk',
      pin: cfg.pinBtnOk,
      message: `BTN_OK: ${describeForbiddenPinReason(cfg.pinBtnOk)}`,
    });
  } else if (cfg.batteryEnabled && !isValidRtcPin(cfg.pinBtnOk)) {
    errors.push({
      severity: 'error',
      code: 'PIN_ROLE',
      field: 'pinBtnOk',
      pin: cfg.pinBtnOk,
      message:
        cfg.pinBtnOk === 0
          ? 'BTN_OK: GPIO 0 is not allowed when Battery Sense is enabled. Choose an RTC GPIO (1–21, excluding 3, 19, 20).'
          : `BTN_OK: GPIO ${cfg.pinBtnOk} is not an RTC GPIO. Battery Sense requires an RTC GPIO (1–21, excluding 3, 19, 20) for deep-sleep wake.`,
    });
  }

  // 2. Nav requires OLED
  if (cfg.navEnabled && !cfg.oledEnabled) {
    errors.push({
      severity: 'error',
      code: 'NAV_WITHOUT_OLED',
      field: 'navEnabled',
      message: 'Navigation buttons (UP/DOWN/BACK) require OLED Display to be enabled.',
    });
  }

  // 3. OLED parameters & pins
  if (cfg.oledEnabled) {
    if (cfg.oledHeight !== 32 && cfg.oledHeight !== 64) {
      errors.push({
        severity: 'error',
        code: 'OLED_PARAMS',
        field: 'oledHeight',
        message: `OLED height must be 32 or 64 pixels (got ${cfg.oledHeight}).`,
      });
    }
    if (!Number.isInteger(cfg.oledXOffset) || cfg.oledXOffset < 0 || cfg.oledXOffset > 4) {
      errors.push({
        severity: 'error',
        code: 'OLED_PARAMS',
        field: 'oledXOffset',
        message: `OLED X-offset must be between 0 and 4 (got ${cfg.oledXOffset}).`,
      });
    }
    if (cfg.oledI2cAddr !== 0x3c && cfg.oledI2cAddr !== 0x3d) {
      errors.push({
        severity: 'error',
        code: 'OLED_PARAMS',
        field: 'oledI2cAddr',
        message: `OLED I2C address must be 0x3C or 0x3D (got 0x${cfg.oledI2cAddr.toString(16).toUpperCase()}).`,
      });
    }
    checkGeneralPin('pinOledSda', cfg.pinOledSda);
    checkGeneralPin('pinOledScl', cfg.pinOledScl);
  }

  // 4. Nav buttons
  if (cfg.navEnabled) {
    checkGeneralPin('pinBtnUp', cfg.pinBtnUp);
    checkGeneralPin('pinBtnDown', cfg.pinBtnDown);
    checkGeneralPin('pinBtnBack', cfg.pinBtnBack);
  }

  // 5. Battery sense (ADC1 + RTC)
  if (cfg.batteryEnabled) {
    if (cfg.pinVbatAdc === HW_CFG_PIN_NONE) {
      errors.push({
        severity: 'error',
        code: 'PIN_ROLE',
        field: 'pinVbatAdc',
        pin: cfg.pinVbatAdc,
        message: 'VBAT_ADC must be assigned an ESP32-S3 ADC1 pin (GPIO 1–10, excluding 3).',
      });
    } else if (isForbiddenEsp32S3Pin(cfg.pinVbatAdc)) {
      errors.push({
        severity: 'error',
        code: 'FORBIDDEN_PIN',
        field: 'pinVbatAdc',
        pin: cfg.pinVbatAdc,
        message: `VBAT_ADC: ${describeForbiddenPinReason(cfg.pinVbatAdc)}`,
      });
    } else if (!isValidAdc1Pin(cfg.pinVbatAdc)) {
      errors.push({
        severity: 'error',
        code: 'PIN_ROLE',
        field: 'pinVbatAdc',
        pin: cfg.pinVbatAdc,
        message: `VBAT_ADC: GPIO ${cfg.pinVbatAdc} is not an ADC1 pin. Choose GPIO 1–10 (excluding 3).`,
      });
    }

    if (cfg.pinVbusSense === HW_CFG_PIN_NONE) {
      errors.push({
        severity: 'error',
        code: 'PIN_ROLE',
        field: 'pinVbusSense',
        pin: cfg.pinVbusSense,
        message: 'VBUS_SENSE must be assigned an ESP32-S3 RTC pin (GPIO 1–21, excluding 3, 19, 20).',
      });
    } else if (isForbiddenEsp32S3Pin(cfg.pinVbusSense)) {
      errors.push({
        severity: 'error',
        code: 'FORBIDDEN_PIN',
        field: 'pinVbusSense',
        pin: cfg.pinVbusSense,
        message: `VBUS_SENSE: ${describeForbiddenPinReason(cfg.pinVbusSense)}`,
      });
    } else if (!isValidRtcPin(cfg.pinVbusSense)) {
      errors.push({
        severity: 'error',
        code: 'PIN_ROLE',
        field: 'pinVbusSense',
        pin: cfg.pinVbusSense,
        message: `VBUS_SENSE: GPIO ${cfg.pinVbusSense} is not an RTC GPIO. Choose GPIO 1–21 (excluding 3, 19, 20).`,
      });
    }
  }

  // 6. Status LED
  if (cfg.ledEnabled) {
    checkGeneralPin('pinStatusLed', cfg.pinStatusLed);
  }

  // 7. Duplicate pin detection among enabled roles + UART0 console warnings
  const activeRoles: Array<{ role: HwPinRole; pin: number }> = [
    { role: 'pinBtnOk', pin: cfg.pinBtnOk },
  ];
  if (cfg.oledEnabled) {
    activeRoles.push({ role: 'pinOledSda', pin: cfg.pinOledSda });
    activeRoles.push({ role: 'pinOledScl', pin: cfg.pinOledScl });
  }
  if (cfg.navEnabled) {
    activeRoles.push({ role: 'pinBtnUp', pin: cfg.pinBtnUp });
    activeRoles.push({ role: 'pinBtnDown', pin: cfg.pinBtnDown });
    activeRoles.push({ role: 'pinBtnBack', pin: cfg.pinBtnBack });
  }
  if (cfg.batteryEnabled) {
    activeRoles.push({ role: 'pinVbatAdc', pin: cfg.pinVbatAdc });
    activeRoles.push({ role: 'pinVbusSense', pin: cfg.pinVbusSense });
  }
  if (cfg.ledEnabled) {
    activeRoles.push({ role: 'pinStatusLed', pin: cfg.pinStatusLed });
  }

  const rolesByPin = new Map<number, HwPinRole[]>();
  for (const entry of activeRoles) {
    if (entry.pin === HW_CFG_PIN_NONE || !Number.isInteger(entry.pin) || entry.pin < 0 || entry.pin > 48) {
      continue;
    }
    const existing = rolesByPin.get(entry.pin);
    if (existing) {
      existing.push(entry.role);
    } else {
      rolesByPin.set(entry.pin, [entry.role]);
    }

    if (isUart0ConsolePin(entry.pin)) {
      warnings.push({
        severity: 'warning',
        code: 'UART0_CONSOLE_WARNING',
        field: entry.role,
        pin: entry.pin,
        message: `${HW_PIN_ROLE_LABELS[entry.role]} uses GPIO ${entry.pin} (UART0 ${entry.pin === 43 ? 'TX' : 'RX'}), which shares the ROM/debug serial console.`,
      });
    }
  }

  for (const [pin, roles] of rolesByPin.entries()) {
    if (roles.length > 1) {
      const names = roles.map((r) => HW_PIN_ROLE_LABELS[r]).join(', ');
      errors.push({
        severity: 'error',
        code: 'PIN_CONFLICT',
        field: roles[0],
        pin,
        message: `Pin conflict on GPIO ${pin}: assigned to ${names}.`,
      });
    }
  }

  return {
    valid: errors.length === 0,
    errors,
    warnings,
  };
}

/**
 * IEEE 802.3 CRC-32 (reflected polynomial 0xEDB88320, init 0xFFFFFFFF, xorout 0xFFFFFFFF).
 */
const CRC32_TABLE = (() => {
  const table = new Uint32Array(256);
  for (let i = 0; i < 256; i++) {
    let c = i;
    for (let k = 0; k < 8; k++) {
      c = (c & 1) !== 0 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    }
    table[i] = c >>> 0;
  }
  return table;
})();

export function crc32Ieee(data: Uint8Array, length = data.byteLength): number {
  let crc = 0xffffffff;
  const end = Math.min(length, data.byteLength);
  for (let i = 0; i < end; i++) {
    crc = CRC32_TABLE[(crc ^ data[i]) & 0xff] ^ (crc >>> 8);
  }
  return (crc ^ 0xffffffff) >>> 0;
}

export function encodeHwConfig64(cfg: HwConfig): Uint8Array {
  const validation = validateHwConfig(cfg);
  if (!validation.valid) {
    throw new VeriKeyError('INVALID_HW_CONFIG', validation.errors[0].message);
  }

  const norm = normalizeHwConfig(cfg);
  const buf = new Uint8Array(HW_CFG_STRUCT_SIZE_V1); // zero-filled (reserved[24..59] = 0x00)
  const view = new DataView(buf.buffer, buf.byteOffset, buf.byteLength);

  buf[0] = HW_CFG_MAGIC_BYTES[0];
  buf[1] = HW_CFG_MAGIC_BYTES[1];
  buf[2] = HW_CFG_MAGIC_BYTES[2];
  buf[3] = HW_CFG_MAGIC_BYTES[3];

  view.setUint16(4, HW_CFG_VERSION_V1, true);
  view.setUint16(6, HW_CFG_STRUCT_SIZE_V1, true);

  let flags = 0;
  if (norm.oledEnabled) flags |= HW_FLAG_OLED_EN;
  if (norm.navEnabled) flags |= HW_FLAG_NAV_EN;
  if (norm.batteryEnabled) flags |= HW_FLAG_BATTERY_EN;
  if (norm.ledEnabled) flags |= HW_FLAG_LED_EN;
  if (norm.ledEnabled && norm.ledActiveLow) flags |= HW_FLAG_LED_ACTIVE_LOW;
  view.setUint32(8, flags >>> 0, true);

  buf[12] = norm.oledHeight;
  buf[13] = norm.oledXOffset;
  buf[14] = norm.oledI2cAddr;
  buf[15] = norm.pinOledSda;
  buf[16] = norm.pinOledScl;
  buf[17] = norm.pinBtnOk;
  buf[18] = norm.pinBtnUp;
  buf[19] = norm.pinBtnDown;
  buf[20] = norm.pinBtnBack;
  buf[21] = norm.pinVbatAdc;
  buf[22] = norm.pinVbusSense;
  buf[23] = norm.pinStatusLed;

  const crc = crc32Ieee(buf, 60);
  view.setUint32(60, crc, true);
  return buf;
}

export function encodeHwConfigPartition(cfg: HwConfig): Uint8Array {
  const block64 = encodeHwConfig64(cfg);
  const partition = new Uint8Array(HW_CFG_PARTITION_SIZE).fill(0xff);
  partition.set(block64, 0);
  return partition;
}

export function decodeHwConfig(bytes: Uint8Array): HwConfig {
  if (bytes.byteLength < HW_CFG_STRUCT_SIZE_V1) {
    throw new VeriKeyError(
      'INVALID_HW_CONFIG',
      `Hardware config buffer too short (${bytes.byteLength} B; expected >= ${HW_CFG_STRUCT_SIZE_V1} B).`,
    );
  }

  if (
    bytes[0] !== HW_CFG_MAGIC_BYTES[0] ||
    bytes[1] !== HW_CFG_MAGIC_BYTES[1] ||
    bytes[2] !== HW_CFG_MAGIC_BYTES[2] ||
    bytes[3] !== HW_CFG_MAGIC_BYTES[3]
  ) {
    throw new VeriKeyError('INVALID_HW_CONFIG', 'Invalid hw_cfg magic (expected VKHC).');
  }

  const view = new DataView(bytes.buffer, bytes.byteOffset, HW_CFG_STRUCT_SIZE_V1);
  const version = view.getUint16(4, true);
  if (version !== HW_CFG_VERSION_V1) {
    throw new VeriKeyError(
      'INVALID_HW_CONFIG',
      `Unsupported hw_cfg version ${version} (expected ${HW_CFG_VERSION_V1}).`,
    );
  }

  const structSize = view.getUint16(6, true);
  if (structSize !== HW_CFG_STRUCT_SIZE_V1) {
    throw new VeriKeyError(
      'INVALID_HW_CONFIG',
      `Invalid hw_cfg struct_size ${structSize} (expected ${HW_CFG_STRUCT_SIZE_V1}).`,
    );
  }

  const storedCrc = view.getUint32(60, true);
  const computedCrc = crc32Ieee(bytes, 60);
  if (storedCrc !== computedCrc) {
    throw new VeriKeyError(
      'INVALID_HW_CONFIG',
      `hw_cfg CRC-32 mismatch (stored 0x${storedCrc.toString(16).padStart(8, '0')}, computed 0x${computedCrc.toString(16).padStart(8, '0')}).`,
    );
  }

  const flags = view.getUint32(8, true);
  if ((flags & ~HW_FLAG_KNOWN_MASK) !== 0) {
    throw new VeriKeyError(
      'INVALID_HW_CONFIG',
      `hw_cfg contains unknown flags (0x${flags.toString(16)}).`,
    );
  }

  const oledEnabled = (flags & HW_FLAG_OLED_EN) !== 0;
  const decoded: HwConfig = {
    oledEnabled,
    navEnabled: (flags & HW_FLAG_NAV_EN) !== 0,
    batteryEnabled: (flags & HW_FLAG_BATTERY_EN) !== 0,
    ledEnabled: (flags & HW_FLAG_LED_EN) !== 0,
    ledActiveLow: (flags & HW_FLAG_LED_ACTIVE_LOW) !== 0,
    oledHeight: !oledEnabled && bytes[12] === 0 ? 32 : bytes[12],
    oledXOffset: bytes[13],
    oledI2cAddr: bytes[14],
    pinOledSda: bytes[15],
    pinOledScl: bytes[16],
    pinBtnOk: bytes[17],
    pinBtnUp: bytes[18],
    pinBtnDown: bytes[19],
    pinBtnBack: bytes[20],
    pinVbatAdc: bytes[21],
    pinVbusSense: bytes[22],
    pinStatusLed: bytes[23],
  };

  const validation = validateHwConfig(decoded);
  if (!validation.valid) {
    throw new VeriKeyError('INVALID_HW_CONFIG', validation.errors[0].message);
  }

  return decoded;
}

export function formatCrc32Hex(crc: number): string {
  return `0x${(crc >>> 0).toString(16).padStart(8, '0')}`;
}

export function formatWiringSummary(cfg: HwConfig): string {
  const controllerName =
    cfg.oledXOffset === 0
      ? 'SSD1306'
      : cfg.oledXOffset === 2
        ? 'SH1106 (x+2)'
        : `Custom (x+${cfg.oledXOffset})`;
  const i2cHex = `0x${cfg.oledI2cAddr.toString(16).toUpperCase().padStart(2, '0')}`;

  const btnOkNote =
    cfg.pinBtnOk === 0
      ? 'Onboard BOOT, active-low'
      : cfg.batteryEnabled
        ? 'Active-low, RTC wake'
        : 'Active-low, internal pull-up';

  const lines: string[] = [
    'USB OTG (Fixed): D- = GPIO19, D+ = GPIO20',
    `BTN_OK         : GPIO${cfg.pinBtnOk} (${btnOkNote})`,
    cfg.oledEnabled
      ? `OLED Display   : 128x${cfg.oledHeight} ${controllerName} @ ${i2cHex} (SDA = GPIO${cfg.pinOledSda}, SCL = GPIO${cfg.pinOledScl})`
      : 'OLED Display   : Disabled',
    cfg.navEnabled
      ? `Nav Buttons    : UP = GPIO${cfg.pinBtnUp}, DOWN = GPIO${cfg.pinBtnDown}, BACK = GPIO${cfg.pinBtnBack}`
      : 'Nav Buttons    : Disabled',
    cfg.batteryEnabled
      ? `Battery Sense  : VBAT_ADC = GPIO${cfg.pinVbatAdc} (ADC1), VBUS_SENSE = GPIO${cfg.pinVbusSense} (RTC)`
      : 'Battery Sense  : Disabled',
    cfg.ledEnabled
      ? `Status LED     : GPIO${cfg.pinStatusLed} (${cfg.ledActiveLow ? 'Active-Low' : 'Active-High'})`
      : 'Status LED     : Disabled',
  ];

  return lines.join('\n');
}
