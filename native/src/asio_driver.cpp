#include "reac_asio/asio_driver.hpp"

#ifdef _WIN32

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <shellapi.h>

extern HMODULE g_reac_asio_module;

namespace reac {

namespace {

inline ASIO64Bit ToAsio64(uint64_t v) noexcept {
    ASIO64Bit out{};
    out.hi = static_cast<uint32_t>((v >> 32) & 0xFFFFFFFFu);
    out.lo = static_cast<uint32_t>(v & 0xFFFFFFFFu);
    return out;
}

inline int32_t ReadInt24LsbToInt32Lj(const uint8_t* p) noexcept {
    const uint32_t u = (static_cast<uint32_t>(p[0]) << 8) |
                       (static_cast<uint32_t>(p[1]) << 16) |
                       (static_cast<uint32_t>(p[2]) << 24);
    return static_cast<int32_t>(u);
}

inline void WriteInt32LjToInt24Lsb(int32_t sample, uint8_t* p) noexcept {
    const uint32_t u = static_cast<uint32_t>(sample);
    p[0] = static_cast<uint8_t>((u >> 8) & 0xFFu);
    p[1] = static_cast<uint8_t>((u >> 16) & 0xFFu);
    p[2] = static_cast<uint8_t>((u >> 24) & 0xFFu);
}

} // namespace

ReacAsioDriver::ReacAsioDriver()
    : engine_(std::make_unique<ReacNetworkEngine>()) {
    config_ = LoadDriverConfig();
    sample_rate_ = static_cast<double>(config_.preferred_rate);
    buffer_size_ = static_cast<long>(config_.buffer_size);
}

ReacAsioDriver::~ReacAsioDriver() {
    stop();
    disposeBuffers();
}

HRESULT STDMETHODCALLTYPE ReacAsioDriver::QueryInterface(REFIID riid, void** ppvObject) {
    if (!ppvObject) return E_POINTER;
    if (riid == IID_IUnknown || riid == CLSID_RolandReacAsio) {
        *ppvObject = static_cast<IASIO*>(this);
        AddRef();
        return S_OK;
    }
    *ppvObject = nullptr;
    return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE ReacAsioDriver::AddRef() {
    return ref_count_.fetch_add(1, std::memory_order_relaxed) + 1;
}

ULONG STDMETHODCALLTYPE ReacAsioDriver::Release() {
    const ULONG count = ref_count_.fetch_sub(1, std::memory_order_acq_rel) - 1;
    if (count == 0) {
        delete this;
    }
    return count;
}

ASIOBool ReacAsioDriver::init(void* sysHandle) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    sys_handle_ = sysHandle;
    config_ = LoadDriverConfig();
    sample_rate_ = static_cast<double>(config_.preferred_rate);
    buffer_size_ = static_cast<long>(config_.buffer_size);
    initialized_ = true;
    last_error_.clear();
    return ASIOTrue;
}

void ReacAsioDriver::getDriverName(char* name) {
    if (name) {
        std::snprintf(name, 32, "Roland REAC ASIO");
    }
}

long ReacAsioDriver::getDriverVersion() {
    return kDriverVersion;
}

void ReacAsioDriver::getErrorMessage(char* string) {
    if (string) {
        std::snprintf(string, 124, "%s", last_error_.empty() ? "No error" : last_error_.c_str());
    }
}

ASIOError ReacAsioDriver::getChannels(long* numInputChannels, long* numOutputChannels) {
    if (!numInputChannels || !numOutputChannels) return ASE_InvalidParameter;
    *numInputChannels = kNumInputChannels;
    *numOutputChannels = kNumOutputChannels;
    return ASE_OK;
}

ASIOError ReacAsioDriver::getLatencies(long* inputLatency, long* outputLatency) {
    if (!inputLatency || !outputLatency) return ASE_InvalidParameter;
    // REAC wire latency is 3 packet slots (36 samples) + ASIO buffer + 12-sample Npcap alignment
    const long wire_samples = static_cast<long>(kSamplesPerPacket * 3);
    *inputLatency = buffer_size_ + wire_samples;
    *outputLatency = (buffer_size_ * 2) + wire_samples;
    return ASE_OK;
}

ASIOError ReacAsioDriver::getBufferSize(long* minSize, long* maxSize, long* preferredSize, long* granularity) {
    if (!minSize || !maxSize || !preferredSize || !granularity) return ASE_InvalidParameter;
    config_ = LoadDriverConfig();
    *minSize = kMinBufferSize;
    *maxSize = kMaxBufferSize;
    *preferredSize = static_cast<long>(config_.buffer_size);
    *granularity = -1; // Power-of-2 steps (64, 128, 256, 512, 1024)
    return ASE_OK;
}

ASIOError ReacAsioDriver::canSampleRate(ASIOSampleRate sampleRate) {
    const long sr = static_cast<long>(std::llround(sampleRate));
    if (sr == 44100 || sr == 48000 || sr == 96000) {
        return ASE_OK;
    }
    return ASE_NoClock;
}

ASIOError ReacAsioDriver::getSampleRate(ASIOSampleRate* sampleRate) {
    if (!sampleRate) return ASE_InvalidParameter;
    if (engine_ && engine_->IsRunning()) {
        const uint32_t wire_sr = engine_->ActiveSampleRate();
        if (wire_sr == 44100 || wire_sr == 48000 || wire_sr == 96000) {
            sample_rate_ = static_cast<double>(wire_sr);
        }
    }
    *sampleRate = sample_rate_;
    return ASE_OK;
}

ASIOError ReacAsioDriver::setSampleRate(ASIOSampleRate sampleRate) {
    if (canSampleRate(sampleRate) != ASE_OK) {
        return ASE_NoClock;
    }
    sample_rate_ = sampleRate;
    config_.preferred_rate = static_cast<uint32_t>(std::llround(sampleRate));
    return ASE_OK;
}

ASIOError ReacAsioDriver::getClockSources(ASIOClockSource* clocks, long* numSources) {
    if (!clocks || !numSources || *numSources < 1) return ASE_InvalidParameter;
    clocks[0].index = 0;
    clocks[0].associatedChannel = -1;
    clocks[0].associatedGroup = -1;
    clocks[0].isCurrentSource = ASIOTrue;
    std::snprintf(clocks[0].name, 32, "M-5000C REAC Master");
    *numSources = 1;
    return ASE_OK;
}

ASIOError ReacAsioDriver::setClockSource(long reference) {
    return (reference == 0) ? ASE_OK : ASE_InvalidParameter;
}

ASIOError ReacAsioDriver::getSamplePosition(ASIOSamples* sPos, ASIOTimeStamp* tStamp) {
    if (!sPos || !tStamp) return ASE_InvalidParameter;
    *sPos = ToAsio64(sample_position_.load(std::memory_order_acquire));
    *tStamp = ToAsio64(static_cast<uint64_t>(last_timestamp_ns_.load(std::memory_order_acquire)));
    return ASE_OK;
}

ASIOError ReacAsioDriver::getChannelInfo(ASIOChannelInfo* info) {
    if (!info) return ASE_InvalidParameter;
    if (info->channel < 0 || info->channel >= (info->isInput ? kNumInputChannels : kNumOutputChannels)) {
        return ASE_InvalidParameter;
    }
    info->isActive = ASIOFalse;
    for (const auto& ac : active_channels_) {
        if ((ac.is_input == (info->isInput != ASIOFalse)) && ac.channel_num == info->channel) {
            info->isActive = ASIOTrue;
            break;
        }
    }
    info->channelGroup = 0;
    info->type = (config_.sample_format == AsioPcmFormat::Int24LSB) ? ASIOSTInt24LSB : ASIOSTInt32LSB;
    std::snprintf(
        info->name, 32,
        "%s %ld",
        info->isInput ? "REAC In" : "REAC Out",
        info->channel + 1);
    return ASE_OK;
}

ASIOError ReacAsioDriver::createBuffers(
    ASIOBufferInfo* bufferInfos,
    long numChannels,
    long bufferSize,
    ASIOCallbacks* callbacks) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    if (!initialized_) return ASE_NotPresent;
    if (!bufferInfos || !callbacks || numChannels <= 0 || numChannels > (kNumInputChannels + kNumOutputChannels)) {
        return ASE_InvalidParameter;
    }
    if (bufferSize < kMinBufferSize || bufferSize > kMaxBufferSize) {
        return ASE_InvalidParameter;
    }

