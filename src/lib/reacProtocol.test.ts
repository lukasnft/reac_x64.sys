import test from 'node:test';
import assert from 'node:assert/strict';
import {
  buildReacFrame,
  calculateBufferRoundTripLatencyMs,
  calculateLatencyMetrics,
  decodeBraidedAudio,
  encodeBraidedAudio,
  FRAME_BYTES_40CH,
  makeHeadAmpControlBlock,
  makeMasterAnnounceBlock,
  parseHeadAmpControlBlock,
  parseMac,
  parseReacFrame,
  sensValueToDbu,
  verifyControlChecksum,
  verifyRolandDt1Checksum,
} from './reacProtocol';
import { generateSyntheticReacPcap, parseReacPcap } from './pcapCodec';

test('even/odd braid matches exact obs-h8819-source / reac_braid.h byte layout', () => {
  const ch0 = new Int32Array(12);
  const ch1 = new Int32Array(12);
  // Test unsigned/signed 24-bit patterns:
  // ch0 = 0x123456 -> lo=0x56, mid=0x34, hi=0x12 -> g+3=0x56, g+0=0x34, g+1=0x12
  // ch1 = -0x102030 = 0xEFDFD0 -> lo=0xD0, mid=0xDF, hi=0xEF -> g+4=0xD0, g+5=0xDF, g+2=0xEF
  ch0[0] = 0x123456;
  ch1[0] = -0x102030;

  const wire = encodeBraidedAudio([ch0, ch1], 2);
  assert.equal(wire.length, 72);
  assert.equal(wire[0], 0x34);
  assert.equal(wire[1], 0x12);
  assert.equal(wire[2], 0xef);
  assert.equal(wire[3], 0x56);
  assert.equal(wire[4], 0xd0);
  assert.equal(wire[5], 0xdf);

  const decoded = decodeBraidedAudio(wire, 2);
  assert.equal(decoded[0][0], 0x123456);
  assert.equal(decoded[1][0], -0x102030);
});

test('40-channel 1492-byte MASTER_ANNOUNCE frame builds, verifies checksum, and parses paceCode', () => {
  const masterMac = parseMac('00:40:ab:c9:cc:03');
  const bcast = parseMac('ff:ff:ff:ff:ff:ff');
  const channels = Array.from({ length: 40 }, (_, ch) => {
    const arr = new Int32Array(12);
    for (let s = 0; s < 12; s++) {
      arr[s] = ((ch - 20) * 100000 + s * 4096) | 0;
    }
    return arr;
  });

  const ctrl = makeMasterAnnounceBlock(masterMac, 40, 16, 96000, 1);
  assert.equal(verifyControlChecksum(ctrl), true);

  const frame = buildReacFrame({
    dstMac: bcast,
    srcMac: masterMac,
    counter: 0xbeef,
    frameType: 'MASTER_ANNOUNCE',
    controlBlock: ctrl,
    channels,
    nCh: 40,
  });

  assert.equal(frame.length, FRAME_BYTES_40CH);
  const parsed = parseReacFrame(frame);
  assert.equal(parsed.valid, true);
  assert.equal(parsed.checksumOk, true);
  assert.equal(parsed.numChannels, 40);
  assert.equal(parsed.counter, 0xbeef);
  assert.equal(parsed.frameType, 'MASTER_ANNOUNCE');
  assert.equal(parsed.masterAnnounce?.detectedSampleRate, 96000);
  assert.equal(parsed.masterAnnounce?.masterMac, '00:40:ab:c9:cc:03');

  const decodedPcm = decodeBraidedAudio(frame.subarray(parsed.audioOffset, parsed.audioOffset + 1440), 40);
  for (let ch = 0; ch < 40; ch++) {
    for (let s = 0; s < 12; s++) {
      assert.equal(decodedPcm[ch][s], channels[ch][s]);
    }
  }
});

test('parseReacFrame cleanly strips 2-byte FCS capture residue (1494 B)', () => {
  const frame = buildReacFrame({
    dstMac: parseMac('ff:ff:ff:ff:ff:ff'),
    srcMac: parseMac('00:40:ab:11:22:33'),
    counter: 7,
    frameType: 'FILLER',
    channels: Array.from({ length: 40 }, () => new Int32Array(12)),
  });
  const withResidue = new Uint8Array(1494);
  withResidue.set(frame, 0);
  withResidue[1492] = 0xab;
  withResidue[1493] = 0xcd;

  const parsed = parseReacFrame(withResidue);
  assert.equal(parsed.valid, true);
  assert.equal(parsed.hadFcsResidue, true);
  assert.equal(parsed.cleanLength, 1492);
  assert.equal(parsed.numChannels, 40);
});

