#pragma once

#include <cstdint>
#include <string>

namespace reac {

enum class AsioPcmFormat : uint32_t {
    Int32LSB = 0, // Steinberg ASIOSTInt32LSB (24-bit left-justified in 32 bits)
    Int24LSB = 1  // Steinberg ASIOSTInt24LSB (packed 3-byte little-endian)
};

struct DriverConfig {
    std::string adapter_name;        // Npcap device name (e.g., \Device\NPF_{GUID})
    std::string adapter_description; // Friendly adapter name
    uint32_t buffer_size = 128;      // 64, 128, 256, 512, 1024 samples
    uint32_t preferred_rate = 96000; // 44100, 48000, 96000 (overridden by M-5000C wire clock)
    AsioPcmFormat sample_format = AsioPcmFormat::Int32LSB;
    bool enable_slave_tx = true;     // Send 40ch Slave return + 1Hz heartbeat to M-5000C
    bool auto_follow_master_rate = true;
    bool pcap_replay_enabled = false;
    std::string pcap_replay_path;
    bool pcap_replay_loop = true;
};

// Persists configuration in both HKCU\Software\RolandREAC_ASIO (Windows)
// and %APPDATA%\RolandREAC_ASIO\config.json (cross-platform JSON helper).
DriverConfig LoadDriverConfig();
bool SaveDriverConfig(const DriverConfig& cfg);
std::string GetConfigJsonPath();

} // namespace reac
