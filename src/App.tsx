import { useEffect, useRef, useState } from 'react';
import { Activity, Cpu, FileSearch, Sliders } from 'lucide-react';
import {
  ControlPanelView,
  SIMULATED_NICS,
  type SignalPreset,
} from './components/ControlPanelView';
import {
  buildHeadAmpLog,
  createInitialStageboxChannels,
  DEFAULT_SENS_VALUE,
  STAGEBOX_UNITS,
  type HeadAmpCommandLog,
  type StageboxChannelState,
  type StageboxUnitMeta,
} from './components/StageboxControlPanel';
import { WireDissectorView } from './components/WireDissectorView';
import { DriverArchitectureView } from './components/DriverArchitectureView';
import type {
  AsioSampleFormat,
  HeadAmpParamName,
  SupportedBufferSize,
  SupportedSampleRate,
} from './lib/reacProtocol';
import {
  appendHistorySnapshot,
  SIGNAL_HISTORY_SAMPLE_INTERVAL_MS,
  SIGNAL_HISTORY_WINDOW_MS,
  type SignalHistorySnapshot,
} from './lib/signalHistory';

function computeSimulatedRxLevels(
  phase: number,
  preset: SignalPreset,
  sb: StageboxChannelState[],
): number[] {
  const next = new Array<number>(40);
  for (let ch = 0; ch < 40; ch++) {
    if (preset === 'muted') {
      next[ch] = -96;
    } else {
      let preampOffset = 0;
      if (ch < 24 && sb[ch]) {
        // Applying S-1608 (ch 0..15) / S-0816 (ch 16..23) SENS & -20 dB PAD
        preampOffset = (sb[ch].sens - DEFAULT_SENS_VALUE) * 0.65 + (sb[ch].pad ? -20 : 0);
      }
      if (preset === 'sine_sweep') {
        const base = ch < 24 ? -12 + Math.sin(phase + ch * 0.2) * 1.5 + preampOffset : -60;
        next[ch] = Math.max(-96, Math.min(0, base));
      } else {
        // M-5000C + S-1608 (1-16) + S-0816 (17-24) + Bus/Matrix returns (25-40)
        const base = ch < 16 ? -18 : ch < 24 ? -22 : ch < 32 ? -28 : -36;
        const mod = Math.sin(phase * 1.7 + ch * 0.65) * 9 + Math.cos(phase * 0.9 + ch) * 4;
        next[ch] = Math.max(-60, Math.min(0, base + mod + preampOffset));
      }
    }
  }
  return next;
}

function createInitialRxHistory(
  nowMs: number,
  sb: StageboxChannelState[],
): SignalHistorySnapshot[] {
  const count = Math.floor(SIGNAL_HISTORY_WINDOW_MS / SIGNAL_HISTORY_SAMPLE_INTERVAL_MS);
  const snapshots: SignalHistorySnapshot[] = [];
  for (let i = count; i >= 0; i--) {
    const tMs = nowMs - i * SIGNAL_HISTORY_SAMPLE_INTERVAL_MS;
    const phase = -i * (0.14 * (SIGNAL_HISTORY_SAMPLE_INTERVAL_MS / 90));
    snapshots.push({
      tMs,
      levelsDb: computeSimulatedRxLevels(phase, 'program', sb),
    });
  }
  return snapshots;
}

type ActiveTab = 'control' | 'dissector' | 'architecture';

interface PersistedUiConfig {
  nicId: string;
  sampleRate: SupportedSampleRate;
  bufferSize: SupportedBufferSize;
  sampleFormat: AsioSampleFormat;
  enableSlaveTx: boolean;
  stageboxChannels?: StageboxChannelState[];
}

const STORAGE_KEY = 'roland_reac_asio_ui_config_v1';

