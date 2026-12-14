#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace reac {

// ---- REAC Layer-2 Wire Constants (Verified against freereac/reac-protocol & hardware captures) ----
inline constexpr uint16_t kEtherTypeReac      = 0x8819;
inline constexpr uint16_t kEtherTypeVlan      = 0x8100;
inline constexpr size_t   kEthHeaderLen       = 14;
inline constexpr size_t   kVlanTagLen         = 4;
inline constexpr size_t   kReacHeaderLen      = 36; // 2 counter + 2 type + 32 control_block
inline constexpr size_t   kL2HeaderLen        = kEthHeaderLen + kReacHeaderLen; // 50 bytes
inline constexpr size_t   kEndMarkerLen       = 2;
inline constexpr size_t   kFrameOverhead      = kL2HeaderLen + kEndMarkerLen;    // 52 bytes
inline constexpr size_t   kMaxChannels        = 40;
inline constexpr size_t   kSamplesPerPacket   = 12; // Rate-invariant: 12 samples/frame @ 44.1/48/96k
inline constexpr size_t   kBytesPerSample     = 3;  // 24-bit linear PCM
inline constexpr size_t   kBytesPerChannel    = kSamplesPerPacket * kBytesPerSample; // 36 bytes
inline constexpr size_t   kAudioBytes40Ch     = kMaxChannels * kBytesPerChannel;     // 1440 bytes
inline constexpr size_t   kFrameBytes40Ch     = kFrameOverhead + kAudioBytes40Ch;    // 1492 bytes
inline constexpr size_t   kFrameBytesMaxCap   = kFrameBytes40Ch + kVlanTagLen + 4;   // 1500 bytes (VLAN + FCS residue)

inline constexpr uint8_t  kEndMarker0         = 0xC2;
inline constexpr uint8_t  kEndMarker1         = 0xEA;

inline constexpr size_t   kCtrlBlockOffset    = 18;
inline constexpr size_t   kCtrlBlockLen       = 32;
inline constexpr size_t   kLinkCheckFrames    = 600; // Master/Box link-check timeout budget in frames

inline constexpr std::array<uint8_t, 6> kBroadcastMac = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
inline constexpr std::array<uint8_t, 6> kDefaultSlaveMac = {0x00, 0x40, 0xAB, 0xC4, 0x80, 0xF6};

enum class FrameType : uint16_t {
    Filler         = 0x0000,
    Control        = 0xCDEA,
    MasterAnnounce = 0xCFEA,
    SplitAnnounce  = 0xCEEA,
    Ending         = 0xC2EA,
    Unknown        = 0xFFFF
};

enum class SampleRate : uint32_t {
    Unknown = 0,
    Rate44100 = 44100,
    Rate48000 = 48000,
    Rate96000 = 96000
};

enum class PaceCode : uint8_t {
    Rate48k   = 0x00,
    Rate96k   = 0x01,
    Rate44k1  = 0x02,
    Unknown   = 0xFF
};

enum class SlaveState : uint8_t {
    Listening = 0,     // Waiting for M-5000C MasterAnnounce / Master traffic
    Joining,           // Sending initial commit report + join control frames
    Streaming          // Locked to Master clock; bidirectional 40ch audio + 1Hz keep-alive
};

struct MasterAnnounceInfo {
    std::array<uint8_t, 6> master_mac{};
    uint8_t announce_kind = 0;   // 0x0D = primary announce, 0x0A = split response
    uint8_t total_slots = 0;     // 0x28 (40) on console
    uint8_t upstream_width = 0;  // 0x08 / 0x10 / 0x20 / 0x28
    PaceCode pace_code = PaceCode::Unknown;
    uint16_t box_count = 0;
    bool valid = false;
};

struct DecodedFrameMeta {
    bool valid = false;
    bool has_vlan = false;
    uint16_t vlan_tci = 0;
    size_t l2_offset = 0;        // 0 if untagged, 4 if 802.1Q tagged
    size_t clean_length = 0;     // frame length excluding FCS capture residue
    uint8_t num_channels = 0;    // 2..40 even
    std::array<uint8_t, 6> dst_mac{};
    std::array<uint8_t, 6> src_mac{};
    uint16_t counter = 0;
    FrameType frame_type = FrameType::Unknown;
    bool checksum_ok = false;
    MasterAnnounceInfo announce{};
};

constexpr uint32_t PacketsPerSecondForRate(SampleRate sr) noexcept {
    switch (sr) {
        case SampleRate::Rate44100: return 3675;
        case SampleRate::Rate48000: return 4000;
        case SampleRate::Rate96000: return 8000;
        default: return 0;
    }
}

