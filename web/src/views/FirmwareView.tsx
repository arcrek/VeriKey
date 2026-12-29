import React, { useEffect, useMemo, useRef, useState } from 'react';
import {
  Accordion,
  AccordionDetails,
  AccordionSummary,
  Alert,
  Box,
  Button,
  Card,
  CardContent,
  Chip,
  CircularProgress,
  Collapse,
  Dialog,
  DialogActions,
  DialogContent,
  DialogTitle,
  Divider,
  FormControl,
  FormControlLabel,
  InputLabel,
  LinearProgress,
  Link,
  MenuItem,
  Select,
  Stack,
  Switch,
  TextField,
  ToggleButton,
  ToggleButtonGroup,
  Typography,
} from '@mui/material';
import CheckCircleIcon from '@mui/icons-material/CheckCircle';
import DownloadIcon from '@mui/icons-material/Download';
import ExpandMoreIcon from '@mui/icons-material/ExpandMore';
import MemoryIcon from '@mui/icons-material/Memory';
import TuneIcon from '@mui/icons-material/Tune';
import UploadFileIcon from '@mui/icons-material/UploadFile';
import VerifiedUserIcon from '@mui/icons-material/VerifiedUser';
import WarningAmberIcon from '@mui/icons-material/WarningAmber';
import {
  detectPresetId,
  encodeHwConfig64,
  encodeHwConfigPartition,
  formatCrc32Hex,
  formatPinOptionLabel,
  formatWiringSummary,
  getAllowedPinsForRole,
  getPresetConfig,
  HW_CFG_PIN_NONE,
  HW_PRESETS,
  validateHwConfig,
  type HwConfig,
  type HwPinRole,
  type HwPresetId,
} from '../flasher/hw-config';
import type { WebSerialFlashProgress } from '../flasher/webserial-flasher';
import {
  fetchFirmwareManifest,
  performOtaUpdate,
  validateAppImage,
  type FirmwareManifest,
  type FirmwareRelease,
  type OtaProgress,
} from '../protocols/ota-client';
import { useDevice } from '../state/DeviceContext';
import { M3_MOTION, M3_SHAPE, monoMetaSx } from '../theme/m3-theme';

async function fetchBinary(relativePath: string): Promise<Uint8Array> {
  const res = await fetch(`./firmware/${relativePath}`, { cache: 'no-store' });
  if (!res.ok) {
    throw new Error(`Failed to download ${relativePath} (${res.status})`);
  }
  return new Uint8Array(await res.arrayBuffer());
}

interface GpioSelectProps {
  id: string;
  label: string;
  role: HwPinRole;
  value: number;
  hwConfig: HwConfig;
  error?: boolean;
  disabled?: boolean;
  onChange: (pin: number) => void;
}

const GpioSelect: React.FC<GpioSelectProps> = ({
  id,
  label,
  role,
  value,
  hwConfig,
  error = false,
  disabled = false,
  onChange,
}) => {
  const allowedPins = useMemo(
    () => getAllowedPinsForRole(role, hwConfig),
    [role, hwConfig.batteryEnabled],
  );
  const currentIsAllowed = allowedPins.includes(value);

  return (
    <FormControl size="small" fullWidth error={error} disabled={disabled}>
      <InputLabel id={`${id}-label`}>{label}</InputLabel>
      <Select
        labelId={`${id}-label`}
        id={id}
        label={label}
        value={value}
        onChange={(e) => onChange(Number(e.target.value))}
        sx={monoMetaSx}
      >
        {!currentIsAllowed && (
          <MenuItem value={value} sx={monoMetaSx}>
            {`${formatPinOptionLabel(value, role)} (Invalid)`}
          </MenuItem>
        )}
        {allowedPins.map((pin) => (
          <MenuItem key={pin} value={pin} sx={monoMetaSx}>
            {formatPinOptionLabel(pin, role)}
          </MenuItem>
        ))}
      </Select>
    </FormControl>
  );
};

const COMPACT_SEGMENTED_SX = {
  '& .MuiToggleButton-root': {
    minHeight: 44,
    px: 1.5,
    py: 0.75,
  },
} as const;

const PRESET_CARD_SX = (active: boolean) =>
  ({
    justifyContent: 'flex-start',
    alignItems: 'flex-start',
    textAlign: 'left',
    borderRadius: M3_SHAPE.md,
    py: 1.5,
    px: 2,
    border: '1px solid',
    borderColor: active
      ? 'var(--mui-palette-m3-primary)'
      : 'var(--mui-palette-m3-outlineVariant)',
    bgcolor: active
      ? 'var(--mui-palette-m3-secondaryContainer)'
      : 'var(--mui-palette-m3-surfaceContainerLowest)',
    color: active
      ? 'var(--mui-palette-m3-onSecondaryContainer)'
      : 'var(--mui-palette-m3-onSurface)',
    '&:hover': {
      borderColor: active
        ? 'var(--mui-palette-m3-primary)'
        : 'var(--mui-palette-m3-outline)',
      bgcolor: active
        ? 'color-mix(in srgb, var(--mui-palette-m3-onSecondaryContainer) 8%, var(--mui-palette-m3-secondaryContainer))'
        : 'var(--mui-palette-m3-surfaceContainerDefault)',
    },
    '&:active:not(:disabled)': {
      bgcolor: active
        ? 'color-mix(in srgb, var(--mui-palette-m3-onSecondaryContainer) 12%, var(--mui-palette-m3-secondaryContainer))'
        : 'color-mix(in srgb, var(--mui-palette-m3-onSurface) 8%, var(--mui-palette-m3-surfaceContainerDefault))',
    },
  }) as const;

const MODULE_PANEL_SX = {
  p: 2,
  borderRadius: M3_SHAPE.md,
  border: '1px solid var(--mui-palette-m3-outlineVariant)',
  bgcolor: 'var(--mui-palette-m3-surfaceContainerLowest)',
  transition: `border-color ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}`,
} as const;

