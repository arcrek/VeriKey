import React from 'react';
import {
  Box,
  Button,
  Divider,
  Drawer,
  IconButton,
  Stack,
  Typography,
} from '@mui/material';
import CloseIcon from '@mui/icons-material/Close';
import ContentCopyIcon from '@mui/icons-material/ContentCopy';
import OpenInNewIcon from '@mui/icons-material/OpenInNew';
import { M3_MOTION, M3_SHAPE, monoMetaSx } from '../theme/m3-theme';

const UDEV_RULE =
  'SUBSYSTEM=="usb", ATTR{idVendor}=="20a0", ATTR{idProduct}=="42d4", MODE="0666", GROUP="plugdev"';

export interface TroubleshootingDrawerProps {
  open: boolean;
  onClose: () => void;
  onCopyUdev?: () => void;
}

export const TroubleshootingDrawer: React.FC<TroubleshootingDrawerProps> = ({
  open,
  onClose,
  onCopyUdev,
}) => {
  const handleCopy = async () => {
    try {
      await navigator.clipboard?.writeText(UDEV_RULE);
      onCopyUdev?.();
    } catch {
      // Clipboard may be unavailable in test environments
    }
  };

  return (
    <Drawer
      anchor="right"
      open={open}
      onClose={onClose}
      transitionDuration={{
        enter: M3_MOTION.durationEnterMs,
        exit: M3_MOTION.durationExitMs,
      }}
      slotProps={{
        paper: {
          sx: {
            width: '100%',
            maxWidth: 360,
            bgcolor: 'var(--mui-palette-m3-surfaceContainerHigh)',
            color: 'var(--mui-palette-m3-onSurface)',
            borderLeft: { xs: 'none', sm: '1px solid var(--mui-palette-m3-outlineVariant)' },
            borderTopLeftRadius: { xs: 0, sm: M3_SHAPE.lg },
            borderBottomLeftRadius: { xs: 0, sm: M3_SHAPE.lg },
            p: 3,
          },
        },
      }}
    >
      <Stack direction="row" alignItems="center" justifyContent="space-between" sx={{ mb: 2 }}>
        <Typography variant="h6" component="h2">
          USB Troubleshooting
        </Typography>
        <IconButton onClick={onClose} aria-label="Close troubleshooting drawer">
          <CloseIcon />
        </IconButton>
      </Stack>

      <Stack spacing={2.5} divider={<Divider />}>
        <Box>
          <Typography variant="subtitle1" component="h3" gutterBottom>
            1. Windows Driverless WinUSB
          </Typography>
          <Typography variant="body2" color="text.secondary">
            VeriKey unified firmware (<strong>STM32U585</strong> &amp; <strong>ESP32-S3</strong>)
            with{' '}
            <Box component="code" sx={monoMetaSx}>
              bcdDevice 0x0101
            </Box>{' '}
            auto-binds WinUSB to Interface 2 with zero Zadig steps. If you are upgrading from an
            older firmware build, flash once via <strong>Firmware</strong> recovery.
          </Typography>
        </Box>

        <Box>
          <Typography variant="subtitle1" component="h3" gutterBottom>
            2. Linux udev Permissions
          </Typography>
          <Typography variant="body2" color="text.secondary" sx={{ mb: 1 }}>
            If Chrome reports <em>Access denied</em> or <em>SecurityError</em>, save this rule to{' '}
            <Box component="code" sx={monoMetaSx}>
              /etc/udev/rules.d/69-verikey.rules
            </Box>
            , reload udev, and replug:
          </Typography>
          <Box
            sx={{
              p: 1.5,
              borderRadius: M3_SHAPE.sm,
              bgcolor: 'var(--mui-palette-m3-surfaceContainerLowest)',
              border: '1px solid var(--mui-palette-m3-outlineVariant)',
              overflowX: 'auto',
              mb: 1,
            }}
          >
            <Typography component="pre" sx={{ ...monoMetaSx, m: 0, whiteSpace: 'pre' }}>
              {UDEV_RULE}
            </Typography>
          </Box>
          <Button
            size="small"
            variant="outlined"
            startIcon={<ContentCopyIcon />}
            onClick={() => void handleCopy()}
          >
            Copy udev rule
          </Button>
        </Box>

        <Box>
          <Typography variant="subtitle1" component="h3" gutterBottom>
            3. Close Competing Smart-Card Apps
          </Typography>
          <Typography variant="body2" color="text.secondary">
            Background services like{' '}
            <Box component="code" sx={monoMetaSx}>
              pcscd
            </Box>
            , Yubico Authenticator, or open serial monitors can hold a transport lease and cause{' '}
            <Box component="code" sx={monoMetaSx}>
              BUSY
            </Box>{' '}
            errors. Close them before connecting.
          </Typography>
        </Box>

        <Box>
          <Typography variant="subtitle1" component="h3" gutterBottom>
            4. Multi-MCU Recovery Bootloaders
          </Typography>
          <Stack spacing={1}>
            <Typography variant="body2" color="text.secondary">
              <strong>STM32U585 (DFU / SWD):</strong> Hold <strong>BOOT0</strong>, tap{' '}
              <strong>NRST</strong> (or plug in USB-C while holding <strong>BOOT0</strong>), then
              release <strong>BOOT0</strong> for ROM DFU (
              <Box component="code" sx={monoMetaSx}>
                0x08000000
              </Box>{' '}
              Non-TrustZone Quick-Start). Provision TF-M Hardware RoT (
              <Box component="code" sx={monoMetaSx}>
                /ns
              </Box>
              ) builds via SWD{' '}
              <Box component="code" sx={monoMetaSx}>
                .hex
              </Box>
              .
            </Typography>
            <Typography variant="body2" color="text.secondary">
              <strong>ESP32-S3 (WebSerial):</strong> Hold <strong>BOOT</strong>, tap{' '}
              <strong>RESET</strong>, then release <strong>BOOT</strong> to enter ROM Bootloader for
              NVS-preserving recovery flashing.
            </Typography>
          </Stack>
        </Box>
      </Stack>

      <Stack spacing={1.5} sx={{ mt: 'auto', pt: 3 }}>
        <Button
          component="a"
          href="./docs/guide/troubleshooting"
          target="_blank"
          rel="noopener noreferrer"
          variant="outlined"
          fullWidth
          endIcon={<OpenInNewIcon />}
        >
          Open Full Documentation
        </Button>

        <Typography
          variant="caption"
          sx={{
            ...monoMetaSx,
            color: 'var(--mui-palette-m3-onSurfaceVariant)',
          }}
        >
          VeriKey Web Manager v{__APP_VERSION__}
        </Typography>
      </Stack>
    </Drawer>
  );
};
