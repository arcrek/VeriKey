import React from 'react';
import { Box, Button, Card, CardContent, Stack, Typography } from '@mui/material';
import UsbIcon from '@mui/icons-material/Usb';
import HelpOutlineIcon from '@mui/icons-material/HelpOutline';
import SystemUpdateAltIcon from '@mui/icons-material/SystemUpdateAlt';
import { useDevice } from '../state/DeviceContext';

export const DisconnectedOnboarding: React.FC = () => {
  const {
    connectDevice,
    isWebUsbSupported,
    isMockMode,
    setTroubleshootingOpen,
    setActiveDestination,
    reportError,
  } = useDevice();

  const handleConnect = async () => {
    try {
      await connectDevice();
    } catch (err) {
      reportError(err);
    }
  };

  return (
    <Card sx={{ maxWidth: 560, mx: 'auto', mt: 2 }}>
      <CardContent sx={{ p: { xs: 3, sm: 4 }, textAlign: 'center' }}>
        <Box
          aria-hidden="true"
          sx={{
            width: 72,
            height: 72,
            mx: 'auto',
            mb: 2,
            borderRadius: '50%',
            bgcolor: 'var(--mui-palette-m3-primaryContainer)',
            color: 'var(--mui-palette-m3-onPrimaryContainer)',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
          }}
        >
          <UsbIcon sx={{ fontSize: 36 }} />
        </Box>

        <Typography variant="h4" component="h1" gutterBottom>
          Connect your VeriKey
        </Typography>
        <Typography variant="body1" color="text.secondary" sx={{ mb: 3 }}>
          Zero-install, zero-telemetry hardware management directly in your browser.
        </Typography>

        <Stack
          spacing={1.5}
          sx={{
            textAlign: 'left',
            mb: 3,
            p: 2,
            borderRadius: 3,
            bgcolor: 'var(--mui-palette-m3-surfaceContainerDefault)',
          }}
        >
          <Typography variant="body2">
            <strong>1.</strong> Plug your VeriKey ESP32-S3 into USB.
          </Typography>
          <Typography variant="body2">
            <strong>2.</strong> Click <strong>Connect VeriKey</strong> and select the device.
          </Typography>
          <Typography variant="body2">
            <strong>3.</strong> Press the physical button on VeriKey when prompted to unlock management.
          </Typography>
        </Stack>

        <Stack direction={{ xs: 'column', sm: 'row' }} spacing={1.5} justifyContent="center">
          <Button
            variant="contained"
            startIcon={<UsbIcon />}
            onClick={() => void handleConnect()}
            disabled={!isWebUsbSupported && !isMockMode}
          >
            Connect VeriKey
          </Button>
          <Button
            variant="outlined"
            startIcon={<HelpOutlineIcon />}
            onClick={() => setTroubleshootingOpen(true)}
          >
            USB Troubleshooting
          </Button>
        </Stack>

        <Box sx={{ mt: 2.5 }}>
          <Button
            variant="text"
            size="small"
            startIcon={<SystemUpdateAltIcon />}
            onClick={() => setActiveDestination('firmware')}
          >
            Need to flash a blank board? Open Firmware Recovery
          </Button>
        </Box>
      </CardContent>
    </Card>
  );
};
