#include "reac_asio/reac_config.hpp"
#include "reac_asio/reac_network_engine.hpp"
#include "reac_asio/reac_protocol.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

int main(int argc, char** argv) {
    reac::DriverConfig cfg = reac::LoadDriverConfig();
    std::string replay_file;
    int duration_sec = 5;

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--pcap-replay") == 0 && i + 1 < argc) {
            replay_file = argv[++i];
        } else if (std::strcmp(argv[i], "--seconds") == 0 && i + 1 < argc) {
            duration_sec = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--list-adapters") == 0) {
            reac::WpcapApi api;
            std::string err;
            if (!api.Load(&err)) {
                std::fprintf(stderr, "Error: %s\n", err.c_str());
                return 1;
            }
            auto devs = api.EnumerateAdapters(&err);
            for (size_t idx = 0; idx < devs.size(); ++idx) {
                std::printf("[%zu] %s (%s)\n", idx, devs[idx].friendly_name.c_str(), devs[idx].pcap_name.c_str());
            }
            return 0;
        }
    }

    if (!replay_file.empty()) {
        cfg.pcap_replay_enabled = true;
        cfg.pcap_replay_path = replay_file;
        cfg.pcap_replay_loop = false;
    }

    reac::ReacNetworkEngine engine;
    std::atomic<uint64_t> callbacks{0};
    std::string err;
    if (!engine.Start(cfg, [&](uint64_t /*pos*/, int64_t /*ns*/, uint32_t rate) {
        callbacks.fetch_add(1, std::memory_order_relaxed);
        reac::ReacAudioBlock blk{};
        while (engine.PopRxBlock(blk)) {
            // Drain ring buffer
        }
        (void)rate;
    }, &err)) {
        std::fprintf(stderr, "Engine failed to start: %s\n", err.c_str());
        return 1;
    }

    std::printf("REAC probe running (%s) for %d seconds...\n",
                cfg.pcap_replay_enabled ? cfg.pcap_replay_path.c_str() : "live NIC",
                duration_sec);
    std::this_thread::sleep_for(std::chrono::seconds(duration_sec));
    engine.Stop();

    std::printf("Summary: RX=%llu pkts, TX=%llu pkts, Dropped=%llu pkts, Rate=%u Hz, ASIO Callbacks=%llu\n",
                static_cast<unsigned long long>(engine.RxPacketCount()),
                static_cast<unsigned long long>(engine.TxPacketCount()),
                static_cast<unsigned long long>(engine.DroppedPacketCount()),
                engine.ActiveSampleRate(),
                static_cast<unsigned long long>(callbacks.load()));
    return 0;
}