function loadInitialConfig(): PersistedUiConfig {
  try {
    const raw = localStorage.getItem(STORAGE_KEY);
    if (raw) {
      const parsed = JSON.parse(raw) as Partial<PersistedUiConfig>;
      const validStagebox =
        Array.isArray(parsed.stageboxChannels) && parsed.stageboxChannels.length === 24
          ? parsed.stageboxChannels.map((ch) => ({
              sens:
                typeof ch?.sens === 'number'
                  ? Math.max(0, Math.min(55, Math.round(ch.sens)))
                  : DEFAULT_SENS_VALUE,
              phantom: Boolean(ch?.phantom),
              pad: Boolean(ch?.pad),
            }))
          : undefined;
      return {
        nicId: parsed.nicId || SIMULATED_NICS[0].id,
        sampleRate:
          parsed.sampleRate === 44100 || parsed.sampleRate === 48000 || parsed.sampleRate === 96000
            ? parsed.sampleRate
            : 96000,
        bufferSize:
          parsed.bufferSize === 64 ||
          parsed.bufferSize === 128 ||
          parsed.bufferSize === 256 ||
          parsed.bufferSize === 512 ||
          parsed.bufferSize === 1024
            ? parsed.bufferSize
            : 128,
        sampleFormat:
          parsed.sampleFormat === 'ASIOSTInt24LSB' ? 'ASIOSTInt24LSB' : 'ASIOSTInt32LSB',
        enableSlaveTx: parsed.enableSlaveTx ?? true,
        stageboxChannels: validStagebox,
      };
    }
  } catch {
    // ignore storage parse failure
  }
  return {
    nicId: SIMULATED_NICS[0].id,
    sampleRate: 96000,
    bufferSize: 128,
    sampleFormat: 'ASIOSTInt32LSB',
    enableSlaveTx: true,
  };
}

