import fs from 'node:fs';
import path from 'node:path';
import React from 'react';
import { fireEvent, render, screen } from '@testing-library/react';
import { describe, expect, it, vi } from 'vitest';
import { App } from '../../App';
import { ESP_APP_DESC_MAGIC } from '../../protocols/ota-client';
import {
  crc32Ieee,
  decodeHwConfig,
  detectPresetId,
  encodeHwConfig64,
  encodeHwConfigPartition,
  formatCrc32Hex,
  formatWiringSummary,
  getAllowedPinsForRole,
  getPresetConfig,
  HW_CFG_PARTITION_OFFSET,
  HW_CFG_PARTITION_SIZE,
  HW_CFG_PIN_NONE,
  HW_CFG_STRUCT_SIZE_V1,
  isForbiddenEsp32S3Pin,
  validateHwConfig,
  type HwConfig,
} from '../hw-config';
import {
  buildCustomAppSegments,
  buildDiscreteRecoverySegments,
  buildHwConfigOnlySegments,
  DISCRETE_RECOVERY_OFFSETS,
} from '../webserial-flasher';

interface VectorConfigJson {
  oled_enabled: boolean;
  nav_enabled: boolean;
  battery_enabled: boolean;
  led_enabled: boolean;
  led_active_low: boolean;
  oled_height: number;
  oled_x_offset: number;
  oled_i2c_addr: number;
  pin_oled_sda: number;
  pin_oled_scl: number;
  pin_btn_ok: number;
  pin_btn_up: number;
  pin_btn_down: number;
  pin_btn_back: number;
  pin_vbat_adc: number;
  pin_vbus_sense: number;
  pin_status_led: number;
}

interface VectorFileJson {
  schemaVersion: number;
  structSize: number;
  partitionOffset: number;
  partitionSize: number;
  vectors: Array<{
    name: string;
    config: VectorConfigJson;
    crc32: string;
    hex: string;
  }>;
}

function fromVectorConfig(v: VectorConfigJson): HwConfig {
  return {
    oledEnabled: v.oled_enabled,
    navEnabled: v.nav_enabled,
    batteryEnabled: v.battery_enabled,
    ledEnabled: v.led_enabled,
    ledActiveLow: v.led_active_low,
    oledHeight: v.oled_height,
    oledXOffset: v.oled_x_offset,
    oledI2cAddr: v.oled_i2c_addr,
    pinOledSda: v.pin_oled_sda,
    pinOledScl: v.pin_oled_scl,
    pinBtnOk: v.pin_btn_ok,
    pinBtnUp: v.pin_btn_up,
    pinBtnDown: v.pin_btn_down,
    pinBtnBack: v.pin_btn_back,
    pinVbatAdc: v.pin_vbat_adc,
    pinVbusSense: v.pin_vbus_sense,
    pinStatusLed: v.pin_status_led,
  };
}

function toHex(bytes: Uint8Array): string {
  return Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('');
}

function makeValidAppImage(size = 512): Uint8Array {
  const buf = new Uint8Array(size);
  new DataView(buf.buffer).setUint32(0x20, ESP_APP_DESC_MAGIC, true);
  buf.set(new TextEncoder().encode('v2.0.0'), 0x30);
  return buf;
}

const vectorsPath = path.resolve(process.cwd(), '..', 'scripts', 'hw_cfg_vectors.json');
const vectorFile = JSON.parse(fs.readFileSync(vectorsPath, 'utf8')) as VectorFileJson;