    if (started_.load(std::memory_order_acquire)) {
        return ASE_InvalidMode;
    }

    config_ = LoadDriverConfig();
    buffer_size_ = bufferSize;
    callbacks_ = *callbacks;

    host_supports_time_info_ = false;
    host_supports_time_code_ = false;
    if (callbacks_.asioMessage) {
        if (callbacks_.asioMessage(kAsioSelectorSupported, kAsioSupportsTimeInfo, nullptr, nullptr) == 1) {
            host_supports_time_info_ = true;
        }
        if (callbacks_.asioMessage(kAsioSelectorSupported, kAsioSupportsTimeCode, nullptr, nullptr) == 1) {
            host_supports_time_code_ = true;
        }
    }

    const size_t bytes_per_sample = (config_.sample_format == AsioPcmFormat::Int24LSB) ? 3u : 4u;
    const size_t buf_bytes = static_cast<size_t>(bufferSize) * bytes_per_sample;

    active_channels_.clear();
    active_channels_.reserve(static_cast<size_t>(numChannels));
    for (long i = 0; i < numChannels; ++i) {
        ActiveChannel ch;
        ch.is_input = (bufferInfos[i].isInput != ASIOFalse);
        ch.channel_num = bufferInfos[i].channelNum;
        const long max_ch = ch.is_input ? kNumInputChannels : kNumOutputChannels;
        if (ch.channel_num < 0 || ch.channel_num >= max_ch) {
            active_channels_.clear();
            return ASE_InvalidParameter;
        }
        ch.buf0.assign(buf_bytes, 0);
        ch.buf1.assign(buf_bytes, 0);
        bufferInfos[i].buffers[0] = ch.buf0.data();
        bufferInfos[i].buffers[1] = ch.buf1.data();
        active_channels_.push_back(std::move(ch));
    }

