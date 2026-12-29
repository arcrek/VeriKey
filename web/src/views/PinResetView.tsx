import React, { useCallback, useEffect, useRef, useState } from 'react';
import {
  Alert,
  Box,
  Button,
  Card,
  CardContent,
  Checkbox,
  Chip,
  CircularProgress,
  Dialog,
  DialogActions,
  DialogContent,
  DialogTitle,
  FormControlLabel,
  Stack,
  TextField,
  Typography,
} from '@mui/material';
import WarningAmberIcon from '@mui/icons-material/WarningAmber';
import { DisconnectedOnboarding } from '../components/DisconnectedOnboarding';
import { SessionLockedCard } from '../components/SessionLockedCard';
import { useDevice } from '../state/DeviceContext';
import { M3_SHAPE } from '../theme/m3-theme';
import { VeriKeyError } from '../usb/error-messages';

export const PinResetView: React.FC = () => {
  const {
    connected,
    sessionUnlocked,
    ctap2,
    oath,
    setPinToken,
    setOathUnlocked,
    showSnackbar,
    reportError,
  } = useDevice();

  const [pinSet, setPinSet] = useState(false);
  const [pinRetries, setPinRetries] = useState<number | null>(null);
  const [oathProtected, setOathProtected] = useState(false);
  const [oathDeviceId, setOathDeviceId] = useState<Uint8Array>(new Uint8Array(0));

  // FIDO2 PIN Modal
  const [pinModalOpen, setPinModalOpen] = useState(false);
  const [currentPin, setCurrentPin] = useState('');
  const [newPin, setNewPin] = useState('');
  const [confirmPin, setConfirmPin] = useState('');
  const [pinModalError, setPinModalError] = useState<string | null>(null);
  const [savingPin, setSavingPin] = useState(false);

  // OATH Password Modal & Remove Confirmation Dialog
  const [oathModalOpen, setOathModalOpen] = useState(false);
  const [newOathPw, setNewOathPw] = useState('');
  const [savingOathPw, setSavingOathPw] = useState(false);
  const [removeOathDialogOpen, setRemoveOathDialogOpen] = useState(false);
  const [removeOathError, setRemoveOathError] = useState<string | null>(null);
  const [removingOathPw, setRemovingOathPw] = useState(false);
  const cancelRemoveOathRef = useRef<HTMLButtonElement | null>(null);

  // FIDO2 Factory Reset two-step modal
  const [resetDialogOpen, setResetDialogOpen] = useState(false);
  const [resetChecked, setResetChecked] = useState(false);
  const [resetError, setResetError] = useState<string | null>(null);
  const [resetting, setResetting] = useState(false);
  const cancelResetRef = useRef<HTMLButtonElement | null>(null);

  const loadStatuses = useCallback(async () => {
    if (!connected || !sessionUnlocked) return;
    try {
      const info = await ctap2.getInfo(true);
      setPinSet(info.clientPinSet);
      if (info.clientPinSet) {
        setPinRetries(await ctap2.getPinRetries());
      } else {
        setPinRetries(null);
      }
      const oathInfo = await oath.select();
      setOathProtected(oathInfo.passwordProtected);
      setOathDeviceId(oathInfo.deviceId);
    } catch (err) {
      reportError(err);
    }
  }, [connected, sessionUnlocked, ctap2, oath, reportError]);

  useEffect(() => {
    void loadStatuses();
  }, [loadStatuses]);

  const validateNewPin = (val: string): string | null => {
    const byteLen = new TextEncoder().encode(val).length;
    if (byteLen < 4 || byteLen > 63) {
      return 'PIN must be between 4 and 63 UTF-8 bytes.';
    }
    return null;
  };

  const handleSavePin = async (e: React.FormEvent) => {
    e.preventDefault();
    const errMsg = validateNewPin(newPin);
    if (errMsg) {
      setPinModalError(errMsg);
      return;
    }
    if (newPin !== confirmPin) {
      setPinModalError('New PIN and confirmation do not match.');
      return;
    }
    setSavingPin(true);
    setPinModalError(null);
    try {
      if (pinSet) {
        await ctap2.changePin(currentPin, newPin);
        showSnackbar('FIDO2 PIN updated.');
      } else {
        await ctap2.setPin(newPin);
        showSnackbar('FIDO2 PIN set.');
      }
      setCurrentPin('');
      setNewPin('');
      setConfirmPin('');
      setPinToken(null);
      setPinModalOpen(false);
      await loadStatuses();
    } catch (err) {
      const mapped = reportError(err);
      setPinModalError(mapped.message);
    } finally {
      setSavingPin(false);
    }
  };

  const handleSaveOathPassword = async (e: React.FormEvent) => {
    e.preventDefault();
    setSavingOathPw(true);
    try {
      await oath.setPassword(newOathPw || null, oathDeviceId);
      setNewOathPw('');
      setOathModalOpen(false);
      showSnackbar('OATH password updated.');
      await loadStatuses();
    } catch (err) {
      reportError(err);
    } finally {
      setSavingOathPw(false);
    }
  };

  const handleRemoveOathPassword = async () => {
    if (removingOathPw) return;
    setRemovingOathPw(true);
    setRemoveOathError(null);
    try {
      await oath.setPassword(null, oathDeviceId);
      setOathUnlocked(false);
      setRemoveOathDialogOpen(false);
      showSnackbar('OATH password removed.');
      await loadStatuses();
    } catch (err) {
      const mapped = reportError(err);
      setRemoveOathError(mapped.message);
    } finally {
      setRemovingOathPw(false);
    }
  };

  const handleExecuteReset = async () => {
    setResetting(true);
    setResetError(null);
    try {
      await ctap2.reset();
      setPinToken(null);
      setResetDialogOpen(false);
      setResetChecked(false);
      showSnackbar('FIDO2 factory reset complete. All passkeys and PIN were cleared.');
      await loadStatuses();
    } catch (err) {
      if (err instanceof VeriKeyError && err.code === 'CTAP2_ERR_NOT_ALLOWED') {
        setResetError(
          '10-second boot window expired (CTAP2_ERR_NOT_ALLOWED). Unplug VeriKey, replug it, and click Continue within 10 seconds.',
        );
      } else {
        const mapped = reportError(err);
        setResetError(mapped.message);
      }
    } finally {
      setResetting(false);
    }
  };

  if (!connected) return <DisconnectedOnboarding />;
  if (!sessionUnlocked) return <SessionLockedCard />;

  return (
    <Stack spacing={3}>
      <Box>
        <Typography variant="h4" component="h1">
          PIN &amp; Reset
        </Typography>
        <Typography variant="body2" color="text.secondary">
          Manage your FIDO2 PIN, OATH password, and hardware reset controls.
        </Typography>
      </Box>

      {/* FIDO2 PIN Card */}
      <Card>
        <CardContent sx={{ p: 3 }}>
          <Stack direction="row" alignItems="center" justifyContent="space-between" flexWrap="wrap" gap={1}>
            <Box>
              <Typography variant="h6" component="h2">
                FIDO2 PIN
              </Typography>
              <Typography variant="body2" color="text.secondary">
                Protects passkey registration, sign-in, and credential management.
              </Typography>
            </Box>
            <Stack direction="row" spacing={1} alignItems="center">
              <Chip
                label={pinSet ? 'PIN Set' : 'PIN Not Set'}
                sx={{
                  bgcolor: pinSet
                    ? 'var(--mui-palette-m3-primaryContainer)'
                    : 'var(--mui-palette-m3-surfaceContainerHighest)',
                  color: pinSet
                    ? 'var(--mui-palette-m3-onPrimaryContainer)'
                    : 'var(--mui-palette-m3-onSurface)',
                }}
              />
              {pinRetries !== null && (
                <Chip
                  label={`${pinRetries} of 8 retries left`}
                  color={pinRetries <= 3 ? 'error' : 'default'}
                />
              )}
            </Stack>
          </Stack>
          <Box sx={{ mt: 2 }}>
            <Button variant="contained" onClick={() => setPinModalOpen(true)}>
              {pinSet ? 'Change PIN' : 'Set PIN'}
            </Button>
          </Box>
        </CardContent>
      </Card>

      {/* OATH Password Card */}
      <Card>
        <CardContent sx={{ p: 3 }}>
          <Stack direction="row" alignItems="center" justifyContent="space-between" flexWrap="wrap" gap={1}>
            <Box>
              <Typography variant="h6" component="h2">
                OATH 2FA Password
              </Typography>
              <Typography variant="body2" color="text.secondary">
                Optional password protecting your stored TOTP/HOTP accounts.
              </Typography>
            </Box>
            <Chip label={oathProtected ? 'Protected' : 'Unprotected'} />
          </Stack>
          <Stack direction="row" spacing={1.5} flexWrap="wrap" useFlexGap sx={{ mt: 2 }}>
            <Button variant="contained" onClick={() => setOathModalOpen(true)} disabled={removingOathPw}>
              {oathProtected ? 'Change Password' : 'Set Password'}
            </Button>
            {oathProtected && (
              <Button
                variant="outlined"
                onClick={() => {
                  setRemoveOathError(null);
                  setRemoveOathDialogOpen(true);
                }}
                disabled={removingOathPw}
              >
                Remove Password
              </Button>
            )}
          </Stack>
        </CardContent>
      </Card>

      {/* Danger Zone — 32px spatial separation */}
      <Card
        sx={{
          mt: 4,
          borderColor: 'var(--mui-palette-m3-error)',
          overflow: 'hidden',
        }}
      >
        <Box
          sx={{
            px: 3,
            py: 1.5,
            bgcolor: 'var(--mui-palette-m3-errorContainer)',
            color: 'var(--mui-palette-m3-onErrorContainer)',
            display: 'flex',
            alignItems: 'center',
            gap: 1,
          }}
        >
          <WarningAmberIcon fontSize="small" />
          <Typography variant="subtitle1" component="h2">
            Danger Zone
          </Typography>
        </Box>
        <CardContent sx={{ p: 3 }}>
          <Typography variant="h6" component="h3" gutterBottom>
            Reset FIDO2 (Clears PIN &amp; Deletes All Passkeys)
          </Typography>
          <Typography variant="body2" color="text.secondary" sx={{ mb: 2 }}>
            Permanently erases all FIDO2 passkeys and clears your FIDO2 PIN. Your OATH 2FA accounts
            are NOT affected by FIDO2 Reset.
          </Typography>
          <Button
            variant="contained"
            color="error"
            onClick={() => {
              setResetChecked(false);
              setResetError(null);
              setResetDialogOpen(true);
            }}
          >
            Reset FIDO2 (Clears PIN &amp; Deletes All Passkeys)
          </Button>
        </CardContent>
      </Card>

      {/* Set / Change FIDO2 PIN Modal */}
      <Dialog
        open={pinModalOpen}
        onClose={() => !savingPin && setPinModalOpen(false)}
        aria-labelledby="fido-pin-dialog-title"
        aria-modal="true"
        maxWidth="xs"
        fullWidth
      >
        <DialogTitle id="fido-pin-dialog-title">
          {pinSet ? 'Change FIDO2 PIN' : 'Set FIDO2 PIN'}
        </DialogTitle>
        <Box
          component="form"
          onSubmit={(e) => void handleSavePin(e)}
          sx={{ display: 'flex', flexDirection: 'column', minHeight: 0, flex: '1 1 auto' }}
        >
          <DialogContent>
            <Stack spacing={2}>
              {pinModalError && <Alert severity="error">{pinModalError}</Alert>}
              {pinSet && (
                <TextField
                  fullWidth
                  label="Current PIN"
                  type="password"
                  value={currentPin}
                  onChange={(e) => setCurrentPin(e.target.value)}
                  autoComplete="off"
                  slotProps={{ htmlInput: { autoComplete: 'off', spellCheck: false } }}
                  required
                />
              )}
              <TextField
                fullWidth
                label="New PIN (4–63 UTF-8 bytes)"
                type="password"
                value={newPin}
                onChange={(e) => setNewPin(e.target.value)}
                onBlur={() => setPinModalError(validateNewPin(newPin))}
                autoComplete="off"
                slotProps={{ htmlInput: { autoComplete: 'off', spellCheck: false } }}
                required
              />
              <TextField
                fullWidth
                label="Confirm New PIN"
                type="password"
                value={confirmPin}
                onChange={(e) => setConfirmPin(e.target.value)}
                autoComplete="off"
                slotProps={{ htmlInput: { autoComplete: 'off', spellCheck: false } }}
                required
              />
            </Stack>
          </DialogContent>
          <DialogActions>
            <Button variant="text" onClick={() => setPinModalOpen(false)} disabled={savingPin}>
              Cancel
            </Button>
            <Button
              type="submit"
              variant="contained"
              disabled={savingPin}
              startIcon={savingPin ? <CircularProgress size={16} color="inherit" /> : undefined}
            >
              {savingPin ? 'Saving…' : 'Save PIN'}
            </Button>
          </DialogActions>
        </Box>
      </Dialog>

      {/* Set / Change OATH Password Modal */}
      <Dialog
        open={oathModalOpen}
        onClose={() => !savingOathPw && setOathModalOpen(false)}
        aria-labelledby="oath-pw-dialog-title"
        aria-modal="true"
        maxWidth="xs"
        fullWidth
      >
        <DialogTitle id="oath-pw-dialog-title">
          {oathProtected ? 'Change OATH Password' : 'Set OATH Password'}
        </DialogTitle>
        <Box
          component="form"
          onSubmit={(e) => void handleSaveOathPassword(e)}
          sx={{ display: 'flex', flexDirection: 'column', minHeight: 0, flex: '1 1 auto' }}
        >
          <DialogContent>
            <TextField
              fullWidth
              label="New OATH Password"
              type="password"
              value={newOathPw}
              onChange={(e) => setNewOathPw(e.target.value)}
              autoComplete="off"
              slotProps={{ htmlInput: { autoComplete: 'off', spellCheck: false } }}
              required
            />
          </DialogContent>
          <DialogActions>
            <Button variant="text" onClick={() => setOathModalOpen(false)} disabled={savingOathPw}>
              Cancel
            </Button>
            <Button
              type="submit"
              variant="contained"
              disabled={savingOathPw || !newOathPw}
              startIcon={savingOathPw ? <CircularProgress size={16} color="inherit" /> : undefined}
            >
              {savingOathPw ? 'Saving…' : 'Save Password'}
            </Button>
          </DialogActions>
        </Box>
      </Dialog>

      {/* Remove OATH Password Confirmation Dialog */}
      <Dialog
        open={removeOathDialogOpen}
        onClose={() => !removingOathPw && setRemoveOathDialogOpen(false)}
        slotProps={{ transition: { onEntered: () => cancelRemoveOathRef.current?.focus() } }}
        aria-labelledby="remove-oath-pw-title"
        aria-modal="true"
        maxWidth="xs"
        fullWidth
      >
        <DialogTitle id="remove-oath-pw-title">Remove OATH 2FA password?</DialogTitle>
        <DialogContent>
          <Stack spacing={1.5}>
            <Typography variant="body2" color="text.secondary">
              Stored TOTP and HOTP accounts will no longer require a password to view or manage once
              your VeriKey management session is unlocked. Your existing 2FA accounts will remain
              intact.
            </Typography>
            {removeOathError && <Alert severity="error">{removeOathError}</Alert>}
          </Stack>
        </DialogContent>
        <DialogActions>
          <Button
            ref={cancelRemoveOathRef}
            autoFocus
            variant="text"
            onClick={() => setRemoveOathDialogOpen(false)}
            disabled={removingOathPw}
          >
            Cancel
          </Button>
          <Button
            variant="contained"
            color="error"
            onClick={() => void handleRemoveOathPassword()}
            disabled={removingOathPw}
            startIcon={removingOathPw ? <CircularProgress size={16} color="inherit" /> : undefined}
          >
            {removingOathPw ? 'Removing…' : 'Remove Password'}
          </Button>
        </DialogActions>
      </Dialog>

      {/* Two-Step FIDO2 Factory Reset Dialog */}
      <Dialog
        open={resetDialogOpen}
        onClose={() => !resetting && setResetDialogOpen(false)}
        slotProps={{ transition: { onEntered: () => cancelResetRef.current?.focus() } }}
        aria-labelledby="reset-fido2-title"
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
          }}
        >
          <DialogTitle id="reset-fido2-title" sx={{ p: 0 }}>
            Reset FIDO2 (Clears PIN &amp; Deletes All Passkeys)
          </DialogTitle>
        </Box>
        <DialogContent sx={{ pt: 2.5 }}>
          <Stack spacing={2}>
            <Typography variant="subtitle1">
              Step 1: Prepare the 10-Second USB Boot Window
            </Typography>
            <Stack
              spacing={1}
              sx={{
                p: 2,
                borderRadius: M3_SHAPE.md,
                bgcolor: 'var(--mui-palette-m3-surfaceContainerDefault)',
                border: '1px solid var(--mui-palette-m3-outlineVariant)',
              }}
            >
              <Typography variant="body2">
                <strong>1.</strong> Unplug VeriKey from USB.
              </Typography>
              <Typography variant="body2">
                <strong>2.</strong> Replug VeriKey now.
              </Typography>
              <Typography variant="body2">
                <strong>3.</strong> Within 10 seconds of plugging in, check the box below and click{' '}
                <strong>Continue to Touch Confirm</strong>.
              </Typography>
            </Stack>

            {resetError && <Alert severity="error">{resetError}</Alert>}

            <FormControlLabel
              control={
                <Checkbox
                  checked={resetChecked}
                  onChange={(e) => setResetChecked(e.target.checked)}
                />
              }
              label="I understand this permanently deletes all FIDO2 passkeys and clears my FIDO2 PIN."
            />
          </Stack>
        </DialogContent>
        <DialogActions>
          <Button
            ref={cancelResetRef}
            autoFocus
            variant="text"
            onClick={() => setResetDialogOpen(false)}
            disabled={resetting}
          >
            Cancel
          </Button>
          <Button
            variant="contained"
            color="error"
            disabled={!resetChecked || resetting}
            onClick={() => void handleExecuteReset()}
            startIcon={resetting ? <CircularProgress size={16} color="inherit" /> : undefined}
          >
            {resetting ? 'Waiting for Touch…' : 'Continue to Touch Confirm'}
          </Button>
        </DialogActions>
      </Dialog>
    </Stack>
  );
};
