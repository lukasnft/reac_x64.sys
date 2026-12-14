import React, { useMemo } from 'react';
import {
  Area,
  AreaChart,
  CartesianGrid,
  ReferenceLine,
  ResponsiveContainer,
  Tooltip,
  XAxis,
  YAxis,
} from 'recharts';
import { RotateCcw, TrendingUp } from 'lucide-react';
import {
  buildChannelHistorySeries,
  getInputChannelSourceLabel,
  type ChannelHistoryPoint,
  type SignalHistorySnapshot,
} from '../lib/signalHistory';
import { sensValueToDbu } from '../lib/reacProtocol';
import type { StageboxChannelState } from './StageboxControlPanel';

interface SignalHistoryChartProps {
  history: SignalHistorySnapshot[];
  nowMs: number;
  selectedChannel: number; // 1-based (1..40)
  onSelectChannel: (ch: number) => void;
  onClearHistory: () => void;
  stageboxState?: StageboxChannelState;
  hasClip?: boolean;
}

const Y_TICKS = [0, -12, -24, -36, -48, -60, -72, -96];
const X_TICKS = [-30, -25, -20, -15, -10, -5, 0];

interface CustomTooltipProps {
  active?: boolean;
  payload?: Array<{ payload: ChannelHistoryPoint }>;
}

const HistoryTooltip: React.FC<CustomTooltipProps> = ({ active, payload }) => {
  if (!active || !payload || payload.length === 0) return null;
  const pt = payload[0].payload;
  return (
    <div className="rounded border border-slate-700 bg-[#0b0e13]/95 px-2.5 py-1.5 font-mono text-xs shadow-lg">
      <div className="text-slate-400">{pt.timeLabel}</div>
      <div className="font-semibold text-teal-300">{pt.db.toFixed(1)} dBFS</div>
    </div>
  );
};

