import { createTheme, type Shadows } from '@mui/material/styles';

export interface M3ColorTokens {
  primary: string;
  onPrimary: string;
  primaryContainer: string;
  onPrimaryContainer: string;
  secondary: string;
  onSecondary: string;
  secondaryContainer: string;
  onSecondaryContainer: string;
  tertiary: string;
  onTertiary: string;
  tertiaryContainer: string;
  onTertiaryContainer: string;
  error: string;
  onError: string;
  errorContainer: string;
  onErrorContainer: string;
  surface: string;
  surfaceContainerLowest: string;
  surfaceContainerLow: string;
  surfaceContainerDefault: string;
  surfaceContainerHigh: string;
  surfaceContainerHighest: string;
  onSurface: string;
  onSurfaceVariant: string;
  outline: string;
  outlineVariant: string;
  inverseSurface: string;
  inverseOnSurface: string;
  inversePrimary: string;
}

declare module '@mui/material/styles' {
  interface Palette {
    m3: M3ColorTokens;
  }
  interface PaletteOptions {
    m3?: M3ColorTokens;
  }
}

export const M3_LIGHT_TOKENS: M3ColorTokens = {
  primary: '#006874',
  onPrimary: '#FFFFFF',
  primaryContainer: '#9EEFFD',
  onPrimaryContainer: '#001F24',
  secondary: '#4A6267',
  onSecondary: '#FFFFFF',
  secondaryContainer: '#CDE7EC',
  onSecondaryContainer: '#051F23',
  tertiary: '#7C5800',
  onTertiary: '#FFFFFF',
  tertiaryContainer: '#FFDEA6',
  onTertiaryContainer: '#271900',
  error: '#BA1A1A',
  onError: '#FFFFFF',
  errorContainer: '#FFDAD6',
  onErrorContainer: '#410002',
  surface: '#F5FAFB',
  surfaceContainerLowest: '#FFFFFF',
  surfaceContainerLow: '#EFF5F6',
  surfaceContainerDefault: '#E9EFF0',
  surfaceContainerHigh: '#E3E9EA',
  surfaceContainerHighest: '#DEE3E5',
  onSurface: '#171D1E',
  onSurfaceVariant: '#3F484A',
  outline: '#6F797A',
  outlineVariant: '#BFC8CA',
  inverseSurface: '#2B3133',
  inverseOnSurface: '#ECF2F3',
  inversePrimary: '#82D3E0',
};

export const M3_DARK_TOKENS: M3ColorTokens = {
  primary: '#82D3E0',
  onPrimary: '#00363D',
  primaryContainer: '#004F58',
  onPrimaryContainer: '#9EEFFD',
  secondary: '#B1CBD0',
  onSecondary: '#1C3438',
  secondaryContainer: '#334B4F',
  onSecondaryContainer: '#CDE7EC',
  tertiary: '#F6BE48',
  onTertiary: '#412D00',
  tertiaryContainer: '#5E4200',
  onTertiaryContainer: '#FFDEA6',
  error: '#FFB4AB',
  onError: '#690005',
  errorContainer: '#93000A',
  onErrorContainer: '#FFDAD6',
  surface: '#0E1415',
  surfaceContainerLowest: '#090F10',
  surfaceContainerLow: '#171D1E',
  surfaceContainerDefault: '#1B2122',
  surfaceContainerHigh: '#252B2C',
  surfaceContainerHighest: '#303637',
  onSurface: '#DEE3E5',
  onSurfaceVariant: '#BFC8CA',
  outline: '#899294',
  outlineVariant: '#3F484A',
  inverseSurface: '#DEE3E5',
  inverseOnSurface: '#2B3133',
  inversePrimary: '#006874',
};

export const FONT_SANS =
  "'Inter', 'Roboto', system-ui, -apple-system, sans-serif";
export const FONT_MONO =
  "'JetBrains Mono', ui-monospace, SFMono-Regular, Menlo, monospace";

export const ZERO_SHADOWS = Array(25).fill('none') as Shadows;

