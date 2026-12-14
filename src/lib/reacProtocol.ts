export const ETHERTYPE_REAC = 0x8819;
export const ETHERTYPE_VLAN = 0x8100;
export const ETH_HEADER_LEN = 14;
export const REAC_HEADER_LEN = 36;
export const L2_HEADER_LEN = 50;
export const END_MARKER_LEN = 2;
export const FRAME_OVERHEAD = 52;
export const MAX_CHANNELS = 40;
export const SAMPLES_PER_PACKET = 12;
export const BYTES_PER_SAMPLE = 3;
export const BYTES_PER_CHANNEL = 36;
export const AUDIO_BYTES_40CH = 1440;
export const FRAME_BYTES_40CH = 1492;
export const CTRL_BLOCK_OFFSET = 18;
export const CTRL_BLOCK_LEN = 32;
export const END_MARKER_0 = 0xc2;
export const END_MARKER_1 = 0xea;
export const LINK_CHECK_BUDGET_FRAMES = 600;

export type SupportedSampleRate = 44100 | 48000 | 96000;
export type SupportedBufferSize = 64 | 128 | 256 | 512 | 1024;
export type AsioSampleFormat = 'ASIOSTInt32LSB' | 'ASIOSTInt24LSB';

export type ReacFrameTypeName =
  | 'FILLER'
  | 'CONTROL'
  | 'MASTER_ANNOUNCE'
  | 'SPLIT_ANNOUNCE'
  | 'ENDING'
  | 'UNKNOWN';

export interface MasterAnnounceDecoded {
  announceKind: number;
  masterMac: string;
  totalSlots: number;
  upstreamWidth: number;
  paceCode: number;
  detectedSampleRate: SupportedSampleRate | null;
  boxCount: number;
}

export interface DecodedReacFrame {
  valid: boolean;
  error?: string;
  hasVlan: boolean;
  vlanId?: number;
  cleanLength: number;
  hadFcsResidue: boolean;
  numChannels: number;
  dstMac: string;
  srcMac: string;
  counter: number;
  typeWord: number;
  frameType: ReacFrameTypeName;
  checksumOk: boolean;
  controlBlock: Uint8Array;
  masterAnnounce?: MasterAnnounceDecoded;
  audioOffset: number;
}

export interface LatencyMetrics {
  sampleRate: SupportedSampleRate;
  bufferSize: SupportedBufferSize;
  packetsPerSecond: number;
  slotPeriodUs: number;
  wireBitrateMbps: number;
  rawAudioBitrateMbps: number;
  linkUtilization100BaseTxPct: number;
  linkBudgetMs: number;
  asioBufferMs: number;
  calculatedBufferLatencyMs: number;
  wireProtocolMs: number; // 3 packet slots per Roland spec (0.375 ms @ 96 kHz)
  roundTripEstimatedMs: number;
}

export function formatMac(bytes: Uint8Array, offset = 0): string {
  const parts: string[] = [];
  for (let i = 0; i < 6; i++) {
    parts.push((bytes[offset + i] ?? 0).toString(16).padStart(2, '0'));
  }
  return parts.join(':');
}

export function parseMac(macStr: string): Uint8Array {
  const clean = macStr.trim().split(/[:-]/);
  const out = new Uint8Array(6);
  for (let i = 0; i < 6; i++) {
    out[i] = parseInt(clean[i] || '0', 16) & 0xff;
  }
  return out;
}

export function sampleRateFromPaceCode(paceCode: number): SupportedSampleRate | null {
  switch (paceCode) {
    case 0x00:
      return 48000;
    case 0x01:
      return 96000;
    case 0x02:
      return 44100;
    default:
      return null;
  }
}

export function paceCodeFromSampleRate(sr: SupportedSampleRate): number {
  switch (sr) {
    case 48000:
      return 0x00;
    case 96000:
      return 0x01;
    case 44100:
      return 0x02;
  }
}

export function packetsPerSecondForRate(sr: SupportedSampleRate): number {
  return sr / SAMPLES_PER_PACKET;
}

export function calculateBufferRoundTripLatencyMs(
  sampleRate: SupportedSampleRate,
  bufferSize: SupportedBufferSize,
): number {
  return (bufferSize / sampleRate) * 1000 * 2;
}

