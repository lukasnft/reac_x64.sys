import React from 'react';
import { ArrowRight, Check, Copy, Cpu, HardDrive, Layers, ShieldCheck, Terminal } from 'lucide-react';

const DRIVER_MODULES = [
  {
    layer: 'DAW Host',
    artifact: 'Reaper / Cubase / Studio One (x64)',
    detail: 'Loads REAC_ASIO.dll via HKLM\\SOFTWARE\\ASIO\\Roland REAC ASIO CLSID; invokes IASIO COM vtable.',
  },
  {
    layer: 'Steinberg COM DLL',
    artifact: 'native/src/asio_driver.cpp + iasio.h',
    detail: '40 In / 40 Out (ASIOSTInt32LSB & Int24LSB), 64..1024 buffers, bufferSwitchTimeInfo locked to Master clock.',
  },
  {
    layer: 'Lock-Free SPSC Rings',
    artifact: 'native/include/reac_asio/spsc_ring_buffer.hpp',
    detail: 'Cache-line aligned (alignas(64)) wait-free RX & TX queues of 12-sample x 40-ch ReacAudioBlock frames.',
  },
  {
    layer: 'MMCSS Pro Audio Engine',
    artifact: 'native/src/reac_network_engine.cpp',
    detail: 'AvSetMmThreadCharacteristicsW("Pro Audio"), detects 44.1/48/96 kHz, transmits Slave return & 1Hz 0x81 heartbeat.',
  },
  {
    layer: 'Npcap Layer-2 ABI',
    artifact: 'native/src/wpcap_loader.cpp',
    detail: 'Dynamically loads System32\\Npcap\\wpcap.dll, sets immediate_mode=1, mintocopy=1, BPF "ether proto 0x8819".',
  },
  {
    layer: 'Control Panel GUI',
    artifact: 'native/src/control_panel_main.cpp',
    detail: 'REACControlPanel.exe reads Local\\RolandREAC_ASIO_Telemetry_v1 shared memory & saves HKCU + config.json.',
  },
];

export const DriverArchitectureView: React.FC = () => {
  const [copiedKey, setCopiedKey] = React.useState<string | null>(null);

  const copyCommand = (key: string, text: string) => {
    navigator.clipboard?.writeText(text);
    setCopiedKey(key);
    setTimeout(() => setCopiedKey(null), 1800);
  };

  const cmakeCmd = `cmake -S . -B build -G "Visual Studio 17 2022" -A x64\ncmake --build build --config Release\nctest --test-dir build -C Release --output-on-failure`;
  const regCmd = `regsvr32 dist-win64\\REAC_ASIO.dll\nreac_pcap_probe.exe --pcap-replay reac_m5000c_96000hz_40ch.pcap --seconds 5`;

  return (
    <div className="space-y-5">
      <section className="rounded-lg border border-slate-800 bg-[#11161e] p-5">
        <div className="mb-4 flex flex-wrap items-center justify-between gap-2 border-b border-slate-800 pb-3">
          <div className="flex items-center gap-2">
            <ShieldCheck className="h-4 w-4 text-emerald-400" />
            <h2 className="text-sm font-semibold uppercase tracking-wider text-slate-100">
              100% User-Space Windows 10/11 ASIO Architecture (No Kernel .sys / No EV Code Signing)
            </h2>
          </div>
          <span className="font-mono text-xs text-teal-300">C++20 • MSVC x64 • Npcap</span>
        </div>

        <div className="grid grid-cols-1 gap-3 md:grid-cols-2 lg:grid-cols-3">
          {DRIVER_MODULES.map((m, idx) => (
            <div
              key={m.layer}
              className="relative rounded-md border border-slate-800 bg-[#0b0e13] p-4"
            >
              <div className="mb-1 flex items-center justify-between">
                <span className="font-mono text-xs font-semibold text-teal-400">
                  0{idx + 1}. {m.layer}
                </span>
                {idx % 3 !== 2 && idx < DRIVER_MODULES.length - 1 && (
                  <ArrowRight className="hidden h-3.5 w-3.5 text-slate-600 lg:block" />
                )}
              </div>
              <div className="font-mono text-xs text-slate-200">{m.artifact}</div>
              <p className="mt-1.5 text-xs leading-relaxed text-slate-400">{m.detail}</p>
            </div>
          ))}
        </div>
      </section>

      <div className="grid grid-cols-1 gap-5 lg:grid-cols-2">
        <section className="rounded-lg border border-slate-800 bg-[#11161e] p-5">
          <div className="mb-3 flex items-center justify-between">
            <h3 className="flex items-center gap-2 text-sm font-semibold text-slate-100">
              <Terminal className="h-4 w-4 text-teal-400" />
              Build & Unit-Test (Visual Studio 2022 x64)
            </h3>
            <button
              type="button"
              onClick={() => copyCommand('cmake', cmakeCmd)}
              className="inline-flex items-center gap-1 rounded border border-slate-700 bg-[#0b0e13] px-2.5 py-1 text-xs text-slate-300 hover:border-slate-500"
            >
              {copiedKey === 'cmake' ? <Check className="h-3.5 w-3.5 text-emerald-400" /> : <Copy className="h-3.5 w-3.5" />}
              {copiedKey === 'cmake' ? 'Copied' : 'Copy'}
            </button>
          </div>
          <pre className="overflow-x-auto rounded border border-slate-800 bg-[#080b0f] p-3 font-mono text-xs leading-relaxed text-slate-200">
            {cmakeCmd}
          </pre>
          <p className="mt-2.5 text-xs text-slate-400">
            Or run <code className="text-teal-300">scripts\build.bat</code> to build{' '}
            <code className="text-slate-200">REAC_ASIO.dll</code>,{' '}
            <code className="text-slate-200">REACControlPanel.exe</code>, and{' '}
            <code className="text-slate-200">reac_pcap_probe.exe</code> into{' '}
            <code className="text-slate-200">dist-win64\</code>.
          </p>
        </section>

        <section className="rounded-lg border border-slate-800 bg-[#11161e] p-5">
          <div className="mb-3 flex items-center justify-between">
            <h3 className="flex items-center gap-2 text-sm font-semibold text-slate-100">
              <HardDrive className="h-4 w-4 text-teal-400" />
              COM Registration & Offline --pcap-replay Verification
            </h3>
            <button
              type="button"
              onClick={() => copyCommand('reg', regCmd)}
              className="inline-flex items-center gap-1 rounded border border-slate-700 bg-[#0b0e13] px-2.5 py-1 text-xs text-slate-300 hover:border-slate-500"
            >
              {copiedKey === 'reg' ? <Check className="h-3.5 w-3.5 text-emerald-400" /> : <Copy className="h-3.5 w-3.5" />}
              {copiedKey === 'reg' ? 'Copied' : 'Copy'}
            </button>
          </div>
          <pre className="overflow-x-auto rounded border border-slate-800 bg-[#080b0f] p-3 font-mono text-xs leading-relaxed text-slate-200">
            {regCmd}
          </pre>
          <div className="mt-2.5 flex flex-wrap gap-4 text-xs text-slate-400">
            <span className="inline-flex items-center gap-1.5">
              <Layers className="h-3.5 w-3.5 text-teal-400" /> Spec: <code className="text-slate-200">docs/REAC_PROTOCOL.md</code>
            </span>
            <span className="inline-flex items-center gap-1.5">
              <Cpu className="h-3.5 w-3.5 text-teal-400" /> Scripts: <code className="text-slate-200">scripts/install.bat</code>
            </span>
          </div>
        </section>
      </div>
    </div>
  );
};
