import React, { useState } from 'react';
import {
  AppBar,
  Box,
  Button,
  ButtonBase,
  Chip,
  IconButton,
  Link,
  Menu,
  MenuItem,
  Snackbar,
  Stack,
  Toolbar,
  Tooltip,
  Typography,
  useColorScheme,
  useMediaQuery,
  useTheme,
} from '@mui/material';
import DarkModeOutlinedIcon from '@mui/icons-material/DarkModeOutlined';
import LightModeOutlinedIcon from '@mui/icons-material/LightModeOutlined';
import HelpOutlineIcon from '@mui/icons-material/HelpOutline';
import MenuBookOutlinedIcon from '@mui/icons-material/MenuBookOutlined';
import KeyOutlinedIcon from '@mui/icons-material/KeyOutlined';
import KeyIcon from '@mui/icons-material/Key';
import PinOutlinedIcon from '@mui/icons-material/PinOutlined';
import PinIcon from '@mui/icons-material/Pin';
import ShieldOutlinedIcon from '@mui/icons-material/ShieldOutlined';
import ShieldIcon from '@mui/icons-material/Shield';
import SystemUpdateAltIcon from '@mui/icons-material/SystemUpdateAlt';
import UsbIcon from '@mui/icons-material/Usb';
import LockOutlinedIcon from '@mui/icons-material/LockOutlined';
import VerifiedUserIcon from '@mui/icons-material/VerifiedUser';
import WarningAmberIcon from '@mui/icons-material/WarningAmber';
import { useDevice, type NavDestination } from '../state/DeviceContext';
import { TouchPromptDialog } from './TouchPromptDialog';
import { TroubleshootingDrawer } from './TroubleshootingDrawer';
import { KeystoneMark } from './KeystoneMark';
import { M3_MOTION, M3_SHAPE, monoMetaSx } from '../theme/m3-theme';

interface NavItem {
  id: NavDestination;
  label: string;
  icon: React.ReactNode;
  activeIcon: React.ReactNode;
}

const NAV_ITEMS: NavItem[] = [
  { id: 'passkeys', label: 'Passkeys', icon: <KeyOutlinedIcon />, activeIcon: <KeyIcon /> },
  { id: 'oath', label: '2FA', icon: <PinOutlinedIcon />, activeIcon: <PinIcon /> },
  { id: 'pin-reset', label: 'PIN & Reset', icon: <ShieldOutlinedIcon />, activeIcon: <ShieldIcon /> },
  {
    id: 'firmware',
    label: 'Firmware',
    icon: <SystemUpdateAltIcon />,
    activeIcon: <SystemUpdateAltIcon />,
  },
];

interface NavDestinationButtonProps {
  item: NavItem;
  active: boolean;
  variant: 'rail' | 'bar';
  onSelect: (id: NavDestination) => void;
}