constexpr SampleRate SampleRateFromPaceCode(uint8_t code) noexcept {
    switch (code) {
        case 0x00: return SampleRate::Rate48000;
        case 0x01: return SampleRate::Rate96000;
        case 0x02: return SampleRate::Rate44100;
        default: return SampleRate::Unknown;
    }
}

constexpr PaceCode PaceCodeFromSampleRate(SampleRate sr) noexcept {
    switch (sr) {
        case SampleRate::Rate48000: return PaceCode::Rate48k;
        case SampleRate::Rate96000: return PaceCode::Rate96k;
        case SampleRate::Rate44100: return PaceCode::Rate44k1;
        default: return PaceCode::Unknown;
    }
}

constexpr uint16_t SequenceDelta(uint16_t current, uint16_t previous) noexcept {
    return static_cast<uint16_t>((current - previous - 1u) & 0xFFFFu);
}

// Compute 8-bit modular checksum over control block data[0..31]
uint8_t ComputeControlBlockChecksum(std::span<const uint8_t, kCtrlBlockLen> block) noexcept;
bool VerifyControlBlockChecksum(std::span<const uint8_t, kCtrlBlockLen> block) noexcept;
void StampControlBlockChecksum(std::span<uint8_t, kCtrlBlockLen> block) noexcept;

// Parse Ethernet II + REAC header, strip optional 802.1Q VLAN and 2-byte FCS capture residue,
// validate end marker 0xC2 0xEA and control block checksum.
DecodedFrameMeta ParseFrameHeader(std::span<const uint8_t> raw_packet) noexcept;

// Decode 12 samples x n_ch braided 24-bit PCM into planar int32_t (left-justified 24-in-32: value << 8)
// out_channels must have at least n_ch pointers, each pointing to kSamplesPerPacket (12) int32_t slots.
void DecodeBraidedAudioToInt32LeftJustified(
    const uint8_t* audio_region,
    size_t n_ch,
    int32_t* const* out_channels,
    size_t out_offset = 0) noexcept;

// Decode 12 samples x n_ch braided 24-bit PCM into planar packed 24-bit little-endian (3 bytes/sample).
void DecodeBraidedAudioToInt24Packed(
    const uint8_t* audio_region,
    size_t n_ch,
    uint8_t* const* out_channels,
    size_t out_sample_offset = 0) noexcept;

// Encode 12 samples x n_ch planar int32_t (left-justified 24-in-32) into braided REAC audio region.
void EncodeInt32LeftJustifiedToBraidedAudio(
    const int32_t* const* in_channels,
    size_t in_offset,
    size_t n_ch,
    uint8_t* audio_region) noexcept;

// Encode 12 samples x n_ch planar packed 24-bit little-endian into braided REAC audio region.
void EncodeInt24PackedToBraidedAudio(
    const uint8_t* const* in_channels,
    size_t in_sample_offset,
    size_t n_ch,
    uint8_t* audio_region) noexcept;

// Build a complete REAC Ethernet frame (52 + n_ch * 36 bytes) with sequence counter,
// frame type, optional 32-byte control block (checksummed if non-FILLER), and 0xC2 0xEA end marker.
size_t BuildReacFrameHeaderAndTrailer(
    uint8_t* frame_buf,
    size_t frame_buf_cap,
    std::span<const uint8_t, 6> dst_mac,
    std::span<const uint8_t, 6> src_mac,
    uint16_t counter,
    FrameType type,
    std::span<const uint8_t, kCtrlBlockLen> control_block,
    size_t n_ch) noexcept;

// Build Slave -> Master 32-byte control blocks:
// 1. State-4 commit report (0x01 0x03 0x00 0x10 0x82 + 40ch inventory)
std::array<uint8_t, kCtrlBlockLen> MakeSlaveCommitReportBlock(size_t in_channels, size_t out_channels) noexcept;
// 2. Link-check heartbeat ack (0x01 0x03 0x00 0x01 0x81)
std::array<uint8_t, kCtrlBlockLen> MakeSlaveHeartbeatBlock() noexcept;
// 3. MasterAnnounce (used by synthetic generator / test fixtures)
std::array<uint8_t, kCtrlBlockLen> MakeMasterAnnounceBlock(
    std::span<const uint8_t, 6> master_mac,
    uint8_t total_slots,
    uint8_t upstream_width,
    PaceCode pace_code,
    uint16_t box_count) noexcept;

// Estimate SampleRate from measured inter-frame packet rate (packets per second)
SampleRate InferSampleRateFromPps(double pps) noexcept;

} // namespace reac
