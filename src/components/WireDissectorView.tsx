import React, { useMemo, useState } from 'react';
import {
  CheckCircle2,
  Download,
  FileCode2,
  Search,
  Upload,
  XCircle,
} from 'lucide-react';
import {
  buildReacFrame,
  decodeBraidedAudio,
  makeMasterAnnounceBlock,
  makeSlaveHeartbeatBlock,
  parseMac,
  parseReacFrame,
  type ReacFrameTypeName,
  type SupportedSampleRate,
} from '../lib/reacProtocol';
import {
  generateSyntheticReacPcap,
  parseReacPcap,
  type PcapInspectionResult,
} from '../lib/pcapCodec';

interface WireDissectorViewProps {
  sampleRate: SupportedSampleRate;
}

function toHexByte(b: number): string {
  return b.toString(16).padStart(2, '0');
}

export const WireDissectorView: React.FC<WireDissectorViewProps> = ({ sampleRate }) => {
  const [frameType, setFrameType] = useState<ReacFrameTypeName>('MASTER_ANNOUNCE');
  const [counter, setCounter] = useState<number>(0x002a);
  const [includeResidue, setIncludeResidue] = useState<boolean>(false);
  const [ch1Value, setCh1Value] = useState<number>(0x123456);
  const [ch2Value, setCh2Value] = useState<number>(-0x102030);
  const [pcapResult, setPcapResult] = useState<PcapInspectionResult | null>(null);
  const [pcapFileName, setPcapFileName] = useState<string | null>(null);

  const masterMac = useMemo(() => parseMac('00:40:ab:c9:cc:03'), []);
  const slaveMac = useMemo(() => parseMac('00:40:ab:c4:80:f6'), []);
  const bcastMac = useMemo(() => parseMac('ff:ff:ff:ff:ff:ff'), []);

  const currentFrame = useMemo(() => {
    const channels = Array.from({ length: 40 }, () => new Int32Array(12));
    channels[0][0] = ch1Value;
    channels[1][0] = ch2Value;
    for (let s = 1; s < 12; s++) {
      channels[0][s] = Math.round(Math.sin((s / 12) * Math.PI * 2) * 0x400000);
      channels[1][s] = Math.round(Math.cos((s / 12) * Math.PI * 2) * 0x300000);
    }

    let ctrl: Uint8Array = new Uint8Array(32);
    let dst = bcastMac;
    let src = masterMac;
    if (frameType === 'MASTER_ANNOUNCE') {
      ctrl = makeMasterAnnounceBlock(masterMac, 40, 16, sampleRate, 1);
    } else if (frameType === 'CONTROL') {
      ctrl = makeSlaveHeartbeatBlock();
      dst = masterMac;
      src = slaveMac;
    }

    const base = buildReacFrame({
      dstMac: dst,
      srcMac: src,
      counter,
      frameType,
      controlBlock: ctrl,
      channels,
      nCh: 40,
    });

    if (!includeResidue) return base;
    const withRes = new Uint8Array(base.length + 2);
    withRes.set(base, 0);
    withRes[base.length] = 0xfa;
    withRes[base.length + 1] = 0xce;
    return withRes;
  }, [bcastMac, ch1Value, ch2Value, counter, frameType, includeResidue, masterMac, sampleRate, slaveMac]);

  const decoded = useMemo(() => parseReacFrame(currentFrame), [currentFrame]);
  const decodedAudio = useMemo(() => {
    if (!decoded.valid) return [];
    return decodeBraidedAudio(
      currentFrame.subarray(decoded.audioOffset, decoded.audioOffset + 40 * 36),
      40,
    );
  }, [currentFrame, decoded]);

  const handleDownloadPcap = () => {
    const pcapBytes = generateSyntheticReacPcap({
      sampleRate,
      durationMs: 100,
      activeChannels: [0, 1, 2, 3, 8, 9, 15, 39],
      includeFcsResidue: includeResidue,
    });
    const blob = new Blob([pcapBytes.buffer as ArrayBuffer], { type: 'application/vnd.tcpdump.pcap' });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = `reac_m5000c_${sampleRate}hz_40ch.pcap`;
    a.click();
    URL.revokeObjectURL(url);
  };

  const handleLoadSamplePcap = () => {
    const pcapBytes = generateSyntheticReacPcap({
      sampleRate,
      durationMs: 50,
      activeChannels: [0, 1, 4, 5, 16, 31],
      includeFcsResidue: includeResidue,
    });
    setPcapFileName(`synthetic_m5000c_${sampleRate}hz_50ms.pcap`);
    setPcapResult(parseReacPcap(pcapBytes));
  };

  const handleFileUpload = async (e: React.ChangeEvent<HTMLInputElement>) => {
    const file = e.target.files?.[0];
    if (!file) return;
    const arr = new Uint8Array(await file.arrayBuffer());
    setPcapFileName(file.name);
    setPcapResult(parseReacPcap(arr));
  };

  return (
    <div className="space-y-5">
      {/* Top Controls + .pcap Generator / Loader */}
      <section className="rounded-lg border border-slate-800 bg-[#11161e] p-5">
        <div className="flex flex-wrap items-center justify-between gap-4 border-b border-slate-800 pb-4">
          <div>
            <h2 className="text-sm font-semibold uppercase tracking-wider text-slate-100">
              Layer-2 EtherType 0x8819 Frame Builder & Dissector
            </h2>
            <p className="mt-0.5 text-xs text-slate-400">
              Inspect exact 1,492-byte frame offsets, control checksums, even/odd 24-bit braid, and test offline{' '}
              <code className="text-teal-300">.pcap</code> fixtures for{' '}
              <code className="text-teal-300">--pcap-replay</code>.
            </p>
          </div>
          <div className="flex flex-wrap items-center gap-2">
            <button
              type="button"
              onClick={handleLoadSamplePcap}
              className="inline-flex items-center gap-1.5 rounded-md border border-teal-500/40 bg-teal-500/15 px-3 py-1.5 text-xs font-medium text-teal-200 hover:bg-teal-500/25"
            >
              <Search className="h-3.5 w-3.5" />
              Inspect Sample {(sampleRate / 1000).toFixed(1)} kHz .pcap
            </button>
            <button
              type="button"
              onClick={handleDownloadPcap}
              className="inline-flex items-center gap-1.5 rounded-md bg-teal-600 px-3 py-1.5 text-xs font-medium text-white hover:bg-teal-500"
            >
              <Download className="h-3.5 w-3.5" />
              Download .pcap Fixture
            </button>
            <label className="inline-flex cursor-pointer items-center gap-1.5 rounded-md border border-slate-700 bg-[#0b0e13] px-3 py-1.5 text-xs font-medium text-slate-200 hover:border-slate-500">
              <Upload className="h-3.5 w-3.5" />
              Upload .pcap
              <input
                type="file"
                accept=".pcap,.cap"
                onChange={handleFileUpload}
                className="sr-only"
              />
            </label>
          </div>
        </div>

        <div className="mt-4 grid grid-cols-1 gap-4 md:grid-cols-4">
          <div>
            <label htmlFor="frame-type-select" className="mb-1 block text-xs text-slate-400">
              REAC Frame Type [16..17]
            </label>
            <select
              id="frame-type-select"
              value={frameType}
              onChange={(e) => setFrameType(e.target.value as ReacFrameTypeName)}
              className="w-full rounded border border-slate-700 bg-[#0b0e13] px-2.5 py-1.5 font-mono text-xs text-slate-100"
            >
              <option value="MASTER_ANNOUNCE">0xCF 0xEA — MASTER_ANNOUNCE</option>
              <option value="FILLER">0x00 0x00 — FILLER (Audio Only)</option>
              <option value="CONTROL">0xCD 0xEA — CONTROL (Slave 0x81 Ack)</option>
            </select>
          </div>

          <div>
            <label htmlFor="seq-counter-input" className="mb-1 block text-xs text-slate-400">
              Sequence Counter (u16 LE) [14..15]
            </label>
            <input
              id="seq-counter-input"
              type="number"
              min={0}
              max={65535}
              value={counter}
              onChange={(e) => setCounter(Math.max(0, Math.min(65535, Number(e.target.value) || 0)))}
              className="w-full rounded border border-slate-700 bg-[#0b0e13] px-2.5 py-1.5 font-mono text-xs text-slate-100"
            />
          </div>

          <div>
            <label htmlFor="ch1-sample-input" className="mb-1 block text-xs text-slate-400">
              Ch 1 Sample 0 (24-bit hex)
            </label>
            <input
              id="ch1-sample-input"
              type="text"
              value={`0x${(ch1Value & 0xffffff).toString(16).padStart(6, '0')}`}
              onChange={(e) => {
                const parsed = parseInt(e.target.value, 16);
                if (!Number.isNaN(parsed)) {
                  const s24 = parsed & 0xffffff;
                  setCh1Value(s24 & 0x800000 ? s24 - 0x1000000 : s24);
                }
              }}
              className="w-full rounded border border-slate-700 bg-[#0b0e13] px-2.5 py-1.5 font-mono text-xs text-slate-100"
            />
          </div>

          <div className="flex items-end pb-1">
            <label className="flex cursor-pointer items-center gap-2 text-xs text-slate-300">
              <input
                type="checkbox"
                checked={includeResidue}
                onChange={(e) => setIncludeResidue(e.target.checked)}
                className="h-4 w-4 rounded border-slate-600 bg-slate-900 text-teal-500"
              />
              Simulate 1494 B FCS Residue
            </label>
          </div>
        </div>
      </section>

      {/* Pcap Inspection Summary (if loaded) */}
      {pcapResult && (
        <section
          data-testid="pcap-inspection-summary"
          className="rounded-lg border border-teal-500/40 bg-[#11161e] p-5"
        >
          <div className="mb-3 flex flex-wrap items-center justify-between gap-2">
            <div className="flex items-center gap-2">
              {pcapResult.validFile ? (
                <CheckCircle2 className="h-4 w-4 text-emerald-400" />
              ) : (
                <XCircle className="h-4 w-4 text-rose-400" />
              )}
              <h3 className="text-sm font-semibold text-slate-100">
                .pcap Replay Verification: <span className="font-mono text-teal-300">{pcapFileName}</span>
              </h3>
            </div>
            <span className="font-mono text-xs text-slate-400">
              {pcapResult.durationMs} ms capture • {pcapResult.measuredPps} pps measured
            </span>
          </div>

          {pcapResult.validFile ? (
            <div className="space-y-3">
              <div className="grid grid-cols-2 gap-3 sm:grid-cols-6 font-mono text-xs">
                <div className="rounded border border-slate-800 bg-[#0b0e13] p-2.5">
                  <div className="text-slate-400">Valid REAC</div>
                  <div className="mt-0.5 text-sm font-semibold text-emerald-300">
                    {pcapResult.validReacPackets} / {pcapResult.totalPackets}
                  </div>
                </div>
                <div className="rounded border border-slate-800 bg-[#0b0e13] p-2.5">
                  <div className="text-slate-400">Detected Rate</div>
                  <div className="mt-0.5 text-sm font-semibold text-teal-300">
                    {pcapResult.detectedSampleRate ? `${pcapResult.detectedSampleRate} Hz` : 'Unknown'}
                  </div>
                </div>
                <div className="rounded border border-slate-800 bg-[#0b0e13] p-2.5">
                  <div className="text-slate-400">Channels</div>
                  <div className="mt-0.5 text-sm font-semibold text-slate-100">
                    {pcapResult.channelWidth} ch
                  </div>
                </div>
                <div className="rounded border border-slate-800 bg-[#0b0e13] p-2.5">
                  <div className="text-slate-400">Checksum Errors</div>
                  <div className="mt-0.5 text-sm font-semibold text-slate-100">
                    {pcapResult.checksumErrors}
                  </div>
                </div>
                <div className="rounded border border-slate-800 bg-[#0b0e13] p-2.5">
                  <div className="text-slate-400">Seq Drops</div>
                  <div className="mt-0.5 text-sm font-semibold text-slate-100">
                    {pcapResult.sequenceGaps}
                  </div>
                </div>
                <div className="rounded border border-slate-800 bg-[#0b0e13] p-2.5">
                  <div className="text-slate-400">Master MAC</div>
                  <div className="mt-0.5 text-xs font-semibold text-slate-200">
                    {pcapResult.masterMac ?? 'N/A'}
                  </div>
                </div>
              </div>

              <div>
                <div className="mb-1 text-xs font-medium text-slate-300">
                  Decoded 40-Channel Peak Levels (dBFS)
                </div>
                <div className="grid grid-cols-10 gap-1 font-mono text-[10px] sm:grid-cols-20">
                  {pcapResult.channelPeaksDbfs.map((db, ch) => (
                    <div
                      key={ch}
                      className={`rounded border px-1 py-1 text-center ${
                        db > -60
                          ? 'border-emerald-500/40 bg-emerald-500/10 text-emerald-300'
                          : 'border-slate-800 bg-[#0b0e13] text-slate-500'
                      }`}
                    >
                      <div>{ch + 1}</div>
                      <div>{db <= -90 ? '-∞' : db.toFixed(0)}</div>
                    </div>
                  ))}
                </div>
              </div>
            </div>
          ) : (
            <p className="text-xs text-rose-300">{pcapResult.error}</p>
          )}
        </section>
      )}

      {/* Frame Dissection & Live Hex View */}
      <div className="grid grid-cols-1 gap-5 lg:grid-cols-12">
        <section className="rounded-lg border border-slate-800 bg-[#11161e] p-5 lg:col-span-6">
          <div className="mb-3 flex items-center justify-between border-b border-slate-800 pb-2">
            <h3 className="flex items-center gap-2 text-sm font-semibold text-slate-100">
              <FileCode2 className="h-4 w-4 text-teal-400" />
              Parsed Frame Fields ({currentFrame.length} B on wire → {decoded.cleanLength} B clean)
            </h3>
            <span
              className={`font-mono text-xs ${
                decoded.valid && decoded.checksumOk ? 'text-emerald-400' : 'text-rose-400'
              }`}
            >
              {decoded.valid && decoded.checksumOk ? 'VALID 0x8819 + CKSUM OK' : decoded.error}
            </span>
          </div>

          <div className="overflow-x-auto">
            <table className="w-full text-left font-mono text-xs">
              <thead className="border-b border-slate-800 text-slate-400">
                <tr>
                  <th className="py-1.5 pr-3">Offset</th>
                  <th className="py-1.5 pr-3">Field</th>
                  <th className="py-1.5">Decoded Value</th>
                </tr>
              </thead>
              <tbody className="divide-y divide-slate-800/70 text-slate-200">
                <tr>
                  <td className="py-1.5 pr-3 text-slate-400">00..05</td>
                  <td className="py-1.5 pr-3 text-teal-300">dst_mac</td>
                  <td className="py-1.5">{decoded.dstMac}</td>
                </tr>
                <tr>
                  <td className="py-1.5 pr-3 text-slate-400">06..11</td>
                  <td className="py-1.5 pr-3 text-teal-300">src_mac</td>
                  <td className="py-1.5">{decoded.srcMac}</td>
                </tr>
                <tr>
                  <td className="py-1.5 pr-3 text-slate-400">12..13</td>
                  <td className="py-1.5 pr-3 text-teal-300">ethertype</td>
                  <td className="py-1.5">0x8819 (Roland REAC Layer-2)</td>
                </tr>
                <tr>
                  <td className="py-1.5 pr-3 text-slate-400">14..15</td>
                  <td className="py-1.5 pr-3 text-amber-300">counter (u16 LE)</td>
                  <td className="py-1.5">
                    {decoded.counter} (0x{decoded.counter.toString(16).padStart(4, '0')})
                  </td>
                </tr>
                <tr>
                  <td className="py-1.5 pr-3 text-slate-400">16..17</td>
                  <td className="py-1.5 pr-3 text-amber-300">frame_type</td>
                  <td className="py-1.5">
                    0x{decoded.typeWord.toString(16).padStart(4, '0')} ({decoded.frameType})
                  </td>
                </tr>
                <tr>
                  <td className="py-1.5 pr-3 text-slate-400">18..49</td>
                  <td className="py-1.5 pr-3 text-sky-300">control_block[32]</td>
                  <td className="py-1.5">
                    {decoded.masterAnnounce
                      ? `paceCode=0x${toHexByte(decoded.masterAnnounce.paceCode)} (${
                          decoded.masterAnnounce.detectedSampleRate
                        } Hz), slots=${decoded.masterAnnounce.totalSlots}, boxes=${
                          decoded.masterAnnounce.boxCount
                        }`
                      : decoded.frameType === 'FILLER'
                        ? 'Checksum-exempt FILLER zero block'
                        : `class=0x${toHexByte(decoded.controlBlock[0])}, subtype=0x${toHexByte(
                            decoded.controlBlock[4],
                          )} (sum mod 256 == 0)`}
                  </td>
                </tr>
                <tr>
                  <td className="py-1.5 pr-3 text-slate-400">50..1489</td>
                  <td className="py-1.5 pr-3 text-emerald-300">audio_braid</td>
                  <td className="py-1.5">
                    40 ch × 12 smp × 3 B (Ch1[0]={decodedAudio[0]?.[0] ?? 0}, Ch2[0]=
                    {decodedAudio[1]?.[0] ?? 0})
                  </td>
                </tr>
                <tr>
                  <td className="py-1.5 pr-3 text-slate-400">1490..1491</td>
                  <td className="py-1.5 pr-3 text-rose-300">end_marker</td>
                  <td className="py-1.5">
                    0xC2 0xEA {decoded.hadFcsResidue ? '(+ 2B FCS residue stripped)' : ''}
                  </td>
                </tr>
              </tbody>
            </table>
          </div>
        </section>

        <section className="rounded-lg border border-slate-800 bg-[#11161e] p-5 lg:col-span-6">
          <h3 className="mb-3 border-b border-slate-800 pb-2 text-sm font-semibold text-slate-100">
            Raw Ethernet II Frame Hex Dump (Header [0..49] + Audio Braid [50..97] + Tail)
          </h3>

          <div className="space-y-3 font-mono text-xs">
            <div className="rounded border border-slate-800 bg-[#080b0f] p-3">
              <div className="mb-1.5 text-[11px] text-slate-400">
                Header Bytes 0x0000 – 0x0031 (MAC + 0x8819 + Counter + Type + Control[32])
              </div>
              <div className="grid grid-cols-8 gap-x-2 gap-y-1 sm:grid-cols-16">
                {Array.from(currentFrame.subarray(0, 50)).map((b, i) => {
                  let cls = 'text-slate-300';
                  if (i < 12) cls = 'text-teal-300';
                  else if (i < 14) cls = 'text-emerald-300 font-semibold';
                  else if (i < 18) cls = 'text-amber-300 font-semibold';
                  else cls = 'text-sky-300';
                  return (
                    <span key={i} title={`Offset ${i}`} className={cls}>
                      {toHexByte(b)}
                    </span>
                  );
                })}
              </div>
            </div>

            <div className="rounded border border-slate-800 bg-[#080b0f] p-3">
              <div className="mb-1.5 text-[11px] text-slate-400">
                Audio Braid Bytes 0x0032 – 0x0061 (Sample 0: First 8 Channel Pairs = 48 B)
              </div>
              <div className="grid grid-cols-8 gap-x-2 gap-y-1 sm:grid-cols-16">
                {Array.from(currentFrame.subarray(50, 98)).map((b, i) => (
                  <span
                    key={i}
                    title={`Audio offset ${50 + i}`}
                    className={i < 6 ? 'font-semibold text-emerald-300' : 'text-slate-400'}
                  >
                    {toHexByte(b)}
                  </span>
                ))}
              </div>
            </div>

            <div className="rounded border border-slate-800 bg-[#080b0f] p-3">
              <div className="mb-1.5 text-[11px] text-slate-400">
                Trailer Bytes ({currentFrame.length - 16} – {currentFrame.length - 1})
              </div>
              <div className="flex flex-wrap gap-2">
                {Array.from(currentFrame.subarray(currentFrame.length - 16)).map((b, idx) => {
                  const absOff = currentFrame.length - 16 + idx;
                  const isMarker = absOff === 1490 || absOff === 1491;
                  const isResidue = absOff >= 1492;
                  return (
                    <span
                      key={absOff}
                      className={
                        isMarker
                          ? 'font-semibold text-rose-400'
                          : isResidue
                            ? 'text-amber-400'
                            : 'text-slate-400'
                      }
                    >
                      {toHexByte(b)}
                    </span>
                  );
                })}
              </div>
            </div>
          </div>
        </section>
      </div>
    </div>
  );
};