const NavDestinationButton: React.FC<NavDestinationButtonProps> = ({
  item,
  active,
  variant,
  onSelect,
}) => {
  const isRail = variant === 'rail';
  return (
    <ButtonBase
      disableRipple
      onClick={() => onSelect(item.id)}
      aria-current={active ? 'page' : undefined}
      sx={{
        ...(isRail
          ? { width: 76, minHeight: 56, py: 0.5 }
          : { flex: 1, minWidth: 0, minHeight: 64, py: 0.75 }),
        px: 0.5,
        borderRadius: M3_SHAPE.md,
        display: 'flex',
        flexDirection: 'column',
        alignItems: 'center',
        justifyContent: 'center',
        gap: 0.5,
        color: active
          ? 'var(--mui-palette-m3-onPrimaryContainer)'
          : 'var(--mui-palette-m3-secondary)',
        transition: `color 180ms ${M3_MOTION.easingStandard}`,
        '&:hover .nav-pill-state': {
          opacity: 1,
          bgcolor: 'color-mix(in srgb, currentColor 8%, transparent)',
        },
        '&:focus-visible .nav-pill-state, &:active .nav-pill-state': {
          opacity: 1,
          bgcolor: 'color-mix(in srgb, currentColor 12%, transparent)',
        },
        '&:active .nav-pill': {
          transform: 'scale(0.95)',
        },
      }}
    >
      <Box
        className="nav-pill"
        sx={{
          position: 'relative',
          width: isRail ? 56 : 64,
          height: 32,
          borderRadius: M3_SHAPE.full,
          overflow: 'hidden',
          display: 'flex',
          alignItems: 'center',
          justifyContent: 'center',
          transition: `transform 140ms ${M3_MOTION.easingStandard}`,
        }}
      >
        <Box
          className="nav-pill-indicator"
          aria-hidden="true"
          sx={{
            position: 'absolute',
            inset: 0,
            borderRadius: M3_SHAPE.full,
            bgcolor: 'var(--mui-palette-m3-primaryContainer)',
            opacity: active ? 1 : 0,
            transform: active ? 'scaleX(1)' : 'scaleX(0.45)',
            transition: `transform ${M3_MOTION.durationEnter} ${M3_MOTION.easingEmphasizedDecelerate}, opacity ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}`,
          }}
        />
        <Box
          className="nav-pill-state"
          aria-hidden="true"
          sx={{
            position: 'absolute',
            inset: 0,
            borderRadius: M3_SHAPE.full,
            opacity: 0,
            transition: `opacity ${M3_MOTION.durationShort} ${M3_MOTION.easingStandard}`,
          }}
        />
        <Box
          sx={{
            position: 'relative',
            zIndex: 1,
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
          }}
        >
          {active ? item.activeIcon : item.icon}
        </Box>
      </Box>
      <Typography variant="caption" noWrap={!isRail} sx={{ fontWeight: active ? 600 : 500 }}>
        {item.label}
      </Typography>
    </ButtonBase>
  );
};

