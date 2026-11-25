import React, { useEffect, useRef, useState } from 'react';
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
  Dialog,
  DialogActions,
  DialogContent,
  DialogTitle,
  Divider,
  LinearProgress,
  Link,
  Stack,
  TextField,
  ToggleButton,
  ToggleButtonGroup,
  Typography,
} from '@mui/material';
import DownloadIcon from '@mui/icons-material/Download';
import ExpandMoreIcon from '@mui/icons-material/ExpandMore';
import UploadFileIcon from '@mui/icons-material/UploadFile';
import VerifiedUserIcon from '@mui/icons-material/VerifiedUser';
import WarningAmberIcon from '@mui/icons-material/WarningAmber';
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
import { monoMetaSx } from '../theme/m3-theme';

async function fetchBinary(relativePath: string): Promise<Uint8Array> {
  const res = await fetch(`./firmware/${relativePath}`, { cache: 'no-store' });
  if (!res.ok) {
    throw new Error(`Failed to download ${relativePath} (${res.status})`);
  }
  return new Uint8Array(await res.arrayBuffer());
}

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

  // Path B: WebSerial Recovery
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
      const { buildCustomAppSegments, buildDiscreteRecoverySegments, flashViaWebSerial } =
        await loadFlasherModule();
      if (serialCustomApp) {
        const segments = buildCustomAppSegments(serialCustomApp);
        await flashViaWebSerial(segments, {
          onLog: (line) => setFlashLogs((prev) => [...prev.slice(-100), line]),
          onProgress: (p) => setFlashProgress(p),
        });
        showSnackbar('Custom app flashed to 0x20000 with otadata reset at 0x18000.');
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
      });
      await flashViaWebSerial(segments, {
        onLog: (line) => setFlashLogs((prev) => [...prev.slice(-100), line]),
        onProgress: (p) => setFlashProgress(p),
      });
      showSnackbar('NVS-preserving discrete recovery flash complete.');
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
            borderColor: 'var(--mui-palette-m3-outline)',
            '&:first-of-type': {
              borderTopLeftRadius: 9999,
              borderBottomLeftRadius: 9999,
            },
            '&:last-of-type': {
              borderTopRightRadius: 9999,
              borderBottomRightRadius: 9999,
            },
            '&.Mui-selected': {
              bgcolor: 'var(--mui-palette-m3-secondaryContainer)',
              color: 'var(--mui-palette-m3-onSecondaryContainer)',
            },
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
                  borderRadius: 3,
                  border: '1px dashed var(--mui-palette-m3-outline)',
                  bgcolor: 'var(--mui-palette-m3-surfaceContainerLowest)',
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

              <Stack direction="row" spacing={1.5}>
                <Button
                  variant="contained"
                  disabled={!canStartOta}
                  onClick={() => void handleStartOta()}
                >
                  Install Update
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
                </Stack>

                <Box
                  sx={{
                    p: 2,
                    borderRadius: 2,
                    bgcolor: 'var(--mui-palette-m3-surfaceContainerDefault)',
                  }}
                >
                  <Typography variant="subtitle2" component="h3" gutterBottom>
                    Enter ESP32-S3 ROM Bootloader:
                  </Typography>
                  <Typography variant="body2">
                    1. Hold <strong>BOOT</strong> · 2. Tap <strong>RESET</strong> · 3. Release{' '}
                    <strong>BOOT</strong> · 4. Click <strong>Connect Serial Port &amp; Flash</strong>.
                  </Typography>
                </Box>

                <Box>
                  <Typography variant="subtitle2" component="h3" gutterBottom>
                    Optional: Custom App .bin (flashes 0x20000 + resets otadata at 0x18000)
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
                  alignItems={{ xs: 'flex-start', sm: 'center' }}
                  justifyContent="space-between"
                >
                  <Button
                    variant="contained"
                    disabled={
                      flashing ||
                      !isWebSerialSupported ||
                      (!serialCustomApp && !selectedRelease?.bootloader)
                    }
                    onClick={() => void handleDiscreteRecoveryFlash()}
                  >
                    {flashing ? 'Flashing…' : 'Connect Serial Port & Flash'}
                  </Button>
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
                          borderRadius: 2,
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
                  inputProps={{ autoComplete: 'off' }}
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
            <DialogActions sx={{ px: 3, pb: 2.5 }}>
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