    rx_staging_.assign(static_cast<size_t>(bufferSize), {});
    tx_staging_.assign(static_cast<size_t>(bufferSize), {});
    double_buffer_index_ = 0;
    buffers_created_ = true;
    return ASE_OK;
}

ASIOError ReacAsioDriver::disposeBuffers() {
    stop();
    std::lock_guard<std::mutex> lock(state_mutex_);
    active_channels_.clear();
    rx_staging_.clear();
    tx_staging_.clear();
    buffers_created_ = false;
    return ASE_OK;
}

ASIOError ReacAsioDriver::start() {
    std::lock_guard<std::mutex> lock(state_mutex_);
    if (!buffers_created_) return ASE_InvalidMode;
    if (started_.load(std::memory_order_acquire)) return ASE_OK;

    config_ = LoadDriverConfig();
    config_.buffer_size = static_cast<uint32_t>(buffer_size_);
    config_.preferred_rate = static_cast<uint32_t>(std::llround(sample_rate_));
    sample_position_.store(0, std::memory_order_release);
    double_buffer_index_ = 0;
    rx_leftover_pos_ = kSamplesPerPacket;
    tx_accum_pos_ = 0;
    active_db_idx_.store(-1, std::memory_order_release);
    output_drained_for_tick_.store(true, std::memory_order_release);

    std::string err;
    if (!engine_->Start(
            config_,
            [this](uint64_t sample_pos, int64_t qpc_ns, uint32_t detected_rate) {
                this->OnReacBufferReady(sample_pos, qpc_ns, detected_rate);
            },
            &err)) {
        last_error_ = err;
        return ASE_HWMalfunction;
    }

    started_.store(true, std::memory_order_release);
    return ASE_OK;
}

ASIOError ReacAsioDriver::stop() {
    if (!started_.exchange(false, std::memory_order_acq_rel)) {
        return ASE_OK;
    }
    if (engine_) {
        engine_->Stop();
    }
    return ASE_OK;
}

