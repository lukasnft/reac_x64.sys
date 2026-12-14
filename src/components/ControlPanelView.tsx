import React from 'react';
import {
  Activity,
  CheckCircle2,
  Clock,
  Cpu,
  Network,
  Radio,
  RotateCcw,
  Save,
  Volume2,
  VolumeX,
  Zap,
} from 'lucide-react';
import {
  calculateLatencyMetrics,
  type AsioSampleFormat,
  type HeadAmpParamName,
  type SupportedBufferSize,
  type SupportedSampleRate,
} from '../lib/reacProtocol';
import {
  StageboxControlPanel,
  type HeadAmpCommandLog,
  type StageboxChannelState,
  type StageboxUnitMeta,
} from './StageboxControlPanel';
import { SignalHistoryChart } from './SignalHistoryChart';
import type { SignalHistorySnapshot } from '../lib/signalHistory';

export interface NicOption {
  id: string;
  name: string;
  description: string;
  mac: string;
  linkSpeed: string;
  fcsResidueNote?: string;
}

export const SIMULATED_NICS: NicOption[] = [
  {
    id: '\\Device\\NPF_{8E4A21B0-9C12-4F81-A003-112233445566}',
    name: 'Ethernet 2 — Intel(R) I225-V 2.5GbE',
    description: 'Dedicated REAC Port (Npcap Immediate Mode + mintocopy=1)',
    mac: '00:40:ab:c4:80:f6',
    linkSpeed: '1.0 Gbps Full-Duplex',
  },
  {
    id: '\\Device\\NPF_{3C19F001-442A-4D19-8819-AABBCCDDEEFF}',
    name: 'Ethernet 3 — Realtek PCIe GbE Family',
    description: 'Studio Patchbay Trunk (IEEE 802.1Q VLAN 13)',
    mac: '00:e0:4c:68:19:02',
    linkSpeed: '100 Mbps Full-Duplex (100BASE-TX)',
  },
  {
    id: '\\Device\\NPF_{A1198819-0010-4E22-9100-556677889900}',
    name: 'USB Ethernet — ASIX AX88179 USB 3.0',
    description: 'Portable Rig Adapter',
    mac: '00:0e:c6:88:19:40',
    linkSpeed: '1.0 Gbps (Strips 1494B FCS Residue)',
    fcsResidueNote: 'Auto-strips 2-byte FCS capture residue',
  },
];

export type SignalPreset = 'program' | 'sine_sweep' | 'muted';

interface ControlPanelViewProps {
  selectedNicId: string;
  onSelectNic: (id: string) => void;
  sampleRate: SupportedSampleRate;
  onSelectSampleRate: (sr: SupportedSampleRate) => void;
  bufferSize: SupportedBufferSize;
  onSelectBufferSize: (bs: SupportedBufferSize) => void;
  sampleFormat: AsioSampleFormat;
  onSelectSampleFormat: (fmt: AsioSampleFormat) => void;
  enableSlaveTx: boolean;
  onToggleSlaveTx: (v: boolean) => void;
  signalPreset: SignalPreset;
  onSelectSignalPreset: (p: SignalPreset) => void;
  rxLevelsDb: number[];
  txLevelsDb: number[];
  rxClips: boolean[];
  txClips: boolean[];
  onTriggerClipTest: () => void;
  onClearClips: () => void;
  onSaveConfig: () => void;
  savedBanner: string | null;
  selectedInputChannel: number;
  onSelectInputChannel: (ch: number) => void;
  rxHistory: SignalHistorySnapshot[];
  historyNowMs: number;
  onClearHistory: () => void;
  stageboxChannels: StageboxChannelState[];
  onChangeStageboxChannel: (
    unit: StageboxUnitMeta,
    boxInput: number,
    param: HeadAmpParamName,
    patch: Partial<StageboxChannelState>,
  ) => void;
  onResetStageboxUnitGains: (unit: StageboxUnitMeta) => void;
  onAllStageboxPhantomOff: (unit: StageboxUnitMeta) => void;
  lastHeadAmpCommand: HeadAmpCommandLog;
}

const BUFFER_SIZES: SupportedBufferSize[] = [64, 128, 256, 512, 1024];
const SAMPLE_RATES: { value: SupportedSampleRate; label: string; pps: string }[] = [
  { value: 44100, label: '44.1 kHz', pps: '3,675 pps' },
  { value: 48000, label: '48.0 kHz', pps: '4,000 pps' },
  { value: 96000, label: '96.0 kHz', pps: '8,000 pps' },
];