export function calculateLatencyMetrics(
  sampleRate: SupportedSampleRate,
  bufferSize: SupportedBufferSize,
): LatencyMetrics {
  const pps = packetsPerSecondForRate(sampleRate);
  const slotPeriodUs = 1_000_000 / pps;
  // Whole Ethernet slot on the wire: 1492 B frame + 24 B (8 preamble/SFD + 4 FCS + 12 IFG)
  const wireBitrateMbps = (pps * (FRAME_BYTES_40CH + 24) * 8) / 1_000_000;
  const rawAudioBitrateMbps = (MAX_CHANNELS * 24 * sampleRate) / 1_000_000;
  const linkUtilization100BaseTxPct = (wireBitrateMbps / 100) * 100;
  const linkBudgetMs = (LINK_CHECK_BUDGET_FRAMES / pps) * 1000;
  const asioBufferMs = (bufferSize / sampleRate) * 1000;
  const calculatedBufferLatencyMs = calculateBufferRoundTripLatencyMs(sampleRate, bufferSize);
  const wireProtocolMs = (3 / pps) * 1000; // 3 packet slots = 0.375 ms @ 96kHz
  // Round-trip: Input ASIO buffer + Output ASIO double-buffer + 2x wire slots + 1 Npcap packet alignment
  const roundTripEstimatedMs = ((bufferSize * 3 + 36) / sampleRate) * 1000;

  return {
    sampleRate,
    bufferSize,
    packetsPerSecond: pps,
    slotPeriodUs,
    wireBitrateMbps,
    rawAudioBitrateMbps,
    linkUtilization100BaseTxPct,
    linkBudgetMs,
    asioBufferMs,
    calculatedBufferLatencyMs,
    wireProtocolMs,
    roundTripEstimatedMs,
  };
}

export function computeControlChecksum(block: Uint8Array): number {
  let sum = 0;
  for (let i = 0; i < 31; i++) {
    sum = (sum + block[i]) & 0xff;
  }
  return (256 - sum) & 0xff;
}

export function verifyControlChecksum(block: Uint8Array): boolean {
  let sum = 0;
  for (let i = 0; i < 32; i++) {
    sum = (sum + block[i]) & 0xff;
  }
  return sum === 0;
}

export function stampControlChecksum(block: Uint8Array): Uint8Array {
  block[31] = computeControlChecksum(block);
  return block;
}

export function makeMasterAnnounceBlock(
  masterMac: Uint8Array,
  totalSlots: number,
  upstreamWidth: number,
  sampleRate: SupportedSampleRate,
  boxCount: number,
): Uint8Array {
  const b = new Uint8Array(CTRL_BLOCK_LEN);
  b[0] = 0xff;
  b[1] = 0xff;
  b[2] = 0x01;
  b[3] = 0x00;
  b[4] = 0x01;
  b[5] = 0x03;
  b[6] = 0x0d; // primary announce
  b[7] = 0x01;
  b[8] = 0x04;
  b.set(masterMac.subarray(0, 6), 9);
  b[15] = totalSlots & 0xff;
  b[16] = upstreamWidth & 0xff;
  b[17] = paceCodeFromSampleRate(sampleRate);
  b[18] = (boxCount >> 8) & 0xff;
  b[19] = boxCount & 0xff;
  return stampControlChecksum(b);
}

export function makeSlaveCommitReportBlock(inChannels = 40, outChannels = 40): Uint8Array {
  const b = new Uint8Array(CTRL_BLOCK_LEN);
  b[0] = 0x01;
  b[1] = 0x03;
  b[2] = 0x00;
  b[3] = 0x10;
  b[4] = 0x82;
  const inCells = Math.min(12, Math.ceil(inChannels / 4));
  const outCells = Math.min(12 - inCells, Math.ceil(outChannels / 4));
  for (let i = 0; i < 12; i++) {
    if (i < inCells) b[5 + i] = 0x02;
    else if (i < inCells + outCells) b[5 + i] = 0x01;
    else b[5 + i] = 0x03;
  }
  return stampControlChecksum(b);
}

