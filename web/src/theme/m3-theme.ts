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

/**
 * Material 3 shape scale (explicit px strings avoid MUI's `shape.borderRadius`
 * numeric multiplication trap where `borderRadius: 3` becomes `36px`).
 */
export const M3_SHAPE = {
  xs: '4px',
  sm: '8px',
  md: '12px',
  lg: '16px',
  xl: '28px',
  full: '9999px',
} as const;

/**
 * Material 3 emphasized & standard motion tokens (exit faster than enter: 150ms vs 220ms).
 */
export const M3_MOTION = {
  easingEmphasizedDecelerate: 'cubic-bezier(0.05, 0.7, 0.1, 1.0)',
  easingEmphasizedAccelerate: 'cubic-bezier(0.3, 0.0, 0.8, 0.15)',
  easingStandard: 'cubic-bezier(0.2, 0.0, 0.0, 1.0)',
  durationEnterMs: 220,
  durationExitMs: 150,
  durationEnter: '220ms',
  durationExit: '150ms',
  durationShort: '150ms',
  durationMedium: '220ms',
} as const;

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
  transitions: {
    easing: {
      easeInOut: M3_MOTION.easingStandard,
      easeOut: M3_MOTION.easingEmphasizedDecelerate,
      easeIn: M3_MOTION.easingEmphasizedAccelerate,
      sharp: M3_MOTION.easingStandard,
    },
    duration: {
      shortest: 120,
      shorter: 150,
      short: 180,
      standard: 220,
      complex: 280,
      enteringScreen: M3_MOTION.durationEnterMs,
      leavingScreen: M3_MOTION.durationExitMs,
    },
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
        'button, a, [role="button"]': {
          touchAction: 'manipulation',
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
          borderRadius: M3_SHAPE.full,
          backgroundColor: 'var(--mui-palette-m3-primary)',
          color: 'var(--mui-palette-m3-onPrimary)',
          textDecoration: 'none',
          fontWeight: 600,
        },
        '.skip-link:focus-visible': {
          left: '16px',
        },
        '@keyframes verikey-pulse': {
          '0%': { transform: 'scale(0.96)', opacity: 0.78 },
          '50%': { transform: 'scale(1.14)', opacity: 0.22 },
          '100%': { transform: 'scale(0.96)', opacity: 0.78 },
        },
        '@keyframes verikey-view-enter': {
          '0%': { opacity: 0, transform: 'translateY(6px)' },
          '100%': { opacity: 1, transform: 'none' },
        },
        '@media (prefers-reduced-motion: reduce)': {
          '*, *::before, *::after': {
            animationDuration: '0.01ms !important',
            animationIterationCount: '1 !important',
            transitionDuration: '0.01ms !important',
            scrollBehavior: 'auto !important',
          },
          '.verikey-touch-pulse': {
            animation: 'none !important',
            opacity: '0.85 !important',
            transform: 'scale(1) !important',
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
          borderRadius: M3_SHAPE.lg,
          backgroundColor: 'var(--mui-palette-m3-surfaceContainerLow)',
          border: '1px solid var(--mui-palette-m3-outlineVariant)',
          boxShadow: 'none',
          transition: `border-color ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}, background-color ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}`,
        },
      },
    },
    MuiDialog: {
      defaultProps: {
        transitionDuration: {
          enter: M3_MOTION.durationEnterMs,
          exit: M3_MOTION.durationExitMs,
        },
      },
      styleOverrides: {
        paper: {
          borderRadius: M3_SHAPE.xl,
          backgroundColor: 'var(--mui-palette-m3-surfaceContainerHigh)',
          border: '1px solid var(--mui-palette-m3-outlineVariant)',
          boxShadow: 'none',
        },
      },
    },
    MuiDialogContent: {
      styleOverrides: {
        root: {
          '.MuiDialogTitle-root + &:not(.MuiDialogContent-dividers)': {
            paddingTop: 8,
          },
        },
      },
    },
    MuiDialogActions: {
      styleOverrides: {
        root: {
          padding: '12px 24px 20px',
          gap: '8px',
        },
      },
    },
    MuiMenu: {
      defaultProps: {
        transitionDuration: {
          enter: M3_MOTION.durationEnterMs,
          exit: M3_MOTION.durationExitMs,
        },
      },
      styleOverrides: {
        paper: {
          borderRadius: M3_SHAPE.md,
          backgroundColor: 'var(--mui-palette-m3-surfaceContainerHigh)',
          border: '1px solid var(--mui-palette-m3-outlineVariant)',
          padding: '4px',
        },
      },
    },
    MuiMenuItem: {
      styleOverrides: {
        root: {
          borderRadius: M3_SHAPE.sm,
          minHeight: 44,
          transition: `background-color ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}`,
        },
      },
    },
    MuiAlert: {
      styleOverrides: {
        root: {
          borderRadius: M3_SHAPE.md,
        },
      },
    },
    MuiAccordion: {
      defaultProps: { elevation: 0 },
      styleOverrides: {
        root: {
          borderRadius: `${M3_SHAPE.md} !important`,
          border: '1px solid var(--mui-palette-m3-outlineVariant)',
          backgroundColor: 'var(--mui-palette-m3-surfaceContainerDefault)',
          overflow: 'hidden',
          '&::before': {
            display: 'none',
          },
        },
      },
    },
    MuiButton: {
      defaultProps: { disableElevation: true },
      styleOverrides: {
        root: {
          borderRadius: M3_SHAPE.full,
          minHeight: 44,
          padding: '10px 20px',
          lineHeight: 1.3,
          touchAction: 'manipulation',
          boxShadow: 'none',
          transition: `background-color ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}, border-color ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}, color ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}, transform 140ms ${M3_MOTION.easingStandard}`,
          '&:hover': {
            boxShadow: 'none',
          },
          '&:active:not(:disabled)': {
            transform: 'scale(0.98)',
          },
        },
        sizeSmall: {
          minHeight: 44,
          padding: '8px 16px',
        },
        containedPrimary: {
          '&:hover': {
            backgroundColor:
              'color-mix(in srgb, var(--mui-palette-m3-onPrimary) 8%, var(--mui-palette-m3-primary))',
          },
          '&:active': {
            backgroundColor:
              'color-mix(in srgb, var(--mui-palette-m3-onPrimary) 12%, var(--mui-palette-m3-primary))',
          },
        },
        containedError: {
          '&:hover': {
            backgroundColor:
              'color-mix(in srgb, var(--mui-palette-m3-onError) 8%, var(--mui-palette-m3-error))',
          },
          '&:active': {
            backgroundColor:
              'color-mix(in srgb, var(--mui-palette-m3-onError) 12%, var(--mui-palette-m3-error))',
          },
        },
        outlined: {
          '&:hover': {
            backgroundColor: 'color-mix(in srgb, currentColor 8%, transparent)',
          },
          '&:active': {
            backgroundColor: 'color-mix(in srgb, currentColor 12%, transparent)',
          },
        },
        outlinedPrimary: {
          borderColor: 'var(--mui-palette-m3-outline)',
          '&:hover': {
            borderColor: 'var(--mui-palette-m3-outline)',
          },
        },
        outlinedError: {
          borderColor: 'var(--mui-palette-m3-error)',
          '&:hover': {
            borderColor: 'var(--mui-palette-m3-error)',
          },
        },
        text: {
          '&:hover': {
            backgroundColor: 'color-mix(in srgb, currentColor 8%, transparent)',
          },
          '&:active': {
            backgroundColor: 'color-mix(in srgb, currentColor 12%, transparent)',
          },
        },
      },
    },
    MuiIconButton: {
      styleOverrides: {
        root: {
          minWidth: 48,
          minHeight: 48,
          borderRadius: M3_SHAPE.full,
          touchAction: 'manipulation',
          transition: `background-color ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}, color ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}, transform 140ms ${M3_MOTION.easingStandard}`,
          '&:hover': {
            backgroundColor: 'color-mix(in srgb, currentColor 8%, transparent)',
          },
          '&:active:not(:disabled)': {
            backgroundColor: 'color-mix(in srgb, currentColor 12%, transparent)',
            transform: 'scale(0.94)',
          },
        },
      },
    },
    MuiToggleButtonGroup: {
      styleOverrides: {
        root: {
          borderRadius: M3_SHAPE.full,
        },
        grouped: {
          '&:first-of-type': {
            borderTopLeftRadius: M3_SHAPE.full,
            borderBottomLeftRadius: M3_SHAPE.full,
          },
          '&:last-of-type': {
            borderTopRightRadius: M3_SHAPE.full,
            borderBottomRightRadius: M3_SHAPE.full,
          },
        },
      },
    },
    MuiToggleButton: {
      styleOverrides: {
        root: {
          minHeight: 44,
          padding: '8px 16px',
          textTransform: 'none',
          fontWeight: 500,
          lineHeight: 1.25,
          touchAction: 'manipulation',
          borderColor: 'var(--mui-palette-m3-outline)',
          color: 'var(--mui-palette-m3-onSurface)',
          transition: `background-color ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}, color ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}, border-color ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}`,
          '&:hover': {
            backgroundColor: 'color-mix(in srgb, currentColor 8%, transparent)',
          },
          '&.Mui-selected': {
            backgroundColor: 'var(--mui-palette-m3-secondaryContainer)',
            color: 'var(--mui-palette-m3-onSecondaryContainer)',
            '&:hover': {
              backgroundColor:
                'color-mix(in srgb, var(--mui-palette-m3-onSecondaryContainer) 8%, var(--mui-palette-m3-secondaryContainer))',
            },
          },
        },
      },
    },
    MuiChip: {
      styleOverrides: {
        root: {
          borderRadius: M3_SHAPE.full,
          fontWeight: 500,
          transition: `background-color ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}, transform 140ms ${M3_MOTION.easingStandard}`,
        },
        clickable: {
          touchAction: 'manipulation',
          '&:active': {
            transform: 'scale(0.97)',
          },
        },
      },
    },
    MuiOutlinedInput: {
      styleOverrides: {
        root: {
          borderRadius: M3_SHAPE.sm,
          backgroundColor: 'var(--mui-palette-m3-surfaceContainerLowest)',
          fontSize: '1rem',
          '& .MuiOutlinedInput-notchedOutline': {
            transition: `border-color ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}`,
          },
        },
      },
    },
    MuiFab: {
      styleOverrides: {
        root: {
          borderRadius: M3_SHAPE.lg,
          minHeight: 56,
          paddingLeft: 20,
          paddingRight: 20,
          boxShadow: 'none',
          touchAction: 'manipulation',
          border: '1px solid var(--mui-palette-m3-outlineVariant)',
          backgroundColor: 'var(--mui-palette-m3-primaryContainer)',
          color: 'var(--mui-palette-m3-onPrimaryContainer)',
          transition: `background-color ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}, transform 140ms ${M3_MOTION.easingStandard}`,
          '&:hover': {
            boxShadow: 'none',
            backgroundColor:
              'color-mix(in srgb, var(--mui-palette-m3-onPrimaryContainer) 8%, var(--mui-palette-m3-primaryContainer))',
          },
          '&:active:not(:disabled)': {
            boxShadow: 'none',
            backgroundColor:
              'color-mix(in srgb, var(--mui-palette-m3-onPrimaryContainer) 12%, var(--mui-palette-m3-primaryContainer))',
            transform: 'scale(0.97)',
          },
        },
      },
    },
    MuiLinearProgress: {
      styleOverrides: {
        root: {
          height: 8,
          borderRadius: M3_SHAPE.full,
          backgroundColor: 'var(--mui-palette-m3-surfaceContainerHighest)',
        },
        bar: {
          borderRadius: M3_SHAPE.full,
          transition: `transform ${M3_MOTION.durationEnter} ${M3_MOTION.easingEmphasizedDecelerate}`,
        },
      },
    },
    MuiSnackbarContent: {
      styleOverrides: {
        root: {
          backgroundColor: 'var(--mui-palette-m3-inverseSurface)',
          color: 'var(--mui-palette-m3-inverseOnSurface)',
          borderRadius: M3_SHAPE.md,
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
