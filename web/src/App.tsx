import React from 'react';
import { CssBaseline, ThemeProvider } from '@mui/material';
import { AppShell } from './components/AppShell';
import { DeviceProvider, useDevice } from './state/DeviceContext';
import { m3Theme } from './theme/m3-theme';
import type { VeriKeyTransport } from './usb/transport';
import { FirmwareView } from './views/FirmwareView';
import { OathView } from './views/OathView';
import { PasskeysView } from './views/PasskeysView';
import { PinResetView } from './views/PinResetView';

const ActiveDestinationView: React.FC = () => {
  const { activeDestination } = useDevice();
  switch (activeDestination) {
    case 'oath':
      return <OathView />;
    case 'pin-reset':
      return <PinResetView />;
    case 'firmware':
      return <FirmwareView />;
    case 'passkeys':
    default:
      return <PasskeysView />;
  }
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