export function makeSlaveHeartbeatBlock(): Uint8Array {
  const b = new Uint8Array(CTRL_BLOCK_LEN);
  b[0] = 0x01;
  b[1] = 0x03;
  b[2] = 0x00;
  b[3] = 0x01;
  b[4] = 0x81;
  return stampControlChecksum(b);
}

export type HeadAmpParamName = 'phantom' | 'pad' | 'sens';

export const HEADAMP_PARAM_CODE: Record<HeadAmpParamName, number> = {
  phantom: 0x00,
  pad: 0x01,
  sens: 0x02,
};

export const HEADAMP_SENS_MIN = 0x00; // -10 dBu (pad OFF) / +10 dBu (pad ON)
export const HEADAMP_SENS_MAX = 0x37; // -65 dBu (pad OFF) / -45 dBu (pad ON)

export interface DecodedHeadAmpRecord {
  chByte: number;
  paramCode: number;
  paramName: HeadAmpParamName;
  value: number;
  innerChecksumOk: boolean;
  outerChecksumOk: boolean;
}

export function clampHeadAmpSens(value: number): number {
  return Math.max(HEADAMP_SENS_MIN, Math.min(HEADAMP_SENS_MAX, Math.round(value)));
}

/**
 * Roland REAC SENS law (pad-relative, 1 dB/step linear):
 *   dBu = -10 - VALUE + (pad ? 20 : 0)
 * More negative dBu sensitivity = higher analog preamp gain.
 */
export function sensValueToDbu(sensValue: number, pad: boolean): number {
  const v = clampHeadAmpSens(sensValue);
  return -10 - v + (pad ? 20 : 0);
}

/**
 * Computes Roland DT1 7-bit checksum over address+data bytes:
 *   (128 - (sum & 0x7f)) & 0x7f
 */
export function computeRolandDt1Checksum(addrAndData: Uint8Array): number {
  let sum = 0;
  for (let i = 0; i < addrAndData.length; i++) {
    sum = (sum + addrAndData[i]) & 0x7f;
  }
  return (128 - sum) & 0x7f;
}

export function verifyRolandDt1Checksum(addrDataAndChecksum: Uint8Array): boolean {
  let sum = 0;
  for (let i = 0; i < addrDataAndChecksum.length; i++) {
    sum = (sum + addrDataAndChecksum[i]) & 0x7f;
  }
  return sum === 0;
}

/**
 * Builds a 32-byte REAC CONTROL (0xCD 0xEA) op 0x04 0x03 / TAG 0x01 0x01
 * Roland DT1 head-amp source control block.
 * Stamps inner Roland DT1 checksum at data[21] BEFORE outer block checksum at data[31].
 */
export function makeHeadAmpControlBlock(opts: {
  chByte: number;
  param: HeadAmpParamName;
  value: number;
  deviceId?: number;
}): Uint8Array {
  const b = new Uint8Array(CTRL_BLOCK_LEN);
  const paramCode = HEADAMP_PARAM_CODE[opts.param];
  const val =
    opts.param === 'sens' ? clampHeadAmpSens(opts.value) : opts.value ? 0x01 : 0x00;

  b[0] = 0x04;
  b[1] = 0x03; // DT1 container op
  b[2] = 0x00;
  b[3] = 0x13; // rec_len = 19 bytes
  b[4] = 0x00;
  b[5] = 0x02;
  b[6] = 0x00;
  b[7] = 0xfe; // REAC console wrapper
  b[8] = 0x0e; // SysEx payload len echo (rec_len - 5)
  b[9] = 0xf0; // MIDI SysEx start
  b[10] = 0x41; // Roland manufacturer ID
  b[11] = (opts.deviceId ?? 0x0a) & 0x7f; // Device ID
  b[12] = 0x00;
  b[13] = 0x00;
  b[14] = 0x12; // Extended model ID
  b[15] = 0x12; // DT1 Data Set command
  b[16] = 0x01;
  b[17] = 0x01; // TAG: head-amp source control
  b[18] = opts.chByte & 0x7f;
  b[19] = paramCode;
  b[20] = val;
  b[21] = computeRolandDt1Checksum(b.subarray(16, 21));
  b[22] = 0xf7; // SysEx EOX
  return stampControlChecksum(b);
}

