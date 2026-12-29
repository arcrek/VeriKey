import React, { useCallback, useEffect, useRef, useState } from 'react';
import {
  Alert,
  Box,
  Button,
  ButtonBase,
  Card,
  CardContent,
  Chip,
  CircularProgress,
  Dialog,
  DialogActions,
  DialogContent,
  DialogTitle,
  Fab,
  FormControlLabel,
  Grid,
  IconButton,
  InputAdornment,
  MenuItem,
  Portal,
  Stack,
  Switch,
  TextField,
  ToggleButton,
  ToggleButtonGroup,
  Typography,
} from '@mui/material';
import AddIcon from '@mui/icons-material/Add';
import ContentCopyIcon from '@mui/icons-material/ContentCopy';
import DeleteOutlineIcon from '@mui/icons-material/DeleteOutline';
import RefreshIcon from '@mui/icons-material/Refresh';
import TouchAppIcon from '@mui/icons-material/TouchApp';
import VisibilityIcon from '@mui/icons-material/Visibility';
import VisibilityOffIcon from '@mui/icons-material/VisibilityOff';
import { DisconnectedOnboarding } from '../components/DisconnectedOnboarding';
import { ServiceIcon } from '../components/ServiceIcon';
import { SessionLockedCard } from '../components/SessionLockedCard';
import { zeroize } from '../protocols/ctap2-crypto';
import {
  decodeBase32,
  parseOtpAuthUri,
  type OathAccountCode,
  type OathAlgorithm,
  type OathSelectInfo,
  type OathType,
} from '../protocols/oath-client';
import { useDevice } from '../state/DeviceContext';
import { M3_MOTION, M3_SHAPE, monoCodeSx } from '../theme/m3-theme';

function groupCode(code: string): string {
  if (code.length === 6) return `${code.slice(0, 3)} ${code.slice(3)}`;
  if (code.length === 8) return `${code.slice(0, 4)} ${code.slice(4)}`;
  return code;
}

const CountdownRing: React.FC<{ remaining: number }> = ({ remaining }) => {
  const radius = 12;
  const circumference = 2 * Math.PI * radius;
  const dashOffset = circumference * (1 - remaining / 30);
  const urgent = remaining <= 5;
  return (
    <Box
      role="progressbar"
      aria-label="Seconds remaining for current 2FA code"
      aria-valuemin={0}
      aria-valuemax={30}
      aria-valuenow={remaining}
      sx={{
        width: 32,
        height: 32,
        position: 'relative',
        display: 'inline-flex',
        alignItems: 'center',
        justifyContent: 'center',
        flexShrink: 0,
      }}
    >
      <svg width="32" height="32" viewBox="0 0 32 32" aria-hidden="true">
        <circle
          cx="16"
          cy="16"
          r={radius}
          fill="none"
          stroke="var(--mui-palette-m3-surfaceContainerHighest)"
          strokeWidth="3"
        />
        <circle
          cx="16"
          cy="16"
          r={radius}
          fill="none"
          stroke={urgent ? 'var(--mui-palette-m3-error)' : 'var(--mui-palette-m3-primary)'}
          strokeWidth="3"
          strokeDasharray={circumference}
          strokeDashoffset={dashOffset}
          strokeLinecap="round"
          transform="rotate(-90 16 16)"
          style={{
            transition:
              remaining === 30
                ? `stroke ${M3_MOTION.durationMedium} ${M3_MOTION.easingStandard}`
                : `stroke-dashoffset 280ms ${M3_MOTION.easingStandard}, stroke ${M3_MOTION.durationMedium} ${M3_MOTION.easingStandard}`,
          }}
        />
      </svg>
      <Typography
        component="span"
        variant="caption"
        sx={{
          position: 'absolute',
          fontSize: '0.65rem',
          fontWeight: 600,
          color: urgent ? 'var(--mui-palette-m3-error)' : 'var(--mui-palette-m3-onSurfaceVariant)',
        }}
      >
        {remaining}
      </Typography>
    </Box>
  );
};

