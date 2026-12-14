#pragma once

#include <array>
#include <atomic>
#include <cstdint>

namespace reac {

inline constexpr const wchar_t* kSharedTelemetryName = L"Local\\RolandREAC_ASIO_Telemetry_v1";
inline constexpr uint32_t kTelemetryMagic = 0x52454143; // 'REAC'
inline constexpr uint32_t kTelemetryVersion = 1;

// Lock-free shared-memory telemetry snapshot read by REACControlPanel.exe
struct ReacSharedTelemetry {
    uint32_t magic = kTelemetryMagic;
    uint32_t version = kTelemetryVersion;

    std::atomic<uint64_t> rx_packets{0};
    std::atomic<uint64_t> tx_packets{0};
    std::atomic<uint64_t> dropped_packets{0};
    std::atomic<uint64_t> rx_ring_overruns{0};
    std::atomic<uint64_t> tx_ring_underruns{0};

    std::atomic<uint32_t> active_sample_rate{0};  // 0 if unlocked, else 44100 / 48000 / 96000
    std::atomic<uint32_t> active_buffer_size{128};
    std::atomic<uint32_t> slave_state{0};         // 0=Listening, 1=Joining, 2=Streaming
    std::atomic<uint32_t> master_detected{0};     // 1 if M-5000C frames seen recently
    std::atomic<uint32_t> engine_running{0};      // 1 if ASIO stream active
    std::atomic<uint32_t> replay_mode{0};         // 1 if --pcap-replay active

    std::array<uint8_t, 6> master_mac{};
    std::array<uint8_t, 6> local_mac{};

    // Peak linear magnitude (0..0x7FFFFF) & sticky clip flags per channel
    std::array<std::atomic<uint32_t>, 40> rx_peak{};
    std::array<std::atomic<uint32_t>, 40> tx_peak{};
    std::array<std::atomic<uint8_t>, 40> rx_clip{};
    std::array<std::atomic<uint8_t>, 40> tx_clip{};
};

} // namespace reac