export default function App() {
  const initial = useRef(loadInitialConfig()).current;
  const [activeTab, setActiveTab] = useState<ActiveTab>('control');
  const [nicId, setNicId] = useState<string>(initial.nicId);
  const [sampleRate, setSampleRate] = useState<SupportedSampleRate>(initial.sampleRate);
  const [bufferSize, setBufferSize] = useState<SupportedBufferSize>(initial.bufferSize);
  const [sampleFormat, setSampleFormat] = useState<AsioSampleFormat>(initial.sampleFormat);
  const [enableSlaveTx, setEnableSlaveTx] = useState<boolean>(initial.enableSlaveTx);
  const [signalPreset, setSignalPreset] = useState<SignalPreset>('program');
  const [savedBanner, setSavedBanner] = useState<string | null>(null);

  const [stageboxChannels, setStageboxChannels] = useState<StageboxChannelState[]>(
    () => initial.stageboxChannels ?? createInitialStageboxChannels(),
  );
  const [lastHeadAmpCommand, setLastHeadAmpCommand] = useState<HeadAmpCommandLog>(() => {
    const chs = initial.stageboxChannels ?? createInitialStageboxChannels();
    return buildHeadAmpLog(STAGEBOX_UNITS[0], 1, 'sens', chs[0]);
  });

  const [selectedInputChannel, setSelectedInputChannel] = useState<number>(1);
  const [historyNowMs, setHistoryNowMs] = useState<number>(() => Date.now());
  const [rxHistory, setRxHistory] = useState<SignalHistorySnapshot[]>(() => {
    const now = Date.now();
    const chs = initial.stageboxChannels ?? createInitialStageboxChannels();
    return createInitialRxHistory(now, chs);
  });

  const [rxLevelsDb, setRxLevelsDb] = useState<number[]>(() => Array(40).fill(-42));
  const [txLevelsDb, setTxLevelsDb] = useState<number[]>(() => Array(40).fill(-48));
  const [rxClips, setRxClips] = useState<boolean[]>(() => Array(40).fill(false));
  const [txClips, setTxClips] = useState<boolean[]>(() => Array(40).fill(false));
  const tickRef = useRef(0);
  const stageboxRef = useRef(stageboxChannels);
  stageboxRef.current = stageboxChannels;

  useEffect(() => {
    const timer = window.setInterval(() => {
      tickRef.current += 1;
      const t = tickRef.current * 0.14;
      const sb = stageboxRef.current;

      const nextRx = computeSimulatedRxLevels(t, signalPreset, sb);
      setRxLevelsDb(nextRx);

      if (tickRef.current % 3 === 0) {
        const now = Date.now();
        setHistoryNowMs(now);
        setRxHistory((prev) => appendHistorySnapshot(prev, now, nextRx));
      }

      setTxLevelsDb(() => {
        const next = new Array<number>(40);
        for (let ch = 0; ch < 40; ch++) {
          if (!enableSlaveTx || signalPreset === 'muted') {
            next[ch] = -96;
          } else if (signalPreset === 'sine_sweep') {
            next[ch] = ch < 8 ? -14 + Math.cos(t + ch * 0.25) * 1.2 : -60;
          } else {
            const base = ch < 2 ? -10 : ch < 16 ? -24 : -38;
            const mod = Math.sin(t * 1.3 + ch * 0.5) * 7;
            next[ch] = Math.max(-60, Math.min(-2, base + mod));
          }
        }
        return next;
      });
    }, 90);

    return () => window.clearInterval(timer);
  }, [enableSlaveTx, signalPreset]);

  const handleChangeStageboxChannel = (
    unit: StageboxUnitMeta,
    boxInput: number,
    param: HeadAmpParamName,
    patch: Partial<StageboxChannelState>,
  ) => {
    const globalIdx = unit.reacStartChannel - 1 + (boxInput - 1);
    setStageboxChannels((prev) => {
      const next = [...prev];
      const updated: StageboxChannelState = { ...next[globalIdx], ...patch };
      next[globalIdx] = updated;
      setLastHeadAmpCommand(buildHeadAmpLog(unit, boxInput, param, updated));
      return next;
    });
  };

  const handleResetStageboxUnitGains = (unit: StageboxUnitMeta) => {
    const start = unit.reacStartChannel - 1;
    setStageboxChannels((prev) => {
      const next = [...prev];
      for (let i = 0; i < unit.inputCount; i++) {
        next[start + i] = { ...next[start + i], sens: DEFAULT_SENS_VALUE, pad: false };
      }
      setLastHeadAmpCommand(buildHeadAmpLog(unit, 1, 'sens', next[start]));
      return next;
    });
  };

  const handleAllStageboxPhantomOff = (unit: StageboxUnitMeta) => {
    const start = unit.reacStartChannel - 1;
    setStageboxChannels((prev) => {
      const next = [...prev];
      for (let i = 0; i < unit.inputCount; i++) {
        next[start + i] = { ...next[start + i], phantom: false };
      }
      setLastHeadAmpCommand(buildHeadAmpLog(unit, 1, 'phantom', next[start]));
      return next;
    });
  };

  const handleTriggerClipTest = () => {
    const now = Date.now();
    setRxLevelsDb((prev) => {
      const next = [...prev];
      next[0] = 0;
      next[1] = 0;
      setHistoryNowMs(now);
      setRxHistory((h) => appendHistorySnapshot(h, now, next));
      return next;
    });
    setRxClips((prev) => {
      const next = [...prev];
      next[0] = true;
      next[1] = true;
      return next;
    });
    if (enableSlaveTx) {
      setTxClips((prev) => {
        const next = [...prev];
        next[0] = true;
        next[1] = true;
        return next;
      });
    }
  };

  const handleClearClips = () => {
    setRxClips(Array(40).fill(false));
    setTxClips(Array(40).fill(false));
  };

  const handleClearHistory = () => {
    const now = Date.now();
    setHistoryNowMs(now);
    setRxHistory([{ tMs: now, levelsDb: rxLevelsDb.slice() }]);
  };

  const handleSaveConfig = () => {
    const payload: PersistedUiConfig = {
      nicId,
      sampleRate,
      bufferSize,
      sampleFormat,
      enableSlaveTx,
      stageboxChannels,
    };
    try {
      localStorage.setItem(STORAGE_KEY, JSON.stringify(payload));
    } catch {
      // ignore storage errors
    }
    setSavedBanner(`Saved (${(sampleRate / 1000).toFixed(1)} kHz / ${bufferSize} smp)`);
    window.setTimeout(() => setSavedBanner(null), 2600);
  };

  return (
    <div className="min-h-screen bg-[#0b0e13] text-slate-100">
      <header className="border-b border-slate-800 bg-[#0e131a]">
        <div className="mx-auto flex max-w-7xl flex-wrap items-center justify-between gap-4 px-4 py-3.5 sm:px-6">
          <div className="flex items-center gap-3">
            <div className="flex h-9 w-9 items-center justify-center rounded-md border border-teal-500/40 bg-teal-500/15 text-teal-300">
              <Activity className="h-5 w-5" />
            </div>
            <div>
              <h1 className="text-base font-semibold tracking-tight text-slate-100">
                Roland REAC ASIO Studio
              </h1>
              <p className="font-mono text-[11px] text-slate-400">
                User-Space Windows 10/11 ASIO 2.3 + Npcap 0x8819 • M-5000C & S-1608 / S-0816
              </p>
            </div>
          </div>

          <nav aria-label="Primary Workspace" className="flex flex-wrap items-center gap-1.5">
            <button
              type="button"
              onClick={() => setActiveTab('control')}
              aria-current={activeTab === 'control' ? 'page' : undefined}
              className={`inline-flex items-center gap-1.5 rounded-md px-3 py-1.5 text-xs font-medium transition ${
                activeTab === 'control'
                  ? 'bg-teal-600 text-white'
                  : 'border border-slate-800 bg-[#11161e] text-slate-300 hover:border-slate-700'
              }`}
            >
              <Sliders className="h-3.5 w-3.5" />
              Control Panel & Meters
            </button>
            <button
              type="button"
              onClick={() => setActiveTab('dissector')}
              aria-current={activeTab === 'dissector' ? 'page' : undefined}
              className={`inline-flex items-center gap-1.5 rounded-md px-3 py-1.5 text-xs font-medium transition ${
                activeTab === 'dissector'
                  ? 'bg-teal-600 text-white'
                  : 'border border-slate-800 bg-[#11161e] text-slate-300 hover:border-slate-700'
              }`}
            >
              <FileSearch className="h-3.5 w-3.5" />
              0x8819 Dissector & .pcap
            </button>
            <button
              type="button"
              onClick={() => setActiveTab('architecture')}
              aria-current={activeTab === 'architecture' ? 'page' : undefined}
              className={`inline-flex items-center gap-1.5 rounded-md px-3 py-1.5 text-xs font-medium transition ${
                activeTab === 'architecture'
                  ? 'bg-teal-600 text-white'
                  : 'border border-slate-800 bg-[#11161e] text-slate-300 hover:border-slate-700'
              }`}
            >
              <Cpu className="h-3.5 w-3.5" />
              C++20 Driver & Build
            </button>
          </nav>
        </div>
      </header>

      <main className="mx-auto max-w-7xl px-4 py-5 sm:px-6">
        {activeTab === 'control' && (
          <ControlPanelView
            selectedNicId={nicId}
            onSelectNic={setNicId}
            sampleRate={sampleRate}
            onSelectSampleRate={setSampleRate}
            bufferSize={bufferSize}
            onSelectBufferSize={setBufferSize}
            sampleFormat={sampleFormat}
            onSelectSampleFormat={setSampleFormat}
            enableSlaveTx={enableSlaveTx}
            onToggleSlaveTx={setEnableSlaveTx}
            signalPreset={signalPreset}
            onSelectSignalPreset={setSignalPreset}
            rxLevelsDb={rxLevelsDb}
            txLevelsDb={txLevelsDb}
            rxClips={rxClips}
            txClips={txClips}
            onTriggerClipTest={handleTriggerClipTest}
            onClearClips={handleClearClips}
            onSaveConfig={handleSaveConfig}
            savedBanner={savedBanner}
            selectedInputChannel={selectedInputChannel}
            onSelectInputChannel={setSelectedInputChannel}
            rxHistory={rxHistory}
            historyNowMs={historyNowMs}
            onClearHistory={handleClearHistory}
            stageboxChannels={stageboxChannels}
            onChangeStageboxChannel={handleChangeStageboxChannel}
            onResetStageboxUnitGains={handleResetStageboxUnitGains}
            onAllStageboxPhantomOff={handleAllStageboxPhantomOff}
            lastHeadAmpCommand={lastHeadAmpCommand}
          />
        )}

        {activeTab === 'dissector' && <WireDissectorView sampleRate={sampleRate} />}

        {activeTab === 'architecture' && <DriverArchitectureView />}
      </main>
    </div>
  );
}
