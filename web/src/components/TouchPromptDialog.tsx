import React from 'react';
import {
  Box,
  Button,
  CircularProgress,
  Dialog,
  DialogActions,
  DialogContent,
  DialogTitle,
  Typography,
} from '@mui/material';
import TouchAppIcon from '@mui/icons-material/TouchApp';

export interface TouchPromptDialogProps {
  open: boolean;
  message: string;
  cancelling?: boolean;
  onCancel: () => void | Promise<void>;
}

export const TouchPromptDialog: React.FC<TouchPromptDialogProps> = ({
  open,
  message,
  cancelling = false,
  onCancel,
}) => {
  const handleClose = (_event: object, reason: 'backdropClick' | 'escapeKeyDown') => {
    if (reason === 'backdropClick') {
      // Never dismiss without sending CANCEL (0x20) — prevents wedging device in UP_NEEDED.
      return;
    }
    if (reason === 'escapeKeyDown' && !cancelling) {
      void onCancel();
    }
  };

  return (
    <Dialog
      open={open}
      onClose={handleClose}
      aria-labelledby="touch-prompt-title"
      aria-modal="true"
      maxWidth="xs"
      fullWidth
    >
      <DialogTitle id="touch-prompt-title" sx={{ textAlign: 'center', pt: 3 }}>
        Confirm on VeriKey
      </DialogTitle>
      <DialogContent sx={{ textAlign: 'center', pb: 2 }}>
        <Box
          sx={{
            position: 'relative',
            width: 96,
            height: 96,
            mx: 'auto',
            my: 2,
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
          }}
        >
          <Box
            aria-hidden="true"
            className="verikey-touch-pulse"
            sx={{
              position: 'absolute',
              inset: 0,
              borderRadius: '50%',
              border: '3px solid var(--mui-palette-m3-tertiary)',
              animation: 'verikey-pulse 1.8s cubic-bezier(0.2, 0, 0, 1) infinite',
            }}
          />
          <Box
            aria-hidden="true"
            className="verikey-touch-pulse"
            sx={{
              position: 'absolute',
              inset: 6,
              borderRadius: '50%',
              border: '2px solid var(--mui-palette-m3-tertiary)',
              animation: 'verikey-pulse 1.8s cubic-bezier(0.2, 0, 0, 1) 0.45s infinite',
            }}
          />
          <Box
            sx={{
              width: 68,
              height: 68,
              borderRadius: '50%',
              bgcolor: 'var(--mui-palette-m3-tertiaryContainer)',
              color: 'var(--mui-palette-m3-onTertiaryContainer)',
              display: 'flex',
              alignItems: 'center',
              justifyContent: 'center',
            }}
          >
            <TouchAppIcon sx={{ fontSize: 34 }} />
          </Box>
        </Box>
        <Typography
          variant="body1"
          aria-live="assertive"
          sx={{ color: 'var(--mui-palette-m3-onSurface)', fontWeight: 500 }}
        >
          {message || 'Touch the physical button on your VeriKey to continue.'}
        </Typography>
        <Typography
          variant="body2"
          sx={{ mt: 1, color: 'var(--mui-palette-m3-onSurfaceVariant)' }}
        >
          Physical confirmation prevents unauthorized remote access.
        </Typography>
      </DialogContent>
      <DialogActions sx={{ justifyContent: 'center', pb: 3, px: 3 }}>
        <Button
          variant="outlined"
          onClick={() => void onCancel()}
          disabled={cancelling}
          startIcon={cancelling ? <CircularProgress size={16} color="inherit" /> : undefined}
          sx={{ minWidth: 120 }}
        >
          {cancelling ? 'Cancelling…' : 'Cancel'}
        </Button>
      </DialogActions>
    </Dialog>
  );
};
