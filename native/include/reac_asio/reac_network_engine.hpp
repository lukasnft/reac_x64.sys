#pragma once

#include "reac_asio/reac_config.hpp"
#include "reac_asio/reac_protocol.hpp"
#include "reac_asio/reac_telemetry.hpp"
#include "reac_asio/spsc_ring_buffer.hpp"
#include "reac_asio/wpcap_loader.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#endif

namespace reac {

class ReacNetworkEngine {
public:
    // Callback invoked on the dedicated Pro Audio ASIO thread whenever `buffer_size`
    // input samples have arrived from the M-5000C Master clock.
    using BufferReadyCallback = std::function<void(uint64_t sample_pos, int64_t qpc_ns, uint32_t detected_rate)>;

    ReacNetworkEngine();
    ~ReacNetworkEngine();

    ReacNetworkEngine(const ReacNetworkEngine&) = delete;
    ReacNetworkEngine& operator=(const ReacNetworkEngine&) = delete;

    bool Start(const DriverConfig& config, BufferReadyCallback on_buffer_ready, std::string* err_out = nullptr);
    void Stop();

    [[nodiscard]] bool IsRunning() const noexcept { return running_.load(std::memory_order_acquire); }
    [[nodiscard]] uint32_t ActiveSampleRate() const noexcept { return active_sample_rate_.load(std::memory_order_acquire); }
    [[nodiscard]] uint64_t RxPacketCount() const noexcept;
    [[nodiscard]] uint64_t TxPacketCount() const noexcept;
    [[nodiscard]] uint64_t DroppedPacketCount() const noexcept;

    // Called by ASIO driver inside bufferSwitch callback to read 12-sample blocks from RX ring
    // and push 12-sample blocks into TX ring.
    bool PopRxBlock(ReacAudioBlock& out_block) noexcept { return rx_ring_.pop(out_block); }
    bool PushTxBlock(const ReacAudioBlock& in_block) noexcept { return tx_ring_.push(in_block); }
    [[nodiscard]] size_t RxAvailableBlocks() const noexcept { return rx_ring_.size_approx(); }
    [[nodiscard]] size_t TxAvailableBlocks() const noexcept { return tx_ring_.size_approx(); }

    void ResetMeters() noexcept;
    void UpdateChannelTelemetry(size_t ch, bool is_input, int32_t peak_abs) noexcept;

    ReacSharedTelemetry* Telemetry() noexcept { return telemetry_; }
    const WpcapApi& PcapApi() const noexcept { return wpcap_; }

private:
    PcapHandle* OpenPcapForDevice(const std::string& dev_name, bool allow_promisc_fallback, std::string* err_out);
    void NetworkThreadProc();
    void ReplayThreadProc();
    void ProcessIncomingPacket(const uint8_t* data, uint32_t caplen, int64_t now_ns);
    void TransmitSlaveReturnFrame(uint32_t active_rate);
    void InitSharedTelemetry();
    void CloseSharedTelemetry();

    DriverConfig config_{};
    BufferReadyCallback buffer_cb_;

    WpcapApi wpcap_;
    PcapHandle* pcap_handle_ = nullptr;

    std::atomic<bool> running_{false};
    std::atomic<bool> stop_requested_{false};
    std::thread worker_thread_;

    // Power-of-2 lock-free SPSC rings: 512 blocks * 12 samples = 6,144 samples (~64 ms @ 96k)
    SpscRingBuffer<ReacAudioBlock, 512> rx_ring_;
    SpscRingBuffer<ReacAudioBlock, 512> tx_ring_;

    std::atomic<uint32_t> active_sample_rate_{48000};
    std::atomic<uint32_t> rx_samples_accum_{0};
    uint64_t total_rx_samples_ = 0;

    // Master tracking & sequence loss
    bool have_prev_seq_ = false;
    uint16_t prev_rx_seq_ = 0;
    uint16_t tx_seq_ = 0;
    SlaveState slave_state_ = SlaveState::Listening;
    std::array<uint8_t, 6> master_mac_ = kBroadcastMac;
    std::array<uint8_t, 6> local_mac_ = kDefaultSlaveMac;
    uint64_t frames_since_heartbeat_ = 0;
    uint64_t frames_since_master_ = 0;
    uint32_t join_burst_remaining_ = 0;
    int64_t last_pace_code_ns_ = 0;

    // Cadence-based sample rate estimation
    int64_t cadence_window_start_ns_ = 0;
    uint64_t cadence_window_frames_ = 0;

    // Shared memory telemetry for REACControlPanel.exe
#ifdef _WIN32
    HANDLE shm_handle_ = nullptr;
#endif
    ReacSharedTelemetry* telemetry_ = nullptr;
    ReacSharedTelemetry local_telemetry_fallback_{};
};

} // namespace reac
