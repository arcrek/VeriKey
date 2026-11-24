import React, {
  createContext,
  useCallback,
  useContext,
  useEffect,
  useMemo,
  useRef,
  useState,
} from 'react';
import { Ctap2Client } from '../protocols/ctap2-client';
import { zeroize, type PinProtocolVersion } from '../protocols/ctap2-crypto';
import { OathClient } from '../protocols/oath-client';
import { mapErrorToRecovery, type ErrorRecovery } from '../usb/error-messages';
import { MockTransport } from '../usb/mock-transport';
import { WEBUSB_STAT, type OtaInfo, type VeriKeyTransport } from '../usb/transport';
import { WebUsbTransport } from '../usb/webusb-transport';

export const IDLE_LOCK_TIMEOUT_MS = 5 * 60 * 1000;

export type NavDestination = 'passkeys' | 'oath' | 'pin-reset' | 'firmware';

export interface SnackbarAction {
  label: string;
  onAction: () => void;
}

export interface SnackbarState {
  open: boolean;
  message: string;
  action?: SnackbarAction;
}

export interface TouchPromptState {
  open: boolean;
  message: string;
  cancelling: boolean;
}

export interface DeviceContextValue {
  transport: VeriKeyTransport;
  ctap2: Ctap2Client;
  oath: OathClient;
  isMockMode: boolean;
  isWebUsbSupported: boolean;
  isWebSerialSupported: boolean;
  connected: boolean;
  sessionUnlocked: boolean;
  otaInfo: OtaInfo | null;
  pinToken: Uint8Array | null;
  pinProtocol: PinProtocolVersion;
  oathUnlocked: boolean;
  pollingPaused: boolean;
  pauseReason: 'hidden' | 'idle' | null;
  touchPrompt: TouchPromptState;
  snackbar: SnackbarState;
  troubleshootingOpen: boolean;
  activeDestination: NavDestination;
  setActiveDestination: (dest: NavDestination) => void;
  setTroubleshootingOpen: (open: boolean) => void;
  showSnackbar: (message: string, action?: SnackbarAction) => void;
  closeSnackbar: () => void;
  connectDevice: () => Promise<void>;
  disconnectDevice: () => Promise<void>;
  unlockSession: () => Promise<void>;
  lockSessionLocal: (reason?: string) => void;
  setPinToken: (token: Uint8Array | null, protocol?: PinProtocolVersion) => void;
  setOathUnlocked: (unlocked: boolean) => void;
  resumePolling: () => void;
  cancelTouchPrompt: () => Promise<void>;
  refreshOtaInfo: () => Promise<void>;
  reportError: (err: unknown) => ErrorRecovery;
}

const DeviceContext = createContext<DeviceContextValue | null>(null);

function createInitialTransport(injected?: VeriKeyTransport): {
  transport: VeriKeyTransport;
  isMockMode: boolean;
} {
  if (injected) {
    return { transport: injected, isMockMode: injected.isMock };
  }
  if (import.meta.env.DEV && typeof window !== 'undefined') {
    const params = new URLSearchParams(window.location.search);
    if (params.get('mock') === '1') {
      return { transport: new MockTransport(), isMockMode: true };
    }
  }
  return { transport: new WebUsbTransport(), isMockMode: false };
}