export const FirmwareView: React.FC = () => {
  const {
    transport,
    connected,
    otaInfo,
    isWebSerialSupported,
    refreshOtaInfo,
    showSnackbar,
    reportError,
  } = useDevice();

  const [mode, setMode] = useState<'ota' | 'serial'>(connected ? 'ota' : 'serial');
  const [manifest, setManifest] = useState<FirmwareManifest | null>(null);
  const [selectedRelease, setSelectedRelease] = useState<FirmwareRelease | null>(null);

  // Path A: WebUSB Dual-OTA
  const [customAppBytes, setCustomAppBytes] = useState<Uint8Array | null>(null);
  const [customAppName, setCustomAppName] = useState<string>('');
  const [customAppVersion, setCustomAppVersion] = useState<string | null>(null);
  const [customAppError, setCustomAppError] = useState<string | null>(null);
  const [customSigBytes, setCustomSigBytes] = useState<Uint8Array | null>(null);
  const [customSigName, setCustomSigName] = useState<string>('');
  const [otaRunning, setOtaRunning] = useState(false);
  const [otaProgress, setOtaProgress] = useState<OtaProgress | null>(null);
  const [otaRebooting, setOtaRebooting] = useState(false);
  const otaAbortRef = useRef<AbortController | null>(null);
  const otaAppInputRef = useRef<HTMLInputElement | null>(null);
  const otaSigInputRef = useRef<HTMLInputElement | null>(null);
  const serialAppInputRef = useRef<HTMLInputElement | null>(null);
  const mergedInputRef = useRef<HTMLInputElement | null>(null);
  const flasherModuleRef = useRef<Promise<typeof import('../flasher/webserial-flasher')> | null>(null);

  const loadFlasherModule = () => {
    if (!flasherModuleRef.current) {
      flasherModuleRef.current = import('../flasher/webserial-flasher');
    }
    return flasherModuleRef.current;
  };

  useEffect(() => {
    if (mode === 'serial') {
      void loadFlasherModule().catch(() => {
        flasherModuleRef.current = null;
      });
    }
  }, [mode]);

  // Path B: WebSerial Recovery & Universal Hardware Configurator
  const [hwConfig, setHwConfig] = useState<HwConfig>(() => getPresetConfig('bare-devkit'));
  const [presetId, setPresetId] = useState<HwPresetId>('bare-devkit');
  const [serialCustomApp, setSerialCustomApp] = useState<Uint8Array | null>(null);
  const [serialCustomAppName, setSerialCustomAppName] = useState('');
  const [serialCustomError, setSerialCustomError] = useState<string | null>(null);
  const [mergedFileBytes, setMergedFileBytes] = useState<Uint8Array | null>(null);
  const [mergedFileName, setMergedFileName] = useState('');
  const [wipeDialogOpen, setWipeDialogOpen] = useState(false);
  const [wipeConfirm, setWipeConfirm] = useState('');
  const cancelWipeRef = useRef<HTMLButtonElement | null>(null);
  const [flashing, setFlashing] = useState(false);
  const [flashProgress, setFlashProgress] = useState<WebSerialFlashProgress | null>(null);
  const [flashLogs, setFlashLogs] = useState<string[]>([]);

  const hwValidation = useMemo(() => validateHwConfig(hwConfig), [hwConfig]);
  const hwWiringSummary = useMemo(() => formatWiringSummary(hwConfig), [hwConfig]);
  const hwCrc32Hex = useMemo(() => {
    if (!hwValidation.valid) return null;
    try {
      const block = encodeHwConfig64(hwConfig);
      const crc = new DataView(block.buffer, block.byteOffset, block.byteLength).getUint32(
        60,
        true,
      );
      return formatCrc32Hex(crc);
    } catch {
      return null;
    }
  }, [hwConfig, hwValidation.valid]);

  const errorFields = useMemo(() => {
    const set = new Set<string>();
    for (const issue of hwValidation.errors) {
      if (issue.field) set.add(issue.field);
      if (issue.code === 'PIN_CONFLICT' && issue.pin !== undefined) {
        const pin = issue.pin;
        if (hwConfig.pinBtnOk === pin) set.add('pinBtnOk');
        if (hwConfig.oledEnabled && hwConfig.pinOledSda === pin) set.add('pinOledSda');
        if (hwConfig.oledEnabled && hwConfig.pinOledScl === pin) set.add('pinOledScl');
        if (hwConfig.navEnabled && hwConfig.pinBtnUp === pin) set.add('pinBtnUp');
        if (hwConfig.navEnabled && hwConfig.pinBtnDown === pin) set.add('pinBtnDown');
        if (hwConfig.navEnabled && hwConfig.pinBtnBack === pin) set.add('pinBtnBack');
        if (hwConfig.batteryEnabled && hwConfig.pinVbatAdc === pin) set.add('pinVbatAdc');
        if (hwConfig.batteryEnabled && hwConfig.pinVbusSense === pin) set.add('pinVbusSense');
        if (hwConfig.ledEnabled && hwConfig.pinStatusLed === pin) set.add('pinStatusLed');
      }
    }
    return set;
  }, [hwValidation.errors, hwConfig]);

  const updateHwConfig = (updater: (prev: HwConfig) => HwConfig) => {
    setHwConfig((prev) => {
      const next = updater(prev);
      setPresetId(detectPresetId(next));
      return next;
    });
  };

  const handleSelectPreset = (nextPreset: HwPresetId) => {
    if (nextPreset === 'custom') {
      setPresetId('custom');
      return;
    }
    setHwConfig(getPresetConfig(nextPreset));
    setPresetId(nextPreset);
  };

  const handleToggleOled = (enabled: boolean) => {
    updateHwConfig((prev) => ({
      ...prev,
      oledEnabled: enabled,
      navEnabled: enabled ? prev.navEnabled : false,
      oledHeight: enabled && prev.oledHeight !== 32 && prev.oledHeight !== 64 ? 64 : prev.oledHeight,
      pinOledSda: enabled && prev.pinOledSda === HW_CFG_PIN_NONE ? 8 : prev.pinOledSda,
      pinOledScl: enabled && prev.pinOledScl === HW_CFG_PIN_NONE ? 9 : prev.pinOledScl,
    }));
  };

  const handleToggleNav = (enabled: boolean) => {
    updateHwConfig((prev) => ({
      ...prev,
      navEnabled: enabled,
      pinBtnUp: enabled && prev.pinBtnUp === HW_CFG_PIN_NONE ? 2 : prev.pinBtnUp,
      pinBtnDown: enabled && prev.pinBtnDown === HW_CFG_PIN_NONE ? 4 : prev.pinBtnDown,
      pinBtnBack: enabled && prev.pinBtnBack === HW_CFG_PIN_NONE ? 7 : prev.pinBtnBack,
    }));
  };

  const handleToggleBattery = (enabled: boolean) => {
    updateHwConfig((prev) => ({
      ...prev,
      batteryEnabled: enabled,
      pinVbatAdc: enabled && prev.pinVbatAdc === HW_CFG_PIN_NONE ? 5 : prev.pinVbatAdc,
      pinVbusSense: enabled && prev.pinVbusSense === HW_CFG_PIN_NONE ? 6 : prev.pinVbusSense,
    }));
  };

  const handleToggleLed = (enabled: boolean) => {
    updateHwConfig((prev) => ({
      ...prev,
      ledEnabled: enabled,
      pinStatusLed: enabled && prev.pinStatusLed === HW_CFG_PIN_NONE ? 48 : prev.pinStatusLed,
    }));
  };

  useEffect(() => {
    void fetchFirmwareManifest()
      .then((m) => {
        setManifest(m);
        if (m.releases.length > 0) setSelectedRelease(m.releases[0]);
      })
      .catch(() => {
        setManifest({ schemaVersion: 1, generatedAt: null, releases: [] });
      });
  }, []);

  const handleOtaAppFile = async (file: File | undefined) => {
    if (!file) return;
    const bytes = new Uint8Array(await file.arrayBuffer());
    const check = validateAppImage(bytes);
    if (!check.valid) {
      setCustomAppBytes(null);
      setCustomAppName(file.name);
      setCustomAppVersion(null);
      setCustomAppError(check.reason ?? 'Invalid ESP-IDF app binary.');
      return;
    }
    if (otaInfo && bytes.byteLength > otaInfo.partSize) {
      setCustomAppBytes(null);
      setCustomAppName(file.name);
      setCustomAppVersion(null);
      setCustomAppError(`Binary (${bytes.byteLength} B) exceeds partition size (${otaInfo.partSize} B).`);
      return;
    }
    setCustomAppBytes(bytes);
    setCustomAppName(file.name);
    setCustomAppVersion(check.version);
    setCustomAppError(null);
  };

  const handleOtaSigFile = async (file: File | undefined) => {
    if (!file) return;
    const bytes = new Uint8Array(await file.arrayBuffer());
    if (bytes.byteLength !== 64) {
      setCustomSigBytes(null);
      setCustomSigName(file.name);
      setCustomAppError('Signature file (.sig) must be exactly 64 bytes (Ed25519).');
      return;
    }
    setCustomSigBytes(bytes);
    setCustomSigName(file.name);
    setCustomAppError(null);
  };

  const handleStartOta = async () => {
    setOtaRunning(true);
    setOtaProgress(null);
    setOtaRebooting(false);
    const controller = new AbortController();
    otaAbortRef.current = controller;
    try {
      let appBytes = customAppBytes;
      let sigBytes = customSigBytes;
      if (!appBytes && selectedRelease) {
        appBytes = await fetchBinary(selectedRelease.app.file);
        sigBytes = selectedRelease.signature
          ? await fetchBinary(selectedRelease.signature.file)
          : new Uint8Array(64);
      }
      if (!appBytes || !sigBytes) {
        throw new Error('Select a release or provide both .bin and 64-byte .sig files.');
      }
      await performOtaUpdate(transport, appBytes, sigBytes, {
        signal: controller.signal,
        onProgress: (p) => setOtaProgress(p),
      });
      setOtaRebooting(true);
      await refreshOtaInfo();
      showSnackbar('Firmware update committed. VeriKey is rebooting into the new slot.');
    } catch (err) {
      reportError(err);
    } finally {
      setOtaRunning(false);
      setOtaRebooting(false);
      otaAbortRef.current = null;
    }
  };

  const handleAbortOta = async () => {
    otaAbortRef.current?.abort();
    await transport.otaAbort().catch(() => {});
    showSnackbar('Firmware update aborted.');
  };

  const handleSerialCustomAppFile = async (file: File | undefined) => {
    if (!file) return;
    const bytes = new Uint8Array(await file.arrayBuffer());
    const check = validateAppImage(bytes);
    if (!check.valid) {
      setSerialCustomApp(null);
      setSerialCustomAppName(file.name);
      setSerialCustomError(check.reason ?? 'Invalid ESP-IDF app binary.');
      return;
    }
    setSerialCustomApp(bytes);
    setSerialCustomAppName(file.name);
    setSerialCustomError(null);
  };

  const handleDiscreteRecoveryFlash = async () => {
    setFlashing(true);
    setFlashLogs([]);
    setFlashProgress(null);
    try {
      const hwConfigPartition = encodeHwConfigPartition(hwConfig);
      const { buildCustomAppSegments, buildDiscreteRecoverySegments, flashViaWebSerial } =
        await loadFlasherModule();
      if (serialCustomApp) {
        const segments = buildCustomAppSegments(serialCustomApp, undefined, hwConfigPartition);
        await flashViaWebSerial(segments, {
          onLog: (line) => setFlashLogs((prev) => [...prev.slice(-100), line]),
          onProgress: (p) => setFlashProgress(p),
        });
        showSnackbar('Custom app (0x20000) and hw_cfg (0x460000) flashed with NVS preserved.');
        return;
      }
      if (
        !selectedRelease ||
        !selectedRelease.bootloader ||
        !selectedRelease.partitionTable
      ) {
        throw new Error('No discrete recovery release available. Select a custom app .bin instead.');
      }
      const [bootloader, partitionTable, app, otaDataInitial] = await Promise.all([
        fetchBinary(selectedRelease.bootloader.file),
        fetchBinary(selectedRelease.partitionTable.file),
        fetchBinary(selectedRelease.app.file),
        selectedRelease.otaDataInitial
          ? fetchBinary(selectedRelease.otaDataInitial.file)
          : Promise.resolve(undefined),
      ]);
      const segments = buildDiscreteRecoverySegments({
        bootloader,
        partitionTable,
        otaDataInitial,
        app,
        hwConfig: hwConfigPartition,
      });
      await flashViaWebSerial(segments, {
        onLog: (line) => setFlashLogs((prev) => [...prev.slice(-100), line]),
        onProgress: (p) => setFlashProgress(p),
      });
      showSnackbar('Firmware and hardware config (0x460000) flashed with NVS preserved.');
    } catch (err) {
      reportError(err);
    } finally {
      setFlashing(false);
    }
  };

  const handleFlashHwConfigOnly = async () => {
    setFlashing(true);
    setFlashLogs([]);
    setFlashProgress(null);
    try {
      const hwConfigPartition = encodeHwConfigPartition(hwConfig);
      const { buildHwConfigOnlySegments, flashViaWebSerial } = await loadFlasherModule();
      const segments = buildHwConfigOnlySegments(hwConfigPartition);
      await flashViaWebSerial(segments, {
        onLog: (line) => setFlashLogs((prev) => [...prev.slice(-100), line]),
        onProgress: (p) => setFlashProgress(p),
      });
      showSnackbar('Hardware config flashed to 0x460000 (firmware, NVS & passkeys preserved).');
    } catch (err) {
      reportError(err);
    } finally {
      setFlashing(false);
    }
  };

  const handleMergedWipeFlash = async () => {
    setFlashing(true);
    setFlashLogs([]);
    setFlashProgress(null);
    try {
      const { buildMergedWipeSegment, flashViaWebSerial } = await loadFlasherModule();
      let bytes = mergedFileBytes;
      if (!bytes && selectedRelease?.merged) {
        bytes = await fetchBinary(selectedRelease.merged.file);
      }
      if (!bytes) {
        throw new Error('Select a merged 0x0 firmware binary first.');
      }
      const segments = buildMergedWipeSegment(bytes, wipeConfirm);
      await flashViaWebSerial(segments, {
        onLog: (line) => setFlashLogs((prev) => [...prev.slice(-100), line]),
        onProgress: (p) => setFlashProgress(p),
      });
      setWipeConfirm('');
      setWipeDialogOpen(false);
      showSnackbar('Factory wipe & merged 0x0 flash complete.');
    } catch (err) {
      reportError(err);
    } finally {
      setFlashing(false);
    }
  };

  const canStartOta =
    connected &&
    !otaRunning &&
    ((Boolean(customAppBytes) && Boolean(customSigBytes)) || Boolean(selectedRelease));

  return (
    <Stack spacing={3}>
      <Box>
        <Typography variant="h4" component="h1">
          Firmware
        </Typography>
        <Typography variant="body2" color="text.secondary">
          Install Ed25519-signed Dual-OTA updates over WebUSB or recover via WebSerial.
        </Typography>
      </Box>

      {/* Running Firmware Card */}
      <Card>
        <CardContent sx={{ p: 3 }}>
          <Typography variant="subtitle1" component="h2" gutterBottom>
            Running Firmware
          </Typography>
          {connected && otaInfo ? (
            <Stack direction="row" spacing={1.5} flexWrap="wrap" alignItems="center" useFlexGap>
              <Chip label={`Version ${otaInfo.version}`} sx={monoMetaSx} />
              <Chip
                label={`Active Slot: ota_${otaInfo.runningSlot}`}
                sx={{
                  ...monoMetaSx,
                  bgcolor: 'var(--mui-palette-m3-primaryContainer)',
                  color: 'var(--mui-palette-m3-onPrimaryContainer)',
                }}
              />
              <Chip
                label={`Partition: ${Math.round(otaInfo.partSize / 1024)} KiB`}
                sx={monoMetaSx}
              />
              <Chip
                icon={<VerifiedUserIcon />}
                label={
                  otaInfo.sigRequired
                    ? 'Ed25519 Signed OTA Required'
                    : 'Unsigned Dev OTA Allowed'
                }
              />
            </Stack>
          ) : (
            <Typography variant="body2" color="text.secondary">
              Connect VeriKey to inspect running firmware, or use Recovery Flash below.
            </Typography>
          )}
        </CardContent>
      </Card>

      {/* Official Release Catalog (Same-Origin ./firmware/manifest.json — downloadable on all browsers) */}
      <Card>
        <CardContent sx={{ p: 3 }}>
          <Typography variant="subtitle1" component="h2" gutterBottom>
            Official Releases (Same-Origin)
          </Typography>
          {manifest && manifest.releases.length > 0 ? (
            <Stack spacing={1.5} divider={<Divider />}>
              {manifest.releases.map((rel) => {
                const selected = selectedRelease?.version === rel.version;
                return (
                  <Stack
                    key={rel.version}
                    direction={{ xs: 'column', sm: 'row' }}
                    alignItems={{ sm: 'center' }}
                    justifyContent="space-between"
                    spacing={1.5}
                  >
                    <Box>
                      <Stack direction="row" spacing={1} alignItems="center">
                        <Typography variant="subtitle2" sx={monoMetaSx}>
                          {rel.version}
                        </Typography>
                        <Typography variant="caption" color="text.secondary">
                          {rel.date}
                        </Typography>
                        {rel.app.sha256 && (
                          <Typography variant="caption" sx={monoMetaSx} color="text.secondary">
                            SHA-256: {rel.app.sha256.slice(0, 12)}…
                          </Typography>
                        )}
                      </Stack>
                      {rel.notesUrl && (
                        <Link href={rel.notesUrl} target="_blank" rel="noopener noreferrer" variant="caption">
                          Release notes
                        </Link>
                      )}
                    </Box>
                    <Stack direction="row" spacing={1} flexWrap="wrap" useFlexGap>
                      <Button
                        size="small"
                        variant={selected ? 'contained' : 'outlined'}
                        onClick={() => setSelectedRelease(rel)}
                      >
                        {selected ? 'Selected' : 'Select'}
                      </Button>
                      <Button
                        size="small"
                        variant="outlined"
                        component="a"
                        href={`./firmware/${rel.app.file}`}
                        download
                        startIcon={<DownloadIcon />}
                      >
                        .bin
                      </Button>
                      {rel.signature && (
                        <Button
                          size="small"
                          variant="outlined"
                          component="a"
                          href={`./firmware/${rel.signature.file}`}
                          download
                          startIcon={<DownloadIcon />}
                        >
                          .sig
                        </Button>
                      )}
                    </Stack>
                  </Stack>
                );
              })}
            </Stack>
          ) : (
            <Typography variant="body2" color="text.secondary">
              No packaged release found in <code>./firmware/manifest.json</code> yet. You can upload
              a custom signed <code>.bin</code> + <code>.sig</code> below or use WebSerial recovery.
            </Typography>
          )}
        </CardContent>
      </Card>

      {/* Mode Switcher (M3 SegmentedButton) */}
      <ToggleButtonGroup
        exclusive
        fullWidth
        value={mode}
        onChange={(_e, val) => val && setMode(val)}
        aria-label="Firmware update mode"
        sx={{
          '& .MuiToggleButton-root': {
            minHeight: 48,
            px: { xs: 1.5, sm: 2.5 },
            py: 1,
          },
        }}
      >
        <ToggleButton value="ota">In-App Update (WebUSB Dual-OTA)</ToggleButton>
        <ToggleButton value="serial">Initial / Recovery Flash (WebSerial)</ToggleButton>
      </ToggleButtonGroup>

      {/* Path A: WebUSB Dual-OTA */}
      {mode === 'ota' && (
        <Card>
          <CardContent sx={{ p: 3 }}>
            <Stack spacing={2.5}>
              <Box>
                <Typography variant="h6" component="h2">
                  In-App Update (WebUSB Dual-OTA)
                </Typography>
                <Typography variant="body2" color="text.secondary">
                  Safely writes to the inactive OTA slot (<code>ota_0 ↔ ota_1</code>) and preserves{' '}
                  <code>canokey_lfs</code> (all Passkeys and 2FA accounts).
                </Typography>
              </Box>

              {/* Custom .bin + .sig Dropzone */}
              <Box
                sx={{
                  p: 2.5,
                  borderRadius: M3_SHAPE.md,
                  border: '1px dashed var(--mui-palette-m3-outline)',
                  bgcolor: 'var(--mui-palette-m3-surfaceContainerLowest)',
                  transition: `border-color ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}`,
                  '&:hover': {
                    borderColor: 'var(--mui-palette-m3-primary)',
                  },
                }}
              >
                <Typography variant="subtitle2" component="h3" gutterBottom>
                  Custom Signed Firmware (.bin + .sig)
                </Typography>
                <Stack direction={{ xs: 'column', sm: 'row' }} spacing={1.5} sx={{ mt: 1 }}>
                  <input
                    ref={otaAppInputRef}
                    type="file"
                    accept=".bin"
                    hidden
                    onChange={(e) => {
                      const f = e.target.files?.[0];
                      e.currentTarget.value = '';
                      void handleOtaAppFile(f);
                    }}
                  />
                  <Button
                    variant="outlined"
                    startIcon={<UploadFileIcon />}
                    onClick={() => otaAppInputRef.current?.click()}
                  >
                    {customAppName || 'Choose App .bin'}
                  </Button>
                  <input
                    ref={otaSigInputRef}
                    type="file"
                    accept=".sig"
                    hidden
                    onChange={(e) => {
                      const f = e.target.files?.[0];
                      e.currentTarget.value = '';
                      void handleOtaSigFile(f);
                    }}
                  />
                  <Button
                    variant="outlined"
                    startIcon={<UploadFileIcon />}
                    onClick={() => otaSigInputRef.current?.click()}
                  >
                    {customSigName || 'Choose Ed25519 .sig'}
                  </Button>
                </Stack>
                {customAppVersion && (
                  <Typography variant="caption" sx={{ ...monoMetaSx, display: 'block', mt: 1 }}>
                    Verified ESP-IDF app magic 0xABCD5432 · Version {customAppVersion}
                  </Typography>
                )}
              </Box>

              {customAppError && <Alert severity="error">{customAppError}</Alert>}

              {otaRunning && otaProgress && (
                <Stack spacing={1}>
                  <Stack direction="row" justifyContent="space-between">
                    <Typography variant="body2">Uploading firmware…</Typography>
                    <Typography variant="caption" sx={monoMetaSx}>
                      chunk {otaProgress.chunkIdx} / {otaProgress.totalChunks} ({otaProgress.percent}%)
                    </Typography>
                  </Stack>
                  <LinearProgress
                    variant="determinate"
                    value={otaProgress.percent}
                    aria-label="OTA upload progress"
                  />
                </Stack>
              )}

              {otaRebooting && (
                <Stack spacing={1}>
                  <Typography variant="body2">
                    VeriKey is rebooting into new slot… waiting for USB reconnect (up to 15s)
                  </Typography>
                  <LinearProgress variant="indeterminate" aria-label="Waiting for reboot" />
                </Stack>
              )}

              <Stack direction={{ xs: 'column', sm: 'row' }} spacing={1.5}>
                <Button
                  variant="contained"
                  disabled={!canStartOta}
                  onClick={() => void handleStartOta()}
                  startIcon={otaRunning ? <CircularProgress size={16} color="inherit" /> : undefined}
                >
                  {otaRunning ? 'Installing…' : 'Install Update'}
                </Button>
                {otaRunning && (
                  <Button
                    variant="outlined"
                    color="error"
                    onClick={() => void handleAbortOta()}
                  >
                    Abort Update
                  </Button>
                )}
              </Stack>
            </Stack>
          </CardContent>
        </Card>
      )}

      {/* Path B: WebSerial Recovery */}
      {mode === 'serial' && (
        <Stack spacing={2.5}>
          {/* Hardware Configuration Panel (hw_cfg v1 @ 0x460000) */}
          <Card>
            <CardContent sx={{ p: 3 }}>
              <Stack spacing={2.5}>
                <Stack
                  direction={{ xs: 'column', sm: 'row' }}
                  spacing={1.5}
                  justifyContent="space-between"
                  alignItems={{ xs: 'flex-start', sm: 'center' }}
                >
                  <Box>
                    <Stack direction="row" spacing={1} alignItems="center">
                      <TuneIcon fontSize="small" color="primary" />
                      <Typography variant="h6" component="h2">
                        Hardware Configuration (ESP32-S3)
                      </Typography>
                    </Stack>
                    <Typography variant="body2" color="text.secondary">
                      Configure OLED, buttons, battery sense, and status LED for the universal
                      ESP32-S3 firmware (written to unencrypted 4 KB <code>hw_cfg</code> partition
                      at <code>0x460000</code>).
                    </Typography>
                  </Box>
                  <Stack direction="row" spacing={1} flexWrap="wrap" useFlexGap>
                    <Chip label="0x460000 · 4096 B" sx={monoMetaSx} />
                    {hwCrc32Hex ? (
                      <Chip
                        label={`CRC-32 ${hwCrc32Hex}`}
                        sx={{
                          ...monoMetaSx,
                          bgcolor: 'var(--mui-palette-m3-primaryContainer)',
                          color: 'var(--mui-palette-m3-onPrimaryContainer)',
                        }}
                      />
                    ) : (
                      <Chip
                        label="Config Invalid"
                        sx={{
                          ...monoMetaSx,
                          bgcolor: 'var(--mui-palette-m3-errorContainer)',
                          color: 'var(--mui-palette-m3-onErrorContainer)',
                        }}
                      />
                    )}
                  </Stack>
                </Stack>

                {/* Quick Presets */}
                <Box>
                  <Typography variant="subtitle2" component="h3" gutterBottom>
                    Quick Presets
                  </Typography>
                  <Box
                    role="group"
                    aria-label="Hardware configuration presets"
                    sx={{
                      display: 'grid',
                      gridTemplateColumns: { xs: '1fr', sm: '1fr 1fr' },
                      gap: 1.25,
                    }}
                  >
                    {HW_PRESETS.map((preset) => {
                      const active = presetId === preset.id;
                      return (
                        <Button
                          key={preset.id}
                          variant="outlined"
                          aria-pressed={active}
                          onClick={() => handleSelectPreset(preset.id)}
                          sx={PRESET_CARD_SX(active)}
                        >
                          <Stack spacing={0.25} sx={{ width: '100%' }}>
                            <Stack
                              direction="row"
                              alignItems="center"
                              justifyContent="space-between"
                              spacing={1}
                            >
                              <Typography variant="subtitle2" component="span">
                                {preset.name}
                              </Typography>
                              {active && (
                                <CheckCircleIcon
                                  fontSize="small"
                                  aria-hidden="true"
                                  sx={{ color: 'var(--mui-palette-m3-primary)', flexShrink: 0 }}
                                />
                              )}
                            </Stack>
                            <Typography variant="caption" color="text.secondary" component="span">
                              {preset.description}
                            </Typography>
                          </Stack>
                        </Button>
                      );
                    })}
                    <Button
                      variant="outlined"
                      aria-pressed={presetId === 'custom'}
                      onClick={() => handleSelectPreset('custom')}
                      sx={PRESET_CARD_SX(presetId === 'custom')}
                    >
                      <Stack spacing={0.25} sx={{ width: '100%' }}>
                        <Stack
                          direction="row"
                          alignItems="center"
                          justifyContent="space-between"
                          spacing={1}
                        >
                          <Typography variant="subtitle2" component="span">
                            Custom
                          </Typography>
                          {presetId === 'custom' && (
                            <CheckCircleIcon
                              fontSize="small"
                              aria-hidden="true"
                              sx={{ color: 'var(--mui-palette-m3-primary)', flexShrink: 0 }}
                            />
                          )}
                        </Stack>
                        <Typography variant="caption" color="text.secondary" component="span">
                          Customize module toggles, OLED controller, and GPIO pinout below.
                        </Typography>
                      </Stack>
                    </Button>
                  </Box>
                </Box>

                {/* Module Configuration Grid */}
                <Box
                  sx={{
                    display: 'grid',
                    gridTemplateColumns: { xs: '1fr', md: '1fr 1fr' },
                    gap: 2,
                  }}
                >
                  {/* OLED Display Module */}
                  <Box sx={MODULE_PANEL_SX}>
                    <Stack spacing={1.75}>
                      <Stack direction="row" justifyContent="space-between" alignItems="center">
                        <Typography variant="subtitle2" component="h3">
                          OLED Display (I2C)
                        </Typography>
                        <FormControlLabel
                          control={
                            <Switch
                              checked={hwConfig.oledEnabled}
                              onChange={(e) => handleToggleOled(e.target.checked)}
                              slotProps={{
                                input: { role: 'switch', 'aria-label': 'Enable OLED Display' },
                              }}
                            />
                          }
                          label={hwConfig.oledEnabled ? 'Enabled' : 'Off'}
                          labelPlacement="start"
                          sx={{ m: 0 }}
                        />
                      </Stack>

                      <Collapse
                        in={hwConfig.oledEnabled}
                        timeout={{ enter: M3_MOTION.durationEnterMs, exit: M3_MOTION.durationExitMs }}
                        unmountOnExit
                      >
                        <Stack spacing={1.5} sx={{ pt: 0.75 }}>
                          <Stack direction={{ xs: 'column', sm: 'row' }} spacing={1.5}>
                            <Box sx={{ flex: 1 }}>
                              <Typography
                                variant="caption"
                                color="text.secondary"
                                display="block"
                                gutterBottom
                              >
                                Resolution
                              </Typography>
                              <ToggleButtonGroup
                                exclusive
                                fullWidth
                                size="small"
                                aria-label="OLED resolution"
                                value={hwConfig.oledHeight}
                                onChange={(_e, val: number | null) => {
                                  if (val !== null) {
                                    updateHwConfig((prev) => ({ ...prev, oledHeight: val }));
                                  }
                                }}
                                sx={COMPACT_SEGMENTED_SX}
                              >
                                <ToggleButton value={32} sx={monoMetaSx}>
                                  128x32
                                </ToggleButton>
                                <ToggleButton value={64} sx={monoMetaSx}>
                                  128x64
                                </ToggleButton>
                              </ToggleButtonGroup>
                            </Box>

                            <Box sx={{ flex: 1 }}>
                              <Typography
                                variant="caption"
                                color="text.secondary"
                                display="block"
                                gutterBottom
                              >
                                Controller
                              </Typography>
                              <ToggleButtonGroup
                                exclusive
                                fullWidth
                                size="small"
                                aria-label="OLED controller"
                                value={hwConfig.oledXOffset}
                                onChange={(_e, val: number | null) => {
                                  if (val !== null) {
                                    updateHwConfig((prev) => ({ ...prev, oledXOffset: val }));
                                  }
                                }}
                                sx={COMPACT_SEGMENTED_SX}
                              >
                                <ToggleButton value={0} sx={monoMetaSx}>
                                  SSD1306
                                </ToggleButton>
                                <ToggleButton value={2} sx={monoMetaSx}>
                                  SH1106
                                </ToggleButton>
                              </ToggleButtonGroup>
                            </Box>
                          </Stack>

                          <Box>
                            <Typography
                              variant="caption"
                              color="text.secondary"
                              display="block"
                              gutterBottom
                            >
                              I2C Address
                            </Typography>
                            <ToggleButtonGroup
                              exclusive
                              fullWidth
                              size="small"
                              aria-label="OLED I2C address"
                              value={hwConfig.oledI2cAddr}
                              onChange={(_e, val: number | null) => {
                                if (val !== null) {
                                  updateHwConfig((prev) => ({ ...prev, oledI2cAddr: val }));
                                }
                              }}
                              sx={COMPACT_SEGMENTED_SX}
                            >
                              <ToggleButton value={0x3c} sx={monoMetaSx}>
                                0x3C
                              </ToggleButton>
                              <ToggleButton value={0x3d} sx={monoMetaSx}>
                                0x3D
                              </ToggleButton>
                            </ToggleButtonGroup>
                          </Box>

                          <Stack direction={{ xs: 'column', sm: 'row' }} spacing={1.5}>
                            <GpioSelect
                              id="hw-pin-oled-sda"
                              label="OLED SDA"
                              role="pinOledSda"
                              value={hwConfig.pinOledSda}
                              hwConfig={hwConfig}
                              error={errorFields.has('pinOledSda')}
                              onChange={(pin) =>
                                updateHwConfig((prev) => ({ ...prev, pinOledSda: pin }))
                              }
                            />
                            <GpioSelect
                              id="hw-pin-oled-scl"
                              label="OLED SCL"
                              role="pinOledScl"
                              value={hwConfig.pinOledScl}
                              hwConfig={hwConfig}
                              error={errorFields.has('pinOledScl')}
                              onChange={(pin) =>
                                updateHwConfig((prev) => ({ ...prev, pinOledScl: pin }))
                              }
                            />
                          </Stack>
                        </Stack>
                      </Collapse>
                      {!hwConfig.oledEnabled && (
                        <Typography variant="caption" color="text.secondary">
                          Headless mode — no I2C OLED initialized.
                        </Typography>
                      )}
                    </Stack>
                  </Box>

                  {/* Buttons Module (BTN_OK + Nav Buttons) */}
                  <Box sx={MODULE_PANEL_SX}>
                    <Stack spacing={1.75}>
                      <Typography variant="subtitle2" component="h3">
                        Buttons (User Presence &amp; Navigation)
                      </Typography>

                      <GpioSelect
                        id="hw-pin-btn-ok"
                        label="BTN_OK (Mandatory)"
                        role="pinBtnOk"
                        value={hwConfig.pinBtnOk}
                        hwConfig={hwConfig}
                        error={errorFields.has('pinBtnOk')}
                        onChange={(pin) =>
                          updateHwConfig((prev) => ({ ...prev, pinBtnOk: pin }))
                        }
                      />

                      <Divider />

                      <Stack direction="row" justifyContent="space-between" alignItems="center">
                        <Box>
                          <Typography variant="subtitle2" component="span">
                            Nav Buttons (UP / DOWN / BACK)
                          </Typography>
                          {!hwConfig.oledEnabled && (
                            <Typography variant="caption" color="text.secondary" display="block">
                              Requires OLED Display
                            </Typography>
                          )}
                        </Box>
                        <FormControlLabel
                          control={
                            <Switch
                              checked={hwConfig.navEnabled}
                              disabled={!hwConfig.oledEnabled}
                              onChange={(e) => handleToggleNav(e.target.checked)}
                              slotProps={{
                                input: {
                                  role: 'switch',
                                  'aria-label': 'Enable Navigation Buttons',
                                },
                              }}
                            />
                          }
                          label={hwConfig.navEnabled ? 'Enabled' : 'Off'}
                          labelPlacement="start"
                          sx={{ m: 0 }}
                        />
                      </Stack>

                      <Collapse
                        in={hwConfig.navEnabled}
                        timeout={{ enter: M3_MOTION.durationEnterMs, exit: M3_MOTION.durationExitMs }}
                        unmountOnExit
                      >
                        <Stack direction={{ xs: 'column', sm: 'row' }} spacing={1.25} sx={{ pt: 0.75 }}>
                          <GpioSelect
                            id="hw-pin-btn-up"
                            label="BTN_UP"
                            role="pinBtnUp"
                            value={hwConfig.pinBtnUp}
                            hwConfig={hwConfig}
                            error={errorFields.has('pinBtnUp')}
                            onChange={(pin) =>
                              updateHwConfig((prev) => ({ ...prev, pinBtnUp: pin }))
                            }
                          />
                          <GpioSelect
                            id="hw-pin-btn-down"
                            label="BTN_DOWN"
                            role="pinBtnDown"
                            value={hwConfig.pinBtnDown}
                            hwConfig={hwConfig}
                            error={errorFields.has('pinBtnDown')}
                            onChange={(pin) =>
                              updateHwConfig((prev) => ({ ...prev, pinBtnDown: pin }))
                            }
                          />
                          <GpioSelect
                            id="hw-pin-btn-back"
                            label="BTN_BACK"
                            role="pinBtnBack"
                            value={hwConfig.pinBtnBack}
                            hwConfig={hwConfig}
                            error={errorFields.has('pinBtnBack')}
                            onChange={(pin) =>
                              updateHwConfig((prev) => ({ ...prev, pinBtnBack: pin }))
                            }
                          />
                        </Stack>
                      </Collapse>
                    </Stack>
                  </Box>

                  {/* Battery Sense Module */}
                  <Box sx={MODULE_PANEL_SX}>
                    <Stack spacing={1.75}>
                      <Stack direction="row" justifyContent="space-between" alignItems="center">
                        <Typography variant="subtitle2" component="h3">
                          Battery Sense (LiPo &amp; Deep Sleep)
                        </Typography>
                        <FormControlLabel
                          control={
                            <Switch
                              checked={hwConfig.batteryEnabled}
                              onChange={(e) => handleToggleBattery(e.target.checked)}
                              slotProps={{
                                input: { role: 'switch', 'aria-label': 'Enable Battery Sense' },
                              }}
                            />
                          }
                          label={hwConfig.batteryEnabled ? 'Enabled' : 'Off'}
                          labelPlacement="start"
                          sx={{ m: 0 }}
                        />
                      </Stack>

                      <Collapse
                        in={hwConfig.batteryEnabled}
                        timeout={{ enter: M3_MOTION.durationEnterMs, exit: M3_MOTION.durationExitMs }}
                        unmountOnExit
                      >
                        <Stack direction={{ xs: 'column', sm: 'row' }} spacing={1.5} sx={{ pt: 0.75 }}>
                          <GpioSelect
                            id="hw-pin-vbat-adc"
                            label="VBAT_ADC (ADC1)"
                            role="pinVbatAdc"
                            value={hwConfig.pinVbatAdc}
                            hwConfig={hwConfig}
                            error={errorFields.has('pinVbatAdc')}
                            onChange={(pin) =>
                              updateHwConfig((prev) => ({ ...prev, pinVbatAdc: pin }))
                            }
                          />
                          <GpioSelect
                            id="hw-pin-vbus-sense"
                            label="VBUS_SENSE (RTC)"
                            role="pinVbusSense"
                            value={hwConfig.pinVbusSense}
                            hwConfig={hwConfig}
                            error={errorFields.has('pinVbusSense')}
                            onChange={(pin) =>
                              updateHwConfig((prev) => ({ ...prev, pinVbusSense: pin }))
                            }
                          />
                        </Stack>
                      </Collapse>
                      {!hwConfig.batteryEnabled && (
                        <Typography variant="caption" color="text.secondary">
                          USB-C bus-powered mode — deep sleep &amp; VBAT ADC disabled.
                        </Typography>
                      )}
                    </Stack>
                  </Box>

                  {/* Status LED Module */}
                  <Box sx={MODULE_PANEL_SX}>
                    <Stack spacing={1.75}>
                      <Stack direction="row" justifyContent="space-between" alignItems="center">
                        <Typography variant="subtitle2" component="h3">
                          Status LED
                        </Typography>
                        <FormControlLabel
                          control={
                            <Switch
                              checked={hwConfig.ledEnabled}
                              onChange={(e) => handleToggleLed(e.target.checked)}
                              slotProps={{
                                input: { role: 'switch', 'aria-label': 'Enable Status LED' },
                              }}
                            />
                          }
                          label={hwConfig.ledEnabled ? 'Enabled' : 'Off'}
                          labelPlacement="start"
                          sx={{ m: 0 }}
                        />
                      </Stack>

                      <Collapse
                        in={hwConfig.ledEnabled}
                        timeout={{ enter: M3_MOTION.durationEnterMs, exit: M3_MOTION.durationExitMs }}
                        unmountOnExit
                      >
                        <Stack spacing={1.5} sx={{ pt: 0.75 }}>
                          <GpioSelect
                            id="hw-pin-status-led"
                            label="STATUS_LED"
                            role="pinStatusLed"
                            value={hwConfig.pinStatusLed}
                            hwConfig={hwConfig}
                            error={errorFields.has('pinStatusLed')}
                            onChange={(pin) =>
                              updateHwConfig((prev) => ({ ...prev, pinStatusLed: pin }))
                            }
                          />
                          <Box>
                            <Typography
                              variant="caption"
                              color="text.secondary"
                              display="block"
                              gutterBottom
                            >
                              LED Polarity
                            </Typography>
                            <ToggleButtonGroup
                              exclusive
                              fullWidth
                              size="small"
                              aria-label="Status LED polarity"
                              value={hwConfig.ledActiveLow ? 'low' : 'high'}
                              onChange={(_e, val: 'high' | 'low' | null) => {
                                if (val !== null) {
                                  updateHwConfig((prev) => ({
                                    ...prev,
                                    ledActiveLow: val === 'low',
                                  }));
                                }
                              }}
                              sx={COMPACT_SEGMENTED_SX}
                            >
                              <ToggleButton value="high">Active High</ToggleButton>
                              <ToggleButton value="low">Active Low</ToggleButton>
                            </ToggleButtonGroup>
                          </Box>
                        </Stack>
                      </Collapse>
                      {!hwConfig.ledEnabled && (
                        <Typography variant="caption" color="text.secondary">
                          No external status LED driven.
                        </Typography>
                      )}
                    </Stack>
                  </Box>
                </Box>

                {/* Live Validation Alerts */}
                {hwValidation.errors.length > 0 && (
                  <Alert severity="error" data-testid="hw-config-error-alert">
                    <Typography variant="subtitle2" component="div" gutterBottom>
                      Hardware configuration has {hwValidation.errors.length}{' '}
                      {hwValidation.errors.length === 1 ? 'error' : 'errors'} — fix before flashing:
                    </Typography>
                    <Stack component="ul" spacing={0.25} sx={{ m: 0, pl: 2.25 }}>
                      {hwValidation.errors.map((issue, idx) => (
                        <Typography key={`${issue.code}-${idx}`} component="li" variant="body2">
                          {issue.message}
                        </Typography>
                      ))}
                    </Stack>
                  </Alert>
                )}

                {hwValidation.warnings.length > 0 && (
                  <Alert severity="warning" data-testid="hw-config-warning-alert">
                    <Stack spacing={0.25}>
                      {hwValidation.warnings.map((issue, idx) => (
                        <Typography key={`${issue.code}-${idx}`} variant="body2">
                          {issue.message}
                        </Typography>
                      ))}
                    </Stack>
                  </Alert>
                )}

                {/* Dynamic Wiring Summary */}
                <Box>
                  <Stack direction="row" spacing={1} alignItems="center" sx={{ mb: 1 }}>
                    <MemoryIcon fontSize="small" color="secondary" />
                    <Typography variant="subtitle2" component="h3">
                      Wiring Summary
                    </Typography>
                  </Stack>
                  <Box
                    component="pre"
                    data-testid="hw-wiring-summary"
                    sx={{
                      ...monoMetaSx,
                      m: 0,
                      p: 2,
                      borderRadius: M3_SHAPE.sm,
                      overflowX: 'auto',
                      border: '1px solid var(--mui-palette-m3-outlineVariant)',
                      bgcolor: 'var(--mui-palette-m3-surfaceContainerLowest)',
                    }}
                  >
                    {hwWiringSummary}
                  </Box>
                </Box>
              </Stack>
            </CardContent>
          </Card>

          <Card>
            <CardContent sx={{ p: 3 }}>
              <Stack spacing={2}>
                <Box>
                  <Typography variant="h6" component="h2">
                    NVS-Preserving Discrete Recovery (Recommended)
                  </Typography>
                  <Typography variant="body2" color="text.secondary">
                    Skips 0x11000–0x17FFF (nvs / canokey_lfs) — preserves saved Passkeys &amp; 2FA
                    accounts.
                  </Typography>
                </Box>

                <Stack direction="row" spacing={1} flexWrap="wrap" useFlexGap>
                  <Chip label="0x0 bootloader" sx={monoMetaSx} />
                  <Chip label="0x10000 partition-table" sx={monoMetaSx} />
                  <Chip label="0x18000 ota_data_initial" sx={monoMetaSx} />
                  <Chip label="0x20000 app" sx={monoMetaSx} />
                  <Chip
                    label="0x460000 hw_cfg"
                    sx={{
                      ...monoMetaSx,
                      bgcolor: 'var(--mui-palette-m3-primaryContainer)',
                      color: 'var(--mui-palette-m3-onPrimaryContainer)',
                    }}
                  />
                </Stack>

                <Box
                  sx={{
                    p: 2,
                    borderRadius: M3_SHAPE.md,
                    bgcolor: 'var(--mui-palette-m3-surfaceContainerDefault)',
                    border: '1px solid var(--mui-palette-m3-outlineVariant)',
                  }}
                >
                  <Typography variant="subtitle2" component="h3" gutterBottom>
                    Enter ESP32-S3 ROM Bootloader:
                  </Typography>
                  <Typography variant="body2">
                    1. Hold <strong>BOOT</strong> · 2. Tap <strong>RESET</strong> · 3. Release{' '}
                    <strong>BOOT</strong> · 4. Click <strong>Flash Firmware + Config</strong> or{' '}
                    <strong>Flash Config Only (~1s)</strong>.
                  </Typography>
                </Box>

                <Box>
                  <Typography variant="subtitle2" component="h3" gutterBottom>
                    Optional: Custom App .bin (flashes 0x20000 + otadata 0x18000 + hw_cfg 0x460000)
                  </Typography>
                  <input
                    ref={serialAppInputRef}
                    type="file"
                    accept=".bin"
                    hidden
                    onChange={(e) => {
                      const f = e.target.files?.[0];
                      e.currentTarget.value = '';
                      void handleSerialCustomAppFile(f);
                    }}
                  />
                  <Button
                    variant="outlined"
                    startIcon={<UploadFileIcon />}
                    onClick={() => serialAppInputRef.current?.click()}
                  >
                    {serialCustomAppName || 'Choose Custom App .bin'}
                  </Button>
                </Box>

                {serialCustomError && <Alert severity="error">{serialCustomError}</Alert>}

                {flashing && flashProgress && (
                  <Stack spacing={1}>
                    <Stack direction="row" justifyContent="space-between">
                      <Typography variant="body2">
                        Flashing {flashProgress.segmentLabel}…
                      </Typography>
                      <Typography variant="caption" sx={monoMetaSx}>
                        {flashProgress.percent}%
                      </Typography>
                    </Stack>
                    <LinearProgress
                      variant="determinate"
                      value={flashProgress.percent}
                      aria-label="Recovery flash progress"
                    />
                  </Stack>
                )}

                <Stack
                  direction={{ xs: 'column', sm: 'row' }}
                  spacing={1.5}
                  flexWrap="wrap"
                  useFlexGap
                  alignItems={{ xs: 'stretch', sm: 'center' }}
                  justifyContent="space-between"
                >
                  <Stack direction={{ xs: 'column', sm: 'row' }} spacing={1.5} flexWrap="wrap" useFlexGap>
                    <Button
                      variant="contained"
                      disabled={
                        flashing ||
                        !isWebSerialSupported ||
                        !hwValidation.valid ||
                        (!serialCustomApp && !selectedRelease?.bootloader)
                      }
                      onClick={() => void handleDiscreteRecoveryFlash()}
                      startIcon={flashing ? <CircularProgress size={16} color="inherit" /> : undefined}
                    >
                      {flashing ? 'Flashing…' : 'Flash Firmware + Config'}
                    </Button>
                    <Button
                      variant="outlined"
                      disabled={flashing || !isWebSerialSupported || !hwValidation.valid}
                      onClick={() => void handleFlashHwConfigOnly()}
                      startIcon={flashing ? <CircularProgress size={16} color="inherit" /> : undefined}
                    >
                      {flashing ? 'Flashing…' : 'Flash Config Only (~1s)'}
                    </Button>
                  </Stack>
                  <Button
                    variant="text"
                    color="error"
                    size="small"
                    disabled={flashing}
                    startIcon={<WarningAmberIcon fontSize="small" />}
                    onClick={() => {
                      setWipeConfirm('');
                      setWipeDialogOpen(true);
                    }}
                  >
                    Advanced: Factory Wipe &amp; Flash (Merged 0x0)
                  </Button>
                </Stack>

                {flashLogs.length > 0 && (
                  <Accordion>
                    <AccordionSummary expandIcon={<ExpandMoreIcon />}>
                      <Typography variant="subtitle2">Flasher Log ({flashLogs.length})</Typography>
                    </AccordionSummary>
                    <AccordionDetails>
                      <Box
                        component="pre"
                        sx={{
                          ...monoMetaSx,
                          maxHeight: 200,
                          overflow: 'auto',
                          m: 0,
                          p: 1.5,
                          borderRadius: M3_SHAPE.sm,
                          border: '1px solid var(--mui-palette-m3-outlineVariant)',
                          bgcolor: 'var(--mui-palette-m3-surfaceContainerLowest)',
                        }}
                      >
                        {flashLogs.join('\n')}
                      </Box>
                    </AccordionDetails>
                  </Accordion>
                )}
              </Stack>
            </CardContent>
          </Card>

          {/* Advanced Danger Dialog: Merged 0x0 Factory Wipe */}
          <Dialog
            open={wipeDialogOpen}
            onClose={() => !flashing && setWipeDialogOpen(false)}
            slotProps={{ transition: { onEntered: () => cancelWipeRef.current?.focus() } }}
            aria-labelledby="factory-wipe-dialog-title"
            aria-modal="true"
            maxWidth="sm"
            fullWidth
          >
            <Box
              sx={{
                px: 3,
                py: 2,
                bgcolor: 'var(--mui-palette-m3-errorContainer)',
                color: 'var(--mui-palette-m3-onErrorContainer)',
                display: 'flex',
                alignItems: 'center',
                gap: 1,
              }}
            >
              <WarningAmberIcon fontSize="small" />
              <DialogTitle id="factory-wipe-dialog-title" sx={{ p: 0 }}>
                Factory Wipe &amp; Flash (Merged 0x0)
              </DialogTitle>
            </Box>
            <DialogContent sx={{ pt: 2.5 }}>
              <Stack spacing={2}>
                <Typography variant="body2" color="text.secondary">
                  Flashing a merged 0x0 image overwrites nvs and canokey_lfs, permanently erasing
                  all Passkeys, PINs, and 2FA accounts.
                </Typography>
                <Box>
                  <input
                    ref={mergedInputRef}
                    type="file"
                    accept=".bin"
                    hidden
                    onChange={(e) => {
                      const f = e.target.files?.[0];
                      e.currentTarget.value = '';
                      if (!f) return;
                      void f
                        .arrayBuffer()
                        .then((buf) => {
                          setMergedFileBytes(new Uint8Array(buf));
                          setMergedFileName(f.name);
                        })
                        .catch((err) => {
                          reportError(err);
                        });
                    }}
                  />
                  <Button
                    variant="outlined"
                    color="error"
                    startIcon={<UploadFileIcon />}
                    onClick={() => mergedInputRef.current?.click()}
                    disabled={flashing}
                  >
                    {mergedFileName || 'Choose Merged 0x0 .bin'}
                  </Button>
                </Box>
                <TextField
                  fullWidth
                  label="Type WIPE to confirm"
                  value={wipeConfirm}
                  onChange={(e) => setWipeConfirm(e.target.value)}
                  autoComplete="off"
                  slotProps={{ htmlInput: { autoComplete: 'off' } }}
                  size="small"
                  disabled={flashing}
                />
                {flashing && flashProgress && (
                  <Stack spacing={1}>
                    <Stack direction="row" justifyContent="space-between">
                      <Typography variant="body2">
                        Flashing {flashProgress.segmentLabel}…
                      </Typography>
                      <Typography variant="caption" sx={monoMetaSx}>
                        {flashProgress.percent}%
                      </Typography>
                    </Stack>
                    <LinearProgress
                      variant="determinate"
                      value={flashProgress.percent}
                      aria-label="Factory wipe flash progress"
                    />
                  </Stack>
                )}
              </Stack>
            </DialogContent>
            <DialogActions>
              <Button
                ref={cancelWipeRef}
                autoFocus
                variant="text"
                onClick={() => setWipeDialogOpen(false)}
                disabled={flashing}
              >
                Cancel
              </Button>
              <Button
                variant="contained"
                color="error"
                disabled={wipeConfirm !== 'WIPE' || flashing || !isWebSerialSupported}
                onClick={() => void handleMergedWipeFlash()}
                startIcon={flashing ? <CircularProgress size={16} color="inherit" /> : undefined}
              >
                {flashing ? 'Flashing…' : 'Factory Wipe & Flash'}
              </Button>
            </DialogActions>
          </Dialog>
        </Stack>
      )}
    </Stack>
  );
};
