#include "reac_asio/reac_network_engine.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <new>
#include <vector>

#ifdef _WIN32
#include <avrt.h>
#include <mmsystem.h>
#endif

namespace reac {

namespace {

int64_t GetMonotonicNs() noexcept {
#ifdef _WIN32
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    const int64_t sec = now.QuadPart / freq.QuadPart;
    const int64_t rem = now.QuadPart % freq.QuadPart;
    return sec * 1000000000LL + (rem * 1000000000LL) / freq.QuadPart;
#else
    using namespace std::chrono;
    return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
#endif
}

bool ContainsAsciiICase(const std::string& haystack, const char* needle) noexcept {
    if (!needle || !*needle) return false;
    const size_t nlen = std::strlen(needle);
    if (nlen > haystack.size()) return false;
    for (size_t i = 0; i <= haystack.size() - nlen; ++i) {
        bool match = true;
        for (size_t j = 0; j < nlen; ++j) {
            char a = haystack[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
            if (a != b) { match = false; break; }
        }
        if (match) return true;
    }
    return false;
}

bool IsLikelyVirtualAdapter(const NetworkAdapterInfo& a) noexcept {
    const char* patterns[] = {
        "vethernet", "hyper-v", "vmware", "virtualbox",
        "tap-windows", "wintun", "wireguard", "bluetooth",
        "npcap loopback", "wan miniport", "teredo", "isatap"
    };
    for (const char* p : patterns) {
        if (ContainsAsciiICase(a.friendly_name, p) || ContainsAsciiICase(a.description, p)) {
            return true;
        }
    }
    return false;
}

// Built-in lightweight libpcap file reader so --pcap-replay works even without wpcap.dll
struct PcapGlobalHeader {
    uint32_t magic;
    uint16_t version_major;
    uint16_t version_minor;
    int32_t  thiszone;
    uint32_t sigfigs;
    uint32_t snaplen;
    uint32_t network;
};

struct PcapRecordHeader {
    uint32_t ts_sec;
    uint32_t ts_usec;
    uint32_t incl_len;
    uint32_t orig_len;
};

inline uint32_t ByteSwap32(uint32_t v) noexcept {
    return ((v & 0x000000FFu) << 24) |
           ((v & 0x0000FF00u) << 8)  |
           ((v & 0x00FF0000u) >> 8)  |
           ((v & 0xFF000000u) >> 24);
}

inline uint16_t ByteSwap16(uint16_t v) noexcept {
    return static_cast<uint16_t>((v >> 8) | (v << 8));
}

} // namespace

ReacNetworkEngine::ReacNetworkEngine() {
    InitSharedTelemetry();
}

ReacNetworkEngine::~ReacNetworkEngine() {
    Stop();
    CloseSharedTelemetry();
}

void ReacNetworkEngine::InitSharedTelemetry() {
#ifdef _WIN32
    shm_handle_ = CreateFileMappingW(
        INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
        sizeof(ReacSharedTelemetry), kSharedTelemetryName);
    if (shm_handle_) {
        void* view = MapViewOfFile(shm_handle_, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(ReacSharedTelemetry));
        if (view) {
            telemetry_ = reinterpret_cast<ReacSharedTelemetry*>(view);
            if (telemetry_->magic != kTelemetryMagic || telemetry_->version != kTelemetryVersion) {
                new (telemetry_) ReacSharedTelemetry();
            }
            return;
        }
    }
#endif
    telemetry_ = &local_telemetry_fallback_;
}

void ReacNetworkEngine::CloseSharedTelemetry() {
#ifdef _WIN32
    if (telemetry_ && telemetry_ != &local_telemetry_fallback_) {
        UnmapViewOfFile(telemetry_);
    }
    if (shm_handle_) {
        CloseHandle(shm_handle_);
        shm_handle_ = nullptr;
    }
#endif
    telemetry_ = nullptr;
}

uint64_t ReacNetworkEngine::RxPacketCount() const noexcept {
    return telemetry_ ? telemetry_->rx_packets.load(std::memory_order_relaxed) : 0;
}

uint64_t ReacNetworkEngine::TxPacketCount() const noexcept {
    return telemetry_ ? telemetry_->tx_packets.load(std::memory_order_relaxed) : 0;
}

uint64_t ReacNetworkEngine::DroppedPacketCount() const noexcept {
    return telemetry_ ? telemetry_->dropped_packets.load(std::memory_order_relaxed) : 0;
}

void ReacNetworkEngine::ResetMeters() noexcept {
    if (!telemetry_) return;
    for (size_t i = 0; i < kMaxChannels; ++i) {
        telemetry_->rx_peak[i].store(0, std::memory_order_relaxed);
        telemetry_->tx_peak[i].store(0, std::memory_order_relaxed);
        telemetry_->rx_clip[i].store(0, std::memory_order_relaxed);
        telemetry_->tx_clip[i].store(0, std::memory_order_relaxed);
    }
}

void ReacNetworkEngine::UpdateChannelTelemetry(size_t ch, bool is_input, int32_t peak_abs) noexcept {
    if (!telemetry_ || ch >= kMaxChannels) return;
    const uint32_t upeak = static_cast<uint32_t>(peak_abs >> 8); // 24-bit unsigned magnitude (0..0x7FFFFF)
    if (is_input) {
        telemetry_->rx_peak[ch].store(upeak, std::memory_order_relaxed);
        if (upeak >= 0x7FFF00u) {
            telemetry_->rx_clip[ch].store(1, std::memory_order_relaxed);
        }
    } else {
        telemetry_->tx_peak[ch].store(upeak, std::memory_order_relaxed);
        if (upeak >= 0x7FFF00u) {
            telemetry_->tx_clip[ch].store(1, std::memory_order_relaxed);
        }
    }
}

bool ReacNetworkEngine::Start(const DriverConfig& config, BufferReadyCallback on_buffer_ready, std::string* err_out) {
    if (running_.load(std::memory_order_acquire)) {
        return true;
    }

    config_ = config;
    buffer_cb_ = std::move(on_buffer_ready);
    rx_ring_.reset();
    tx_ring_.reset();
    have_prev_seq_ = false;
    prev_rx_seq_ = 0;
    tx_seq_ = 0;
    rx_samples_accum_.store(0, std::memory_order_relaxed);
    total_rx_samples_ = 0;
    slave_state_ = SlaveState::Listening;
    master_mac_ = kBroadcastMac;
    local_mac_ = kDefaultSlaveMac;
    frames_since_heartbeat_ = 0;
    frames_since_master_ = 0;
    join_burst_remaining_ = 0;
    last_pace_code_ns_ = 0;
    cadence_window_start_ns_ = 0;
    cadence_window_frames_ = 0;
    active_sample_rate_.store(config_.preferred_rate, std::memory_order_release);

    if (telemetry_) {
        telemetry_->rx_packets.store(0, std::memory_order_relaxed);
        telemetry_->tx_packets.store(0, std::memory_order_relaxed);
        telemetry_->dropped_packets.store(0, std::memory_order_relaxed);
        telemetry_->rx_ring_overruns.store(0, std::memory_order_relaxed);
        telemetry_->tx_ring_underruns.store(0, std::memory_order_relaxed);
        telemetry_->active_sample_rate.store(config_.preferred_rate, std::memory_order_relaxed);
        telemetry_->active_buffer_size.store(config_.buffer_size, std::memory_order_relaxed);
        telemetry_->slave_state.store(0, std::memory_order_relaxed);
        telemetry_->master_detected.store(0, std::memory_order_relaxed);
        telemetry_->replay_mode.store(config_.pcap_replay_enabled ? 1u : 0u, std::memory_order_relaxed);
        telemetry_->engine_running.store(1u, std::memory_order_relaxed);
    }

    if (config_.pcap_replay_enabled && !config_.pcap_replay_path.empty()) {
        stop_requested_.store(false, std::memory_order_release);
        running_.store(true, std::memory_order_release);
        worker_thread_ = std::thread(&ReacNetworkEngine::ReplayThreadProc, this);
        return true;
    }

    if (!wpcap_.Load(err_out)) {
        if (telemetry_) telemetry_->engine_running.store(0u, std::memory_order_relaxed);
        return false;
    }

    std::string target_dev = config_.adapter_name;
    auto adapters = wpcap_.EnumerateAdapters(err_out);
    if (target_dev.empty()) {
        // Rank physical wired Ethernet adapters first so zero-config startup works out of the box.
        std::vector<const NetworkAdapterInfo*> candidates;
        for (const auto& a : adapters) {
            if (!a.is_loopback && !a.is_wireless && !a.pcap_name.empty()) {
                candidates.push_back(&a);
            }
        }
        auto rank = [](const NetworkAdapterInfo* a) -> int {
            int score = 0;
            if (a->is_up) score += 100;
            if (a->is_ethernet) score += 50;
            if (!IsLikelyVirtualAdapter(*a)) score += 25;
            if (a->has_mac) score += 10;
            return score;
        };
        std::stable_sort(candidates.begin(), candidates.end(), [&](const NetworkAdapterInfo* lhs, const NetworkAdapterInfo* rhs) {
            return rank(lhs) > rank(rhs);
        });

        // If multiple active NICs exist (e.g., LAN + dedicated REAC NIC), briefly probe for live 0x8819 traffic.
        if (candidates.size() > 1) {
            for (const NetworkAdapterInfo* cand : candidates) {
                if (!cand->is_up) break;
                std::string probe_err;
                PcapHandle* probe_handle = OpenPcapForDevice(cand->pcap_name, true, &probe_err);
                if (!probe_handle) continue;

                const int64_t deadline = GetMonotonicNs() + 65000000LL; // 65 ms probe window (~240-520 REAC pkts)
                bool found_reac = false;
                while (GetMonotonicNs() < deadline) {
                    PcapPkthdr* hdr = nullptr;
                    const uint8_t* pkt = nullptr;
                    const int rc = wpcap_.pcap_next_ex(probe_handle, &hdr, &pkt);
                    if (rc == 1 && hdr && pkt) {
                        const DecodedFrameMeta m = ParseFrameHeader(std::span<const uint8_t>(pkt, hdr->caplen));
                        if (m.valid) {
                            found_reac = true;
                            break;
                        }
                    } else if (rc < 0) {
                        break;
                    } else {
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    }
                }
                if (found_reac) {
                    target_dev = cand->pcap_name;
                    if (cand->has_mac) std::memcpy(local_mac_.data(), cand->mac, 6);
                    pcap_handle_ = probe_handle;
                    break;
                }
                wpcap_.pcap_close(probe_handle);
            }
        }

        if (target_dev.empty() && !candidates.empty()) {
            target_dev = candidates.front()->pcap_name;
            if (candidates.front()->has_mac) std::memcpy(local_mac_.data(), candidates.front()->mac, 6);
        }
    } else {
        for (const auto& a : adapters) {
            if (a.pcap_name == target_dev && a.has_mac) {
                std::memcpy(local_mac_.data(), a.mac, 6);
                break;
            }
        }
    }

    if (target_dev.empty()) {
        if (err_out) *err_out = "No Ethernet adapter selected or available for REAC capture.";
        if (telemetry_) telemetry_->engine_running.store(0u, std::memory_order_relaxed);
        return false;
    }

    if (telemetry_) {
        telemetry_->local_mac = local_mac_;
    }

    if (!pcap_handle_) {
        pcap_handle_ = OpenPcapForDevice(target_dev, true, err_out);
        if (!pcap_handle_) {
            if (telemetry_) telemetry_->engine_running.store(0u, std::memory_order_relaxed);
            return false;
        }
    }

    stop_requested_.store(false, std::memory_order_release);
    running_.store(true, std::memory_order_release);
    worker_thread_ = std::thread(&ReacNetworkEngine::NetworkThreadProc, this);
    return true;
}

PcapHandle* ReacNetworkEngine::OpenPcapForDevice(
    const std::string& dev_name,
    bool allow_promisc_fallback,
    std::string* err_out) {
    for (int attempt = 0; attempt < (allow_promisc_fallback ? 2 : 1); ++attempt) {
        const int promisc = (attempt == 0) ? 1 : 0;
        char errbuf[WpcapApi::kErrBufSize]{};
        PcapHandle* handle = wpcap_.pcap_create(dev_name.c_str(), errbuf);
        if (!handle) {
            if (err_out) *err_out = errbuf;
            return nullptr;
        }

        wpcap_.pcap_set_snaplen(handle, 2048);
        wpcap_.pcap_set_promisc(handle, promisc);
        wpcap_.pcap_set_timeout(handle, 1);
        wpcap_.pcap_set_buffer_size(handle, 4 * 1024 * 1024);
        if (wpcap_.pcap_set_immediate_mode) {
            wpcap_.pcap_set_immediate_mode(handle, 1);
        }

        const int act = wpcap_.pcap_activate(handle);
        if (act < 0) {
            const char* pcap_err = wpcap_.pcap_geterr ? wpcap_.pcap_geterr(handle) : "";
            if (err_out) {
                *err_out = (pcap_err && *pcap_err) ? pcap_err : "pcap_activate failed (check Npcap permissions)";
            }
            wpcap_.pcap_close(handle);
            continue;
        }

        if (wpcap_.pcap_setmintocopy) {
            // Wake thread immediately on every single incoming REAC Ethernet frame (sub-ms latency)
            wpcap_.pcap_setmintocopy(handle, 1);
        }

        // Accept both untagged 0x8819 frames and 802.1Q VLAN-tagged 0x8819 frames
        BpfProgram bpf{};
        if (wpcap_.pcap_compile(handle, &bpf, "ether proto 0x8819 or (vlan and ether proto 0x8819)", 1, WpcapApi::kNetmaskUnknown) == 0) {
            wpcap_.pcap_setfilter(handle, &bpf);
            wpcap_.pcap_freecode(&bpf);
        } else if (wpcap_.pcap_compile(handle, &bpf, "ether proto 0x8819", 1, WpcapApi::kNetmaskUnknown) == 0) {
            wpcap_.pcap_setfilter(handle, &bpf);
            wpcap_.pcap_freecode(&bpf);
        }
        return handle;
    }
    return nullptr;
}

void ReacNetworkEngine::Stop() {
    if (!running_.load(std::memory_order_acquire)) {
        return;
    }
    stop_requested_.store(true, std::memory_order_release);
    if (pcap_handle_ && wpcap_.pcap_breakloop) {
        wpcap_.pcap_breakloop(pcap_handle_);
    }
    if (worker_thread_.joinable()) {
        worker_thread_.join();
    }
    if (pcap_handle_) {
        wpcap_.pcap_close(pcap_handle_);
        pcap_handle_ = nullptr;
    }
    running_.store(false, std::memory_order_release);
    if (telemetry_) {
        telemetry_->engine_running.store(0u, std::memory_order_relaxed);
        telemetry_->master_detected.store(0u, std::memory_order_relaxed);
    }
}

void ReacNetworkEngine::ProcessIncomingPacket(const uint8_t* data, uint32_t caplen, int64_t now_ns) {
    const DecodedFrameMeta meta = ParseFrameHeader(std::span<const uint8_t>(data, caplen));
    if (!meta.valid || !meta.checksum_ok) {
        return;
    }

    // Ignore our own transmitted Slave frames echoed back by promiscuous NIC
    if (meta.src_mac == local_mac_) {
        return;
    }

    // Accept Master downstream broadcasts, MasterAnnounce frames, or frames unicast to us
    // (excludes unicast upstream return traffic from other Slaves on the fabric)
    const bool is_master_frame = (meta.dst_mac == kBroadcastMac) ||
                                 (meta.frame_type == FrameType::MasterAnnounce) ||
                                 (meta.dst_mac == local_mac_);
    if (!is_master_frame) {
        return;
    }

    if (telemetry_) {
        telemetry_->rx_packets.fetch_add(1, std::memory_order_relaxed);
        telemetry_->master_detected.store(1u, std::memory_order_relaxed);
    }

    // Sequence loss tracking
    if (have_prev_seq_) {
        const uint16_t skipped = SequenceDelta(meta.counter, prev_rx_seq_);
        if (skipped > 0 && skipped < 4000 && telemetry_) {
            telemetry_->dropped_packets.fetch_add(skipped, std::memory_order_relaxed);
        }
    }
    prev_rx_seq_ = meta.counter;
    have_prev_seq_ = true;

    // Master discovery & sample rate detection
    uint32_t detected_rate = active_sample_rate_.load(std::memory_order_relaxed);
    if (meta.frame_type == FrameType::MasterAnnounce && meta.announce.valid) {
        master_mac_ = meta.announce.master_mac;
        if (telemetry_) telemetry_->master_mac = master_mac_;
        const SampleRate sr = SampleRateFromPaceCode(static_cast<uint8_t>(meta.announce.pace_code));
        if (sr != SampleRate::Unknown) {
            last_pace_code_ns_ = now_ns;
            if (config_.auto_follow_master_rate) {
                detected_rate = static_cast<uint32_t>(sr);
                active_sample_rate_.store(detected_rate, std::memory_order_release);
                if (telemetry_) telemetry_->active_sample_rate.store(detected_rate, std::memory_order_relaxed);
            }
        }
        if (slave_state_ == SlaveState::Listening) {
            slave_state_ = SlaveState::Joining;
            join_burst_remaining_ = 4;
            if (telemetry_) telemetry_->slave_state.store(1u, std::memory_order_relaxed);
        }
    } else if (slave_state_ == SlaveState::Listening) {
        master_mac_ = meta.src_mac;
        if (telemetry_) telemetry_->master_mac = master_mac_;
        slave_state_ = SlaveState::Joining;
        join_burst_remaining_ = 4;
        if (telemetry_) telemetry_->slave_state.store(1u, std::memory_order_relaxed);
    }

    // Cadence fallback if no authoritative 0xCFEA paceCode has been seen in the last 2.5 seconds
    if (cadence_window_start_ns_ == 0) {
        cadence_window_start_ns_ = now_ns;
        cadence_window_frames_ = 0;
    } else {
        ++cadence_window_frames_;
        const int64_t elapsed_ns = now_ns - cadence_window_start_ns_;
        if (elapsed_ns >= 250000000LL) { // 250 ms measurement window
            const bool have_fresh_pace_code =
                (last_pace_code_ns_ != 0) && ((now_ns - last_pace_code_ns_) < 2500000000LL);
            if (!have_fresh_pace_code && config_.auto_follow_master_rate) {
                const double pps = (static_cast<double>(cadence_window_frames_) * 1e9) / static_cast<double>(elapsed_ns);
                const SampleRate measured = InferSampleRateFromPps(pps);
                if (measured != SampleRate::Unknown) {
                    detected_rate = static_cast<uint32_t>(measured);
                    active_sample_rate_.store(detected_rate, std::memory_order_release);
                    if (telemetry_) telemetry_->active_sample_rate.store(detected_rate, std::memory_order_relaxed);
                }
            }
            cadence_window_start_ns_ = now_ns;
            cadence_window_frames_ = 0;
        }
    }

    // Unpack 40 channels x 12 samples of braided 24-bit audio into SPSC RX ring buffer
    ReacAudioBlock rx_block{};
    rx_block.sequence = meta.counter;
    rx_block.sample_rate = detected_rate;
    rx_block.channels = meta.num_channels;

    int32_t* ch_ptrs[kMaxChannels]{};
    for (size_t ch = 0; ch < meta.num_channels; ++ch) {
        ch_ptrs[ch] = rx_block.pcm[ch].data();
    }
    const uint8_t* audio_ptr = data + kL2HeaderLen + meta.l2_offset;
    DecodeBraidedAudioToInt32LeftJustified(audio_ptr, meta.num_channels, ch_ptrs, 0);

    if (!rx_ring_.push(rx_block)) {
        if (telemetry_) telemetry_->rx_ring_overruns.fetch_add(1, std::memory_order_relaxed);
    }

    // Transmit Slave return frame locked 1:1 to incoming M-5000C Master clock
    if (config_.enable_slave_tx && pcap_handle_) {
        TransmitSlaveReturnFrame(detected_rate);
    }

    // Drive ASIO bufferSwitch directly from the incoming Master packet clock!
    total_rx_samples_ += kSamplesPerPacket;
    const uint32_t accum = rx_samples_accum_.fetch_add(kSamplesPerPacket, std::memory_order_relaxed) + kSamplesPerPacket;
    if (accum >= config_.buffer_size) {
        rx_samples_accum_.store(accum - config_.buffer_size, std::memory_order_relaxed);
        if (buffer_cb_) {
            buffer_cb_(total_rx_samples_, now_ns, detected_rate);
        }
    }
}

void ReacNetworkEngine::TransmitSlaveReturnFrame(uint32_t active_rate) {
    uint8_t tx_frame[kFrameBytes40Ch]{};
    FrameType ftype = FrameType::Filler;
    std::array<uint8_t, kCtrlBlockLen> ctrl{};

    const uint32_t pps = (active_rate == 96000) ? 8000u : ((active_rate == 44100) ? 3675u : 4000u);

    if (slave_state_ == SlaveState::Joining && join_burst_remaining_ > 0) {
        ftype = FrameType::Control;
        ctrl = MakeSlaveCommitReportBlock(kMaxChannels, kMaxChannels);
        --join_burst_remaining_;
        if (join_burst_remaining_ == 0) {
            slave_state_ = SlaveState::Streaming;
            if (telemetry_) telemetry_->slave_state.store(2u, std::memory_order_relaxed);
        }
    } else if (frames_since_heartbeat_ >= pps) {
        // ~1 Hz link-check heartbeat to keep Master's 600-frame budget armed
        ftype = FrameType::Control;
        ctrl = MakeSlaveHeartbeatBlock();
        frames_since_heartbeat_ = 0;
    } else {
        ++frames_since_heartbeat_;
    }

    BuildReacFrameHeaderAndTrailer(
        tx_frame, sizeof(tx_frame),
        master_mac_, local_mac_,
        tx_seq_++, ftype, ctrl, kMaxChannels);

    ReacAudioBlock tx_block{};
    if (tx_ring_.pop(tx_block)) {
        const int32_t* ch_ptrs[kMaxChannels]{};
        for (size_t ch = 0; ch < kMaxChannels; ++ch) {
            ch_ptrs[ch] = tx_block.pcm[ch].data();
        }
        EncodeInt32LeftJustifiedToBraidedAudio(ch_ptrs, 0, kMaxChannels, tx_frame + kL2HeaderLen);
    } else {
        if (telemetry_) telemetry_->tx_ring_underruns.fetch_add(1, std::memory_order_relaxed);
        // Zero-filled audio payload on underrun (already zeroed in tx_frame)
    }

    if (wpcap_.pcap_sendpacket(pcap_handle_, tx_frame, static_cast<int>(kFrameBytes40Ch)) == 0) {
        if (telemetry_) telemetry_->tx_packets.fetch_add(1, std::memory_order_relaxed);
    }
}

void ReacNetworkEngine::NetworkThreadProc() {
#ifdef _WIN32
    DWORD mmcss_task_idx = 0;
    HANDLE mmcss_handle = AvSetMmThreadCharacteristicsW(L"Pro Audio", &mmcss_task_idx);
    if (mmcss_handle) {
        AvSetMmThreadPriority(mmcss_handle, AVRT_PRIORITY_CRITICAL);
    }
    timeBeginPeriod(1);
    HANDLE pcap_ev = wpcap_.pcap_getevent ? wpcap_.pcap_getevent(pcap_handle_) : nullptr;
#endif

    while (!stop_requested_.load(std::memory_order_acquire)) {
#ifdef _WIN32
        if (pcap_ev) {
            WaitForSingleObject(pcap_ev, 5);
        }
#endif
        PcapPkthdr* pkt_hdr = nullptr;
        const uint8_t* pkt_data = nullptr;
        bool had_packet = false;
        while (!stop_requested_.load(std::memory_order_acquire)) {
            const int rc = wpcap_.pcap_next_ex(pcap_handle_, &pkt_hdr, &pkt_data);
            if (rc == 1 && pkt_hdr && pkt_data) {
                had_packet = true;
                ProcessIncomingPacket(pkt_data, pkt_hdr->caplen, GetMonotonicNs());
            } else if (rc == -1) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                break;
            } else {
                break; // 0 = timeout, -2 = breakloop
            }
        }
#ifdef _WIN32
        if (!pcap_ev && !had_packet && !stop_requested_.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
#else
        if (!had_packet && !stop_requested_.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
#endif
    }

#ifdef _WIN32
    timeEndPeriod(1);
    if (mmcss_handle) {
        AvRevertMmThreadCharacteristics(mmcss_handle);
    }
#endif
}

void ReacNetworkEngine::ReplayThreadProc() {
#ifdef _WIN32
    DWORD mmcss_task_idx = 0;
    HANDLE mmcss_handle = AvSetMmThreadCharacteristicsW(L"Pro Audio", &mmcss_task_idx);
    timeBeginPeriod(1);
#endif

    do {
        std::ifstream ifs(config_.pcap_replay_path, std::ios::binary);
        if (!ifs.is_open()) {
            break;
        }

        PcapGlobalHeader ghdr{};
        ifs.read(reinterpret_cast<char*>(&ghdr), sizeof(ghdr));
        if (!ifs.good()) {
            break;
        }

        bool swapped = false;
        bool nanosec = false;
        if (ghdr.magic == 0xA1B2C3D4u) {
            swapped = false; nanosec = false;
        } else if (ghdr.magic == 0xD4C3B2A1u) {
            swapped = true; nanosec = false;
        } else if (ghdr.magic == 0xA1B23C4Du) {
            swapped = false; nanosec = true;
        } else if (ghdr.magic == 0x4D3CB2A1u) {
            swapped = true; nanosec = true;
        } else {
            break;
        }

        std::vector<uint8_t> pkt_buf(2048);
        int64_t first_pcap_ns = -1;
        int64_t wall_origin_ns = GetMonotonicNs();

        while (!stop_requested_.load(std::memory_order_acquire)) {
            PcapRecordHeader rhdr{};
            ifs.read(reinterpret_cast<char*>(&rhdr), sizeof(rhdr));
            if (!ifs.good()) {
                break;
            }
            if (swapped) {
                rhdr.ts_sec = ByteSwap32(rhdr.ts_sec);
                rhdr.ts_usec = ByteSwap32(rhdr.ts_usec);
                rhdr.incl_len = ByteSwap32(rhdr.incl_len);
                rhdr.orig_len = ByteSwap32(rhdr.orig_len);
            }
            if (rhdr.incl_len > 65536u) {
                break;
            }
            if (pkt_buf.size() < rhdr.incl_len) {
                pkt_buf.resize(rhdr.incl_len);
            }
            ifs.read(reinterpret_cast<char*>(pkt_buf.data()), rhdr.incl_len);
            if (!ifs.good()) {
                break;
            }

            const int64_t pkt_pcap_ns = static_cast<int64_t>(rhdr.ts_sec) * 1000000000LL +
                static_cast<int64_t>(rhdr.ts_usec) * (nanosec ? 1LL : 1000LL);
            if (first_pcap_ns < 0) {
                first_pcap_ns = pkt_pcap_ns;
                wall_origin_ns = GetMonotonicNs();
            }

            const int64_t target_wall_ns = wall_origin_ns + (pkt_pcap_ns - first_pcap_ns);
            while (!stop_requested_.load(std::memory_order_acquire)) {
                const int64_t now_ns = GetMonotonicNs();
                const int64_t diff = target_wall_ns - now_ns;
                if (diff <= 0) break;
                if (diff > 2000000LL) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                } else {
                    std::this_thread::yield();
                }
            }

            ProcessIncomingPacket(pkt_buf.data(), rhdr.incl_len, GetMonotonicNs());
        }
    } while (!stop_requested_.load(std::memory_order_acquire) && config_.pcap_replay_loop);

#ifdef _WIN32
    timeEndPeriod(1);
    if (mmcss_handle) {
        AvRevertMmThreadCharacteristics(mmcss_handle);
    }
#endif
}

} // namespace reac
