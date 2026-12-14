#pragma once

#include "reac_asio/iasio.h"
#include "reac_asio/reac_config.hpp"
#include "reac_asio/reac_network_engine.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>

namespace reac {

// {4A8B9C10-5E2D-4C7A-9F11-88190000A510}
inline constexpr CLSID CLSID_RolandReacAsio = {
    0x4A8B9C10, 0x5E2D, 0x4C7A, {0x9F, 0x11, 0x88, 0x19, 0x00, 0x00, 0xA5, 0x10}
};

class ReacAsioDriver final : public IASIO {
public:
    static constexpr long kNumInputChannels  = 40;
    static constexpr long kNumOutputChannels = 40;
    static constexpr long kMinBufferSize     = 64;
    static constexpr long kMaxBufferSize     = 1024;
    static constexpr long kDriverVersion     = 100; // v1.0.0

    ReacAsioDriver();
    ~ReacAsioDriver();

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    // IASIO
    ASIOBool init(void* sysHandle) override;
    void getDriverName(char* name) override;
    long getDriverVersion() override;
    void getErrorMessage(char* string) override;
    ASIOError start() override;
    ASIOError stop() override;
    ASIOError getChannels(long* numInputChannels, long* numOutputChannels) override;
    ASIOError getLatencies(long* inputLatency, long* outputLatency) override;
    ASIOError getBufferSize(long* minSize, long* maxSize, long* preferredSize, long* granularity) override;
    ASIOError canSampleRate(ASIOSampleRate sampleRate) override;
    ASIOError getSampleRate(ASIOSampleRate* sampleRate) override;
    ASIOError setSampleRate(ASIOSampleRate sampleRate) override;
    ASIOError getClockSources(ASIOClockSource* clocks, long* numSources) override;
    ASIOError setClockSource(long reference) override;
    ASIOError getSamplePosition(ASIOSamples* sPos, ASIOTimeStamp* tStamp) override;
    ASIOError getChannelInfo(ASIOChannelInfo* info) override;
    ASIOError createBuffers(ASIOBufferInfo* bufferInfos, long numChannels, long bufferSize, ASIOCallbacks* callbacks) override;
    ASIOError disposeBuffers() override;
    ASIOError controlPanel() override;
    ASIOError future(long selector, void* opt) override;
    ASIOError outputReady() override;

private:
    struct ActiveChannel {
        bool is_input = true;
        long channel_num = 0;
        std::vector<uint8_t> buf0;
        std::vector<uint8_t> buf1;
    };

    void OnReacBufferReady(uint64_t sample_pos, int64_t qpc_ns, uint32_t detected_rate);
    void FillAsioInputBuffers(long db_idx);
    void DrainAsioOutputBuffers(long db_idx);

    std::atomic<ULONG> ref_count_{1};
    void* sys_handle_ = nullptr;
    std::string last_error_;

    DriverConfig config_{};
    std::unique_ptr<ReacNetworkEngine> engine_;

    std::mutex state_mutex_;
    bool initialized_ = false;
    bool buffers_created_ = false;
    std::atomic<bool> started_{false};

    double sample_rate_ = 48000.0;
    long buffer_size_ = 128;
    ASIOCallbacks callbacks_{};
    bool host_supports_time_info_ = false;
    bool host_supports_time_code_ = false;

    std::vector<ActiveChannel> active_channels_;
    long double_buffer_index_ = 0;

    // Staging arrays for 12-sample REAC blocks <-> power-of-2 ASIO buffer_size_ (64, 128, 256, 512, 1024)
    std::vector<std::array<int32_t, 40>> rx_staging_;
    std::vector<std::array<int32_t, 40>> tx_staging_;
    ReacAudioBlock rx_leftover_block_{};
    size_t rx_leftover_pos_ = 12; // 12 == empty
    ReacAudioBlock tx_accum_block_{};
    size_t tx_accum_pos_ = 0;
    std::atomic<long> active_db_idx_{-1};
    std::atomic<bool> output_drained_for_tick_{false};

    std::atomic<uint64_t> sample_position_{0};
    std::atomic<int64_t> last_timestamp_ns_{0};
};

} // namespace reac
#endif