function destinationFromHash(): NavDestination {
  if (typeof window === 'undefined') return 'passkeys';
  const hash = window.location.hash.replace(/^#/, '');
  if (hash === 'oath' || hash === 'pin-reset' || hash === 'firmware' || hash === 'passkeys') {
    return hash;
  }
  return 'passkeys';
}

export interface DeviceProviderProps {
  children: React.ReactNode;
  initialTransport?: VeriKeyTransport;
  idleTimeoutMs?: number;
}

export const DeviceProvider: React.FC<DeviceProviderProps> = ({
  children,
  initialTransport,
  idleTimeoutMs = IDLE_LOCK_TIMEOUT_MS,
}) => {
  const [{ transport, isMockMode }] = useState(() => createInitialTransport(initialTransport));
  const ctap2 = useMemo(() => new Ctap2Client(transport), [transport]);
  const oath = useMemo(() => new OathClient(transport), [transport]);

  const isWebUsbSupported = typeof navigator !== 'undefined' && 'usb' in navigator && Boolean(navigator.usb);
  const isWebSerialSupported =
    typeof navigator !== 'undefined' && 'serial' in navigator && Boolean(navigator.serial);

  const [connected, setConnected] = useState(() => transport.isConnected());
  const [sessionUnlocked, setSessionUnlocked] = useState(false);
  const [otaInfo, setOtaInfo] = useState<OtaInfo | null>(null);
  const [pinTokenState, setPinTokenState] = useState<Uint8Array | null>(null);
  const [pinProtocol, setPinProtocol] = useState<PinProtocolVersion>(2);
  const [oathUnlocked, setOathUnlocked] = useState(false);
  const [pollingPaused, setPollingPaused] = useState(false);
  const [pauseReason, setPauseReason] = useState<'hidden' | 'idle' | null>(null);
  const [troubleshootingOpen, setTroubleshootingOpen] = useState(false);
  const [activeDestination, setActiveDestinationState] = useState<NavDestination>(destinationFromHash);
  const [snackbar, setSnackbar] = useState<SnackbarState>({ open: false, message: '' });
  const [touchPrompt, setTouchPrompt] = useState<TouchPromptState>({
    open: false,
    message: '',
    cancelling: false,
  });

  const pinTokenRef = useRef<Uint8Array | null>(null);
  const idleTimerRef = useRef<ReturnType<typeof setTimeout> | null>(null);

  const showSnackbar = useCallback((message: string, action?: SnackbarAction) => {
    setSnackbar({ open: true, message, action });
  }, []);

  const closeSnackbar = useCallback(() => {
    setSnackbar((prev) => ({ ...prev, open: false }));
  }, []);

  const setActiveDestination = useCallback((dest: NavDestination) => {
    setActiveDestinationState(dest);
    if (typeof window !== 'undefined') {
      window.location.hash = `#${dest}`;
    }
  }, []);

  useEffect(() => {
    const onHash = () => setActiveDestinationState(destinationFromHash());
    window.addEventListener('hashchange', onHash);
    return () => window.removeEventListener('hashchange', onHash);
  }, []);

  const clearVolatileSecrets = useCallback(() => {
    if (pinTokenRef.current) {
      zeroize(pinTokenRef.current);
      pinTokenRef.current = null;
    }
    setPinTokenState(null);
    setOathUnlocked(false);
  }, []);

  const setPinToken = useCallback((token: Uint8Array | null, protocol?: PinProtocolVersion) => {
    if (pinTokenRef.current && pinTokenRef.current !== token) {
      zeroize(pinTokenRef.current);
    }
    pinTokenRef.current = token;
    setPinTokenState(token);
    if (protocol) setPinProtocol(protocol);
  }, []);

  const lockSessionLocal = useCallback(
    (reason?: string) => {
      clearVolatileSecrets();
      setSessionUnlocked(false);
      setPollingPaused(true);
      setPauseReason('idle');
      if (reason) {
        showSnackbar(reason);
      }
    },
    [clearVolatileSecrets, showSnackbar],
  );

  // Sync initial status if an already-connected transport was injected (e.g. tests or dev mock)
  useEffect(() => {
    if (!transport.isConnected()) return;
    let active = true;
    void transport
      .getStatus()
      .then((stat) => {
        if (!active) return;
        setConnected(true);
        if (stat === WEBUSB_STAT.IDLE) {
          setSessionUnlocked(true);
        }
      })
      .catch(() => {});
    return () => {
      active = false;
    };
  }, [transport]);

  // Subscribe to transport status & disconnect events
  useEffect(() => {
    const unsubStatus = transport.onStatusChange(({ stat, operation }) => {
      if (stat === WEBUSB_STAT.UP_NEEDED) {
        setTouchPrompt({
          open: true,
          message: operation || 'Touch VeriKey button to confirm',
          cancelling: false,
        });
      } else {
        setTouchPrompt((prev) => (prev.open ? { open: false, message: '', cancelling: false } : prev));
      }
      if (stat === WEBUSB_STAT.SESSION_LOCKED) {
        clearVolatileSecrets();
        setSessionUnlocked(false);
      }
    });

    const unsubDisconnect = transport.onDisconnect(() => {
      clearVolatileSecrets();
      setConnected(false);
      setSessionUnlocked(false);
      setOtaInfo(null);
      setTouchPrompt({ open: false, message: '', cancelling: false });
    });

    return () => {
      unsubStatus();
      unsubDisconnect();
    };
  }, [transport, clearVolatileSecrets]);

  // Zeroize secrets on unmount
  useEffect(() => {
    return () => {
      clearVolatileSecrets();
    };
  }, [clearVolatileSecrets]);

  // Visibility change -> pause passive TOTP polling when tab is hidden
  useEffect(() => {
    const onVisibilityChange = () => {
      if (document.visibilityState === 'hidden') {
        setPollingPaused(true);
        setPauseReason('hidden');
      }
    };
    document.addEventListener('visibilitychange', onVisibilityChange);
    return () => document.removeEventListener('visibilitychange', onVisibilityChange);
  }, []);

  // 5-minute idle auto-lock timer
  useEffect(() => {
    if (!connected && !sessionUnlocked && !pinTokenState) {
      if (idleTimerRef.current) clearTimeout(idleTimerRef.current);
      return;
    }

    const resetIdleTimer = () => {
      if (idleTimerRef.current) clearTimeout(idleTimerRef.current);
      idleTimerRef.current = setTimeout(() => {
        lockSessionLocal('Session locked after 5 minutes of inactivity.');
      }, idleTimeoutMs);
    };

    resetIdleTimer();
    const events: Array<keyof WindowEventMap> = ['pointerdown', 'keydown', 'focus'];
    events.forEach((ev) => window.addEventListener(ev, resetIdleTimer, { passive: true }));
    return () => {
      if (idleTimerRef.current) clearTimeout(idleTimerRef.current);
      events.forEach((ev) => window.removeEventListener(ev, resetIdleTimer));
    };
  }, [connected, sessionUnlocked, pinTokenState, idleTimeoutMs, lockSessionLocal]);

  const refreshOtaInfo = useCallback(async () => {
    if (!transport.isConnected()) return;
    try {
      const info = await transport.otaInfo();
      setOtaInfo(info);
    } catch {
      // Non-fatal if device is busy or locked
    }
  }, [transport]);

  const connectDevice = useCallback(async () => {
    await transport.connect();
    setConnected(true);
    const stat = await transport.getStatus().catch(() => WEBUSB_STAT.SESSION_LOCKED);
    setSessionUnlocked(stat === WEBUSB_STAT.IDLE);
    await refreshOtaInfo();
  }, [transport, refreshOtaInfo]);

  const disconnectDevice = useCallback(async () => {
    clearVolatileSecrets();
    await transport.disconnect();
    setConnected(false);
    setSessionUnlocked(false);
    setOtaInfo(null);
  }, [transport, clearVolatileSecrets]);

  const unlockSession = useCallback(async () => {
    await transport.unlockSession();
    setSessionUnlocked(true);
    setPollingPaused(false);
    setPauseReason(null);
    await refreshOtaInfo();
  }, [transport, refreshOtaInfo]);

  const cancelTouchPrompt = useCallback(async () => {
    setTouchPrompt((prev) => ({ ...prev, cancelling: true }));
    try {
      await transport.cancelPending();
    } finally {
      setTouchPrompt({ open: false, message: '', cancelling: false });
    }
  }, [transport]);

  const resumePolling = useCallback(() => {
    setPollingPaused(false);
    setPauseReason(null);
  }, []);

  const reportError = useCallback(
    (err: unknown): ErrorRecovery => {
      const mapped = mapErrorToRecovery(err);
      let action: SnackbarAction | undefined;
      if (mapped.actionLabel && mapped.actionType === 'troubleshooting') {
        action = {
          label: mapped.actionLabel,
          onAction: () => {
            closeSnackbar();
            setTroubleshootingOpen(true);
          },
        };
      } else if (mapped.actionLabel && mapped.actionType === 'firmware') {
        action = {
          label: mapped.actionLabel,
          onAction: () => {
            closeSnackbar();
            setActiveDestination('firmware');
          },
        };
      } else if (mapped.actionLabel && mapped.actionType === 'unlock-session') {
        action = {
          label: mapped.actionLabel,
          onAction: () => {
            closeSnackbar();
            void unlockSession().catch((unlockErr) => {
              const unlockMapped = mapErrorToRecovery(unlockErr);
              showSnackbar(`${unlockMapped.title}: ${unlockMapped.message}`);
            });
          },
        };
      }
      showSnackbar(`${mapped.title}: ${mapped.message}`, action);
      return mapped;
    },
    [showSnackbar, closeSnackbar, unlockSession, setActiveDestination],
  );

  const value: DeviceContextValue = {
    transport,
    ctap2,
    oath,
    isMockMode,
    isWebUsbSupported,
    isWebSerialSupported,
    connected,
    sessionUnlocked,
    otaInfo,
    pinToken: pinTokenState,
    pinProtocol,
    oathUnlocked,
    pollingPaused,
    pauseReason,
    touchPrompt,
    snackbar,
    troubleshootingOpen,
    activeDestination,
    setActiveDestination,
    setTroubleshootingOpen,
    showSnackbar,
    closeSnackbar,
    connectDevice,
    disconnectDevice,
    unlockSession,
    lockSessionLocal,
    setPinToken,
    setOathUnlocked,
    resumePolling,
    cancelTouchPrompt,
    refreshOtaInfo,
    reportError,
  };

  return <DeviceContext.Provider value={value}>{children}</DeviceContext.Provider>;
};

export function useDevice(): DeviceContextValue {
  const ctx = useContext(DeviceContext);
  if (!ctx) {
    throw new Error('useDevice must be used within a DeviceProvider');
  }
  return ctx;
}