export const AppShell: React.FC<{ children: React.ReactNode }> = ({ children }) => {
  const theme = useTheme();
  const isDesktop = useMediaQuery(theme.breakpoints.up('md')); // 900px
  const isCompactHeader = useMediaQuery(theme.breakpoints.down('sm')); // < 600px
  const { mode, systemMode, setMode } = useColorScheme();
  const {
    isMockMode,
    isWebUsbSupported,
    isWebSerialSupported,
    connected,
    sessionUnlocked,
    otaInfo,
    activeDestination,
    setActiveDestination,
    connectDevice,
    disconnectDevice,
    unlockSession,
    lockSessionLocal,
    touchPrompt,
    cancelTouchPrompt,
    snackbar,
    closeSnackbar,
    showSnackbar,
    troubleshootingOpen,
    setTroubleshootingOpen,
    reportError,
  } = useDevice();

  const [menuAnchor, setMenuAnchor] = useState<HTMLElement | null>(null);
  const resolvedMode = mode === 'system' ? systemMode : mode;
  const isDark = resolvedMode === 'dark';
  const showNonChromiumBanner = !isWebUsbSupported && !isWebSerialSupported && !isMockMode;

  const handleStatusClick = async (event: React.MouseEvent<HTMLElement>) => {
    if (!connected) {
      try {
        await connectDevice();
      } catch (err) {
        reportError(err);
      }
      return;
    }
    if (!sessionUnlocked) {
      try {
        await unlockSession();
      } catch (err) {
        reportError(err);
      }
      return;
    }
    setMenuAnchor(event.currentTarget);
  };

  return (
    <Box sx={{ display: 'flex', minHeight: '100dvh', bgcolor: 'var(--mui-palette-m3-surface)' }}>
      <a href="#main-content" className="skip-link">
        Skip to main content
      </a>

      {/* Desktop Navigation Rail (>= 900px) */}
      {isDesktop && (
        <Box
          component="nav"
          aria-label="Primary navigation"
          sx={{
            width: 88,
            flexShrink: 0,
            bgcolor: 'var(--mui-palette-m3-surfaceContainerDefault)',
            borderRight: '1px solid var(--mui-palette-m3-outlineVariant)',
            display: 'flex',
            flexDirection: 'column',
            alignItems: 'center',
            pt: 10,
            gap: 1.5,
            position: 'fixed',
            top: 0,
            bottom: 0,
            left: 0,
            zIndex: 1100,
          }}
        >
          {NAV_ITEMS.map((item) => (
            <NavDestinationButton
              key={item.id}
              item={item}
              active={activeDestination === item.id}
              variant="rail"
              onSelect={setActiveDestination}
            />
          ))}
        </Box>
      )}

      {/* Main Column */}
      <Box
        sx={{
          flexGrow: 1,
          ml: isDesktop ? '88px' : 0,
          display: 'flex',
          flexDirection: 'column',
          minWidth: 0,
        }}
      >
        <AppBar
          position="sticky"
          elevation={0}
          sx={{
            bgcolor: 'var(--mui-palette-m3-surfaceContainerDefault)',
            color: 'var(--mui-palette-m3-onSurface)',
            borderBottom: '1px solid var(--mui-palette-m3-outlineVariant)',
          }}
        >
          <Toolbar sx={{ minHeight: { xs: 56, md: 64 }, px: { xs: 1, sm: 2 }, gap: { xs: 0.25, sm: 1 } }}>
            <Stack
              direction="row"
              alignItems="center"
              spacing={{ xs: 0.75, sm: 1.25 }}
              sx={{ flexGrow: 1, minWidth: 0, overflow: 'hidden' }}
            >
              <KeystoneMark size={28} />
              <Typography
                variant="h6"
                component="span"
                noWrap
                sx={{ fontSize: { xs: '0.95rem', sm: '1.375rem' }, minWidth: 0 }}
              >
                VeriKey
              </Typography>
              <Typography
                component="span"
                data-testid="web-manager-version"
                title={`VeriKey Web Manager v${__APP_VERSION__}`}
                sx={{
                  ...monoMetaSx,
                  display: { xs: 'none', sm: 'inline-flex' },
                  alignItems: 'center',
                  fontSize: '0.75rem',
                  px: 0.875,
                  py: 0.25,
                  borderRadius: M3_SHAPE.full,
                  bgcolor: 'var(--mui-palette-m3-surfaceContainerHighest)',
                  color: 'var(--mui-palette-m3-onSurfaceVariant)',
                  flexShrink: 0,
                }}
              >
                v{__APP_VERSION__}
              </Typography>
              {import.meta.env.DEV && isMockMode && (
                <Chip
                  size="small"
                  label="Mock Device (DEV)"
                  sx={{
                    display: { xs: 'none', sm: 'inline-flex' },
                    flexShrink: 0,
                    bgcolor: 'var(--mui-palette-m3-tertiaryContainer)',
                    color: 'var(--mui-palette-m3-onTertiaryContainer)',
                  }}
                />
              )}
            </Stack>

            <Chip
              clickable
              onClick={(e) => void handleStatusClick(e)}
              aria-label={
                !connected
                  ? 'Connect VeriKey'
                  : !sessionUnlocked
                    ? 'Tap to Unlock'
                    : 'VeriKey · Unlocked'
              }
              icon={
                !connected ? (
                  <UsbIcon />
                ) : !sessionUnlocked ? (
                  <LockOutlinedIcon />
                ) : (
                  <VerifiedUserIcon />
                )
              }
              label={
                isCompactHeader
                  ? !connected
                    ? 'Connect'
                    : !sessionUnlocked
                      ? 'Unlock'
                      : 'Unlocked'
                  : !connected
                    ? 'Connect VeriKey'
                    : !sessionUnlocked
                      ? 'Tap to Unlock'
                      : 'VeriKey · Unlocked'
              }
              sx={{
                flexShrink: 0,
                minHeight: 44,
                px: { xs: 0.25, sm: 1.25 },
                '& .MuiChip-label': {
                  px: { xs: 0.75, sm: 1.5 },
                },
                borderRadius: M3_SHAPE.full,
                bgcolor: !connected
                  ? 'var(--mui-palette-m3-surfaceContainerHighest)'
                  : !sessionUnlocked
                    ? 'var(--mui-palette-m3-tertiaryContainer)'
                    : 'var(--mui-palette-m3-primaryContainer)',
                color: !connected
                  ? 'var(--mui-palette-m3-onSurface)'
                  : !sessionUnlocked
                    ? 'var(--mui-palette-m3-onTertiaryContainer)'
                    : 'var(--mui-palette-m3-onPrimaryContainer)',
                '&:hover': {
                  bgcolor: !connected
                    ? 'color-mix(in srgb, var(--mui-palette-m3-onSurface) 8%, var(--mui-palette-m3-surfaceContainerHighest))'
                    : !sessionUnlocked
                      ? 'color-mix(in srgb, var(--mui-palette-m3-onTertiaryContainer) 8%, var(--mui-palette-m3-tertiaryContainer))'
                      : 'color-mix(in srgb, var(--mui-palette-m3-onPrimaryContainer) 8%, var(--mui-palette-m3-primaryContainer))',
                },
                '&:active': {
                  bgcolor: !connected
                    ? 'color-mix(in srgb, var(--mui-palette-m3-onSurface) 12%, var(--mui-palette-m3-surfaceContainerHighest))'
                    : !sessionUnlocked
                      ? 'color-mix(in srgb, var(--mui-palette-m3-onTertiaryContainer) 12%, var(--mui-palette-m3-tertiaryContainer))'
                      : 'color-mix(in srgb, var(--mui-palette-m3-onPrimaryContainer) 12%, var(--mui-palette-m3-primaryContainer))',
                },
              }}
            />

            <Menu
              anchorEl={menuAnchor}
              open={Boolean(menuAnchor)}
              onClose={() => setMenuAnchor(null)}
            >
              {otaInfo && (
                <MenuItem disabled>
                  <Typography variant="body2" sx={monoMetaSx}>
                    Firmware {otaInfo.version} (ota_{otaInfo.runningSlot})
                  </Typography>
                </MenuItem>
              )}
              <MenuItem
                onClick={() => {
                  setMenuAnchor(null);
                  lockSessionLocal('Session locked.');
                }}
              >
                Lock Session Now
              </MenuItem>
              <MenuItem
                onClick={() => {
                  setMenuAnchor(null);
                  void disconnectDevice();
                }}
              >
                Disconnect
              </MenuItem>
            </Menu>

            <Tooltip title={isDark ? 'Switch to light theme' : 'Switch to dark theme'}>
              <IconButton
                onClick={() => setMode(isDark ? 'light' : 'dark')}
                aria-label={isDark ? 'Switch to light theme' : 'Switch to dark theme'}
                sx={{ minWidth: { xs: 44, sm: 48 }, minHeight: { xs: 44, sm: 48 } }}
              >
                {isDark ? <LightModeOutlinedIcon /> : <DarkModeOutlinedIcon />}
              </IconButton>
            </Tooltip>

            <Tooltip title="Documentation">
              <IconButton
                component="a"
                href="./docs/"
                target="_blank"
                rel="noopener noreferrer"
                aria-label="Open documentation"
                sx={{ minWidth: { xs: 44, sm: 48 }, minHeight: { xs: 44, sm: 48 } }}
              >
                <MenuBookOutlinedIcon />
              </IconButton>
            </Tooltip>

            <Tooltip title="USB Troubleshooting">
              <IconButton
                onClick={() => setTroubleshootingOpen(true)}
                aria-label="Open USB troubleshooting"
                sx={{ minWidth: { xs: 44, sm: 48 }, minHeight: { xs: 44, sm: 48 } }}
              >
                <HelpOutlineIcon />
              </IconButton>
            </Tooltip>
          </Toolbar>
        </AppBar>

        {/* Non-Chromium Degraded Mode Banner */}
        {showNonChromiumBanner && (
          <Box
            role="status"
            sx={{
              bgcolor: 'var(--mui-palette-m3-tertiaryContainer)',
              color: 'var(--mui-palette-m3-onTertiaryContainer)',
              px: { xs: 2, md: 3 },
              py: 1.5,
              borderBottom: '1px solid var(--mui-palette-m3-outlineVariant)',
            }}
          >
            <Stack direction="row" spacing={1.5} alignItems="center" sx={{ maxWidth: 960, mx: 'auto' }}>
              <WarningAmberIcon fontSize="small" />
              <Typography variant="body2">
                VeriKey Web Manager requires WebUSB/WebSerial (Chrome, Edge, or Brave). You can
                still{' '}
                <Link
                  href="./docs/"
                  target="_blank"
                  rel="noopener noreferrer"
                  color="inherit"
                  underline="always"
                >
                  browse docs
                </Link>{' '}
                and download firmware below.
              </Typography>
            </Stack>
          </Box>
        )}

        {/* Main Content */}
        <Box
          component="main"
          id="main-content"
          tabIndex={-1}
          sx={{
            flexGrow: 1,
            width: '100%',
            maxWidth: 960,
            mx: 'auto',
            px: { xs: 2, md: 3 },
            pt: 3,
            pb: { xs: 'calc(96px + env(safe-area-inset-bottom, 0px))', md: 4 },
            outline: 'none',
          }}
        >
          {children}
          <Box
            component="footer"
            sx={{
              display: { xs: 'flex', sm: 'none' },
              justifyContent: 'center',
              mt: 4,
            }}
          >
            <Typography
              variant="caption"
              sx={{
                ...monoMetaSx,
                fontSize: '0.75rem',
                color: 'var(--mui-palette-m3-onSurfaceVariant)',
              }}
            >
              VeriKey Web Manager v{__APP_VERSION__}
            </Typography>
          </Box>
        </Box>
      </Box>

      {/* Narrow Bottom Navigation Bar (< 900px) */}
      {!isDesktop && (
        <Box
          component="nav"
          aria-label="Primary navigation"
          sx={{
            position: 'fixed',
            bottom: 0,
            left: 0,
            right: 0,
            height: 'calc(80px + env(safe-area-inset-bottom, 0px))',
            pb: 'env(safe-area-inset-bottom, 0px)',
            bgcolor: 'var(--mui-palette-m3-surfaceContainerDefault)',
            borderTop: '1px solid var(--mui-palette-m3-outlineVariant)',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'space-around',
            zIndex: 1100,
          }}
        >
          {NAV_ITEMS.map((item) => (
            <NavDestinationButton
              key={item.id}
              item={item}
              active={activeDestination === item.id}
              variant="bar"
              onSelect={setActiveDestination}
            />
          ))}
        </Box>
      )}

      {/* Global Touch Prompt Dialog */}
      <TouchPromptDialog
        open={touchPrompt.open}
        message={touchPrompt.message}
        cancelling={touchPrompt.cancelling}
        onCancel={cancelTouchPrompt}
      />

      {/* Global Troubleshooting Drawer */}
      <TroubleshootingDrawer
        open={troubleshootingOpen}
        onClose={() => setTroubleshootingOpen(false)}
        onCopyUdev={() => showSnackbar('Copied Linux udev rule to clipboard.')}
      />

      {/* Global Polite Snackbar */}
      <Snackbar
        open={snackbar.open}
        autoHideDuration={snackbar.action ? 6000 : 4000}
        onClose={(_e, reason) => {
          if (reason === 'clickaway' && snackbar.action) return;
          closeSnackbar();
        }}
        sx={{
          bottom: { xs: 'calc(88px + env(safe-area-inset-bottom, 0px))', md: 24 },
        }}
        message={snackbar.message}
        action={
          snackbar.action ? (
            <Button
              color="inherit"
              size="small"
              onClick={snackbar.action.onAction}
              sx={{ color: 'var(--mui-palette-m3-inversePrimary)', minHeight: 44 }}
            >
              {snackbar.action.label}
            </Button>
          ) : undefined
        }
        slotProps={{
          content: {
            'aria-live': 'polite',
          },
        }}
      />
    </Box>
  );
};
