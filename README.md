# Roland REAC ASIO — User-Space Windows 10/11 ASIO Driver (`REAC_ASIO.dll`)

A pure user-space, 64-bit Steinberg **ASIO 2.3 COM driver** (`REAC_ASIO.dll`) and companion configuration utility (`REACControlPanel.exe`) for **Roland Ethernet Audio Communication (REAC)** over raw Layer-2 Ethernet (`EtherType 0x8819`), built on **Npcap** (`wpcap.dll`).

Designed for **Roland M-5000C** (REAC Master) consoles and **S-1608 / S-0816 / S-4000S** digital snakes with **40-channel bidirectional 24-bit PCM** at **44.1 kHz, 48 kHz, and 96 kHz**—without requiring kernel-mode `.sys` EV code signing or Microsoft attestation.

---

## Architecture Overview

- **Layer-2 Wire Protocol Specification:** [`docs/REAC_PROTOCOL.md`](docs/REAC_PROTOCOL.md)
- **Npcap Engine (`native/src/reac_network_engine.cpp`):**
  - Dynamically loads `%SystemRoot%\System32\Npcap\wpcap.dll` (or WinPcap-compatible `wpcap.dll`) at runtime.
  - Configures `pcap_set_immediate_mode(handle, 1)` + `pcap_setmintocopy(handle, 1)` + compiled BPF filter `ether proto 0x8819`.
  - Runs on an **MMCSS `Pro Audio`** (`AVRT_PRIORITY_CRITICAL`) thread, decoding 1,492-byte Master frames (`40 ch × 12 samples × 24-bit even/odd braid`) into a cache-line-aligned **lock-free SPSC ring buffer**.
  - Locks Slave return frames (`FILLER` `0x0000` + ~1 Hz `CONTROL` `0x01 0x03 0x00 0x01 0x81` link-check heartbeat) 1:1 to the M-5000C Master clock, eliminating sample-rate drift and SRC.
- **COM ASIO Driver (`native/src/asio_driver.cpp`, `native/src/dll_main.cpp`):**
  - Implements clean-room binary-compatible `IASIO` (`ASIOSTInt32LSB` and `ASIOSTInt24LSB`, buffer sizes `64..1024`, 40 inputs `REAC In 1–40`, 40 outputs `REAC Out 1–40`).
  - Registers via `regsvr32` under `HKCR\CLSID\{4A8B9C10-5E2D-4C7A-9F11-88190000A510}` and `HKLM\SOFTWARE\ASIO\Roland REAC ASIO`.
- **Control Panel (`native/src/control_panel_main.cpp`):**
  - Native Win32 dark-mode UI launched from DAW "ASIO Control Panel", displaying NIC selection, M-5000C clock rate, Slave FSM state, `--pcap-replay` file picker, and live 40-ch RX/TX signal + clip LED meters over Windows Named Shared Memory (`Local\RolandREAC_ASIO_Telemetry_v1`).
  - Persists settings to `HKCU\Software\RolandREAC_ASIO` and `%APPDATA%\RolandREAC_ASIO\config.json`.

---

## Building on Windows 10/11 (Visual Studio 2022 x64)

### Prerequisites
1. **Visual Studio 2022** (**Desktop development with C++** workload, including **C++ CMake tools for Windows** — or standalone [CMake](https://cmake.org) on `PATH`).
2. **Npcap** runtime installed on the target audio PC ([npcap.com](https://npcap.com)) — WinPcap API-compatible mode optional (we dynamically resolve `System32\Npcap\wpcap.dll` directly).

### Build & Unit Test
`scripts\build.bat` automatically locates Visual Studio 2022's bundled `cmake.exe`:
```bat
scripts\build.bat
```
Or run manually from **x64 Native Tools Command Prompt for VS 2022** (or **Developer Command Prompt for VS 2022**, where `cmake` is on `PATH`):
```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

### Install / Register ASIO Driver
Run as Administrator (or double-click `scripts\install.bat`, which auto-elevates):
```bat
scripts\install.bat
```
To unregister:
```bat
scripts\uninstall.bat
```

### Offline Testing Without M-5000C (`--pcap-replay`)
1. Generate a synthetic 40-channel `.pcap` fixture from the **REAC ASIO Studio** web workbench (or capture one with Wireshark filter `ether proto 0x8819`).
2. Test with the CLI probe:
   ```bat
   dist-win64\reac_pcap_probe.exe --pcap-replay sample_96k_40ch.pcap --seconds 5
   ```
3. Or open `REACControlPanel.exe`, check **Offline `--pcap-replay`**, select the `.pcap` file, click **Save & Apply**, and select **Roland REAC ASIO** inside Reaper / Cubase / Studio One.

---

## Web Companion Workbench (Port 3000)

This repository also includes an interactive TypeScript/React **REAC ASIO Studio** web workbench featuring:
- Interactive Control Panel & latency/bandwidth calculator (`44.1 / 48 / 96 kHz`, `64..1024` buffer sizes)
- 40-Channel RX/TX Meter Bridge with deterministic signal & clip simulation
- Live 1,492-byte Layer-2 `0x8819` Frame Hex Dissector & Checksum Verifier
- Real binary `.pcap` Generator (downloadable for `reac_pcap_probe` / DAW testing) and `.pcap` Capture Inspector
