import React, { useState } from 'react';
import { CheckCircle2, Cpu, PowerOff, RotateCcw, SlidersHorizontal, Zap } from 'lucide-react';
import {
  HEADAMP_SENS_MAX,
  HEADAMP_SENS_MIN,
  makeHeadAmpControlBlock,
  parseHeadAmpControlBlock,
  sensValueToDbu,
  type HeadAmpParamName,
} from '../lib/reacProtocol';

export type StageboxUnitId = 's1608' | 's0816';

export interface StageboxChannelState {
  sens: number; // 0x00..0x37 (0..55 decimal)
  phantom: boolean; // +48V
  pad: boolean; // -20 dB pad
}

export interface HeadAmpCommandLog {
  unitId: StageboxUnitId;
  unitLabel: string;
  boxInput: number; // 1-based input on stagebox
  reacChannel: number; // 1-based REAC channel (1..24)
  chByte: number; // wire CH byte
  param: HeadAmpParamName;
  value: number;
  label: string;
  blockHex: string;
  innerChecksumOk: boolean;
  outerChecksumOk: boolean;
}

export interface StageboxUnitMeta {
  id: StageboxUnitId;
  model: 'S-1608' | 'S-0816';
  title: string;
  ioSummary: string;
  baseAddress: number; // S-1608 = 0x20 (strap 0x02), S-0816 = 0x00 (strap 0x00)
  reacStartChannel: number; // 1-based REAC In start
  inputCount: number;
  mac: string;
}

export const STAGEBOX_UNITS: StageboxUnitMeta[] = [
  {
    id: 's1608',
    model: 'S-1608',
    title: 'Unit 1 — Roland S-1608',
    ioSummary: '16 Preamp In / 8 Analog Out • REAC In 1–16',
    baseAddress: 0x20,
    reacStartChannel: 1,
    inputCount: 16,
    mac: '00:40:ab:c4:01:08',
  },
  {
    id: 's0816',
    model: 'S-0816',
    title: 'Unit 2 — Roland S-0816',
    ioSummary: '8 Preamp In / 16 Analog Out • REAC In 17–24',
    baseAddress: 0x00,
    reacStartChannel: 17,
    inputCount: 8,
    mac: '00:40:ab:c4:02:16',
  },
];

export const DEFAULT_SENS_VALUE = 24; // 0x18 -> -34 dBu (pad OFF)

export function createInitialStageboxChannels(): StageboxChannelState[] {
  return Array.from({ length: 24 }, (_, idx) => ({
    sens: idx < 2 ? 28 : DEFAULT_SENS_VALUE,
    phantom: idx === 0 || idx === 1,
    pad: false,
  }));
}

export function buildHeadAmpLog(
  unit: StageboxUnitMeta,
  boxInput: number,
  param: HeadAmpParamName,
  state: StageboxChannelState,
): HeadAmpCommandLog {
  const chByte = unit.baseAddress + (boxInput - 1);
  const value =
    param === 'sens' ? state.sens : param === 'phantom' ? (state.phantom ? 1 : 0) : state.pad ? 1 : 0;
  const block = makeHeadAmpControlBlock({ chByte, param, value });
  const parsed = parseHeadAmpControlBlock(block);
  const dbu = sensValueToDbu(state.sens, state.pad);

  const label =
    param === 'sens'
      ? `SENS ${dbu >= 0 ? `+${dbu}` : dbu} dBu (0x${state.sens.toString(16).padStart(2, '0')})`
      : param === 'phantom'
        ? `+48V ${state.phantom ? 'ON' : 'OFF'}`
        : `PAD ${state.pad ? '-20 dB ON' : 'OFF'}`;

  return {
    unitId: unit.id,
    unitLabel: unit.model,
    boxInput,
    reacChannel: unit.reacStartChannel + (boxInput - 1),
    chByte,
    param,
    value,
    label,
    blockHex: Array.from(block)
      .map((b) => b.toString(16).padStart(2, '0'))
      .join(' '),
    innerChecksumOk: parsed?.innerChecksumOk ?? false,
    outerChecksumOk: parsed?.outerChecksumOk ?? false,
  };
}

