export const SIGNAL_HISTORY_WINDOW_MS = 30_000;
export const SIGNAL_HISTORY_SAMPLE_INTERVAL_MS = 250;

export interface SignalHistorySnapshot {
  tMs: number;
  levelsDb: number[];
}

export interface ChannelHistoryPoint {
  relSec: number;
  db: number;
  timeLabel: string;
}

export interface ChannelDriftStats {
  currentDb: number;
  minDb: number;
  maxDb: number;
  avgDb: number;
  driftDb: number;
  sampleCount: number;
}

export interface ChannelHistoryResult {
  points: ChannelHistoryPoint[];
  stats: ChannelDriftStats;
}

export function getInputChannelSourceLabel(channelNumber1Based: number): string {
  if (channelNumber1Based >= 1 && channelNumber1Based <= 16) {
    return `REAC In ${channelNumber1Based} (S-1608 In ${channelNumber1Based})`;
  }
  if (channelNumber1Based >= 17 && channelNumber1Based <= 24) {
    return `REAC In ${channelNumber1Based} (S-0816 In ${channelNumber1Based - 16})`;
  }
  return `REAC In ${channelNumber1Based} (M-5000C Direct/Bus)`;
}

export function appendHistorySnapshot(
  history: SignalHistorySnapshot[],
  tMs: number,
  levelsDb: number[],
  windowMs: number = SIGNAL_HISTORY_WINDOW_MS,
): SignalHistorySnapshot[] {
  const cutoff = tMs - windowMs;
  let firstKeep = 0;
  while (firstKeep < history.length && history[firstKeep].tMs < cutoff) {
    firstKeep++;
  }
  const sliced = firstKeep > 0 ? history.slice(firstKeep) : history.slice();
  sliced.push({ tMs, levelsDb: levelsDb.slice() });
  return sliced;
}

export function buildChannelHistorySeries(
  history: SignalHistorySnapshot[],
  channelIndex0Based: number,
  nowMs: number,
  windowMs: number = SIGNAL_HISTORY_WINDOW_MS,
): ChannelHistoryResult {
  const cutoff = nowMs - windowMs;
  const points: ChannelHistoryPoint[] = [];

  let minDb = Infinity;
  let maxDb = -Infinity;
  let sumDb = 0;

  for (let i = 0; i < history.length; i++) {
    const snap = history[i];
    if (snap.tMs < cutoff) continue;
    const rawDb = snap.levelsDb[channelIndex0Based];
    const db = Number.isFinite(rawDb) ? Number(rawDb.toFixed(1)) : -96;
    const relSec = Number(Math.max(-windowMs / 1000, Math.min(0, (snap.tMs - nowMs) / 1000)).toFixed(2));
    const absSec = Math.abs(relSec);
    const timeLabel = absSec < 0.15 ? 'Now' : `-${absSec.toFixed(1)}s`;

    points.push({ relSec, db, timeLabel });
    if (db < minDb) minDb = db;
    if (db > maxDb) maxDb = db;
    sumDb += db;
  }

  if (points.length === 0) {
    return {
      points: [],
      stats: {
        currentDb: -96,
        minDb: -96,
        maxDb: -96,
        avgDb: -96,
        driftDb: 0,
        sampleCount: 0,
      },
    };
  }

  const currentDb = points[points.length - 1].db;
  const avgDb = Number((sumDb / points.length).toFixed(1));
  const driftDb = Number((maxDb - minDb).toFixed(1));

  return {
    points,
    stats: {
      currentDb,
      minDb: Number(minDb.toFixed(1)),
      maxDb: Number(maxDb.toFixed(1)),
      avgDb,
      driftDb,
      sampleCount: points.length,
    },
  };
}
