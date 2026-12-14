import test from 'node:test';
import assert from 'node:assert/strict';
import {
  appendHistorySnapshot,
  buildChannelHistorySeries,
  getInputChannelSourceLabel,
  SIGNAL_HISTORY_WINDOW_MS,
} from './signalHistory';

test('appendHistorySnapshot trims samples older than 30 seconds', () => {
  let history = appendHistorySnapshot([], 10_000, [-20, -30]);
  history = appendHistorySnapshot(history, 25_000, [-18, -28]);
  history = appendHistorySnapshot(history, 40_001, [-12, -24]);

  // Cutoff at 40_001 - 30_000 = 10_001, so tMs=10_000 is trimmed
  assert.equal(history.length, 2);
  assert.equal(history[0].tMs, 25_000);
  assert.equal(history[1].tMs, 40_001);
});

test('buildChannelHistorySeries computes 30s drift, min/max/avg, and relative seconds', () => {
  const now = 100_000;
  let history = appendHistorySnapshot([], now - 35_000, [-50, -10]); // outside 30s
  history = appendHistorySnapshot(history, now - 20_000, [-24.4, -15]);
  history = appendHistorySnapshot(history, now - 10_000, [-12.0, -18]);
  history = appendHistorySnapshot(history, now, [-18.6, -22]);

  const res = buildChannelHistorySeries(history, 0, now, SIGNAL_HISTORY_WINDOW_MS);
  assert.equal(res.points.length, 3);
  assert.equal(res.points[0].relSec, -20);
  assert.equal(res.points[0].timeLabel, '-20.0s');
  assert.equal(res.points[2].relSec, 0);
  assert.equal(res.points[2].timeLabel, 'Now');

  assert.equal(res.stats.sampleCount, 3);
  assert.equal(res.stats.currentDb, -18.6);
  assert.equal(res.stats.minDb, -24.4);
  assert.equal(res.stats.maxDb, -12.0);
  assert.equal(res.stats.driftDb, 12.4);
  assert.equal(res.stats.avgDb, -18.3);
});

test('getInputChannelSourceLabel maps S-1608, S-0816, and M-5000C channels accurately', () => {
  assert.equal(getInputChannelSourceLabel(1), 'REAC In 1 (S-1608 In 1)');
  assert.equal(getInputChannelSourceLabel(16), 'REAC In 16 (S-1608 In 16)');
  assert.equal(getInputChannelSourceLabel(17), 'REAC In 17 (S-0816 In 1)');
  assert.equal(getInputChannelSourceLabel(24), 'REAC In 24 (S-0816 In 8)');
  assert.equal(getInputChannelSourceLabel(25), 'REAC In 25 (M-5000C Direct/Bus)');
});