test('synthetic .pcap generation and inspection round-trips 96kHz 40ch stream', () => {
  const pcap = generateSyntheticReacPcap({
    sampleRate: 96000,
    durationMs: 25,
    activeChannels: [0, 1, 15, 39],
    includeFcsResidue: false,
  });

  const summary = parseReacPcap(pcap);
  assert.equal(summary.validFile, true);
  assert.equal(summary.totalPackets, 200);
  assert.equal(summary.validReacPackets, 200);
  assert.equal(summary.checksumErrors, 0);
  assert.equal(summary.sequenceGaps, 0);
  assert.equal(summary.detectedSampleRate, 96000);
  assert.equal(summary.channelWidth, 40);
  assert.ok(summary.channelPeaksDbfs[0] > -6, 'Ch 1 tone should peak above -6 dBFS');
  assert.equal(summary.channelPeaksDbfs[2], -96, 'Inactive Ch 3 should be silent');
});

test('latency and bandwidth math matches 100BASE-TX 97 Mbps ceiling at 96kHz', () => {
  const m96 = calculateLatencyMetrics(96000, 64);
  assert.equal(m96.packetsPerSecond, 8000);
  assert.equal(m96.slotPeriodUs, 125);
  assert.ok(Math.abs(m96.wireBitrateMbps - 97.024) < 0.05);
  assert.ok(Math.abs(m96.wireProtocolMs - 0.375) < 0.001);
});

test('calculated buffer round-trip latency computes (bufferSize / sampleRate) * 1000 * 2', () => {
  assert.ok(Math.abs(calculateBufferRoundTripLatencyMs(96000, 128) - (128 / 96000) * 2000) < 1e-9);
  assert.equal(calculateLatencyMetrics(96000, 128).calculatedBufferLatencyMs.toFixed(2), '2.67');
  assert.equal(calculateLatencyMetrics(48000, 128).calculatedBufferLatencyMs.toFixed(2), '5.33');
  assert.equal(calculateLatencyMetrics(44100, 128).calculatedBufferLatencyMs.toFixed(2), '5.80');
  assert.equal(calculateLatencyMetrics(48000, 64).calculatedBufferLatencyMs.toFixed(2), '2.67');
  assert.equal(calculateLatencyMetrics(48000, 512).calculatedBufferLatencyMs.toFixed(2), '21.33');
  assert.equal(calculateLatencyMetrics(44100, 1024).calculatedBufferLatencyMs.toFixed(2), '46.44');
});

test('0xCD 0xEA head-amp DT1 record builds with valid nested checksums and parses round-trip', () => {
  // S-1608 Ch 5 uses model base 0x20 + 4 = 0x24
  const block = makeHeadAmpControlBlock({
    chByte: 0x24,
    param: 'sens',
    value: 0x1e, // -10 - 30 = -40 dBu (pad off)
  });

  assert.equal(verifyRolandDt1Checksum(block.subarray(16, 22)), true);
  assert.equal(verifyControlChecksum(block), true);
  assert.equal(block[16] + block[17] + block[18] + block[19] + block[20] + block[21], 0x80);

  const frame = buildReacFrame({
    dstMac: parseMac('ff:ff:ff:ff:ff:ff'),
    srcMac: parseMac('00:40:ab:c9:cc:03'),
    counter: 42,
    frameType: 'CONTROL',
    controlBlock: block,
    channels: Array.from({ length: 40 }, () => new Int32Array(12)),
  });

  const parsedFrame = parseReacFrame(frame);
  assert.equal(parsedFrame.valid, true);
  assert.equal(parsedFrame.frameType, 'CONTROL');
  assert.equal(parsedFrame.checksumOk, true);

  const decodedHeadAmp = parseHeadAmpControlBlock(parsedFrame.controlBlock);
  assert.ok(decodedHeadAmp);
  assert.equal(decodedHeadAmp.chByte, 0x24);
  assert.equal(decodedHeadAmp.paramName, 'sens');
  assert.equal(decodedHeadAmp.value, 0x1e);
  assert.equal(decodedHeadAmp.innerChecksumOk, true);
  assert.equal(decodedHeadAmp.outerChecksumOk, true);

  // Verify pad-relative SENS law
  assert.equal(sensValueToDbu(0x00, false), -10);
  assert.equal(sensValueToDbu(0x37, false), -65);
  assert.equal(sensValueToDbu(0x00, true), 10);
  assert.equal(sensValueToDbu(0x37, true), -45);
});
