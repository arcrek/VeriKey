import React from 'react';
import { Box, CssBaseline, ThemeProvider } from '@mui/material';
import { AppShell } from './components/AppShell';
import { DeviceProvider, useDevice } from './state/DeviceContext';
import { M3_MOTION, m3Theme } from './theme/m3-theme';
import type { VeriKeyTransport } from './usb/transport';
import { FirmwareView } from './views/FirmwareView';
import { OathView } from './views/OathView';
import { PasskeysView } from './views/PasskeysView';
import { PinResetView } from './views/PinResetView';

const ActiveDestinationView: React.FC = () => {
  const { activeDestination } = useDevice();
  let view: React.ReactNode;
  switch (activeDestination) {
    case 'oath':
      view = <OathView />;
      break;
    case 'pin-reset':
      view = <PinResetView />;
      break;
    case 'firmware':
      view = <FirmwareView />;
      break;
    case 'passkeys':
    default:
      view = <PasskeysView />;
      break;
  }

  return (
    <Box
      key={activeDestination}
      sx={{
        animation: `verikey-view-enter ${M3_MOTION.durationEnter} ${M3_MOTION.easingEmphasizedDecelerate}`,
      }}
    >
      {view}
    </Box>
  );
};

export interface AppProps {
  initialTransport?: VeriKeyTransport;
  idleTimeoutMs?: number;
}

export const App: React.FC<AppProps> = ({ initialTransport, idleTimeoutMs }) => {
  return (
    <ThemeProvider theme={m3Theme} defaultMode="system">
      <CssBaseline />
      <DeviceProvider initialTransport={initialTransport} idleTimeoutMs={idleTimeoutMs}>
        <AppShell>
          <ActiveDestinationView />
        </AppShell>
      </DeviceProvider>
    </ThemeProvider>
  );
};

export default App;