export const OathView: React.FC = () => {
  const {
    connected,
    sessionUnlocked,
    oath,
    oathUnlocked,
    setOathUnlocked,
    pollingPaused,
    resumePolling,
    setActiveDestination,
    showSnackbar,
    reportError,
  } = useDevice();

  const [selectInfo, setSelectInfo] = useState<OathSelectInfo | null>(null);
  const [accounts, setAccounts] = useState<OathAccountCode[]>([]);
  const [revealedCodes, setRevealedCodes] = useState<Record<string, string>>({});
  const [oathPasswordInput, setOathPasswordInput] = useState('');
  const [showOathPassword, setShowOathPassword] = useState(false);
  const [validatingPassword, setValidatingPassword] = useState(false);
  const [calculatingName, setCalculatingName] = useState<string | null>(null);
  const calculatingRef = useRef(false);
  const [secondsRemaining, setSecondsRemaining] = useState(() => 30 - (Math.floor(Date.now() / 1000) % 30));

  // Add account dialog state
  const [addOpen, setAddOpen] = useState(false);
  const [addMode, setAddMode] = useState<'uri' | 'manual'>('uri');
  const [uriInput, setUriInput] = useState('');
  const [issuer, setIssuer] = useState('');
  const [accountName, setAccountName] = useState('');
  const [secretInput, setSecretInput] = useState('');
  const [oathType, setOathType] = useState<OathType>('totp');
  const [algorithm, setAlgorithm] = useState<OathAlgorithm>('SHA1');
  const [digits, setDigits] = useState<6 | 8>(6);
  const [touchRequired, setTouchRequired] = useState(false);
  const [addError, setAddError] = useState<string | null>(null);
  const [savingAccount, setSavingAccount] = useState(false);

  // Delete account dialog
  const [deleteTarget, setDeleteTarget] = useState<OathAccountCode | null>(null);
  const [deletingAccount, setDeletingAccount] = useState(false);
  const cancelDeleteRef = useRef<HTMLButtonElement | null>(null);

  const loadOath = useCallback(async () => {
    if (!connected || !sessionUnlocked) return;
    try {
      const info = await oath.select();
      setSelectInfo(info);
      if (!info.passwordProtected || oathUnlocked) {
        const list = await oath.calculateAll();
        setAccounts(list);
      }
    } catch (err) {
      reportError(err);
    }
  }, [connected, sessionUnlocked, oath, oathUnlocked, reportError]);

  useEffect(() => {
    void loadOath();
  }, [loadOath]);

  // 1Hz visual countdown & 30s period refresh (strictly paused when hidden or idle)
  useEffect(() => {
    if (!connected || !sessionUnlocked || pollingPaused) return;
    if (selectInfo?.passwordProtected && !oathUnlocked) return;

    let lastStep = Math.floor(Date.now() / 30000);
    const id = setInterval(() => {
      if (document.visibilityState === 'hidden') return;
      const now = Date.now();
      const rem = 30 - (Math.floor(now / 1000) % 30);
      setSecondsRemaining(rem);
      const step = Math.floor(now / 30000);
      if (step !== lastStep) {
        lastStep = step;
        void oath
          .calculateAll(now)
          .then((list) => setAccounts(list))
          .catch(() => {});
      }
    }, 1000);
    return () => clearInterval(id);
  }, [connected, sessionUnlocked, pollingPaused, selectInfo, oathUnlocked, oath]);

  const handleValidatePassword = async (e: React.FormEvent) => {
    e.preventDefault();
    if (!selectInfo?.challenge || validatingPassword) return;
    setValidatingPassword(true);
    try {
      await oath.validate(oathPasswordInput, selectInfo.deviceId, selectInfo.challenge);
      setOathPasswordInput('');
      setOathUnlocked(true);
      const list = await oath.calculateAll();
      setAccounts(list);
    } catch (err) {
      reportError(err);
    } finally {
      setValidatingPassword(false);
    }
  };

  const handleCopyCode = async (acc: OathAccountCode, code: string) => {
    try {
      await navigator.clipboard?.writeText(code);
      showSnackbar(`Copied 2FA code for ${acc.issuer}`);
    } catch {
      showSnackbar(`2FA code for ${acc.issuer}: ${code}`);
    }
  };

  const handleCalculateSingle = async (acc: OathAccountCode) => {
    if (calculatingRef.current) return;
    calculatingRef.current = true;
    setCalculatingName(acc.name);
    try {
      const code = await oath.calculateOne(acc.name);
      setRevealedCodes((prev) => ({ ...prev, [acc.name]: code }));
      showSnackbar(`Generated 2FA code for ${acc.issuer}`);
    } catch (err) {
      reportError(err);
    } finally {
      calculatingRef.current = false;
      setCalculatingName((curr) => (curr === acc.name ? null : curr));
    }
  };

  const handleSaveAccount = async (e: React.FormEvent) => {
    e.preventDefault();
    setAddError(null);
    setSavingAccount(true);
    let secretBytes: Uint8Array | null = null;
    try {
      if (addMode === 'uri') {
        const parsed = parseOtpAuthUri(uriInput);
        secretBytes = parsed.secret;
        await oath.putAccount({
          name: parsed.name,
          secret: secretBytes,
          type: parsed.type,
          algorithm: parsed.algorithm,
          digits: parsed.digits,
          touchRequired,
          counter: parsed.counter,
        });
      } else {
        secretBytes = decodeBase32(secretInput);
        const fullName = accountName.trim()
          ? `${issuer.trim() || 'Account'}:${accountName.trim()}`
          : issuer.trim() || 'Account';
        await oath.putAccount({
          name: fullName,
          secret: secretBytes,
          type: oathType,
          algorithm,
          digits,
          touchRequired,
        });
      }
      setUriInput('');
      setSecretInput('');
      setIssuer('');
      setAccountName('');
      setAddOpen(false);
      showSnackbar('Added 2FA account to VeriKey.');
      await loadOath();
    } catch (err) {
      setAddError(err instanceof Error ? err.message : 'Failed to add account');
    } finally {
      zeroize(secretBytes);
      setSavingAccount(false);
    }
  };

  const handleDeleteAccount = async () => {
    if (!deleteTarget || deletingAccount) return;
    setDeletingAccount(true);
    try {
      await oath.deleteAccount(deleteTarget.name);
      showSnackbar(`Deleted 2FA account ${deleteTarget.issuer}`);
      setDeleteTarget(null);
      await loadOath();
    } catch (err) {
      reportError(err);
    } finally {
      setDeletingAccount(false);
    }
  };

  if (!connected) return <DisconnectedOnboarding />;
  if (!sessionUnlocked) return <SessionLockedCard />;

  const needsPassword = Boolean(selectInfo?.passwordProtected && !oathUnlocked);

  return (
    <Stack spacing={3} useFlexGap sx={{ pb: { xs: 10, md: 8 } }}>
      <Stack direction="row" alignItems="center" justifyContent="space-between" flexWrap="wrap" gap={1}>
        <Box>
          <Typography variant="h4" component="h1">
            2FA (OATH)
          </Typography>
          <Typography variant="body2" color="text.secondary">
            Hardware-backed TOTP and HOTP authenticator codes.
          </Typography>
        </Box>
        <Chip
          clickable
          onClick={() => setActiveDestination('pin-reset')}
          label={selectInfo?.passwordProtected ? 'Password protected' : 'No OATH password'}
          sx={{
            bgcolor: 'var(--mui-palette-m3-surfaceContainerHighest)',
            color: 'var(--mui-palette-m3-onSurface)',
          }}
        />
      </Stack>

      {/* Visibility / Idle Pause Banner */}
      {pollingPaused && (
        <Box
          role="status"
          sx={{
            p: 2,
            borderRadius: M3_SHAPE.md,
            bgcolor: 'var(--mui-palette-m3-tertiaryContainer)',
            color: 'var(--mui-palette-m3-onTertiaryContainer)',
            border: '1px solid var(--mui-palette-m3-tertiary)',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'space-between',
            flexWrap: 'wrap',
            gap: 1.5,
          }}
        >
          <Typography variant="body2">
            Live 2FA codes paused to protect your session.
          </Typography>
          <Button
            size="small"
            variant="contained"
            onClick={() => {
              resumePolling();
              void loadOath();
            }}
          >
            Resume
          </Button>
        </Box>
      )}

      {needsPassword ? (
        <Card sx={{ maxWidth: 480, alignSelf: 'center', width: '100%' }}>
          <CardContent sx={{ p: 3 }}>
            <Typography variant="h6" component="h2" gutterBottom>
              Unlock OATH 2FA
            </Typography>
            <Typography variant="body2" color="text.secondary" sx={{ mb: 2 }}>
              This VeriKey requires an OATH password to calculate 2FA codes.
            </Typography>
            <Box component="form" onSubmit={(e) => void handleValidatePassword(e)}>
              <TextField
                fullWidth
                label="OATH Password"
                type={showOathPassword ? 'text' : 'password'}
                value={oathPasswordInput}
                onChange={(e) => setOathPasswordInput(e.target.value)}
                autoComplete="off"
                inputProps={{ autoComplete: 'off', spellCheck: false }}
                InputProps={{
                  endAdornment: (
                    <InputAdornment position="end">
                      <IconButton
                        aria-label={showOathPassword ? 'Hide OATH password' : 'Show OATH password'}
                        onClick={() => setShowOathPassword((v) => !v)}
                        edge="end"
                      >
                        {showOathPassword ? <VisibilityOffIcon /> : <VisibilityIcon />}
                      </IconButton>
                    </InputAdornment>
                  ),
                }}
                sx={{ mb: 2 }}
              />
              <Button
                type="submit"
                variant="contained"
                fullWidth
                disabled={!oathPasswordInput || validatingPassword}
                startIcon={
                  validatingPassword ? <CircularProgress size={16} color="inherit" /> : undefined
                }
              >
                {validatingPassword ? 'Unlocking…' : 'Unlock 2FA'}
              </Button>
            </Box>
          </CardContent>
        </Card>
      ) : accounts.length === 0 ? (
        <Card>
          <CardContent sx={{ p: 4, textAlign: 'center' }}>
            <Typography variant="subtitle1" component="h2" gutterBottom>
              No 2FA accounts yet
            </Typography>
            <Typography variant="body2" color="text.secondary" sx={{ mb: 2 }}>
              Add your first TOTP or HOTP account using an otpauth:// URI or manual Base32 secret.
            </Typography>
            <Button variant="contained" startIcon={<AddIcon />} onClick={() => setAddOpen(true)}>
              Add Account
            </Button>
          </CardContent>
        </Card>
      ) : (
        <Grid container spacing={2}>
          {accounts.map((acc) => {
            const effectiveCode = acc.code ?? revealedCodes[acc.name] ?? null;
            return (
              <Grid size={{ xs: 12, sm: 6 }} key={acc.name}>
                <Card sx={{ height: '100%' }}>
                  <CardContent sx={{ p: 2.5 }}>
                    <Stack direction="row" alignItems="center" spacing={1.5}>
                      <ServiceIcon kind="issuer" value={acc.issuer} />
                      <Box sx={{ minWidth: 0, flexGrow: 1, pr: 0.5 }}>
                        <Typography variant="subtitle1" component="h2" noWrap title={acc.issuer}>
                          {acc.issuer}
                        </Typography>
                        <Typography
                          variant="body2"
                          color="text.secondary"
                          noWrap
                          title={acc.account || undefined}
                        >
                          {acc.account || acc.type.toUpperCase()}
                        </Typography>
                      </Box>
                      <IconButton
                        size="small"
                        aria-label={`Delete 2FA account ${acc.issuer}`}
                        onClick={() => setDeleteTarget(acc)}
                        sx={{ flexShrink: 0 }}
                      >
                        <DeleteOutlineIcon fontSize="small" />
                      </IconButton>
                    </Stack>

                    <Stack
                      direction="row"
                      alignItems="center"
                      justifyContent="space-between"
                      flexWrap="wrap"
                      rowGap={1}
                      columnGap={1}
                      sx={{ mt: 2 }}
                    >
                      {acc.touchRequired && !effectiveCode ? (
                        <Stack
                          direction="row"
                          alignItems="center"
                          justifyContent="space-between"
                          flexWrap="wrap"
                          rowGap={1}
                          columnGap={1.5}
                          sx={{ width: '100%' }}
                        >
                          <Typography sx={monoCodeSx} color="text.secondary">
                            ••• •••
                          </Typography>
                          <Button
                            size="small"
                            variant="contained"
                            disabled={calculatingName !== null}
                            startIcon={
                              calculatingName === acc.name ? (
                                <CircularProgress size={16} color="inherit" />
                              ) : (
                                <TouchAppIcon />
                              )
                            }
                            onClick={() => void handleCalculateSingle(acc)}
                            sx={{
                              ml: 'auto',
                              whiteSpace: 'nowrap',
                              flexShrink: 0,
                              bgcolor: 'var(--mui-palette-m3-tertiaryContainer)',
                              color: 'var(--mui-palette-m3-onTertiaryContainer)',
                              '&:hover': {
                                bgcolor:
                                  'color-mix(in srgb, var(--mui-palette-m3-onTertiaryContainer) 8%, var(--mui-palette-m3-tertiaryContainer))',
                              },
                              '&:active': {
                                bgcolor:
                                  'color-mix(in srgb, var(--mui-palette-m3-onTertiaryContainer) 12%, var(--mui-palette-m3-tertiaryContainer))',
                              },
                            }}
                          >
                            {calculatingName === acc.name ? 'Waiting…' : 'Touch to reveal'}
                          </Button>
                        </Stack>
                      ) : acc.type === 'hotp' ? (
                        <Stack
                          direction="row"
                          alignItems="center"
                          justifyContent="space-between"
                          flexWrap="wrap"
                          rowGap={1}
                          columnGap={1}
                          sx={{ width: '100%' }}
                        >
                          <Typography sx={monoCodeSx}>
                            {effectiveCode ? groupCode(effectiveCode) : '••• •••'}
                          </Typography>
                          <Button
                            size="small"
                            variant="outlined"
                            disabled={calculatingName !== null}
                            startIcon={
                              calculatingName === acc.name ? (
                                <CircularProgress size={16} color="inherit" />
                              ) : (
                                <RefreshIcon />
                              )
                            }
                            onClick={() => void handleCalculateSingle(acc)}
                            sx={{ ml: 'auto', whiteSpace: 'nowrap', flexShrink: 0 }}
                          >
                            {calculatingName === acc.name ? 'Generating…' : 'Next code'}
                          </Button>
                        </Stack>
                      ) : (
                        <>
                          <ButtonBase
                            disabled={!effectiveCode}
                            aria-label={
                              effectiveCode
                                ? `Copy 2FA code ${groupCode(effectiveCode)} for ${acc.issuer}${acc.account ? ` (${acc.account})` : ''}`
                                : `2FA code unavailable for ${acc.issuer}`
                            }
                            onClick={() => effectiveCode && void handleCopyCode(acc, effectiveCode)}
                            sx={{
                              borderRadius: M3_SHAPE.sm,
                              px: 1,
                              mx: -1,
                              minHeight: 44,
                              color: 'inherit',
                              transition: `background-color ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}, transform 140ms ${M3_MOTION.easingStandard}`,
                              '&:hover': {
                                bgcolor: 'color-mix(in srgb, currentColor 8%, transparent)',
                              },
                              '&:active': {
                                bgcolor: 'color-mix(in srgb, currentColor 12%, transparent)',
                                transform: 'scale(0.98)',
                              },
                            }}
                          >
                            <Typography component="span" sx={monoCodeSx}>
                              {effectiveCode ? groupCode(effectiveCode) : '••• •••'}
                            </Typography>
                          </ButtonBase>
                          <Stack direction="row" alignItems="center" spacing={0.5}>
                            <CountdownRing remaining={secondsRemaining} />
                            <IconButton
                              aria-label={`Copy 2FA code for ${acc.issuer}`}
                              disabled={!effectiveCode}
                              onClick={() => effectiveCode && void handleCopyCode(acc, effectiveCode)}
                            >
                              <ContentCopyIcon fontSize="small" />
                            </IconButton>
                          </Stack>
                        </>
                      )}
                    </Stack>
                  </CardContent>
                </Card>
              </Grid>
            );
          })}
        </Grid>
      )}

      {/* Extended FAB — Portal escapes view-enter transform containing block */}
      {!needsPassword && (
        <Portal>
          <Fab
            variant="extended"
            aria-label="Add 2FA account"
            onClick={() => setAddOpen(true)}
            sx={{
              position: 'fixed',
              right: { xs: 16, md: 24 },
              bottom: { xs: 'calc(96px + env(safe-area-inset-bottom, 0px))', md: 24 },
              zIndex: (t) => t.zIndex.fab,
            }}
          >
            <AddIcon sx={{ mr: 1 }} />
            Add Account
          </Fab>
        </Portal>
      )}

      {/* Add Account Dialog */}
      <Dialog
        open={addOpen}
        onClose={() => !savingAccount && setAddOpen(false)}
        aria-labelledby="add-oath-title"
        aria-modal="true"
        maxWidth="sm"
        fullWidth
      >
        <DialogTitle id="add-oath-title">Add 2FA Account</DialogTitle>
        <Box
          component="form"
          onSubmit={(e) => void handleSaveAccount(e)}
          sx={{ display: 'flex', flexDirection: 'column', minHeight: 0, flex: '1 1 auto' }}
        >
          <DialogContent>
            <Stack spacing={2}>
              <ToggleButtonGroup
                exclusive
                fullWidth
                value={addMode}
                onChange={(_e, val) => val && setAddMode(val)}
                aria-label="Account input mode"
              >
                <ToggleButton value="uri">URI (otpauth://)</ToggleButton>
                <ToggleButton value="manual">Manual</ToggleButton>
              </ToggleButtonGroup>

              {addError && <Alert severity="error">{addError}</Alert>}

              {addMode === 'uri' && (
                <TextField
                  fullWidth
                  label="otpauth:// URI"
                  placeholder="otpauth://totp/GitHub:alice?secret=JBSWY3DPEHPK3PXP&issuer=GitHub"
                  value={uriInput}
                  onChange={(e) => setUriInput(e.target.value)}
                  autoComplete="off"
                  inputProps={{ autoComplete: 'off', spellCheck: false }}
                  required
                />
              )}

              {addMode === 'manual' && (
                <>
                  <TextField
                    fullWidth
                    label="Issuer"
                    value={issuer}
                    onChange={(e) => setIssuer(e.target.value)}
                    required
                  />
                  <TextField
                    fullWidth
                    label="Account (email or username)"
                    value={accountName}
                    onChange={(e) => setAccountName(e.target.value)}
                  />
                  <TextField
                    fullWidth
                    label="Base32 Secret Key"
                    value={secretInput}
                    onChange={(e) => setSecretInput(e.target.value)}
                    autoComplete="off"
                    inputProps={{ autoComplete: 'off', spellCheck: false }}
                    required
                  />
                  <Stack direction={{ xs: 'column', sm: 'row' }} spacing={1.5}>
                    <TextField
                      select
                      fullWidth
                      label="Type"
                      value={oathType}
                      onChange={(e) => setOathType(e.target.value as OathType)}
                    >
                      <MenuItem value="totp">TOTP</MenuItem>
                      <MenuItem value="hotp">HOTP</MenuItem>
                    </TextField>
                    <TextField
                      select
                      fullWidth
                      label="Algorithm"
                      value={algorithm}
                      onChange={(e) => setAlgorithm(e.target.value as OathAlgorithm)}
                    >
                      <MenuItem value="SHA1">SHA1</MenuItem>
                      <MenuItem value="SHA256">SHA256</MenuItem>
                      <MenuItem value="SHA512">SHA512</MenuItem>
                    </TextField>
                    <TextField
                      select
                      fullWidth
                      label="Digits"
                      value={digits}
                      onChange={(e) => setDigits(Number(e.target.value) as 6 | 8)}
                    >
                      <MenuItem value={6}>6</MenuItem>
                      <MenuItem value={8}>8</MenuItem>
                    </TextField>
                  </Stack>
                </>
              )}

              <FormControlLabel
                control={
                  <Switch
                    checked={touchRequired}
                    onChange={(e) => setTouchRequired(e.target.checked)}
                  />
                }
                label="Require physical touch on VeriKey"
              />
            </Stack>
          </DialogContent>
          <DialogActions>
            <Button variant="text" onClick={() => setAddOpen(false)} disabled={savingAccount}>
              Cancel
            </Button>
            <Button
              type="submit"
              variant="contained"
              disabled={savingAccount}
              startIcon={savingAccount ? <CircularProgress size={16} color="inherit" /> : undefined}
            >
              {savingAccount ? 'Saving…' : 'Save Account'}
            </Button>
          </DialogActions>
        </Box>
      </Dialog>

      {/* Delete OATH Account Dialog */}
      <Dialog
        open={Boolean(deleteTarget)}
        onClose={() => !deletingAccount && setDeleteTarget(null)}
        slotProps={{ transition: { onEntered: () => cancelDeleteRef.current?.focus() } }}
        aria-labelledby="delete-oath-title"
        aria-modal="true"
        maxWidth="xs"
        fullWidth
      >
        <DialogTitle id="delete-oath-title">Delete 2FA account?</DialogTitle>
        <DialogContent>
          <Typography variant="body2">
            Removing <strong>{deleteTarget?.issuer}</strong> ({deleteTarget?.account || deleteTarget?.name})
            from VeriKey cannot be undone.
          </Typography>
        </DialogContent>
        <DialogActions>
          <Button
            ref={cancelDeleteRef}
            autoFocus
            variant="text"
            onClick={() => setDeleteTarget(null)}
            disabled={deletingAccount}
          >
            Cancel
          </Button>
          <Button
            variant="contained"
            color="error"
            onClick={() => void handleDeleteAccount()}
            disabled={deletingAccount}
            startIcon={deletingAccount ? <CircularProgress size={16} color="inherit" /> : undefined}
          >
            {deletingAccount ? 'Deleting…' : 'Delete account'}
          </Button>
        </DialogActions>
      </Dialog>
    </Stack>
  );
};