void ReacAsioDriver::OnReacBufferReady(uint64_t sample_pos, int64_t qpc_ns, uint32_t detected_rate) {
    if (!started_.load(std::memory_order_acquire)) {
        return;
    }

    // If M-5000C sample rate changed on the wire, notify DAW via kAsioResetRequest
    if (detected_rate != 0 && static_cast<double>(detected_rate) != sample_rate_) {
        sample_rate_ = static_cast<double>(detected_rate);
        if (callbacks_.sampleRateDidChange) {
            callbacks_.sampleRateDidChange(sample_rate_);
        }
        if (callbacks_.asioMessage) {
            callbacks_.asioMessage(kAsioResetRequest, 0, nullptr, nullptr);
        }
        return;
    }

    sample_position_.store(sample_pos, std::memory_order_release);
    last_timestamp_ns_.store(qpc_ns, std::memory_order_release);

    const long db_idx = double_buffer_index_;
    double_buffer_index_ = (db_idx == 0) ? 1 : 0;

    FillAsioInputBuffers(db_idx);

    active_db_idx_.store(db_idx, std::memory_order_release);
    output_drained_for_tick_.store(false, std::memory_order_release);

    if (host_supports_time_info_ && callbacks_.bufferSwitchTimeInfo) {
        ASIOTime time{};
        time.timeInfo.speed = 1.0;
        time.timeInfo.systemTime = ToAsio64(static_cast<uint64_t>(qpc_ns));
        time.timeInfo.samplePosition = ToAsio64(sample_pos);
        time.timeInfo.sampleRate = sample_rate_;
        time.timeInfo.flags = kSystemTimeValid | kSamplePositionValid | kSampleRateValid | kSpeedValid;
        callbacks_.bufferSwitchTimeInfo(&time, db_idx, ASIOTrue);
    } else if (callbacks_.bufferSwitch) {
        callbacks_.bufferSwitch(db_idx, ASIOTrue);
    }

    // Drain DAW output buffer if host didn't already invoke outputReady() inside bufferSwitch
    if (!output_drained_for_tick_.exchange(true, std::memory_order_acq_rel)) {
        DrainAsioOutputBuffers(db_idx);
    }
}

void ReacAsioDriver::FillAsioInputBuffers(long db_idx) {
    const size_t n_samples = static_cast<size_t>(buffer_size_);
    size_t filled = 0;

    // Preserve exact sample continuity across 12-sample REAC frames <-> power-of-2 ASIO buffers
    while (filled < n_samples) {
        if (rx_leftover_pos_ >= kSamplesPerPacket) {
            if (!engine_->PopRxBlock(rx_leftover_block_)) {
                break;
            }
            rx_leftover_pos_ = 0;
        }
        const size_t avail = kSamplesPerPacket - rx_leftover_pos_;
        const size_t take = std::min<size_t>(avail, n_samples - filled);
        for (size_t s = 0; s < take; ++s) {
            for (size_t ch = 0; ch < kMaxChannels; ++ch) {
                rx_staging_[filled + s][ch] = rx_leftover_block_.pcm[ch][rx_leftover_pos_ + s];
            }
        }
        filled += take;
        rx_leftover_pos_ += take;
    }

    while (filled < n_samples) {
        rx_staging_[filled++].fill(0);
    }

    const bool is_24 = (config_.sample_format == AsioPcmFormat::Int24LSB);
    for (auto& ac : active_channels_) {
        if (!ac.is_input) continue;
        uint8_t* dst = (db_idx == 0) ? ac.buf0.data() : ac.buf1.data();
        const size_t ch = static_cast<size_t>(ac.channel_num);
        int32_t peak = 0;

        if (is_24) {
            for (size_t s = 0; s < n_samples; ++s) {
                const int32_t v = rx_staging_[s][ch];
                WriteInt32LjToInt24Lsb(v, dst + s * 3);
                const int32_t a = (v == INT32_MIN) ? INT32_MAX : std::abs(v);
                if (a > peak) peak = a;
            }
        } else {
            auto* dst32 = reinterpret_cast<int32_t*>(dst);
            for (size_t s = 0; s < n_samples; ++s) {
                const int32_t v = rx_staging_[s][ch];
                dst32[s] = v;
                const int32_t a = (v == INT32_MIN) ? INT32_MAX : std::abs(v);
                if (a > peak) peak = a;
            }
        }
        engine_->UpdateChannelTelemetry(ch, true, peak);
    }
}