export function parseHeadAmpControlBlock(block: Uint8Array): DecodedHeadAmpRecord | null {
  if (
    block.length < CTRL_BLOCK_LEN ||
    block[0] !== 0x04 ||
    block[1] !== 0x03 ||
    block[4] !== 0x00 ||
    block[5] !== 0x02 ||
    block[6] !== 0x00 ||
    block[7] !== 0xfe ||
    block[9] !== 0xf0 ||
    block[10] !== 0x41 ||
    block[15] !== 0x12 ||
    block[16] !== 0x01 ||
    block[17] !== 0x01 ||
    block[22] !== 0xf7
  ) {
    return null;
  }

  const paramCode = block[19];
  const paramName: HeadAmpParamName | null =
    paramCode === 0x00
      ? 'phantom'
      : paramCode === 0x01
        ? 'pad'
        : paramCode === 0x02
          ? 'sens'
          : null;
  if (!paramName) return null;

  return {
    chByte: block[18],
    paramCode,
    paramName,
    value: block[20],
    innerChecksumOk: verifyRolandDt1Checksum(block.subarray(16, 22)),
    outerChecksumOk: verifyControlChecksum(block),
  };
}

/**
 * Encode nCh channels x 12 signed 24-bit integer samples (range [-8388608, 8388607])
 * into the REAC even/odd braided audio region (nCh * 36 bytes).
 */
export function encodeBraidedAudio(channels: Int32Array[], nCh: number): Uint8Array {
  const out = new Uint8Array(nCh * BYTES_PER_CHANNEL);
  const stride = nCh * BYTES_PER_SAMPLE;

  for (let ch = 0; ch < nCh; ch += 2) {
    let offset = ch * BYTES_PER_SAMPLE;
    const evenCh = channels[ch];
    const oddCh = ch + 1 < nCh ? channels[ch + 1] : null;

    for (let s = 0; s < SAMPLES_PER_PACKET; s++) {
      const ev = evenCh ? evenCh[s] | 0 : 0;
      const od = oddCh ? oddCh[s] | 0 : 0;

      // Even channel s24 LE (lo, mid, hi) -> g+3, g+0, g+1
      out[offset + 3] = ev & 0xff;
      out[offset + 0] = (ev >> 8) & 0xff;
      out[offset + 1] = (ev >> 16) & 0xff;

      // Odd channel s24 LE (lo, mid, hi) -> g+4, g+5, g+2
      out[offset + 4] = od & 0xff;
      out[offset + 5] = (od >> 8) & 0xff;
      out[offset + 2] = (od >> 16) & 0xff;

      offset += stride;
    }
  }
  return out;
}

/**
 * Decode nCh * 36 bytes of REAC braided audio into nCh Int32Arrays of 12 signed 24-bit samples
 * (range [-8388608, 8388607]).
 */
export function decodeBraidedAudio(audioBytes: Uint8Array, nCh: number): Int32Array[] {
  const out: Int32Array[] = Array.from({ length: nCh }, () => new Int32Array(SAMPLES_PER_PACKET));
  const stride = nCh * BYTES_PER_SAMPLE;

  for (let ch = 0; ch < nCh; ch += 2) {
    let offset = ch * BYTES_PER_SAMPLE;
    const evenDst = out[ch];
    const oddDst = ch + 1 < nCh ? out[ch + 1] : null;

    for (let s = 0; s < SAMPLES_PER_PACKET; s++) {
      const evU =
        (audioBytes[offset + 3] |
          (audioBytes[offset + 0] << 8) |
          (audioBytes[offset + 1] << 16)) >>>
        0;
      evenDst[s] = evU & 0x800000 ? evU - 0x1000000 : evU;

      if (oddDst) {
        const odU =
          (audioBytes[offset + 4] |
            (audioBytes[offset + 5] << 8) |
            (audioBytes[offset + 2] << 16)) >>>
          0;
        oddDst[s] = odU & 0x800000 ? odU - 0x1000000 : odU;
      }
      offset += stride;
    }
  }
  return out;
}

export function frameTypeWord(type: ReacFrameTypeName): number {
  switch (type) {
    case 'FILLER':
      return 0x0000;
    case 'CONTROL':
      return 0xcdea;
    case 'MASTER_ANNOUNCE':
      return 0xcfea;
    case 'SPLIT_ANNOUNCE':
      return 0xceea;
    case 'ENDING':
      return 0xc2ea;
    default:
      return 0xffff;
  }
}

