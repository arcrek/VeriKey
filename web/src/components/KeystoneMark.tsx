import React from 'react';
import { Box, type SxProps, type Theme } from '@mui/material';

export interface KeystoneMarkProps {
  size?: number;
  sx?: SxProps<Theme>;
  'aria-hidden'?: boolean | 'true' | 'false';
}

export const KeystoneMark: React.FC<KeystoneMarkProps> = ({
  size = 28,
  sx,
  'aria-hidden': ariaHidden = true,
}) => (
  <Box
    component="svg"
    viewBox="0 0 64 64"
    aria-hidden={ariaHidden}
    sx={[
      { width: size, height: size, flexShrink: 0, display: 'block' },
      ...(Array.isArray(sx) ? sx : sx ? [sx] : []),
    ]}
  >
    <path
      d="M14 4 H46 L60 18 V50 C60 55.523 55.523 60 50 60 H18 L4 46 V14 C4 8.477 8.477 4 14 4 Z"
      fill="var(--mui-palette-m3-primary)"
    />
    <rect
      x="20"
      y="11.5"
      width="10"
      height="3"
      rx="1.5"
      fill="var(--mui-palette-m3-onPrimary)"
      opacity="0.72"
    />
    <rect
      x="34"
      y="11.5"
      width="10"
      height="3"
      rx="1.5"
      fill="var(--mui-palette-m3-onPrimary)"
      opacity="0.72"
    />
    <path
      d="M16 19.5 H24.2 L32 39.8 L39.8 19.5 H48 L35.8 50.5 H28.2 L16 19.5 Z"
      fill="var(--mui-palette-m3-onPrimary)"
    />
  </Box>
);
