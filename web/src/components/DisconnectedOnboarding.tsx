import React from 'react';
import { Box, Button, Card, CardContent, Chip, Stack, Typography } from '@mui/material';
import UsbIcon from '@mui/icons-material/Usb';
import HelpOutlineIcon from '@mui/icons-material/HelpOutline';
import SystemUpdateAltIcon from '@mui/icons-material/SystemUpdateAlt';
import { useDevice } from '../state/DeviceContext';
import { KeystoneMark } from './KeystoneMark';
import { M3_SHAPE } from '../theme/m3-theme';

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
            borderRadius: M3_SHAPE.lg,
            bgcolor: 'var(--mui-palette-m3-surfaceContainerDefault)',
            border: '1px solid var(--mui-palette-m3-outlineVariant)',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
          }}
        >
          <KeystoneMark size={40} />
        </Box>

        <Typography variant="h4" component="h1" gutterBottom>
          Connect your VeriKey
        </Typography>
        <Typography
          variant="body1"
          color="text.secondary"
          sx={{ mb: 2, maxWidth: '46ch', mx: 'auto' }}
        >
          Zero-install, zero-telemetry hardware management for unified multi-MCU VeriKey security
          keys directly in your browser.
        </Typography>

        <Stack
          direction="row"
          spacing={1}
          useFlexGap
          flexWrap="wrap"
          justifyContent="center"
          sx={{ mb: 3 }}
        >
          <Chip
            size="small"
            label="STM32U585 · TF-M"
            sx={{
              bgcolor: 'var(--mui-palette-m3-primaryContainer)',
              color: 'var(--mui-palette-m3-onPrimaryContainer)',
            }}
          />
          <Chip
            size="small"
            label="ESP32-S3"
            sx={{
              bgcolor: 'var(--mui-palette-m3-secondaryContainer)',
              color: 'var(--mui-palette-m3-onSecondaryContainer)',
            }}
          />
          <Chip
            size="small"
            label="PN7160 NFC"
            sx={{
              bgcolor: 'var(--mui-palette-m3-primaryContainer)',
              color: 'var(--mui-palette-m3-onPrimaryContainer)',
            }}
          />
          <Chip
            size="small"
            label="Fresh-Edge BTN_OK UP"
            sx={{
              bgcolor: 'var(--mui-palette-m3-tertiaryContainer)',
              color: 'var(--mui-palette-m3-onTertiaryContainer)',
            }}
          />
        </Stack>

        <Stack
          spacing={1.5}
          sx={{
            textAlign: 'left',
            mb: 3,
            p: 2,
            borderRadius: M3_SHAPE.md,
            bgcolor: 'var(--mui-palette-m3-surfaceContainerDefault)',
            border: '1px solid var(--mui-palette-m3-outlineVariant)',
          }}
        >
          <Typography variant="body2">
            <strong>1.</strong> Plug your VeriKey hardware security key (STM32U585 TF-M or
            ESP32-S3) into USB-C.
          </Typography>
          <Typography variant="body2">
            <strong>2.</strong> Click <strong>Connect VeriKey</strong> and select the WebUSB
            device.
          </Typography>
          <Typography variant="body2">
            <strong>3.</strong> Press the physical Fresh-Edge <strong>BTN_OK</strong> button on
            VeriKey when prompted to unlock management.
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