function MeterBank({
  title,
  subtitle,
  levelsDb,
  clips,
  testId,
  selectedChannel,
  onSelectChannel,
}: {
  title: string;
  subtitle: string;
  levelsDb: number[];
  clips: boolean[];
  testId: string;
  selectedChannel?: number;
  onSelectChannel?: (ch: number) => void;
}) {
  return (
    <section
      data-testid={testId}
      className="rounded-lg border border-slate-800 bg-[#11161e] p-4"
    >
      <div className="mb-3 flex flex-wrap items-center justify-between gap-2">
        <div>
          <h3 className="text-sm font-semibold tracking-wide text-slate-100">{title}</h3>
          <p className="text-xs text-slate-400">{subtitle}</p>
        </div>
        <div className="flex items-center gap-3 text-[11px] font-mono text-slate-400">
          <span className="inline-flex items-center gap-1.5">
            <span className="h-2 w-2 rounded-xs bg-emerald-500" /> -60..-12 dBFS
          </span>
          <span className="inline-flex items-center gap-1.5">
            <span className="h-2 w-2 rounded-xs bg-amber-400" /> -12..-3 dBFS
          </span>
          <span className="inline-flex items-center gap-1.5">
            <span className="h-2 w-2 rounded-xs bg-rose-500" /> CLIP
          </span>
        </div>
      </div>

      <div className="grid grid-cols-20 gap-1 sm:grid-cols-40 sm:gap-1">
        {levelsDb.map((db, idx) => {
          const chNum = idx + 1;
          const isSelected = selectedChannel === chNum;
          const norm = Math.max(0, Math.min(1, (db + 60) / 60));
          const isClip = clips[idx];
          const barColor =
            norm > 0.88
              ? 'bg-rose-500'
              : norm > 0.72
                ? 'bg-amber-400'
                : 'bg-emerald-500';
          const content = (
            <>
              <div
                title={`Ch ${chNum}: ${db.toFixed(1)} dBFS${isClip ? ' (CLIP)' : ''}`}
                className={`h-1.5 w-full rounded-[1px] transition-colors ${
                  isClip ? 'bg-rose-500 shadow-[0_0_6px_rgba(244,63,94,0.85)]' : 'bg-rose-950/50'
                }`}
              />
              <div
                className={`relative h-20 w-full overflow-hidden rounded-[2px] bg-[#080b0f] ${
                  isSelected
                    ? 'ring-2 ring-teal-400 shadow-[0_0_8px_rgba(45,212,191,0.35)]'
                    : 'ring-1 ring-slate-800/80'
                }`}
              >
                <div
                  className={`absolute inset-x-0 bottom-0 transition-[height] duration-75 ${barColor}`}
                  style={{ height: `${Math.round(norm * 100)}%` }}
                />
              </div>
              <span
                className={`text-[9px] font-mono leading-none ${
                  isSelected ? 'font-bold text-teal-300' : 'text-slate-500'
                }`}
              >
                {isSelected || idx === 0 || chNum % 4 === 0 ? chNum : ''}
              </span>
            </>
          );

          if (onSelectChannel) {
            return (
              <button
                key={idx}
                type="button"
                data-testid={`${testId}-ch-${chNum}`}
                aria-label={`Select Input Channel ${chNum} for 30-second drift history`}
                aria-pressed={isSelected}
                onClick={() => onSelectChannel(chNum)}
                className="flex cursor-pointer flex-col items-center gap-1 rounded-[2px] focus:outline-none focus-visible:ring-1 focus-visible:ring-teal-400"
              >
                {content}
              </button>
            );
          }

          return (
            <div key={idx} className="flex flex-col items-center gap-1">
              {content}
            </div>
          );
        })}
      </div>
    </section>
  );
}