export const SignalHistoryChart: React.FC<SignalHistoryChartProps> = ({
  history,
  nowMs,
  selectedChannel,
  onSelectChannel,
  onClearHistory,
  stageboxState,
  hasClip = false,
}) => {
  const { points, stats } = useMemo(
    () => buildChannelHistorySeries(history, selectedChannel - 1, nowMs),
    [history, selectedChannel, nowMs],
  );

  const sourceLabel = getInputChannelSourceLabel(selectedChannel);
  const stageboxDbu = stageboxState
    ? sensValueToDbu(stageboxState.sens, stageboxState.pad)
    : null;

  return (
    <section
      data-testid="signal-history-panel"
      aria-label="30-Second Input Signal Level Drift History"
      className="rounded-lg border border-slate-800 bg-[#11161e] p-4"
    >
      {/* Header Row */}
      <div className="mb-3 flex flex-wrap items-center justify-between gap-3 border-b border-slate-800 pb-3">
        <div className="flex items-start gap-2.5">
          <div className="mt-0.5 flex h-8 w-8 shrink-0 items-center justify-center rounded-md border border-teal-500/40 bg-teal-500/15 text-teal-300">
            <TrendingUp className="h-4 w-4" />
          </div>
          <div>
            <h3 className="text-sm font-semibold tracking-wide text-slate-100">
              30-Second Signal Level Drift — {sourceLabel}
            </h3>
            <p className="text-xs text-slate-400">
              Click any bar in <span className="text-slate-200">REAC IN 1–40</span> or choose an
              input channel to inspect real-time dBFS envelope drift
            </p>
          </div>
        </div>

        <div className="flex flex-wrap items-center gap-2">
          <label htmlFor="history-channel-select" className="sr-only">
            Selected Input Channel
          </label>
          <select
            id="history-channel-select"
            data-testid="history-channel-select"
            value={selectedChannel}
            onChange={(e) => onSelectChannel(Number(e.target.value))}
            className="rounded-md border border-slate-700 bg-[#0b0e13] px-2.5 py-1.5 font-mono text-xs text-slate-100 focus:border-teal-500 focus:outline-none"
          >
            {Array.from({ length: 40 }, (_, i) => i + 1).map((ch) => (
              <option key={ch} value={ch}>
                {getInputChannelSourceLabel(ch)}
              </option>
            ))}
          </select>

          <button
            type="button"
            data-testid="history-clear-btn"
            onClick={onClearHistory}
            className="inline-flex items-center gap-1.5 rounded-md border border-slate-700 bg-[#0b0e13] px-2.5 py-1.5 text-xs text-slate-300 hover:border-slate-600 hover:text-white"
          >
            <RotateCcw className="h-3.5 w-3.5 text-teal-400" />
            Reset Trace
          </button>
        </div>
      </div>

      {/* Summary Telemetry Strip */}
      <div className="mb-3 grid grid-cols-2 gap-2.5 sm:grid-cols-5">
        <div className="rounded-md border border-slate-800 bg-[#0b0e13] px-3 py-2">
          <div className="text-[10px] uppercase tracking-wider text-slate-400">Current Level</div>
          <div
            data-testid="history-stat-current"
            className={`mt-0.5 font-mono text-sm font-semibold ${
              hasClip || stats.currentDb > -3
                ? 'text-rose-400'
                : stats.currentDb > -12
                  ? 'text-amber-300'
                  : 'text-emerald-300'
            }`}
          >
            {stats.currentDb.toFixed(1)} dBFS
          </div>
        </div>

        <div className="rounded-md border border-slate-800 bg-[#0b0e13] px-3 py-2">
          <div className="text-[10px] uppercase tracking-wider text-slate-400">30s Peak</div>
          <div data-testid="history-stat-max" className="mt-0.5 font-mono text-sm font-semibold text-slate-100">
            {stats.maxDb.toFixed(1)} dBFS
          </div>
        </div>

        <div className="rounded-md border border-slate-800 bg-[#0b0e13] px-3 py-2">
          <div className="text-[10px] uppercase tracking-wider text-slate-400">30s Floor</div>
          <div data-testid="history-stat-min" className="mt-0.5 font-mono text-sm font-semibold text-slate-100">
            {stats.minDb.toFixed(1)} dBFS
          </div>
        </div>

        <div className="rounded-md border border-slate-800 bg-[#0b0e13] px-3 py-2">
          <div className="text-[10px] uppercase tracking-wider text-slate-400">30s Drift (Δ)</div>
          <div data-testid="history-stat-drift" className="mt-0.5 font-mono text-sm font-semibold text-teal-300">
            {stats.driftDb.toFixed(1)} dB
          </div>
        </div>

        <div className="rounded-md border border-slate-800 bg-[#0b0e13] px-3 py-2">
          <div className="text-[10px] uppercase tracking-wider text-slate-400">
            {stageboxState ? 'Linked Preamp' : '30s Average'}
          </div>
          {stageboxState && stageboxDbu !== null ? (
            <div className="mt-0.5 font-mono text-xs font-semibold text-slate-200">
              {stageboxDbu >= 0 ? `+${stageboxDbu}` : stageboxDbu} dBu
              {stageboxState.phantom ? ' • 48V' : ''}
              {stageboxState.pad ? ' • PAD' : ''}
            </div>
          ) : (
            <div className="mt-0.5 font-mono text-sm font-semibold text-slate-200">
              {stats.avgDb.toFixed(1)} dBFS
            </div>
          )}
        </div>
      </div>

      {/* Recharts 30s Drift Area Chart */}
      <div
        data-testid="signal-history-chart"
        className="h-[228px] w-full min-w-0 rounded-md border border-slate-800 bg-[#080b0f] p-2"
      >
        <ResponsiveContainer width="100%" height="100%">
          <AreaChart data={points} margin={{ top: 18, right: 16, left: -8, bottom: 2 }}>
            <defs>
              <linearGradient id="reacSignalGradient" x1="0" y1="0" x2="0" y2="1">
                <stop offset="0%" stopColor="#14b8a6" stopOpacity={0.45} />
                <stop offset="75%" stopColor="#10b981" stopOpacity={0.14} />
                <stop offset="100%" stopColor="#10b981" stopOpacity={0.02} />
              </linearGradient>
            </defs>

            <CartesianGrid stroke="#1e293b" strokeDasharray="3 3" vertical={true} />

            <XAxis
              dataKey="relSec"
              type="number"
              domain={[-30, 0]}
              ticks={X_TICKS}
              tickFormatter={(v: number) => (v === 0 ? 'Now' : `${v}s`)}
              stroke="#64748b"
              tick={{ fill: '#94a3b8', fontSize: 11, fontFamily: 'monospace' }}
              allowDataOverflow={true}
            />

            <YAxis
              domain={[-96, 0]}
              ticks={Y_TICKS}
              interval={0}
              tickFormatter={(v: number) => `${v}`}
              stroke="#64748b"
              tick={{ fill: '#94a3b8', fontSize: 11, fontFamily: 'monospace' }}
              width={42}
            />

            <Tooltip content={<HistoryTooltip />} isAnimationActive={false} />

            <ReferenceLine
              y={-3}
              stroke="#f43f5e"
              strokeDasharray="4 4"
              strokeOpacity={0.75}
              label={{
                value: '-3 dBFS CLIP',
                position: 'insideTopRight',
                dy: -14,
                fill: '#fb7185',
                fontSize: 10,
                fontFamily: 'monospace',
              }}
            />

            <ReferenceLine
              y={-12}
              stroke="#f59e0b"
              strokeDasharray="3 3"
              strokeOpacity={0.65}
              label={{
                value: '-12 dBFS NOMINAL',
                position: 'insideBottomRight',
                dy: 12,
                fill: '#fbbf24',
                fontSize: 10,
                fontFamily: 'monospace',
              }}
            />

            <Area
              type="monotone"
              dataKey="db"
              baseValue={-96}
              stroke="#2dd4bf"
              strokeWidth={2}
              fill="url(#reacSignalGradient)"
              isAnimationActive={false}
              dot={false}
              activeDot={{ r: 4, fill: '#2dd4bf', stroke: '#0b0e13', strokeWidth: 2 }}
            />
          </AreaChart>
        </ResponsiveContainer>
      </div>
    </section>
  );
};