interface StageboxControlPanelProps {
  channels: StageboxChannelState[];
  rxLevelsDb: number[];
  onChangeChannel: (
    unit: StageboxUnitMeta,
    boxInput: number,
    param: HeadAmpParamName,
    patch: Partial<StageboxChannelState>,
  ) => void;
  onResetUnitGains: (unit: StageboxUnitMeta) => void;
  onAllPhantomOff: (unit: StageboxUnitMeta) => void;
  lastCommand: HeadAmpCommandLog;
}

export const StageboxControlPanel: React.FC<StageboxControlPanelProps> = ({
  channels,
  rxLevelsDb,
  onChangeChannel,
  onResetUnitGains,
  onAllPhantomOff,
  lastCommand,
}) => {
  const [activeUnitId, setActiveUnitId] = useState<StageboxUnitId>('s1608');
  const activeUnit = STAGEBOX_UNITS.find((u) => u.id === activeUnitId) ?? STAGEBOX_UNITS[0];

  const unitSliceStart = activeUnit.reacStartChannel - 1;
  const unitChannels = channels.slice(unitSliceStart, unitSliceStart + activeUnit.inputCount);
  const activePhantomCount = unitChannels.filter((c) => c.phantom).length;
  const activePadCount = unitChannels.filter((c) => c.pad).length;

  return (
    <section
      data-testid="stagebox-control-panel"
      aria-label="Stagebox Head-Amp Control"
      className="rounded-lg border border-slate-800 bg-[#11161e] p-5"
    >
      {/* Header + Unit Switcher */}
      <div className="mb-4 flex flex-wrap items-center justify-between gap-3 border-b border-slate-800 pb-4">
        <div className="flex items-start gap-2.5">
          <div className="mt-0.5 flex h-8 w-8 shrink-0 items-center justify-center rounded-md border border-teal-500/40 bg-teal-500/15 text-teal-300">
            <SlidersHorizontal className="h-4 w-4" />
          </div>
          <div>
            <h2 className="text-sm font-semibold uppercase tracking-wider text-slate-100">
              Stagebox Head-Amp Control (S-1608 / S-0816)
            </h2>
            <p className="text-xs text-slate-400">
              REAC <code className="text-teal-300">0xCD 0xEA</code> DT1 pre-converter preamp remote
              (+48V Phantom, -20 dB PAD, 1 dB SENS +10..-65 dBu)
            </p>
          </div>
        </div>

        <div className="flex flex-wrap items-center gap-2">
          {STAGEBOX_UNITS.map((unit) => {
            const active = unit.id === activeUnit.id;
            return (
              <button
                key={unit.id}
                type="button"
                data-testid={`stagebox-tab-${unit.id}`}
                onClick={() => setActiveUnitId(unit.id)}
                aria-pressed={active}
                className={`rounded-md border px-3 py-1.5 text-left transition ${
                  active
                    ? 'border-teal-500 bg-teal-500/15 text-teal-100'
                    : 'border-slate-700 bg-[#0b0e13] text-slate-300 hover:border-slate-600'
                }`}
              >
                <div className="text-xs font-semibold font-mono">{unit.model}</div>
                <div className="text-[10px] font-mono text-slate-400">
                  In {unit.reacStartChannel}–{unit.reacStartChannel + unit.inputCount - 1} • Base 0x
                  {unit.baseAddress.toString(16).padStart(2, '0')}
                </div>
              </button>
            );
          })}
        </div>
      </div>

      {/* Active Unit Telemetry & Bulk Utility Bar */}
      <div className="mb-4 flex flex-wrap items-center justify-between gap-3 rounded-md border border-slate-800 bg-[#0b0e13] px-3.5 py-2.5 text-xs">
        <div className="flex flex-wrap items-center gap-x-4 gap-y-1 font-mono text-[11px]">
          <span className="inline-flex items-center gap-1.5 text-slate-200">
            <Cpu className="h-3.5 w-3.5 text-teal-400" />
            {activeUnit.title}
          </span>
          <span className="text-slate-400">MAC: {activeUnit.mac}</span>
          <span className="text-slate-400">{activeUnit.ioSummary}</span>
          <span className={activePhantomCount > 0 ? 'text-rose-300' : 'text-slate-400'}>
            +48V Active: {activePhantomCount}/{activeUnit.inputCount}
          </span>
          <span className={activePadCount > 0 ? 'text-amber-300' : 'text-slate-400'}>
            PAD Active: {activePadCount}/{activeUnit.inputCount}
          </span>
        </div>

        <div className="flex flex-wrap items-center gap-2">
          <button
            type="button"
            data-testid="stagebox-reset-gains"
            onClick={() => onResetUnitGains(activeUnit)}
            className="inline-flex items-center gap-1.5 rounded border border-slate-700 bg-slate-900 px-2.5 py-1 text-xs text-slate-200 hover:border-slate-600 hover:bg-slate-800"
          >
            <RotateCcw className="h-3.5 w-3.5 text-teal-400" />
            Reset Gains (-34 dBu)
          </button>
          <button
            type="button"
            data-testid="stagebox-all-phantom-off"
            onClick={() => onAllPhantomOff(activeUnit)}
            className="inline-flex items-center gap-1.5 rounded border border-rose-500/40 bg-rose-500/10 px-2.5 py-1 text-xs text-rose-200 hover:bg-rose-500/20"
          >
            <PowerOff className="h-3.5 w-3.5" />
            All +48V Off
          </button>
        </div>
      </div>

      {/* Preamp Channel Strips */}
      <div className="grid grid-cols-2 gap-2.5 sm:grid-cols-4 lg:grid-cols-8">
        {unitChannels.map((ch, idx) => {
          const boxInput = idx + 1;
          const reacCh = activeUnit.reacStartChannel + idx;
          const wireChByte = activeUnit.baseAddress + idx;
          const dbu = sensValueToDbu(ch.sens, ch.pad);
          const levelDb = rxLevelsDb[reacCh - 1] ?? -96;
          const levelPct = Math.max(0, Math.min(100, ((levelDb + 60) / 60) * 100));

          return (
            <div
              key={`${activeUnit.id}-ch-${boxInput}`}
              data-testid={`stagebox-strip-${boxInput}`}
              className="flex flex-col justify-between rounded-md border border-slate-800 bg-[#0b0e13] p-2.5"
            >
              {/* Strip Header */}
              <div className="mb-2 flex items-start justify-between gap-1 border-b border-slate-800/80 pb-1.5">
                <div>
                  <div className="font-mono text-xs font-semibold text-slate-100">
                    In {boxInput}
                  </div>
                  <div className="font-mono text-[10px] text-teal-400">REAC {reacCh}</div>
                </div>
                <span className="font-mono text-[10px] text-slate-500">
                  0x{wireChByte.toString(16).padStart(2, '0')}
                </span>
              </div>

              {/* +48V and PAD Toggles */}
              <div className="mb-2.5 grid grid-cols-2 gap-1.5">
                <button
                  type="button"
                  data-testid={`stagebox-phantom-${boxInput}`}
                  aria-pressed={ch.phantom}
                  onClick={() =>
                    onChangeChannel(activeUnit, boxInput, 'phantom', { phantom: !ch.phantom })
                  }
                  className={`inline-flex items-center justify-center gap-0.5 rounded border px-1.5 py-1 font-mono text-[11px] font-semibold transition ${
                    ch.phantom
                      ? 'border-rose-500 bg-rose-500/20 text-rose-200 shadow-[0_0_8px_rgba(244,63,94,0.3)]'
                      : 'border-slate-700 bg-slate-900/80 text-slate-400 hover:border-slate-600 hover:text-slate-200'
                  }`}
                >
                  <Zap className="h-3 w-3" />
                  48V
                </button>
                <button
                  type="button"
                  data-testid={`stagebox-pad-${boxInput}`}
                  aria-pressed={ch.pad}
                  onClick={() => onChangeChannel(activeUnit, boxInput, 'pad', { pad: !ch.pad })}
                  className={`rounded border px-1.5 py-1 font-mono text-[11px] font-semibold transition ${
                    ch.pad
                      ? 'border-amber-500 bg-amber-500/20 text-amber-200'
                      : 'border-slate-700 bg-slate-900/80 text-slate-400 hover:border-slate-600 hover:text-slate-200'
                  }`}
                >
                  PAD
                </button>
              </div>

              {/* SENS Readout + Mini Signal Bar */}
              <div className="mb-1.5 flex items-baseline justify-between font-mono">
                <span
                  data-testid={`stagebox-sens-dbu-${boxInput}`}
                  className="text-xs font-semibold text-slate-100"
                >
                  {dbu >= 0 ? `+${dbu}` : dbu} dBu
                </span>
                <span className="text-[10px] text-slate-500">
                  0x{ch.sens.toString(16).padStart(2, '0')}
                </span>
              </div>

              <div className="mb-2 h-1 w-full overflow-hidden rounded-full bg-slate-900">
                <div
                  className={`h-full transition-[width] duration-75 ${
                    levelPct > 88
                      ? 'bg-rose-500'
                      : levelPct > 72
                        ? 'bg-amber-400'
                        : 'bg-emerald-500'
                  }`}
                  style={{ width: `${Math.round(levelPct)}%` }}
                />
              </div>

              {/* SENS Slider + Stepper */}
              <div className="space-y-1.5">
                <input
                  type="range"
                  aria-label={`${activeUnit.model} Input ${boxInput} Sensitivity`}
                  data-testid={`stagebox-sens-slider-${boxInput}`}
                  min={HEADAMP_SENS_MIN}
                  max={HEADAMP_SENS_MAX}
                  step={1}
                  value={ch.sens}
                  onChange={(e) =>
                    onChangeChannel(activeUnit, boxInput, 'sens', {
                      sens: Number(e.target.value),
                    })
                  }
                  className="h-1.5 w-full cursor-pointer accent-teal-500"
                />
                <div className="flex items-center justify-between gap-1">
                  <button
                    type="button"
                    aria-label={`Decrease ${activeUnit.model} Input ${boxInput} gain`}
                    onClick={() =>
                      onChangeChannel(activeUnit, boxInput, 'sens', {
                        sens: Math.max(HEADAMP_SENS_MIN, ch.sens - 1),
                      })
                    }
                    className="flex-1 rounded border border-slate-800 bg-slate-900 py-0.5 font-mono text-[11px] text-slate-300 hover:border-slate-700 hover:text-white"
                  >
                    -1dB
                  </button>
                  <button
                    type="button"
                    aria-label={`Increase ${activeUnit.model} Input ${boxInput} gain`}
                    onClick={() =>
                      onChangeChannel(activeUnit, boxInput, 'sens', {
                        sens: Math.min(HEADAMP_SENS_MAX, ch.sens + 1),
                      })
                    }
                    className="flex-1 rounded border border-slate-800 bg-slate-900 py-0.5 font-mono text-[11px] text-slate-300 hover:border-slate-700 hover:text-white"
                  >
                    +1dB
                  </button>
                </div>
              </div>
            </div>
          );
        })}
      </div>

      {/* Live 0xCD 0xEA DT1 Packet Inspector Footer */}
      <div
        data-testid="stagebox-dt1-inspector"
        className="mt-4 rounded-md border border-slate-800 bg-[#0b0e13] p-3"
      >
        <div className="mb-1.5 flex flex-wrap items-center justify-between gap-2 text-xs">
          <div className="flex flex-wrap items-center gap-2 font-mono">
            <span className="font-semibold text-teal-300">Last 0xCD 0xEA DT1 Control Block:</span>
            <span className="text-slate-200">
              {lastCommand.unitLabel} In {lastCommand.boxInput} (REAC {lastCommand.reacChannel})
            </span>
            <span className="text-slate-400">
              CH 0x{lastCommand.chByte.toString(16).padStart(2, '0')} • {lastCommand.label}
            </span>
          </div>
          <div className="flex flex-wrap items-center gap-3 font-mono text-[11px]">
            <span
              className={`inline-flex items-center gap-1 ${
                lastCommand.innerChecksumOk ? 'text-emerald-400' : 'text-rose-400'
              }`}
            >
              <CheckCircle2 className="h-3.5 w-3.5" />
              DT1 Inner (mod 128): {lastCommand.innerChecksumOk ? 'OK' : 'ERR'}
            </span>
            <span
              className={`inline-flex items-center gap-1 ${
                lastCommand.outerChecksumOk ? 'text-emerald-400' : 'text-rose-400'
              }`}
            >
              <CheckCircle2 className="h-3.5 w-3.5" />
              REAC Block (mod 256): {lastCommand.outerChecksumOk ? 'OK' : 'ERR'}
            </span>
          </div>
        </div>
        <div className="overflow-x-auto font-mono text-[11px] text-slate-300">
          <code data-testid="stagebox-dt1-hex">{lastCommand.blockHex}</code>
        </div>
      </div>
    </section>
  );
};
