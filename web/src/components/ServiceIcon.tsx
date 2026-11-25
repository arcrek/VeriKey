import React from 'react';
import { Box } from '@mui/material';
import {
  getMonogramFallback,
  resolveServiceIcon,
  type ServiceIconTarget,
} from '../icons/resolve-service-icon';

export interface ServiceIconProps {
  kind: ServiceIconTarget['kind'];
  value: string;
  size?: number;
}

/**
 * Decorative 40x40 Material 3 circular tonal badge displaying either an offline
 * monochrome service vector mark or a 2-letter uppercase monogram fallback.
 */
export const ServiceIcon: React.FC<ServiceIconProps> = ({ kind, value, size = 40 }) => {
  const resolved = resolveServiceIcon({ kind, value });
  const glyphSize = Math.round(size * 0.5);

  return (
    <Box
      aria-hidden="true"
      data-service-icon={resolved ? resolved.id : 'fallback'}
      sx={{
        width: size,
        height: size,
        borderRadius: '50%',
        flexShrink: 0,
        bgcolor: 'var(--mui-palette-m3-secondaryContainer)',
        color: 'var(--mui-palette-m3-onSecondaryContainer)',
        display: 'flex',
        alignItems: 'center',
        justifyContent: 'center',
        fontSize: Math.round(size * 0.375),
        lineHeight: 1,
        fontWeight: 600,
        textTransform: 'uppercase',
        userSelect: 'none',
      }}
    >
      {resolved ? (
        <svg
          width={glyphSize}
          height={glyphSize}
          viewBox={resolved.viewBox}
          fill="currentColor"
          focusable="false"
        >
          <path d={resolved.path} />
        </svg>
      ) : (
        getMonogramFallback(value)
      )}
    </Box>
  );
};