describe('hw_cfg v1 Binary Contract & Shared Test Vectors', () => {
  it('matches canonical metadata and encodes all scripts/hw_cfg_vectors.json byte-for-byte with CRC32', () => {
    expect(vectorFile.schemaVersion).toBe(1);
    expect(vectorFile.structSize).toBe(HW_CFG_STRUCT_SIZE_V1);
    expect(vectorFile.partitionOffset).toBe(HW_CFG_PARTITION_OFFSET);
    expect(vectorFile.partitionSize).toBe(HW_CFG_PARTITION_SIZE);
    expect(vectorFile.vectors.length).toBeGreaterThanOrEqual(4);

    for (const vec of vectorFile.vectors) {
      const cfg = fromVectorConfig(vec.config);
      const validation = validateHwConfig(cfg);
      expect(validation.valid, `Vector ${vec.name} should be valid`).toBe(true);
      expect(validation.errors).toEqual([]);

      const encoded64 = encodeHwConfig64(cfg);
      expect(encoded64.byteLength).toBe(64);
      expect(toHex(encoded64), `Hex mismatch for ${vec.name}`).toBe(vec.hex);

      const crc = crc32Ieee(encoded64, 60);
      expect(formatCrc32Hex(crc), `CRC32 mismatch for ${vec.name}`).toBe(vec.crc32);

      // Verify 4096 B partition encoding padded with 0xFF
      const partition = encodeHwConfigPartition(cfg);
      expect(partition.byteLength).toBe(4096);
      expect(toHex(partition.subarray(0, 64))).toBe(vec.hex);
      for (let i = 64; i < 4096; i++) {
        expect(partition[i]).toBe(0xff);
      }

      // Round-trip decode from both 64 B and 4096 B buffers
      expect(decodeHwConfig(encoded64)).toEqual(cfg);
      expect(decodeHwConfig(partition)).toEqual(cfg);
    }
  });

  it('aligns Quick Presets byte-for-byte with canonical vectors and detects preset identity', () => {
    for (const id of ['bare-devkit', 'breadboard-oled64', 'full-lipo-oled32'] as const) {
      const vec = vectorFile.vectors.find((v) => v.name === id);
      expect(vec).toBeDefined();
      const presetCfg = getPresetConfig(id);
      expect(toHex(encodeHwConfig64(presetCfg))).toBe(vec!.hex);
      expect(detectPresetId(presetCfg)).toBe(id);
    }

    const customVec = vectorFile.vectors.find((v) => v.name === 'custom-sh1106-led');
    expect(customVec).toBeDefined();
    expect(detectPresetId(fromVectorConfig(customVec!.config))).toBe('custom');
  });

  it('rejects malformed headers, corrupted CRC32, unknown flags, and handles non-zero byteOffset', () => {
    const valid = encodeHwConfig64(getPresetConfig('bare-devkit'));

    // Non-zero byteOffset subarray decodes cleanly
    const padded = new Uint8Array(80);
    padded.set(valid, 8);
    expect(decodeHwConfig(padded.subarray(8, 72))).toEqual(getPresetConfig('bare-devkit'));

    // Too short
    expect(() => decodeHwConfig(valid.subarray(0, 63))).toThrow(/too short/i);

    // Bad magic
    const badMagic = new Uint8Array(valid);
    badMagic[0] = 0x00;
    expect(() => decodeHwConfig(badMagic)).toThrow(/magic/i);

    // Bad version
    const badVersion = new Uint8Array(valid);
    new DataView(badVersion.buffer).setUint16(4, 2, true);
    new DataView(badVersion.buffer).setUint32(60, crc32Ieee(badVersion, 60), true);
    expect(() => decodeHwConfig(badVersion)).toThrow(/version/i);

    // Bad struct_size
    const badSize = new Uint8Array(valid);
    new DataView(badSize.buffer).setUint16(6, 32, true);
    new DataView(badSize.buffer).setUint32(60, crc32Ieee(badSize, 60), true);
    expect(() => decodeHwConfig(badSize)).toThrow(/struct_size/i);

    // Corrupted payload -> CRC mismatch
    const badCrc = new Uint8Array(valid);
    badCrc[17] ^= 0x01;
    expect(() => decodeHwConfig(badCrc)).toThrow(/CRC-32 mismatch/i);

    // Unknown flag bits with valid CRC
    const badFlags = new Uint8Array(valid);
    new DataView(badFlags.buffer).setUint32(8, 1 << 5, true);
    new DataView(badFlags.buffer).setUint32(60, crc32Ieee(badFlags, 60), true);
    expect(() => decodeHwConfig(badFlags)).toThrow(/unknown flags/i);
  });
});