export const ControlPanelView: React.FC<ControlPanelViewProps> = ({
  selectedNicId,
  onSelectNic,
  sampleRate,
  onSelectSampleRate,
  bufferSize,
  onSelectBufferSize,
  sampleFormat,
  onSelectSampleFormat,
  enableSlaveTx,
  onToggleSlaveTx,
  signalPreset,
  onSelectSignalPreset,
  rxLevelsDb,
  txLevelsDb,
  rxClips,
  txClips,
  onTriggerClipTest,
  onClearClips,
  onSaveConfig,
  savedBanner,
  selectedInputChannel,
  onSelectInputChannel,
  rxHistory,
  historyNowMs,
  onClearHistory,
  stageboxChannels,
  onChangeStageboxChannel,
  onResetStageboxUnitGains,
  onAllStageboxPhantomOff,
  lastHeadAmpCommand,
}) => {
  const metrics = calculateLatencyMetrics(sampleRate, bufferSize);
  const selectedNic = SIMULATED_NICS.find((n) => n.id === selectedNicId) ?? SIMULATED_NICS[0];

  return (
    <div className="space-y-5">
      <div className="grid grid-cols-1 gap-5 lg:grid-cols-12">
        {/* Left: Driver Configuration */}
        <section className="rounded-lg border border-slate-800 bg-[#11161e] p-5 lg:col-span-5">
          <div className="mb-4 flex items-center justify-between border-b border-slate-800 pb-3">
            <div className="flex items-center gap-2">
              <Network className="h-4 w-4 text-teal-400" />
              <h2 className="text-sm font-semibold uppercase tracking-wider text-slate-200">
                Npcap Adapter & ASIO Settings
              </h2>
            </div>
            <span className="font-mono text-xs text-teal-400">HKCU\RolandREAC_ASIO</span>
          </div>

          <div className="space-y-4">
            <div>
              <label htmlFor="nic-select" className="mb-1.5 block text-xs font-medium text-slate-300">
                Physical Ethernet Interface (BPF: <code className="text-teal-300">ether proto 0x8819</code>)
              </label>
              <select
                id="nic-select"
                value={selectedNicId}
                onChange={(e) => onSelectNic(e.target.value)}
                className="w-full rounded-md border border-slate-700 bg-[#0b0e13] px-3 py-2 text-sm text-slate-100 focus:border-teal-500 focus:outline-none"
              >
                {SIMULATED_NICS.map((nic) => (
                  <option key={nic.id} value={nic.id}>
                    {nic.name}
                  </option>
                ))}
              </select>
              <div className="mt-1.5 flex flex-wrap items-center justify-between gap-2 text-xs text-slate-400 font-mono">
                <span>MAC: {selectedNic.mac}</span>
                <span>{selectedNic.linkSpeed}</span>
              </div>
            </div>

            <div>
              <span className="mb-1.5 block text-xs font-medium text-slate-300">
                M-5000C Master Clock Domain (Detected from Wire Cadence & 0xCFEA paceCode)
              </span>
              <div className="grid grid-cols-3 gap-2">
                {SAMPLE_RATES.map((sr) => {
                  const active = sampleRate === sr.value;
                  return (
                    <button
                      key={sr.value}
                      type="button"
                      onClick={() => onSelectSampleRate(sr.value)}
                      className={`rounded-md border px-3 py-2 text-left transition ${
                        active
                          ? 'border-teal-500 bg-teal-500/15 text-teal-200'
                          : 'border-slate-700 bg-[#0b0e13] text-slate-300 hover:border-slate-600'
                      }`}
                    >
                      <div className="text-sm font-semibold font-mono">{sr.label}</div>
                      <div className="text-[11px] font-mono text-slate-400">{sr.pps}</div>
                    </button>
                  );
                })}
              </div>
            </div>

            <div className="grid grid-cols-1 gap-4 sm:grid-cols-2">
              <div>
                <label htmlFor="buffer-size-select" className="mb-1.5 block text-xs font-medium text-slate-300">
                  ASIO Buffer Size
                </label>
                <select
                  id="buffer-size-select"
                  value={bufferSize}
                  onChange={(e) => onSelectBufferSize(Number(e.target.value) as SupportedBufferSize)}
                  className="w-full rounded-md border border-slate-700 bg-[#0b0e13] px-2.5 py-2 font-mono text-xs text-slate-100 focus:border-teal-500 focus:outline-none"
                >
                  {BUFFER_SIZES.map((bs) => (
                    <option key={bs} value={bs}>
                      {bs} smp ({((bs / sampleRate) * 1000).toFixed(2)} ms)
                    </option>
                  ))}
                </select>
              </div>

              <div>
                <label htmlFor="sample-format-select" className="mb-1.5 block text-xs font-medium text-slate-300">
                  ASIO Sample Format
                </label>
                <select
                  id="sample-format-select"
                  value={sampleFormat}
                  onChange={(e) => onSelectSampleFormat(e.target.value as AsioSampleFormat)}
                  className="w-full rounded-md border border-slate-700 bg-[#0b0e13] px-2.5 py-2 font-mono text-xs text-slate-100 focus:border-teal-500 focus:outline-none"
                >
                  <option value="ASIOSTInt32LSB">Int32LSB (24-in-32)</option>
                  <option value="ASIOSTInt24LSB">Int24LSB (Packed 24)</option>
                </select>
              </div>
            </div>

            <div
              data-testid="calculated-buffer-latency"
              className="flex items-center justify-between gap-3 rounded-md border border-teal-500/30 bg-[#0b0e13] px-3.5 py-2.5"
            >
              <div className="min-w-0">
                <div className="flex items-center gap-1.5 text-xs font-medium text-slate-200">
                  <Clock className="h-3.5 w-3.5 shrink-0 text-teal-400" />
                  <span>Calculated Buffer Latency</span>
                </div>
                <div className="mt-0.5 font-mono text-[11px] text-slate-400">
                  {metrics.asioBufferMs.toFixed(2)} ms in + {metrics.asioBufferMs.toFixed(2)} ms out
                </div>
              </div>
              <div className="shrink-0 text-right">
                <div
                  data-testid="metric-calculated-buffer-latency"
                  className="font-mono text-lg font-semibold leading-tight text-teal-300"
                >
                  {metrics.calculatedBufferLatencyMs.toFixed(2)} ms
                </div>
                <div className="font-mono text-[10px] text-slate-400">
                  2 × {bufferSize} @ {(sampleRate / 1000).toFixed(1)} kHz
                </div>
              </div>
            </div>

            <div className="rounded-md border border-slate-800 bg-[#0b0e13] p-3">
              <label className="flex cursor-pointer items-start gap-3">
                <input
                  type="checkbox"
                  checked={enableSlaveTx}
                  onChange={(e) => onToggleSlaveTx(e.target.checked)}
                  className="mt-0.5 h-4 w-4 rounded border-slate-600 bg-slate-900 text-teal-500 focus:ring-teal-500"
                />
                <span className="text-xs leading-relaxed text-slate-300">
                  <strong className="text-slate-100">Enable REAC Slave TX Return</strong> — Transmit 40 playback
                  channels + 1 Hz <code className="text-teal-300">0xCD 0xEA</code> (<code className="text-teal-300">0x81</code>)
                  keep-alive unicast to M-5000C locked 1:1 to Master RX clock.
                </span>
              </label>
            </div>

            <div className="flex flex-wrap items-center justify-between gap-3 pt-1">
              <button
                type="button"
                onClick={onSaveConfig}
                className="inline-flex items-center gap-2 rounded-md bg-teal-600 px-4 py-2 text-sm font-medium text-white hover:bg-teal-500 focus:outline-none focus:ring-2 focus:ring-teal-400"
              >
                <Save className="h-4 w-4" />
                Save & Apply Config
              </button>
              {savedBanner && (
                <span className="inline-flex items-center gap-1.5 text-xs font-medium text-emerald-400">
                  <CheckCircle2 className="h-4 w-4" />
                  {savedBanner}
                </span>
              )}
            </div>
          </div>
        </section>

        {/* Right: Hardware Link Status & Latency Budget */}
        <section className="flex flex-col justify-between rounded-lg border border-slate-800 bg-[#11161e] p-5 lg:col-span-7">
          <div>
            <div className="mb-4 flex flex-wrap items-center justify-between gap-2 border-b border-slate-800 pb-3">
              <div className="flex items-center gap-2">
                <Radio className="h-4 w-4 text-emerald-400" />
                <h2 className="text-sm font-semibold uppercase tracking-wider text-slate-200">
                  Hardware Clock & Npcap Engine Telemetry
                </h2>
              </div>
              <div className="flex items-center gap-2 font-mono text-xs">
                <span className="h-2 w-2 rounded-full bg-emerald-400" />
                <span className="text-emerald-300">
                  {enableSlaveTx ? 'SLAVE STREAMING (LOCKED)' : 'PASSIVE SPLIT MONITOR'}
                </span>
              </div>
            </div>

            <div className="grid grid-cols-2 gap-3 sm:grid-cols-4">
              <div className="rounded-md border border-slate-800 bg-[#0b0e13] p-3">
                <div className="text-[11px] uppercase tracking-wider text-slate-400">Wire Cadence</div>
                <div data-testid="metric-pps" className="mt-1 font-mono text-lg font-semibold text-slate-100">
                  {metrics.packetsPerSecond.toLocaleString()} pps
                </div>
                <div className="mt-0.5 font-mono text-xs text-teal-400">
                  {metrics.slotPeriodUs.toFixed(1)} µs / frame
                </div>
              </div>

              <div className="rounded-md border border-slate-800 bg-[#0b0e13] p-3">
                <div className="text-[11px] uppercase tracking-wider text-slate-400">Wire Bandwidth</div>
                <div data-testid="metric-mbps" className="mt-1 font-mono text-lg font-semibold text-slate-100">
                  {metrics.wireBitrateMbps.toFixed(2)} Mbps
                </div>
                <div className="mt-0.5 font-mono text-xs text-amber-400">
                  {metrics.linkUtilization100BaseTxPct.toFixed(1)}% of 100BASE-TX
                </div>
              </div>

              <div className="rounded-md border border-slate-800 bg-[#0b0e13] p-3">
                <div className="text-[11px] uppercase tracking-wider text-slate-400">ASIO Buffer</div>
                <div data-testid="metric-asio-ms" className="mt-1 font-mono text-lg font-semibold text-slate-100">
                  {metrics.asioBufferMs.toFixed(2)} ms
                </div>
                <div className="mt-0.5 font-mono text-xs text-slate-400">
                  {bufferSize} smp @ {(sampleRate / 1000).toFixed(1)}k
                </div>
              </div>

              <div className="rounded-md border border-slate-800 bg-[#0b0e13] p-3">
                <div className="text-[11px] uppercase tracking-wider text-slate-400">Est. Round-Trip</div>
                <div data-testid="metric-rtl" className="mt-1 font-mono text-lg font-semibold text-emerald-300">
                  {metrics.roundTripEstimatedMs.toFixed(2)} ms
                </div>
                <div className="mt-0.5 font-mono text-xs text-slate-400">
                  REAC wire: {metrics.wireProtocolMs.toFixed(3)} ms
                </div>
              </div>
            </div>

            <div className="mt-4 grid grid-cols-1 gap-3 sm:grid-cols-2">
              <div className="rounded-md border border-slate-800 bg-[#0b0e13] p-3 text-xs">
                <div className="mb-1.5 flex items-center gap-1.5 font-semibold text-slate-200">
                  <Cpu className="h-3.5 w-3.5 text-teal-400" />
                  Detected REAC Topology
                </div>
                <dl className="space-y-1.5 font-mono text-[11px]">
                  <div className="flex items-center justify-between gap-2">
                    <dt className="whitespace-nowrap text-slate-400">Console Master:</dt>
                    <dd className="whitespace-nowrap text-slate-200">M-5000C (00:40:ab:c9:cc:03)</dd>
                  </div>
                  <div className="flex items-center justify-between gap-2">
                    <dt className="whitespace-nowrap text-slate-400">Stagebox Chain:</dt>
                    <dd className="whitespace-nowrap text-slate-200">S-1608 (16/8) + S-0816 (8/16)</dd>
                  </div>
                  <div className="flex items-center justify-between gap-2">
                    <dt className="whitespace-nowrap text-slate-400">ASIO Endpoints:</dt>
                    <dd className="whitespace-nowrap text-teal-300">
                      40 In / 40 Out ({sampleFormat === 'ASIOSTInt24LSB' ? 'Int24LSB' : 'Int32LSB'})
                    </dd>
                  </div>
                  <div className="flex items-center justify-between gap-2">
                    <dt className="whitespace-nowrap text-slate-400">600-Frame Budget:</dt>
                    <dd className="whitespace-nowrap text-slate-200">{metrics.linkBudgetMs.toFixed(1)} ms hold</dd>
                  </div>
                </dl>
              </div>

              <div className="rounded-md border border-slate-800 bg-[#0b0e13] p-3 text-xs">
                <div className="mb-2 flex items-center gap-1.5 font-semibold text-slate-200">
                  <Activity className="h-3.5 w-3.5 text-teal-400" />
                  40-Channel Signal Generator
                </div>
                <div className="flex flex-wrap gap-1.5">
                  <button
                    type="button"
                    onClick={() => onSelectSignalPreset('program')}
                    className={`inline-flex items-center gap-1 rounded border px-2.5 py-1 text-xs ${
                      signalPreset === 'program'
                        ? 'border-teal-500 bg-teal-500/20 text-teal-200'
                        : 'border-slate-700 bg-slate-900 text-slate-300'
                    }`}
                  >
                    <Volume2 className="h-3.5 w-3.5" /> Program Bus
                  </button>
                  <button
                    type="button"
                    onClick={() => onSelectSignalPreset('sine_sweep')}
                    className={`inline-flex items-center gap-1 rounded border px-2.5 py-1 text-xs ${
                      signalPreset === 'sine_sweep'
                        ? 'border-teal-500 bg-teal-500/20 text-teal-200'
                        : 'border-slate-700 bg-slate-900 text-slate-300'
                    }`}
                  >
                    <Activity className="h-3.5 w-3.5" /> 1 kHz Align
                  </button>
                  <button
                    type="button"
                    onClick={() => onSelectSignalPreset('muted')}
                    className={`inline-flex items-center gap-1 rounded border px-2.5 py-1 text-xs ${
                      signalPreset === 'muted'
                        ? 'border-amber-500 bg-amber-500/20 text-amber-200'
                        : 'border-slate-700 bg-slate-900 text-slate-300'
                    }`}
                  >
                    <VolumeX className="h-3.5 w-3.5" /> Silence
                  </button>
                </div>
                <div className="mt-2.5 flex flex-wrap gap-2">
                  <button
                    type="button"
                    onClick={onTriggerClipTest}
                    className="inline-flex items-center gap-1 rounded border border-rose-500/40 bg-rose-500/10 px-2.5 py-1 text-xs text-rose-300 hover:bg-rose-500/20"
                  >
                    <Zap className="h-3.5 w-3.5" /> Trigger Ch 1–2 Clip
                  </button>
                  <button
                    type="button"
                    onClick={onClearClips}
                    className="inline-flex items-center gap-1 rounded border border-slate-700 bg-slate-900 px-2.5 py-1 text-xs text-slate-300 hover:bg-slate-800"
                  >
                    <RotateCcw className="h-3.5 w-3.5" /> Clear Clips
                  </button>
                </div>
              </div>
            </div>
          </div>
        </section>
      </div>

      {/* 40-Channel Input & Output Meter Bridges */}
      <MeterBank
        testId="meter-bank-rx"
        title="REAC IN 1–40 (M-5000C Master / S-1608 / S-0816 → DAW)"
        subtitle="Unpacked via MMCSS Pro Audio Npcap RX thread using even/odd 24-bit braid → SPSC ring buffer (click any channel bar to plot 30s drift)"
        levelsDb={rxLevelsDb}
        clips={rxClips}
        selectedChannel={selectedInputChannel}
        onSelectChannel={onSelectInputChannel}
      />

      <SignalHistoryChart
        history={rxHistory}
        nowMs={historyNowMs}
        selectedChannel={selectedInputChannel}
        onSelectChannel={onSelectInputChannel}
        onClearHistory={onClearHistory}
        stageboxState={
          selectedInputChannel <= 24 ? stageboxChannels[selectedInputChannel - 1] : undefined
        }
        hasClip={rxClips[selectedInputChannel - 1]}
      />

      <MeterBank
        testId="meter-bank-tx"
        title="REAC OUT 1–40 (DAW → M-5000C Slave Return)"
        subtitle={
          enableSlaveTx
            ? 'Active: Packing 40ch playback into 1,492 B Slave frames via pcap_sendpacket()'
            : 'Slave TX Disabled (Receive-Only Split Monitor Mode)'
        }
        levelsDb={txLevelsDb}
        clips={txClips}
      />

      {/* Bottom of Page: Stagebox Head-Amp Remote Control */}
      <StageboxControlPanel
        channels={stageboxChannels}
        rxLevelsDb={rxLevelsDb}
        onChangeChannel={onChangeStageboxChannel}
        onResetUnitGains={onResetStageboxUnitGains}
        onAllPhantomOff={onAllStageboxPhantomOff}
        lastCommand={lastHeadAmpCommand}
      />
    </div>
  );
};