void ReacAsioDriver::DrainAsioOutputBuffers(long db_idx) {
    const size_t n_samples = static_cast<size_t>(buffer_size_);
    for (auto& row : tx_staging_) {
        row.fill(0);
    }

    const bool is_24 = (config_.sample_format == AsioPcmFormat::Int24LSB);
    for (const auto& ac : active_channels_) {
        if (ac.is_input) continue;
        const uint8_t* src = (db_idx == 0) ? ac.buf0.data() : ac.buf1.data();
        const size_t ch = static_cast<size_t>(ac.channel_num);
        int32_t peak = 0;

        if (is_24) {
            for (size_t s = 0; s < n_samples; ++s) {
                const int32_t v = ReadInt24LsbToInt32Lj(src + s * 3);
                tx_staging_[s][ch] = v;
                const int32_t a = (v == INT32_MIN) ? INT32_MAX : std::abs(v);
                if (a > peak) peak = a;
            }
        } else {
            const auto* src32 = reinterpret_cast<const int32_t*>(src);
            for (size_t s = 0; s < n_samples; ++s) {
                const int32_t v = src32[s];
                tx_staging_[s][ch] = v;
                const int32_t a = (v == INT32_MIN) ? INT32_MAX : std::abs(v);
                if (a > peak) peak = a;
            }
        }
        engine_->UpdateChannelTelemetry(ch, false, peak);
    }

    // Re-packetize power-of-2 ASIO buffer into exact 12-sample REAC TX blocks with zero gaps
    size_t offset = 0;
    while (offset < n_samples) {
        if (tx_accum_pos_ == 0) {
            tx_accum_block_.sample_rate = static_cast<uint32_t>(std::llround(sample_rate_));
            tx_accum_block_.channels = static_cast<uint8_t>(kMaxChannels);
        }
        const size_t room = kSamplesPerPacket - tx_accum_pos_;
        const size_t copy_n = std::min<size_t>(room, n_samples - offset);
        for (size_t s = 0; s < copy_n; ++s) {
            for (size_t ch = 0; ch < kMaxChannels; ++ch) {
                tx_accum_block_.pcm[ch][tx_accum_pos_ + s] = tx_staging_[offset + s][ch];
            }
        }
        tx_accum_pos_ += copy_n;
        offset += copy_n;

        if (tx_accum_pos_ == kSamplesPerPacket) {
            engine_->PushTxBlock(tx_accum_block_);
            tx_accum_pos_ = 0;
        }
    }
}

ASIOError ReacAsioDriver::outputReady() {
    const long db_idx = active_db_idx_.load(std::memory_order_acquire);
    if (db_idx >= 0 && !output_drained_for_tick_.exchange(true, std::memory_order_acq_rel)) {
        DrainAsioOutputBuffers(db_idx);
    }
    return ASE_OK;
}

ASIOError ReacAsioDriver::controlPanel() {
    wchar_t dll_path[MAX_PATH]{};
    std::filesystem::path exe_path = L"REACControlPanel.exe";
    if (GetModuleFileNameW(g_reac_asio_module, dll_path, MAX_PATH) > 0) {
        auto candidate = std::filesystem::path(dll_path).parent_path() / L"REACControlPanel.exe";
        if (std::filesystem::exists(candidate)) {
            exe_path = candidate;
        }
    }
    HINSTANCE res = ShellExecuteW(
        static_cast<HWND>(sys_handle_),
        L"open",
        exe_path.c_str(),
        nullptr,
        exe_path.has_parent_path() ? exe_path.parent_path().c_str() : nullptr,
        SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(res) <= 32) {
        last_error_ = "Failed to launch REACControlPanel.exe";
        return ASE_HWMalfunction;
    }
    return ASE_OK;
}

ASIOError ReacAsioDriver::future(long selector, void* /*opt*/) {
    switch (selector) {
        case kAsioCanTimeInfo:
            return ASE_SUCCESS;
        default:
            return ASE_InvalidParameter;
    }
}

} // namespace reac

#endif // _WIN32
