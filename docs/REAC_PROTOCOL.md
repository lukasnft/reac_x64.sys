# Roland Ethernet Audio Communication (REAC) — Layer-2 Wire Protocol Specification

**Target Hardware:** Roland M-5000C (OHRCA REAC Master), S-1608 / S-0816 / S-4000S Digital Snakes  
**Transport:** IEEE 802.3 Ethernet II (Raw Layer-2, Non-IP)  
**EtherType:** `0x8819` (`bpf: ether proto 0x8819`)  
**Sources Verified:** `freereac/reac-protocol` (`wire-format.md`, `spec/reac.ksy`, `spec/protocol-facts.yaml`), `freereac/libreac` (`reac.h`, `reac_braid.h`), `norihiro/obs-h8819-source`, `norihiro/reaccapture`, `per-gron/reacdriver`.

---

## 1. Physical & Data-Link Layer

- **Link Standard:** `100BASE-TX` Full-Duplex Fast Ethernet (or Gigabit Ethernet switch ports running `100BASE-TX` / `1000BASE-T` unmanaged).
- **No IP / UDP / TCP Headers:** REAC operates directly over Ethernet II frames using custom EtherType **`0x8819`** (big-endian `0x88, 0x19` at frame bytes `12..13`).
- **Roland OUI:** `00:40:ab` (e.g., M-5000C, M-200i, S-1608, S-0816). Software slaves/splits use either the host NIC's MAC or a locally administered MAC.
- **802.1Q VLAN Tagging:** Multi-port REAC trunks on managed switches may prepend a 4-byte `0x8100` VLAN tag before EtherType `0x8819`. User-space capture parsers should inspect bytes `12..13` for `0x8100` and advance the L2 header offset by 4 bytes when present.
- **Capture Residue (1494-byte frames):** Certain USB Ethernet adapters and switch mirror rigs append **2 trailing bytes** after the `0xC2 0xEA` end marker (the low 16 bits of the frame's Ethernet FCS). Ingest paths must validate `52 + n_ch * 36` up to the `0xC2 0xEA` end marker and strip any trailing 2-byte FCS residue; transmitters must **never** emit those 2 extra bytes.

---

## 2. Frame Geometry Law (`52 + n * 36`)

Every REAC frame in both directions obeys the exact length equation:

```text
FrameLength(n_channels) = 52 + (n_channels * 36)   [bytes]
```

Where:
- **52 bytes overhead** = `14` (Ethernet II header) + `2` (sequence counter) + `2` (frame type) + `32` (control block) + `2` (end marker).
- **36 bytes per channel** = `12` time samples per frame × `3` bytes per sample (24-bit linear PCM).

| Direction / Device | Channel Width (`n`) | Audio Payload (`n * 36`) | Total Ethernet Frame (excl. FCS) | Destination MAC |
|---|---:|---:|---:|---|
| **M-5000C Master → Fabric (Downstream)** | 40 ch | 1,440 B | **1,492 B** | `ff:ff:ff:ff:ff:ff` (Broadcast) |
| **REAC ASIO Slave → M-5000C (Upstream, full)** | 40 ch | 1,440 B | **1,492 B** | Master MAC (Unicast) |
| **S-4000S (32-in) → Master** | 32 ch | 1,152 B | **1,204 B** | Master MAC (Unicast) |
| **S-1608 (16-in) → Master** | 16 ch | 576 B | **628 B** | Master MAC (Unicast) |
| **S-0808 / S-0816 (8-in) → Master** | 8 ch | 288 B | **340 B** | Master MAC (Unicast) |

> **Important:** The downstream master broadcast is **rate-invariant** and **always 1,492 bytes (40 channels)** at 44.1 kHz, 48 kHz, and 96 kHz. REAC scales sample rate by changing the **packet rate**, not the packet size.

---

## 3. Ethernet & REAC Header Layout (`Bytes 0..49`)

```text
 0                   1                   2                   3
 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|                   Destination MAC [0..5]                      |
+                               +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|                               |         Source MAC [6..11]    |
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|                      Source MAC (cont.)                       |
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|    EtherType = 0x8819 [12..13]|  Seq Counter (u16 LE) [14..15]|
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|     Frame Type Word [16..17]  |                               |
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+                               +
|                                                               |
~                  Control Block data[0..31] [18..49]           ~
|                                               +-+-+-+-+-+-+-+-+
|                                               | Cksum [49]    |
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|                                                               |
~         Braided 24-bit PCM Audio (12 * n_ch * 3 B) [50..]     ~
|                                                               |
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
|    End Marker = 0xC2 0xEA     |
+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
```

### Field Reference

| Byte Offset | Size | Field | Endianness | Description |
|---:|---:|---|---|---|
| `0..5` | 6 | `dst_mac` | Network | `ff:ff:ff:ff:ff:ff` for Master downstream; Master's MAC for Slave upstream |
| `6..11` | 6 | `src_mac` | Network | Transmitter MAC address (Roland OUI `00:40:ab` for hardware) |
| `12..13` | 2 | `ethertype` | Big-Endian | Constant **`0x88 0x19`** |
| `14..15` | 2 | `counter` | **Little-Endian** | `u16` monotonic sequence counter (`b[14] | (b[15] << 8)`), `+1` per frame, wraps at `65536`. Loss = `(rx_counter - prev_counter - 1) & 0xFFFF`. |
| `16..17` | 2 | `type` | Raw byte pair | Frame Type Registry (see §4) |
| `18..49` | 32 | `data[0..31]` | Mixed | Control / Announce block; `data[31]` (frame offset `49`) is the 8-bit modular checksum |
| `50..(50+n*36-1)` | `n*36` | `audio` | Even/Odd Braid | `12` time samples × `n` channels × `3` bytes (see §6) |
| `50+n*36` | 2 | `end_marker` | Constant | Constant **`0xC2 0xEA`** |

---

## 4. Frame Type Registry (`frame[16..17]`)

| Bytes `[16..17]` | Name | Direction | Checksum | Purpose |
|---|---|---|---|---|
| `0x00 0x00` | `FILLER` | Both | Exempt | Normal audio frame when no control/announce message is scheduled |
| `0xCD 0xEA` | `CONTROL` | Both | Required | Session management, slot maps, head-amp DT1 records, keep-alive heartbeats |
| `0xCF 0xEA` | `MASTER_ANNOUNCE` | Master → Fabric | Required | ~1 Hz broadcast carrying Master MAC, fabric width, upstream width, **paceCode (sample rate)**, and enrolled box count |
| `0xCE 0xEA` | `SPLIT_ANNOUNCE` | Split → Master | Required | Passive-split registration and ~1 Hz keep-alive |
| `0xC2 0xEA` | `ENDING` | Split/Teardown | Required | Stream teardown (distinct from the `0xC2 0xEA` end marker at the tail of every frame) |

> **Note:** Audio rides in **every** frame type, including `FILLER`, `CONTROL`, and `MASTER_ANNOUNCE`.

---

## 5. Control Block Checksums & Packet Formats

### 5.1 Dual Checksum Rules
1. **Outer Control Block Checksum (`data[0..31]` / `frame[18..49]`):**
   - Applies to all non-`FILLER` frames (`type != 0x0000`).
   - **Verify:** `(sum_{i=0}^{31} data[i]) mod 256 == 0`
   - **Compute:** `data[31] = (256 - (sum_{i=0}^{30} data[i]) mod 256) & 0xFF`
2. **Inner Roland DT1 Record Checksum (`class == 0x04`):**
   - Standard Roland 7-bit Data Set 1 rule over `TAG .. CKSUM`: `(sum) mod 128 == 0` (`0x80` on short records).
   - Must be stamped **before** computing the outer `data[31]` block checksum.

### 5.2 `MASTER_ANNOUNCE` (`0xCF 0xEA`) Layout (`data[0..31]`)

| `data` Offset | Size | Field | Value / Description |
|---:|---:|---|---|
| `0..1` | 2 | `op` | `0xFF 0xFF` (`control_op::announce`) |
| `2..3` | 2 | `len` | `0x01 0x00` |
| `4..8` | 5 | `header` | `0x01 0x03 0x0D 0x01 0x04` (`data[6] == 0x0D` primary announce; `0x0A` split response) |
| `9..14` | 6 | `master_mac` | Master's MAC address (matches `src_mac`) |
| `15` | 1 | `total_slots` | `0x28` (40) on consoles (M-5000C / M-200i); box width (`0x10`/`0x20`) if stagebox is Master |
| `16` | 1 | `upstream_width` | Active upstream return width: `0x08`, `0x10`, `0x20`, or `0x28` |
| `17` | 1 | `pace_code` | **Sample rate class:** `0x00` = **48 kHz**, `0x01` = **96 kHz**, `0x02` = **44.1 kHz** |
| `18..19` | 2 | `box_count` | `u16` big-endian enrolled slave count (`0x0000` idle, `0x0001+` when enrolled) |
| `20..30` | 11 | `pad` | `0x00` |
| `31` | 1 | `checksum` | 8-bit modular checksum (`sum(data[0..31]) & 0xFF == 0`) |

### 5.3 `CONTROL` (`0xCD 0xEA`) Header (`data[0..4]`)

| `data` Offset | Field | Description |
|---:|---|---|
| `0` | `class` | `0x01` = session/enrolment/heartbeat, `0x04` = Roland DT1 parameter record |
| `1` | `fragment` | Bit 0 = FIRST, Bit 1 = LAST (`0x03` = complete single-frame record, `0x01` = start, `0x00` = cont, `0x02` = end) |
| `2..3` | `rec_len` | `u16` **big-endian** byte length counted from `data[4]` inclusive |
| `4` | `subtype` | Operation subtype; **bit 7 set (`0x80` mask)** indicates a Slave/Box reply (`0x81` = link-check ack, `0x82`/`0x84` = state-4 commit report) |

### 5.4 Slave Enrollment & Keep-Alive State Machine
1. **Discovery (`IDLE` → `MASTER_FOUND`):** Listen for `MASTER_ANNOUNCE` (`0xCF 0xEA`, `data[6] == 0x0D`) or Master `CONTROL` frames (`0xCD 0xEA`); latch `master_mac`, `total_slots`, and `pace_code` (sample rate).
2. **Cold-Connect & Commit Report (`JOINING`):** Unicast `CONTROL` (`0xCD 0xEA`) `0x04 0x03` join records (tags `0x0100`, `0x0302`) and `0x01 0x03 0x00 0x10 0x82` (or `0x84`) commit report with 12-cell I/O inventory (`0x02` input, `0x01` output, `0x03` absent; e.g., 40-ch ASIO slave declares `8 × 0x02` + `2 × 0x01` or full `0x02` fabric).
3. **Established Streaming (`STREAMING`):**
   - Continuously emit `FILLER` (`0x00 0x00`) unicast frames to `master_mac` locked 1:1 to each incoming Master frame clock tick (or paced at `rate / 12` fps).
   - Emit ~1 Hz `CONTROL` (`0xCD 0xEA`) link-check heartbeat (`0x01 0x03 0x00 0x01 0x81`) to re-arm the Master's **600-frame link-check budget** (`150 ms` @ 48 kHz, `75 ms` @ 96 kHz).
   - **Fallback / Passive Split Mode:** Even without active Master enrollment (e.g., passive tap or `--pcap-replay`), all 40 downstream channels are decoded continuously from every valid `0x8819` frame.

---

## 6. Sample Rates, Packet Cadence & Bandwidth

Every REAC frame carries **12 samples per channel** regardless of sample rate:

| Sample Rate | `pace_code` | Packet Rate (`rate / 12`) | Inter-Frame Period | Downstream Wire Bitrate (`(1492+24)*8*pps`) | Raw Audio Bitrate (`40*24*rate`) | Link-Check Budget (600 frames) |
|---:|---|---:|---:|---:|---:|---:|
| **44.1 kHz** | `0x02` | **3,675 pps** | **272.11 µs** | 44.57 Mbps | 42.34 Mbps | 163.27 ms |
| **48.0 kHz** | `0x00` | **4,000 pps** | **250.00 µs** | 48.51 Mbps | 46.08 Mbps | 150.00 ms |
| **96.0 kHz** | `0x01` | **8,000 pps** | **125.00 µs** | **97.02 Mbps** | 92.16 Mbps | 75.00 ms |

> **96 kHz Critical Constraint:** At 96 kHz, downstream traffic consumes **97.02 Mbps** on `100BASE-TX`. A dedicated Gigabit NIC (or dedicated port on the M-5000C REAC A/B/Split port) with **Npcap immediate mode (`pcap_set_immediate_mode = 1`)** and **`pcap_setmintocopy(1)`** is essential to avoid packet loss or jitter buffer underruns.

---

## 7. 24-Bit Audio Sample Packing — The Even/Odd Channel-Pair Braid

REAC uses a single universal audio layout in **both directions** across all console generations (M-200i, M-300, M-400, M-480, M-5000C) and stageboxes (S-0808, S-0816, S-1608, S-4000S).

Audio starts at `frame[50]` (`REAC_AUDIO_OFFSET = 50`). For `n_ch` channels (`40` for Master downstream) and `12` time samples (`s = 0..11`), each adjacent channel pair `(2k, 2k+1)` occupies a **6-byte group** at byte offset `g` relative to `frame[50]`:

```text
g = (s * n_ch + (ch & ~1)) * 3
```

Within that 6-byte group `[g+0, g+1, g+2, g+3, g+4, g+5]`, a 24-bit signed little-endian sample `(lo, mid, hi)` (where `lo` = bits `[7:0]`, `mid` = bits `[15:8]`, `hi` = bits `[23:16]`) is mapped as:

```text
Even channel (ch % 2 == 0):
  lo  = audio[g + 3]
  mid = audio[g + 0]
  hi  = audio[g + 1]

Odd channel (ch % 2 == 1):
  lo  = audio[g + 4]
  mid = audio[g + 5]
  hi  = audio[g + 2]
```

Equivalently, each channel pair `(even, odd)` is packed big-endian `s24` and then **16-bit-word byte-swapped**!

### Conversion to ASIO Sample Formats
- **`ASIOSTInt24LSB` (3-byte packed little-endian):** Write `(lo, mid, hi)` directly in memory order.
- **`ASIOSTInt32LSB` (32-bit signed left-justified / 24-bit in upper bits, standard Steinberg DAW format):**
  ```cpp
  int32_t s24 = static_cast<int32_t>((uint32_t(lo) << 8) | (uint32_t(mid) << 16) | (uint32_t(hi) << 24));
  // s24 is now 24-bit signed audio left-aligned in 32 bits (bits 31..8, bits 7..0 = 0),
  // matching Steinberg ASIOSTInt32LSB full-scale +/- 0x7FFFFF00!
  ```
  (Note: `ASIOSTInt32LSB` expects 24-bit samples **left-shifted by 8 bits** when 24-bit data is delivered in a 32-bit container — wait: let's double-check ASIO SDK convention! In Steinberg ASIO, `ASIOSTInt32LSB` is full-range 32-bit signed integer `[-2^31, 2^31 - 1]`, so 24-bit hardware converters place the 24 bits in the **most significant 24 bits** `(s24 << 8)`, with LSB byte `0x00`! That ensures 0 dBFS in REAC equals 0 dBFS in Reaper/Cubase/Studio One rather than -48 dBFS!)

---

## 8. End Marker (`0xC2 0xEA`)

Immediately following the `n_ch * 36` audio bytes, at offset `50 + n_ch * 36` (`1490` for 40 channels), every valid REAC frame ends with the 2-byte sentinel:

```text
frame[50 + n_ch * 36 + 0] == 0xC2
frame[50 + n_ch * 36 + 1] == 0xEA
```

A receiver validates:
1. `caplen >= 52 + 2 * 36` (at least 2 channels) and `(clean_len - 52) % 36 == 0` (after stripping optional 2-byte FCS capture residue if `(caplen - 54) % 36 == 0`).
2. `ethertype == 0x8819` (handling optional 802.1Q VLAN tag).
3. `frame[50 + n_ch * 36] == 0xC2 && frame[50 + n_ch * 36 + 1] == 0xEA`.
4. If `type != 0x0000`, `(sum(frame[18..49]) & 0xFF) == 0`.
