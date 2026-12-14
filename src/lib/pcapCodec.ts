import {
  buildReacFrame,
  decodeBraidedAudio,
  makeMasterAnnounceBlock,
  packetsPerSecondForRate,
  parseMac,
  parseReacFrame,
  type DecodedReacFrame,
  type SupportedSampleRate,
} from './reacProtocol';

export interface SyntheticPcapOptions {
  sampleRate: SupportedSampleRate;
  durationMs: number;
  activeChannels: number[];
  masterMac?: string;
  includeFcsResidue?: boolean;
}

export interface PcapPacketSummary {
  index: number;
  timestampUs: number;
  rawBytes: Uint8Array;
  decoded: DecodedReacFrame;
}

export interface PcapInspectionResult {
  validFile: boolean;
  error?: string;
  totalPackets: number;
  validReacPackets: number;
  invalidPackets: number;
  checksumErrors: number;
  sequenceGaps: number;
  detectedSampleRate: SupportedSampleRate | null;
  measuredPps: number;
  channelWidth: number;
  masterMac: string | null;
  durationMs: number;
  channelPeaksDbfs: number[]; // length 40, -96..0 dBFS
  samplePackets: PcapPacketSummary[]; // first 16 packets + any MASTER_ANNOUNCE packets
}

const MASTER_DEFAULT_MAC = parseMac('00:40:ab:c9:cc:03');
const BROADCAST_MAC = new Uint8Array([0xff, 0xff, 0xff, 0xff, 0xff, 0xff]);

/**
 * Generates a real binary libpcap (.pcap) file containing Ethernet 0x8819 REAC
 * 40-channel 24-bit frames paced at the exact hardware rate (3675 / 4000 / 8000 pps),
 * compatible with Wireshark, reac_pcap_probe --pcap-replay, and REAC_ASIO.dll.
 */
export function generateSyntheticReacPcap(opts: SyntheticPcapOptions): Uint8Array {
  const pps = packetsPerSecondForRate(opts.sampleRate);
  const frameCount = Math.max(2, Math.round((opts.durationMs / 1000) * pps));
  const masterMac = opts.masterMac ? parseMac(opts.masterMac) : MASTER_DEFAULT_MAC;
  const activeSet = new Set(opts.activeChannels);
  const residueExtra = opts.includeFcsResidue ? 2 : 0;
  const frameWireLen = 1492 + residueExtra;

  // 24-byte pcap global header + frameCount * (16-byte record hdr + frameWireLen)
  const totalBytes = 24 + frameCount * (16 + frameWireLen);
  const buf = new Uint8Array(totalBytes);
  const view = new DataView(buf.buffer);

  // Little-endian libpcap global header (0xa1b2c3d4)
  view.setUint32(0, 0xa1b2c3d4, true);
  view.setUint16(4, 2, true); // major
  view.setUint16(6, 4, true); // minor
  view.setInt32(8, 0, true);
  view.setUint32(12, 0, true);
  view.setUint32(16, 65535, true);
  view.setUint32(20, 1, true); // LINKTYPE_ETHERNET

  const channels: Int32Array[] = Array.from({ length: 40 }, () => new Int32Array(12));
  const zeroCtrl = new Uint8Array(32);
  const announceCtrl = makeMasterAnnounceBlock(masterMac, 40, 16, opts.sampleRate, 1);

  let writeOff = 24;
  let sampleClock = 0;

  for (let i = 0; i < frameCount; i++) {
    // Generate multi-frequency harmonic sine tones on active channels (-12 dBFS)
    for (let ch = 0; ch < 40; ch++) {
      const arr = channels[ch];
      if (!activeSet.has(ch)) {
        arr.fill(0);
        continue;
      }
      const freq = 110 * Math.pow(1.06, ch % 24);
      const amp = ch === 0 ? 0x5a0000 : 0x200000; // Ch 1 stronger (-3 dBFS), others -12 dBFS
      for (let s = 0; s < 12; s++) {
        const t = (sampleClock + s) / opts.sampleRate;
        arr[s] = Math.round(Math.sin(2 * Math.PI * freq * t) * amp);
      }
    }
    sampleClock += 12;

    const isAnnounce = i === 0 || i % pps === 0;
    const frame = buildReacFrame({
      dstMac: BROADCAST_MAC,
      srcMac: masterMac,
      counter: i & 0xffff,
      frameType: isAnnounce ? 'MASTER_ANNOUNCE' : 'FILLER',
      controlBlock: isAnnounce ? announceCtrl : zeroCtrl,
      channels,
      nCh: 40,
    });

    const tsTotalUs = Math.round((i * 1_000_000) / pps);
    const tsSec = Math.floor(tsTotalUs / 1_000_000);
    const tsUsec = tsTotalUs % 1_000_000;

    view.setUint32(writeOff + 0, tsSec, true);
    view.setUint32(writeOff + 4, tsUsec, true);
    view.setUint32(writeOff + 8, frameWireLen, true);
    view.setUint32(writeOff + 12, frameWireLen, true);
    buf.set(frame, writeOff + 16);

    if (residueExtra === 2) {
      buf[writeOff + 16 + 1492] = 0xfa;
      buf[writeOff + 16 + 1493] = 0xce;
    }

    writeOff += 16 + frameWireLen;
  }

  return buf;
}

