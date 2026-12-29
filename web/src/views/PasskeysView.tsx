import React, { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import {
  Alert,
  Box,
  Button,
  Card,
  CardContent,
  Chip,
  CircularProgress,
  Dialog,
  DialogActions,
  DialogContent,
  DialogTitle,
  Divider,
  IconButton,
  InputAdornment,
  LinearProgress,
  Stack,
  TextField,
  Typography,
} from '@mui/material';
import DeleteOutlineIcon from '@mui/icons-material/DeleteOutline';
import KeyOutlinedIcon from '@mui/icons-material/KeyOutlined';
import SearchIcon from '@mui/icons-material/Search';
import VisibilityIcon from '@mui/icons-material/Visibility';
import VisibilityOffIcon from '@mui/icons-material/VisibilityOff';
import WarningAmberIcon from '@mui/icons-material/WarningAmber';
import { DisconnectedOnboarding } from '../components/DisconnectedOnboarding';
import { ServiceIcon } from '../components/ServiceIcon';
import { SessionLockedCard } from '../components/SessionLockedCard';
import type { CredsMetadata, DiscoverableCredential } from '../protocols/ctap2-client';
import { useDevice } from '../state/DeviceContext';
import { M3_MOTION, M3_SHAPE, monoMetaSx } from '../theme/m3-theme';
import { VeriKeyError } from '../usb/error-messages';

function isPinTokenExpiredError(err: unknown): boolean {
  return (
    err instanceof VeriKeyError &&
    (err.code === 'CTAP2_ERR_PIN_AUTH_INVALID' || err.code === 'CTAP2_ERR_PIN_TOKEN_EXPIRED')
  );
}

function toHexPrefix(bytes: Uint8Array): string {
  return Array.from(bytes.slice(0, 6))
    .map((b) => b.toString(16).padStart(2, '0'))
    .join('');
}

export const PasskeysView: React.FC = () => {
  const {
    connected,
    sessionUnlocked,
    ctap2,
    pinToken,
    pinProtocol,
    setPinToken,
    setActiveDestination,
    showSnackbar,
    reportError,
  } = useDevice();

  const [pinSet, setPinSet] = useState<boolean | null>(null);
  const [retries, setRetries] = useState<number | null>(null);
  const [pinInput, setPinInput] = useState('');
  const [showPin, setShowPin] = useState(false);
  const [submitting, setSubmitting] = useState(false);
  const [pinError, setPinError] = useState<string | null>(null);

  const [loadingCreds, setLoadingCreds] = useState(false);
  const [metadata, setMetadata] = useState<CredsMetadata | null>(null);
  const [credentials, setCredentials] = useState<DiscoverableCredential[]>([]);
  const [searchQuery, setSearchQuery] = useState('');
  const [deleteTarget, setDeleteTarget] = useState<DiscoverableCredential | null>(null);
  const [deleting, setDeleting] = useState(false);

  const cancelDeleteRef = useRef<HTMLButtonElement | null>(null);

  const loadPinStatus = useCallback(async () => {
    if (!connected || !sessionUnlocked) return;
    try {
      const info = await ctap2.getInfo(true);
      setPinSet(info.clientPinSet);
      if (info.clientPinSet) {
        const r = await ctap2.getPinRetries();
        setRetries(r);
      } else {
        setRetries(null);
      }
    } catch (err) {
      reportError(err);
    }
  }, [connected, sessionUnlocked, ctap2, reportError]);

  const loadCredentials = useCallback(async () => {
    if (!connected || !sessionUnlocked || !pinToken) return;
    setLoadingCreds(true);
    try {
      const meta = await ctap2.getCredsMetadata(pinToken, pinProtocol);
      const rps = await ctap2.enumerateRPs(pinToken, pinProtocol);
      const all: DiscoverableCredential[] = [];
      for (const rp of rps) {
        const rpCreds = await ctap2.enumerateCredentials(pinToken, pinProtocol, rp);
        all.push(...rpCreds);
      }
      setMetadata(meta);
      setCredentials(all);
    } catch (err) {
      if (isPinTokenExpiredError(err)) {
        setPinToken(null);
      }
      reportError(err);
    } finally {
      setLoadingCreds(false);
    }
  }, [connected, sessionUnlocked, pinToken, pinProtocol, ctap2, setPinToken, reportError]);

  useEffect(() => {
    void loadPinStatus();
  }, [loadPinStatus]);

  useEffect(() => {
    if (pinToken) {
      void loadCredentials();
    } else {
      setCredentials([]);
      setMetadata(null);
    }
  }, [pinToken, loadCredentials]);

  const handleUnlockPin = async (e: React.FormEvent) => {
    e.preventDefault();
    if (!pinInput) return;
    setSubmitting(true);
    setPinError(null);
    try {
      const { token, protocol } = await ctap2.getPinToken(pinInput);
      setPinInput('');
      setPinToken(token, protocol);
    } catch (err) {
      const mapped = reportError(err);
      setPinError(mapped.message);
      await loadPinStatus();
    } finally {
      setSubmitting(false);
    }
  };

  const handleConfirmDelete = async () => {
    if (!deleteTarget || !pinToken) return;
    setDeleting(true);
    try {
      await ctap2.deleteCredential(pinToken, pinProtocol, deleteTarget.credentialId);
      showSnackbar(`Deleted passkey for ${deleteTarget.userName} on ${deleteTarget.rpId}`);
      setDeleteTarget(null);
      await loadCredentials();
    } catch (err) {
      if (isPinTokenExpiredError(err)) {
        setDeleteTarget(null);
        setPinToken(null);
      }
      reportError(err);
    } finally {
      setDeleting(false);
    }
  };

  const groupedByRp = useMemo(() => {
    const q = searchQuery.trim().toLowerCase();
    const filtered = q
      ? credentials.filter(
          (c) =>
            c.rpId.toLowerCase().includes(q) ||
            c.userName.toLowerCase().includes(q) ||
            c.userDisplayName.toLowerCase().includes(q),
        )
      : credentials;
    const map = new Map<string, DiscoverableCredential[]>();
    for (const cred of filtered) {
      const list = map.get(cred.rpId) ?? [];
      list.push(cred);
      map.set(cred.rpId, list);
    }
    return Array.from(map.entries());
  }, [credentials, searchQuery]);

  if (!connected) return <DisconnectedOnboarding />;
  if (!sessionUnlocked) return <SessionLockedCard />;

  const totalSlots = metadata
    ? metadata.existingResidentCredentialsCount +
      metadata.maxPossibleRemainingResidentCredentialsCount
    : 64;
  const usedSlots = metadata?.existingResidentCredentialsCount ?? credentials.length;
  const usedPercent = totalSlots > 0 ? Math.min(100, Math.round((usedSlots / totalSlots) * 100)) : 0;

  return (
    <Stack spacing={3} useFlexGap>
      <Box>
        <Typography variant="h4" component="h1">
          Passkeys
        </Typography>
        <Typography variant="body2" color="text.secondary">
          Manage discoverable FIDO2 credentials stored on your VeriKey.
        </Typography>
      </Box>

      {pinSet === false && (
        <Card sx={{ maxWidth: 520, alignSelf: 'center', width: '100%' }}>
          <CardContent sx={{ p: 3 }}>
            <Typography variant="h6" component="h2" gutterBottom>
              FIDO2 PIN required
            </Typography>
            <Typography variant="body2" color="text.secondary" sx={{ mb: 2 }}>
              Your VeriKey does not have a FIDO2 PIN set yet. Set a PIN in PIN &amp; Reset before
              inspecting or deleting discoverable passkeys.
            </Typography>
            <Button variant="contained" onClick={() => setActiveDestination('pin-reset')}>
              Go to PIN &amp; Reset
            </Button>
          </CardContent>
        </Card>
      )}

      {pinSet !== false && !pinToken && (
        <Card sx={{ maxWidth: 480, alignSelf: 'center', width: '100%' }}>
          <CardContent sx={{ p: 3 }}>
            <Typography variant="h6" component="h2" gutterBottom>
              Unlock Passkeys
            </Typography>
            <Typography variant="body2" color="text.secondary" sx={{ mb: 2.5 }}>
              Your FIDO2 PIN token is kept only in volatile memory and expires automatically after
              30 seconds of FIDO2 inactivity.
            </Typography>

            <Box component="form" onSubmit={(e) => void handleUnlockPin(e)}>
              <TextField
                fullWidth
                label="FIDO2 PIN"
                type={showPin ? 'text' : 'password'}
                value={pinInput}
                onChange={(e) => setPinInput(e.target.value)}
                autoComplete="off"
                error={Boolean(pinError) || (retries !== null && retries <= 3)}
                helperText={
                  pinError ? (
                    pinError
                  ) : retries !== null ? (
                    <Stack component="span" direction="row" spacing={0.5} alignItems="center">
                      {retries <= 3 && <WarningAmberIcon fontSize="inherit" />}
                      <span>{retries} attempts remaining</span>
                    </Stack>
                  ) : (
                    'Enter your VeriKey FIDO2 PIN'
                  )
                }
                slotProps={{
                  htmlInput: { autoComplete: 'off', spellCheck: false },
                  input: {
                    endAdornment: (
                      <InputAdornment position="end">
                        <IconButton
                          aria-label={showPin ? 'Hide PIN' : 'Show PIN'}
                          onClick={() => setShowPin((v) => !v)}
                          edge="end"
                        >
                          {showPin ? <VisibilityOffIcon /> : <VisibilityIcon />}
                        </IconButton>
                      </InputAdornment>
                    ),
                  },
                }}
                sx={{ mb: 2.5 }}
              />
              <Button
                type="submit"
                variant="contained"
                fullWidth
                disabled={submitting || pinInput.length < 4}
                startIcon={submitting ? <CircularProgress size={16} color="inherit" /> : undefined}
              >
                {submitting ? 'Unlocking…' : 'Unlock Passkeys'}
              </Button>
            </Box>
          </CardContent>
        </Card>
      )}

      {pinToken && (
        <>
          {/* Capacity Bar Card */}
          <Card>
            <CardContent sx={{ p: 2.5 }}>
              <Stack
                direction="row"
                justifyContent="space-between"
                alignItems="center"
                sx={{ mb: 1 }}
              >
                <Typography variant="subtitle1" component="h2">
                  Passkey Storage
                </Typography>
                <Typography variant="caption" sx={monoMetaSx}>
                  {usedSlots} / {totalSlots} slots used
                </Typography>
              </Stack>
              <LinearProgress
                variant="determinate"
                value={usedPercent}
                color={usedPercent >= 95 ? 'error' : usedPercent >= 80 ? 'warning' : 'primary'}
                aria-label="Passkey storage capacity"
              />
            </CardContent>
          </Card>

          {/* Search Filter */}
          <TextField
            fullWidth
            placeholder="Filter by website (e.g. github.com) or username"
            value={searchQuery}
            onChange={(e) => setSearchQuery(e.target.value)}
            slotProps={{
              input: {
                startAdornment: (
                  <InputAdornment position="start">
                    <SearchIcon fontSize="small" />
                  </InputAdornment>
                ),
                sx: { borderRadius: M3_SHAPE.full },
              },
            }}
          />

          {loadingCreds ? (
            <Box sx={{ textAlign: 'center', py: 5 }}>
              <CircularProgress />
            </Box>
          ) : groupedByRp.length === 0 ? (
            <Card>
              <CardContent sx={{ p: 4, textAlign: 'center' }}>
                <KeyOutlinedIcon sx={{ fontSize: 40, color: 'text.secondary', mb: 1 }} />
                {searchQuery.trim() && credentials.length > 0 ? (
                  <>
                    <Typography variant="subtitle1" component="h2" gutterBottom>
                      No passkeys match &ldquo;{searchQuery.trim()}&rdquo;
                    </Typography>
                    <Typography variant="body2" color="text.secondary" sx={{ mb: 2 }}>
                      Try a different website domain or username.
                    </Typography>
                    <Button variant="outlined" onClick={() => setSearchQuery('')}>
                      Clear filter
                    </Button>
                  </>
                ) : (
                  <>
                    <Typography variant="subtitle1" component="h2" gutterBottom>
                      No discoverable passkeys stored yet
                    </Typography>
                    <Typography variant="body2" color="text.secondary">
                      Passkeys you register on websites with resident keys enabled will appear here.
                    </Typography>
                  </>
                )}
              </CardContent>
            </Card>
          ) : (
            <Stack spacing={2}>
              {groupedByRp.map(([rpId, creds]) => (
                <Card key={rpId}>
                  <CardContent sx={{ p: 2.5 }}>
                    <Stack direction="row" alignItems="center" spacing={1.5} sx={{ mb: 1.5 }}>
                      <ServiceIcon kind="rpId" value={rpId} />
                      <Typography
                        variant="subtitle1"
                        component="h2"
                        noWrap
                        title={rpId}
                        sx={{ flexGrow: 1, minWidth: 0 }}
                      >
                        {rpId}
                      </Typography>
                      <Chip size="small" label={`${creds.length}`} sx={{ flexShrink: 0 }} />
                    </Stack>

                    <Stack divider={<Divider />}>
                      {creds.map((cred) => {
                        const idHex = toHexPrefix(cred.credentialId);
                        return (
                          <Stack
                            key={idHex}
                            direction="row"
                            alignItems="center"
                            spacing={1.5}
                            sx={{
                              minHeight: 56,
                              py: 1,
                              px: 1,
                              mx: -1,
                              borderRadius: M3_SHAPE.sm,
                              transition: `background-color ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}`,
                              '&:hover': {
                                bgcolor: 'var(--mui-palette-m3-surfaceContainerDefault)',
                              },
                            }}
                          >
                            <Box sx={{ flexGrow: 1, minWidth: 0 }}>
                              <Typography variant="body1" noWrap>
                                {cred.userDisplayName || cred.userName}
                              </Typography>
                              <Typography variant="body2" color="text.secondary" noWrap>
                                {cred.userName} ·{' '}
                                <Box component="span" sx={monoMetaSx}>
                                  {idHex}
                                </Box>
                              </Typography>
                            </Box>
                            <IconButton
                              aria-label={`Delete passkey for ${cred.userName} on ${cred.rpId}`}
                              onClick={() => setDeleteTarget(cred)}
                              color="error"
                            >
                              <DeleteOutlineIcon />
                            </IconButton>
                          </Stack>
                        );
                      })}
                    </Stack>
                  </CardContent>
                </Card>
              ))}
            </Stack>
          )}
        </>
      )}

      {/* Delete Confirmation Dialog */}
      <Dialog
        open={Boolean(deleteTarget)}
        onClose={() => !deleting && setDeleteTarget(null)}
        slotProps={{ transition: { onEntered: () => cancelDeleteRef.current?.focus() } }}
        aria-labelledby="delete-passkey-title"
        aria-modal="true"
        maxWidth="xs"
        fullWidth
      >
        <DialogTitle id="delete-passkey-title">Delete passkey?</DialogTitle>
        <DialogContent>
          {deleteTarget && (
            <Stack spacing={1.5}>
              <Alert severity="error" variant="outlined">
                You will no longer be able to sign in to <strong>{deleteTarget.rpId}</strong> with
                this passkey unless you register a new one.
              </Alert>
              <Typography variant="body2">
                Account: <strong>{deleteTarget.userName}</strong>
              </Typography>
            </Stack>
          )}
        </DialogContent>
        <DialogActions>
          <Button
            ref={cancelDeleteRef}
            autoFocus
            variant="text"
            onClick={() => setDeleteTarget(null)}
            disabled={deleting}
          >
            Cancel
          </Button>
          <Button
            variant="contained"
            color="error"
            onClick={() => void handleConfirmDelete()}
            disabled={deleting}
            startIcon={deleting ? <CircularProgress size={16} color="inherit" /> : undefined}
          >
            {deleting ? 'Deleting…' : 'Delete passkey'}
          </Button>
        </DialogActions>
      </Dialog>
    </Stack>
  );
};