export const m3Theme = createTheme({
  cssVariables: {
    colorSchemeSelector: 'data-color-scheme',
  },
  colorSchemes: {
    light: {
      palette: {
        mode: 'light',
        primary: {
          main: M3_LIGHT_TOKENS.primary,
          contrastText: M3_LIGHT_TOKENS.onPrimary,
        },
        secondary: {
          main: M3_LIGHT_TOKENS.secondary,
          contrastText: M3_LIGHT_TOKENS.onSecondary,
        },
        warning: {
          main: M3_LIGHT_TOKENS.tertiary,
          contrastText: M3_LIGHT_TOKENS.onTertiary,
        },
        error: {
          main: M3_LIGHT_TOKENS.error,
          contrastText: M3_LIGHT_TOKENS.onError,
        },
        background: {
          default: M3_LIGHT_TOKENS.surface,
          paper: M3_LIGHT_TOKENS.surfaceContainerLow,
        },
        text: {
          primary: M3_LIGHT_TOKENS.onSurface,
          secondary: M3_LIGHT_TOKENS.onSurfaceVariant,
        },
        divider: M3_LIGHT_TOKENS.outlineVariant,
        m3: M3_LIGHT_TOKENS,
      },
    },
    dark: {
      palette: {
        mode: 'dark',
        primary: {
          main: M3_DARK_TOKENS.primary,
          contrastText: M3_DARK_TOKENS.onPrimary,
        },
        secondary: {
          main: M3_DARK_TOKENS.secondary,
          contrastText: M3_DARK_TOKENS.onSecondary,
        },
        warning: {
          main: M3_DARK_TOKENS.tertiary,
          contrastText: M3_DARK_TOKENS.onTertiary,
        },
        error: {
          main: M3_DARK_TOKENS.error,
          contrastText: M3_DARK_TOKENS.onError,
        },
        background: {
          default: M3_DARK_TOKENS.surface,
          paper: M3_DARK_TOKENS.surfaceContainerLow,
        },
        text: {
          primary: M3_DARK_TOKENS.onSurface,
          secondary: M3_DARK_TOKENS.onSurfaceVariant,
        },
        divider: M3_DARK_TOKENS.outlineVariant,
        m3: M3_DARK_TOKENS,
      },
    },
  },
  shadows: ZERO_SHADOWS,
  shape: {
    borderRadius: 12,
  },
  typography: {
    fontFamily: FONT_SANS,
    h3: {
      fontSize: '2.25rem',
      lineHeight: '2.75rem',
      fontWeight: 600,
      letterSpacing: '-0.01em',
    },
    h4: {
      fontSize: '1.75rem',
      lineHeight: '2.25rem',
      fontWeight: 600,
      letterSpacing: '0',
    },
    h5: {
      fontSize: '1.5rem',
      lineHeight: '2rem',
      fontWeight: 600,
      letterSpacing: '0',
    },
    h6: {
      fontSize: '1.375rem',
      lineHeight: '1.75rem',
      fontWeight: 500,
      letterSpacing: '0',
    },
    subtitle1: {
      fontSize: '1rem',
      lineHeight: '1.5rem',
      fontWeight: 600,
      letterSpacing: '0.01em',
    },
    subtitle2: {
      fontSize: '0.875rem',
      lineHeight: '1.25rem',
      fontWeight: 600,
      letterSpacing: '0.007em',
    },
    body1: {
      fontSize: '1rem',
      lineHeight: '1.5rem',
      fontWeight: 400,
      letterSpacing: '0.01em',
    },
    body2: {
      fontSize: '0.875rem',
      lineHeight: '1.25rem',
      fontWeight: 400,
      letterSpacing: '0.015em',
    },
    button: {
      fontSize: '0.875rem',
      lineHeight: '1.25rem',
      fontWeight: 500,
      letterSpacing: '0.007em',
      textTransform: 'none',
    },
    caption: {
      fontSize: '0.75rem',
      lineHeight: '1rem',
      fontWeight: 500,
      letterSpacing: '0.03em',
    },
  },
  components: {
    MuiCssBaseline: {
      styleOverrides: {
        ':root': {
          '--vk-semantic-rot': 'var(--mui-palette-m3-primary)',
          '--vk-semantic-nfc': 'var(--mui-palette-m3-primary)',
          '--vk-semantic-up': 'var(--mui-palette-m3-tertiary)',
          '--vk-semantic-advisory': 'var(--mui-palette-m3-tertiary)',
          '--vk-semantic-ota-mismatch': 'var(--mui-palette-m3-error)',
        },
        body: {
          backgroundColor: 'var(--mui-palette-m3-surface)',
          color: 'var(--mui-palette-m3-onSurface)',
          margin: 0,
        },
        '*:focus-visible': {
          outline: '2px solid var(--mui-palette-m3-primary)',
          outlineOffset: '2px',
        },
        '.skip-link': {
          position: 'absolute',
          left: '-9999px',
          top: '8px',
          zIndex: 2000,
          padding: '10px 20px',
          borderRadius: '9999px',
          backgroundColor: 'var(--mui-palette-m3-primary)',
          color: 'var(--mui-palette-m3-onPrimary)',
          textDecoration: 'none',
          fontWeight: 600,
        },
        '.skip-link:focus-visible': {
          left: '16px',
        },
        '@keyframes verikey-pulse': {
          '0%': { transform: 'scale(1)', opacity: 0.7 },
          '50%': { transform: 'scale(1.12)', opacity: 0.25 },
          '100%': { transform: 'scale(1)', opacity: 0.7 },
        },
        '@media (prefers-reduced-motion: reduce)': {
          '*, *::before, *::after': {
            animationDuration: '0.01ms !important',
            animationIterationCount: '1 !important',
            transitionDuration: '0.01ms !important',
          },
        },
      },
    },
    MuiPaper: {
      defaultProps: { elevation: 0 },
      styleOverrides: {
        root: {
          backgroundImage: 'none',
          boxShadow: 'none',
        },
      },
    },
    MuiCard: {
      defaultProps: { elevation: 0 },
      styleOverrides: {
        root: {
          borderRadius: 16,
          backgroundColor: 'var(--mui-palette-m3-surfaceContainerLow)',
          border: '1px solid var(--mui-palette-m3-outlineVariant)',
          boxShadow: 'none',
        },
      },
    },
    MuiDialog: {
      styleOverrides: {
        paper: {
          borderRadius: 28,
          backgroundColor: 'var(--mui-palette-m3-surfaceContainerHigh)',
          border: '1px solid var(--mui-palette-m3-outlineVariant)',
          boxShadow: 'none',
        },
      },
    },
    MuiButton: {
      defaultProps: { disableElevation: true },
      styleOverrides: {
        root: {
          borderRadius: 9999,
          minHeight: 44,
          paddingLeft: 20,
          paddingRight: 20,
          boxShadow: 'none',
          '&:hover': {
            boxShadow: 'none',
          },
        },
        outlined: {
          borderColor: 'var(--mui-palette-m3-outline)',
        },
      },
    },
    MuiIconButton: {
      styleOverrides: {
        root: {
          minWidth: 48,
          minHeight: 48,
        },
      },
    },
    MuiChip: {
      styleOverrides: {
        root: {
          borderRadius: 9999,
          fontWeight: 500,
        },
      },
    },
    MuiOutlinedInput: {
      styleOverrides: {
        root: {
          borderRadius: 8,
          backgroundColor: 'var(--mui-palette-m3-surfaceContainerLowest)',
          fontSize: '1rem',
        },
      },
    },
    MuiFab: {
      styleOverrides: {
        root: {
          borderRadius: 16,
          boxShadow: 'none',
          backgroundColor: 'var(--mui-palette-m3-primaryContainer)',
          color: 'var(--mui-palette-m3-onPrimaryContainer)',
          '&:hover': {
            boxShadow: 'none',
            backgroundColor: 'var(--mui-palette-m3-primaryContainer)',
          },
        },
      },
    },
    MuiLinearProgress: {
      styleOverrides: {
        root: {
          height: 8,
          borderRadius: 9999,
          backgroundColor: 'var(--mui-palette-m3-surfaceContainerHighest)',
        },
        bar: {
          borderRadius: 9999,
        },
      },
    },
    MuiSnackbarContent: {
      styleOverrides: {
        root: {
          backgroundColor: 'var(--mui-palette-m3-inverseSurface)',
          color: 'var(--mui-palette-m3-inverseOnSurface)',
          borderRadius: 12,
          boxShadow: 'none',
        },
      },
    },
  },
});

export const monoCodeSx = {
  fontFamily: FONT_MONO,
  fontSize: { xs: '1.5rem', sm: '1.75rem' },
  lineHeight: '2.125rem',
  fontWeight: 600,
  letterSpacing: '0.08em',
  whiteSpace: 'nowrap',
  fontVariantNumeric: 'tabular-nums',
  fontFeatureSettings: '"tnum" 1, "zero" 1',
} as const;

export const monoMetaSx = {
  fontFamily: FONT_MONO,
  fontSize: '0.8125rem',
  lineHeight: '1.125rem',
  fontWeight: 500,
  fontVariantNumeric: 'tabular-nums',
  fontFeatureSettings: '"tnum" 1, "zero" 1',
} as const;
