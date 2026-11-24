import React, { useState } from 'react';
import { Box, Button, Card, CardContent, CircularProgress, Typography } from '@mui/material';
import LockOutlinedIcon from '@mui/icons-material/LockOutlined';
import { useDevice } from '../state/DeviceContext';

export const SessionLockedCard: React.FC = () => {
  const { unlockSession, reportError } = useDevice();
  const [unlocking, setUnlocking] = useState(false);

  const handleUnlock = async () => {
    setUnlocking(true);
    try {
      await unlockSession();
    } catch (err) {
      reportError(err);
    } finally {
      setUnlocking(false);
    }
  };

  return (
    <Card
      sx={{
        maxWidth: 520,
        mx: 'auto',
        mt: 2,
        bgcolor: 'var(--mui-palette-m3-tertiaryContainer)',
        color: 'var(--mui-palette-m3-onTertiaryContainer)',
        borderColor: 'var(--mui-palette-m3-tertiary)',
      }}
    >
      <CardContent sx={{ p: 3, textAlign: 'center' }}>
        <Box
          sx={{
            width: 56,
            height: 56,
            mx: 'auto',
            mb: 2,
            borderRadius: '50%',
            bgcolor: 'var(--mui-palette-m3-tertiary)',
            color: 'var(--mui-palette-m3-onTertiary)',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
          }}
        >
          <LockOutlinedIcon />
        </Box>
        <Typography variant="h6" component="h1" gutterBottom>
          Physical confirmation required to unlock management session
        </Typography>
        <Typography variant="body2" sx={{ mb: 2.5, opacity: 0.9 }}>
          Press the VeriKey button to open a temporary WebUSB management session. The session
          auto-locks when unplugged or after 5 minutes of inactivity.
        </Typography>
        <Button
          variant="contained"
          onClick={() => void handleUnlock()}
          disabled={unlocking}
          startIcon={unlocking ? <CircularProgress size={16} color="inherit" /> : <LockOutlinedIcon />}
        >
          {unlocking ? 'Waiting for touch…' : 'Unlock on VeriKey'}
        </Button>
      </CardContent>
    </Card>
  );
};