export function parseReacPcap(bytes: Uint8Array): PcapInspectionResult {
  if (bytes.length < 24) {
    return {
      validFile: false,
      error: 'File smaller than 24-byte libpcap header',
      totalPackets: 0,
      validReacPackets: 0,
      invalidPackets: 0,
      checksumErrors: 0,
      sequenceGaps: 0,
      detectedSampleRate: null,
      measuredPps: 0,
      channelWidth: 0,
      masterMac: null,
      durationMs: 0,
      channelPeaksDbfs: Array(40).fill(-96),
      samplePackets: [],
    };
  }

  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const magicLE = view.getUint32(0, true);
  let littleEndian = true;
  let nanosec = false;

  if (magicLE === 0xa1b2c3d4) {
    littleEndian = true;
    nanosec = false;
  } else if (magicLE === 0xd4c3b2a1) {
    littleEndian = false;
    nanosec = false;
  } else if (magicLE === 0xa1b23c4d) {
    littleEndian = true;
    nanosec = true;
  } else if (magicLE === 0x4d3cb2a1) {
    littleEndian = false;
    nanosec = true;
  } else {
    return {
      validFile: false,
      error: `Unsupported pcap magic 0x${magicLE.toString(16).padStart(8, '0')}. Expected standard libpcap.`,
      totalPackets: 0,
      validReacPackets: 0,
      invalidPackets: 0,
      checksumErrors: 0,
      sequenceGaps: 0,
      detectedSampleRate: null,
      measuredPps: 0,
      channelWidth: 0,
      masterMac: null,
      durationMs: 0,
      channelPeaksDbfs: Array(40).fill(-96),
      samplePackets: [],
    };
  }

  let off = 24;
  let totalPackets = 0;
  let validReacPackets = 0;
  let invalidPackets = 0;
  let checksumErrors = 0;
  let sequenceGaps = 0;
  let prevCounter: number | null = null;
  let detectedRate: SupportedSampleRate | null = null;
  let channelWidth = 0;
  let masterMac: string | null = null;
  let firstTsUs: number | null = null;
  let lastTsUs = 0;

  const peaks = new Int32Array(40);
  const samplePackets: PcapPacketSummary[] = [];

  while (off + 16 <= bytes.length) {
    const tsSec = view.getUint32(off + 0, littleEndian);
    const tsSub = view.getUint32(off + 4, littleEndian);
    const inclLen = view.getUint32(off + 8, littleEndian);
    off += 16;

    if (inclLen > 65536 || off + inclLen > bytes.length) {
      break;
    }

    const raw = bytes.subarray(off, off + inclLen);
    off += inclLen;

    const tsUs = tsSec * 1_000_000 + (nanosec ? Math.round(tsSub / 1000) : tsSub);
    if (firstTsUs === null) firstTsUs = tsUs;
    lastTsUs = tsUs;

    const decoded = parseReacFrame(raw);
    if (decoded.valid) {
      validReacPackets++;
      if (!decoded.checksumOk) checksumErrors++;
      if (decoded.numChannels > channelWidth) channelWidth = decoded.numChannels;

      if (prevCounter !== null) {
        const delta = (decoded.counter - prevCounter - 1) & 0xffff;
        if (delta > 0 && delta < 4000) {
          sequenceGaps += delta;
        }
      }
      prevCounter = decoded.counter;

      if (decoded.masterAnnounce) {
        masterMac = decoded.masterAnnounce.masterMac;
        if (decoded.masterAnnounce.detectedSampleRate) {
          detectedRate = decoded.masterAnnounce.detectedSampleRate;
        }
      }

      const audioRegion = raw.subarray(
        decoded.audioOffset,
        decoded.audioOffset + decoded.numChannels * 36,
      );
      const pcm = decodeBraidedAudio(audioRegion, decoded.numChannels);
      for (let ch = 0; ch < decoded.numChannels; ch++) {
        const arr = pcm[ch];
        for (let s = 0; s < arr.length; s++) {
          const abs = Math.abs(arr[s]);
          if (abs > peaks[ch]) peaks[ch] = abs;
        }
      }

      if (samplePackets.length < 16 || decoded.frameType === 'MASTER_ANNOUNCE') {
        if (samplePackets.length < 24) {
          samplePackets.push({
            index: totalPackets,
            timestampUs: tsUs - (firstTsUs ?? 0),
            rawBytes: raw.slice(),
            decoded,
          });
        }
      }
    } else {
      invalidPackets++;
    }

    totalPackets++;
  }

  const spanUs = firstTsUs !== null ? Math.max(0, lastTsUs - firstTsUs) : 0;
  const measuredPps =
    spanUs > 0 && validReacPackets > 1
      ? ((validReacPackets - 1) * 1_000_000) / spanUs
      : 0;

  if (!detectedRate && measuredPps > 0) {
    if (Math.abs(measuredPps - 8000) < 500) detectedRate = 96000;
    else if (Math.abs(measuredPps - 3675) < 160) detectedRate = 44100;
    else if (Math.abs(measuredPps - 4000) < 300) detectedRate = 48000;
  }

  const channelPeaksDbfs = Array.from(peaks, (p) => {
    if (p <= 0) return -96;
    const db = 20 * Math.log10(p / 8388607);
    return Math.max(-96, Math.min(0, Number(db.toFixed(1))));
  });

  return {
    validFile: true,
    totalPackets,
    validReacPackets,
    invalidPackets,
    checksumErrors,
    sequenceGaps,
    detectedSampleRate: detectedRate,
    measuredPps: Number(measuredPps.toFixed(1)),
    channelWidth,
    masterMac,
    durationMs: Number((spanUs / 1000).toFixed(2)),
    channelPeaksDbfs,
    samplePackets,
  };
}