export function frameTypeFromWord(word: number): ReacFrameTypeName {
  switch (word) {
    case 0x0000:
      return 'FILLER';
    case 0xcdea:
      return 'CONTROL';
    case 0xcfea:
      return 'MASTER_ANNOUNCE';
    case 0xceea:
      return 'SPLIT_ANNOUNCE';
    case 0xc2ea:
      return 'ENDING';
    default:
      return 'UNKNOWN';
  }
}

export function buildReacFrame(opts: {
  dstMac: Uint8Array;
  srcMac: Uint8Array;
  counter: number;
  frameType: ReacFrameTypeName;
  controlBlock?: Uint8Array;
  channels: Int32Array[];
  nCh?: number;
}): Uint8Array {
  const nCh = opts.nCh ?? MAX_CHANNELS;
  const totalLen = FRAME_OVERHEAD + nCh * BYTES_PER_CHANNEL;
  const frame = new Uint8Array(totalLen);

  frame.set(opts.dstMac.subarray(0, 6), 0);
  frame.set(opts.srcMac.subarray(0, 6), 6);
  frame[12] = (ETHERTYPE_REAC >> 8) & 0xff;
  frame[13] = ETHERTYPE_REAC & 0xff;
  frame[14] = opts.counter & 0xff;
  frame[15] = (opts.counter >> 8) & 0xff;

  const tw = frameTypeWord(opts.frameType);
  frame[16] = (tw >> 8) & 0xff;
  frame[17] = tw & 0xff;

  if (opts.controlBlock) {
    frame.set(opts.controlBlock.subarray(0, CTRL_BLOCK_LEN), CTRL_BLOCK_OFFSET);
  }
  if (opts.frameType !== 'FILLER') {
    frame[CTRL_BLOCK_OFFSET + 31] = computeControlChecksum(
      frame.subarray(CTRL_BLOCK_OFFSET, CTRL_BLOCK_OFFSET + CTRL_BLOCK_LEN),
    );
  }

  const audioBytes = encodeBraidedAudio(opts.channels, nCh);
  frame.set(audioBytes, L2_HEADER_LEN);

  frame[totalLen - 2] = END_MARKER_0;
  frame[totalLen - 1] = END_MARKER_1;
  return frame;
}