describe('ESP32-S3 GPIO Safety Validator', () => {
  it('rejects all forbidden ESP32-S3 pins (3, 19, 20, 26..37, 45, 46, > 48, < 0)', () => {
    const forbiddenPins = [
      -1,
      3,
      19,
      20,
      26,
      27,
      28,
      29,
      30,
      31,
      32,
      33,
      34,
      35,
      36,
      37,
      45,
      46,
      49,
      100,
    ];
    for (const pin of forbiddenPins) {
      expect(isForbiddenEsp32S3Pin(pin), `Pin ${pin} should be forbidden`).toBe(true);
      const cfg: HwConfig = { ...getPresetConfig('bare-devkit'), pinBtnOk: pin };
      const res = validateHwConfig(cfg);
      expect(res.valid, `BTN_OK=${pin} must fail validation`).toBe(false);
      expect(res.errors.some((e) => e.code === 'FORBIDDEN_PIN')).toBe(true);
      expect(() => encodeHwConfig64(cfg)).toThrow();
    }
  });

  it('enforces BTN_OK mandatory and battery-mode RTC rules', () => {
    // 0xFF rejected
    const noneBtn = { ...getPresetConfig('bare-devkit'), pinBtnOk: HW_CFG_PIN_NONE };
    expect(validateHwConfig(noneBtn).valid).toBe(false);

    // GPIO0 allowed without battery
    const bootBtn = { ...getPresetConfig('bare-devkit'), pinBtnOk: 0, batteryEnabled: false };
    expect(validateHwConfig(bootBtn).valid).toBe(true);

    // GPIO0 rejected with battery
    const bootWithBatt: HwConfig = {
      ...getPresetConfig('full-lipo-oled32'),
      pinBtnOk: 0,
    };
    const resBootBatt = validateHwConfig(bootWithBatt);
    expect(resBootBatt.valid).toBe(false);
    expect(resBootBatt.errors.some((e) => e.code === 'PIN_ROLE' && e.field === 'pinBtnOk')).toBe(
      true,
    );

    // Non-RTC GPIO38 allowed without battery, rejected with battery
    expect(
      validateHwConfig({ ...getPresetConfig('bare-devkit'), pinBtnOk: 38 }).valid,
    ).toBe(true);
    expect(
      validateHwConfig({ ...getPresetConfig('full-lipo-oled32'), pinBtnOk: 38 }).valid,
    ).toBe(false);
  });

  it('enforces OLED parameters, Nav-requires-OLED, Battery ADC1/RTC, and LED rules', () => {
    // Nav without OLED
    const navNoOled: HwConfig = {
      ...getPresetConfig('bare-devkit'),
      oledEnabled: false,
      navEnabled: true,
      pinBtnUp: 2,
      pinBtnDown: 4,
      pinBtnBack: 7,
    };
    const navRes = validateHwConfig(navNoOled);
    expect(navRes.valid).toBe(false);
    expect(navRes.errors.some((e) => e.code === 'NAV_WITHOUT_OLED')).toBe(true);

    // Invalid OLED height, xOffset, i2cAddr, and GPIO0/0xFF SDA/SCL
    const baseOled = getPresetConfig('breadboard-oled64');
    expect(validateHwConfig({ ...baseOled, oledHeight: 48 }).valid).toBe(false);
    expect(validateHwConfig({ ...baseOled, oledXOffset: 5 }).valid).toBe(false);
    expect(validateHwConfig({ ...baseOled, oledI2cAddr: 0x3e }).valid).toBe(false);
    expect(validateHwConfig({ ...baseOled, pinOledSda: 0 }).valid).toBe(false);
    expect(validateHwConfig({ ...baseOled, pinOledScl: HW_CFG_PIN_NONE }).valid).toBe(false);

    // Valid xOffset boundaries 0..4 and 0x3D
    for (const xOffset of [0, 1, 2, 3, 4]) {
      expect(validateHwConfig({ ...baseOled, oledXOffset: xOffset, oledI2cAddr: 0x3d }).valid).toBe(
        true,
      );
    }

    // Nav button invalid pins
    expect(validateHwConfig({ ...baseOled, pinBtnUp: 0 }).valid).toBe(false);
    expect(validateHwConfig({ ...baseOled, pinBtnDown: 19 }).valid).toBe(false);
    expect(validateHwConfig({ ...baseOled, pinBtnBack: HW_CFG_PIN_NONE }).valid).toBe(false);

    // Battery ADC1 (1..10 excl 3) and VBUS RTC (1..21 excl 3, 19, 20)
    const baseBatt = getPresetConfig('full-lipo-oled32');
    expect(validateHwConfig({ ...baseBatt, pinVbatAdc: 11 }).valid).toBe(false);
    expect(validateHwConfig({ ...baseBatt, pinVbatAdc: 3 }).valid).toBe(false);
    expect(validateHwConfig({ ...baseBatt, pinVbatAdc: 0 }).valid).toBe(false);
    expect(validateHwConfig({ ...baseBatt, pinVbatAdc: 10 }).valid).toBe(true);
    expect(validateHwConfig({ ...baseBatt, pinVbusSense: 22 }).valid).toBe(false);
    expect(validateHwConfig({ ...baseBatt, pinVbusSense: 20 }).valid).toBe(false);
    expect(validateHwConfig({ ...baseBatt, pinVbusSense: 21 }).valid).toBe(true);

    // Status LED
    expect(
      validateHwConfig({ ...getPresetConfig('bare-devkit'), ledEnabled: true, pinStatusLed: 0 })
        .valid,
    ).toBe(false);
    expect(
      validateHwConfig({
        ...getPresetConfig('bare-devkit'),
        ledEnabled: true,
        pinStatusLed: HW_CFG_PIN_NONE,
      }).valid,
    ).toBe(false);
    expect(
      validateHwConfig({ ...getPresetConfig('bare-devkit'), ledEnabled: true, pinStatusLed: 48 })
        .valid,
    ).toBe(true);
  });

  it('detects duplicate pins across enabled roles, ignores disabled roles, and warns on UART0 (43/44)', () => {
    // Duplicate pin among enabled roles
    const conflict = { ...getPresetConfig('breadboard-oled64'), pinBtnUp: 8 };
    const conflictRes = validateHwConfig(conflict);
    expect(conflictRes.valid).toBe(false);
    expect(conflictRes.errors.some((e) => e.code === 'PIN_CONFLICT' && e.pin === 8)).toBe(true);

    // Disabled role leftover pin must NOT conflict and must encode as 0xFF
    const disabledLeftover: HwConfig = {
      ...getPresetConfig('bare-devkit'),
      oledEnabled: false,
      pinOledSda: 0,
      pinBtnOk: 0,
    };
    expect(validateHwConfig(disabledLeftover).valid).toBe(true);
    const encoded = encodeHwConfig64(disabledLeftover);
    expect(encoded[15]).toBe(HW_CFG_PIN_NONE);

    // UART0 console pins 43 & 44 produce non-blocking warnings
    const uartWarnCfg: HwConfig = {
      ...getPresetConfig('bare-devkit'),
      oledEnabled: true,
      pinOledSda: 43,
      pinOledScl: 44,
    };
    const warnRes = validateHwConfig(uartWarnCfg);
    expect(warnRes.valid).toBe(true);
    expect(warnRes.errors).toEqual([]);
    expect(warnRes.warnings).toHaveLength(2);
    expect(warnRes.warnings.every((w) => w.code === 'UART0_CONSOLE_WARNING')).toBe(true);
  });

  it('returns role-filtered GPIO option lists with zero forbidden pins', () => {
    expect(getAllowedPinsForRole('pinVbatAdc')).toEqual([1, 2, 4, 5, 6, 7, 8, 9, 10]);
    expect(getAllowedPinsForRole('pinVbusSense')).toEqual([
      1, 2, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 21,
    ]);
    expect(getAllowedPinsForRole('pinBtnOk', { batteryEnabled: true })).toEqual(
      getAllowedPinsForRole('pinVbusSense'),
    );
    expect(getAllowedPinsForRole('pinBtnOk', { batteryEnabled: false })[0]).toBe(0);
    for (const role of [
      'pinOledSda',
      'pinOledScl',
      'pinBtnOk',
      'pinBtnUp',
      'pinBtnDown',
      'pinBtnBack',
      'pinVbatAdc',
      'pinVbusSense',
      'pinStatusLed',
    ] as const) {
      const pins = getAllowedPinsForRole(role, { batteryEnabled: false });
      expect(pins.every((p) => !isForbiddenEsp32S3Pin(p))).toBe(true);
    }
  });
});

describe('WebSerial Flasher hw_cfg Segments & Wiring Summary', () => {
  it('builds 0x460000 hw_cfg-only and combined recovery segments cleanly', () => {
    expect(DISCRETE_RECOVERY_OFFSETS.hwConfig).toBe(0x460000);

    const hwPart = encodeHwConfigPartition(getPresetConfig('full-lipo-oled32'));
    const onlySegs = buildHwConfigOnlySegments(hwPart);
    expect(onlySegs).toHaveLength(1);
    expect(onlySegs[0].address).toBe(0x460000);
    expect(onlySegs[0].label).toBe('hw_cfg');
    expect(onlySegs[0].data.byteLength).toBe(4096);

    // Rejects wrong length (64 B instead of 4096 B) and corrupted partition
    const raw64 = encodeHwConfig64(getPresetConfig('bare-devkit'));
    expect(() => buildHwConfigOnlySegments(raw64)).toThrow(/4096/);
    const corrupt = new Uint8Array(hwPart);
    corrupt[0] = 0x00;
    expect(() => buildHwConfigOnlySegments(corrupt)).toThrow(/magic/i);

    // Discrete recovery with optional hwConfig
    const app = makeValidAppImage();
    const combined = buildDiscreteRecoverySegments({
      bootloader: new Uint8Array(32),
      partitionTable: new Uint8Array(32),
      app,
      hwConfig: hwPart,
    });
    expect(combined.map((s) => s.address)).toEqual([0x0, 0x10000, 0x18000, 0x20000, 0x460000]);
    expect(combined[4].label).toBe('hw_cfg');

    // Custom app with optional hwConfig
    const customWithHw = buildCustomAppSegments(app, undefined, hwPart);
    expect(customWithHw.map((s) => s.address)).toEqual([0x18000, 0x20000, 0x460000]);
  });

  it('formats a readable wiring summary for headless and full hardware profiles', () => {
    const bareSummary = formatWiringSummary(getPresetConfig('bare-devkit'));
    expect(bareSummary).toContain('GPIO0 (Onboard BOOT');
    expect(bareSummary).toContain('OLED Display   : Disabled');

    const fullSummary = formatWiringSummary(getPresetConfig('full-lipo-oled32'));
    expect(fullSummary).toContain('128x32 SSD1306 @ 0x3C (SDA = GPIO8, SCL = GPIO9)');
    expect(fullSummary).toContain('UP = GPIO2, DOWN = GPIO4, BACK = GPIO7');
    expect(fullSummary).toContain('VBAT_ADC = GPIO5 (ADC1), VBUS_SENSE = GPIO6 (RTC)');
  });

  it('renders Hardware Configuration panel in FirmwareView with presets, live validation, and flash actions', async () => {
    window.location.hash = '#firmware';
    const fetchSpy = vi
      .spyOn(globalThis, 'fetch')
      .mockResolvedValue(new Response(JSON.stringify({ schemaVersion: 1, releases: [] }), { status: 200 }));
    const origSerial = Object.getOwnPropertyDescriptor(navigator, 'serial');
    Object.defineProperty(navigator, 'serial', { configurable: true, value: {} });

    try {
      render(React.createElement(App));
      await screen.findByText(/No packaged release found/i);

      // Quick Presets visible
      expect(screen.getByRole('button', { name: /Bare Devkit \(Headless\)/i })).toBeInTheDocument();
      expect(
        screen.getByRole('button', { name: /Breadboard OLED 0\.96" \(128x64, USB-C\)/i }),
      ).toBeInTheDocument();
      expect(
        screen.getByRole('button', { name: /Full Handheld \(0\.92" 128x32, LiPo\)/i }),
      ).toBeInTheDocument();
      expect(screen.getByRole('button', { name: /^Custom/i })).toBeInTheDocument();

      // Default bare-devkit CRC-32 matches vector
      expect(screen.getByText('CRC-32 0xb43bf0fa')).toBeInTheDocument();
      expect(screen.getByText('0x460000 hw_cfg')).toBeInTheDocument();

      // Both flash actions present; Config Only is enabled immediately with WebSerial
      const flashBothBtn = screen.getByRole('button', { name: /Flash Firmware \+ Config/i });
      const flashConfigOnlyBtn = screen.getByRole('button', {
        name: /Flash Config Only \(~1s\)/i,
      });
      expect(flashBothBtn).toBeDisabled(); // no manifest release loaded
      expect(flashConfigOnlyBtn).toBeEnabled();

      // Switching to Full Handheld updates CRC-32 and wiring summary
      fireEvent.click(
        screen.getByRole('button', { name: /Full Handheld \(0\.92" 128x32, LiPo\)/i }),
      );
      expect(screen.getByText('CRC-32 0x8b750d7b')).toBeInTheDocument();
      expect(screen.getByTestId('hw-wiring-summary')).toHaveTextContent(
        'VBAT_ADC = GPIO5 (ADC1), VBUS_SENSE = GPIO6 (RTC)',
      );

      // Switching to Bare Devkit then enabling Battery Sense triggers live GPIO0-with-battery error and disables flash
      fireEvent.click(screen.getByRole('button', { name: /Bare Devkit \(Headless\)/i }));
      fireEvent.click(screen.getByRole('switch', { name: /Enable Battery Sense/i }));
      expect(screen.getByTestId('hw-config-error-alert')).toHaveTextContent(
        /GPIO 0 is not allowed when Battery Sense is enabled/i,
      );
      expect(flashConfigOnlyBtn).toBeDisabled();
    } finally {
      if (origSerial) {
        Object.defineProperty(navigator, 'serial', origSerial);
      } else {
        Object.defineProperty(navigator, 'serial', { configurable: true, value: undefined });
      }
      fetchSpy.mockRestore();
      window.location.hash = '';
    }
  });

  it('rejects oversized WebSerial segments that would overflow partition boundaries', () => {
    const validApp = new Uint8Array(0x100);
    new DataView(validApp.buffer).setUint32(0x20, 0xabcd5432, true);
    const oversizedApp = new Uint8Array(0x200001);
    new DataView(oversizedApp.buffer).setUint32(0x20, 0xabcd5432, true);

    expect(() => buildCustomAppSegments(oversizedApp)).toThrow(/exceeds ota_0 capacity/i);
    expect(() =>
      buildDiscreteRecoverySegments({
        bootloader: new Uint8Array(0x10001),
        partitionTable: new Uint8Array(0x1000),
        app: validApp,
      }),
    ).toThrow(/exceeds 0x10000/i);
    expect(() =>
      buildDiscreteRecoverySegments({
        bootloader: new Uint8Array(0x1000),
        partitionTable: new Uint8Array(0x1001),
        app: validApp,
      }),
    ).toThrow(/exceeds 0x1000/i);
  });
});