export function parseReacFrame(raw: Uint8Array): DecodedReacFrame {
  if (raw.length < ETH_HEADER_LEN) {
    return {
      valid: false,
      error: 'Frame shorter than 14-byte Ethernet header',
      hasVlan: false,
      cleanLength: raw.length,
      hadFcsResidue: false,
      numChannels: 0,
      dstMac: '',
      srcMac: '',
      counter: 0,
      typeWord: 0,
      frameType: 'UNKNOWN',
      checksumOk: false,
      controlBlock: new Uint8Array(32),
      audioOffset: 0,
    };
  }

  let l2Off = 0;
  let hasVlan = false;
  let vlanId: number | undefined;
  let ethertype = (raw[12] << 8) | raw[13];
  if (ethertype === ETHERTYPE_VLAN) {
    if (raw.length < 18) {
      return {
        valid: false,
        error: 'Truncated 802.1Q VLAN tag',
        hasVlan: true,
        cleanLength: raw.length,
        hadFcsResidue: false,
        numChannels: 0,
        dstMac: formatMac(raw, 0),
        srcMac: formatMac(raw, 6),
        counter: 0,
        typeWord: 0,
        frameType: 'UNKNOWN',
        checksumOk: false,
        controlBlock: new Uint8Array(32),
        audioOffset: 0,
      };
    }
    hasVlan = true;
    vlanId = ((raw[14] << 8) | raw[15]) & 0x0fff;
    l2Off = 4;
    ethertype = (raw[16] << 8) | raw[17];
  }

  if (ethertype !== ETHERTYPE_REAC) {
    return {
      valid: false,
      error: `Non-REAC EtherType 0x${ethertype.toString(16).padStart(4, '0')}`,
      hasVlan,
      vlanId,
      cleanLength: raw.length - l2Off,
      hadFcsResidue: false,
      numChannels: 0,
      dstMac: formatMac(raw, 0),
      srcMac: formatMac(raw, 6),
      counter: 0,
      typeWord: 0,
      frameType: 'UNKNOWN',
      checksumOk: false,
      controlBlock: new Uint8Array(32),
      audioOffset: 0,
    };
  }

  const payloadLen = raw.length - l2Off;
  if (payloadLen < FRAME_OVERHEAD + 2 * BYTES_PER_CHANNEL) {
    return {
      valid: false,
      error: `Frame too short (${payloadLen} B)`,
      hasVlan,
      vlanId,
      cleanLength: payloadLen,
      hadFcsResidue: false,
      numChannels: 0,
      dstMac: formatMac(raw, 0),
      srcMac: formatMac(raw, 6),
      counter: 0,
      typeWord: 0,
      frameType: 'UNKNOWN',
      checksumOk: false,
      controlBlock: new Uint8Array(32),
      audioOffset: 0,
    };
  }

  let cleanLength = payloadLen;
  let hadFcsResidue = false;
  if ((cleanLength - FRAME_OVERHEAD) % BYTES_PER_CHANNEL === 2) {
    cleanLength -= 2;
    hadFcsResidue = true;
  }

  if ((cleanLength - FRAME_OVERHEAD) % BYTES_PER_CHANNEL !== 0) {
    return {
      valid: false,
      error: `Invalid REAC frame geometry (${payloadLen} B does not fit 52 + n*36)`,
      hasVlan,
      vlanId,
      cleanLength,
      hadFcsResidue,
      numChannels: 0,
      dstMac: formatMac(raw, 0),
      srcMac: formatMac(raw, 6),
      counter: 0,
      typeWord: 0,
      frameType: 'UNKNOWN',
      checksumOk: false,
      controlBlock: new Uint8Array(32),
      audioOffset: 0,
    };
  }

  const numChannels = (cleanLength - FRAME_OVERHEAD) / BYTES_PER_CHANNEL;
  const endOff = l2Off + cleanLength - END_MARKER_LEN;
  if (raw[endOff] !== END_MARKER_0 || raw[endOff + 1] !== END_MARKER_1) {
    return {
      valid: false,
      error: `Missing 0xC2 0xEA end marker (found 0x${raw[endOff].toString(16)} 0x${raw[endOff + 1].toString(16)})`,
      hasVlan,
      vlanId,
      cleanLength,
      hadFcsResidue,
      numChannels,
      dstMac: formatMac(raw, 0),
      srcMac: formatMac(raw, 6),
      counter: 0,
      typeWord: 0,
      frameType: 'UNKNOWN',
      checksumOk: false,
      controlBlock: new Uint8Array(32),
      audioOffset: 0,
    };
  }

  const reacOff = ETH_HEADER_LEN + l2Off;
  const counter = raw[reacOff] | (raw[reacOff + 1] << 8);
  const typeWord = (raw[reacOff + 2] << 8) | raw[reacOff + 3];
  const frameType = frameTypeFromWord(typeWord);
  const controlBlock = raw.slice(reacOff + 4, reacOff + 36);
  const checksumOk = frameType === 'FILLER' ? true : verifyControlChecksum(controlBlock);

  let masterAnnounce: MasterAnnounceDecoded | undefined;
  if (
    frameType === 'MASTER_ANNOUNCE' &&
    checksumOk &&
    controlBlock[0] === 0xff &&
    controlBlock[1] === 0xff
  ) {
    masterAnnounce = {
      announceKind: controlBlock[6],
      masterMac: formatMac(controlBlock, 9),
      totalSlots: controlBlock[15],
      upstreamWidth: controlBlock[16],
      paceCode: controlBlock[17],
      detectedSampleRate: sampleRateFromPaceCode(controlBlock[17]),
      boxCount: (controlBlock[18] << 8) | controlBlock[19],
    };
  }

  return {
    valid: true,
    hasVlan,
    vlanId,
    cleanLength,
    hadFcsResidue,
    numChannels,
    dstMac: formatMac(raw, 0),
    srcMac: formatMac(raw, 6),
    counter,
    typeWord,
    frameType,
    checksumOk,
    controlBlock,
    masterAnnounce,
    audioOffset: L2_HEADER_LEN + l2Off,
  };
}
