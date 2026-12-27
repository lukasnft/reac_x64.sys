#include "reac_asio/reac_protocol.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace reac {

uint8_t ComputeControlBlockChecksum(std::span<const uint8_t, kCtrlBlockLen> block) noexcept {
    uint32_t sum = 0;
    for (size_t i = 0; i < kCtrlBlockLen - 1; ++i) {
        sum += block[i];
    }
    return static_cast<uint8_t>((256u - (sum & 0xFFu)) & 0xFFu);
}

bool VerifyControlBlockChecksum(std::span<const uint8_t, kCtrlBlockLen> block) noexcept {
    uint32_t sum = 0;
    for (uint8_t b : block) {
        sum += b;
    }
    return (sum & 0xFFu) == 0u;
}

void StampControlBlockChecksum(std::span<uint8_t, kCtrlBlockLen> block) noexcept {
    block[kCtrlBlockLen - 1] = ComputeControlBlockChecksum(block);
}

DecodedFrameMeta ParseFrameHeader(std::span<const uint8_t> raw_packet) noexcept {
    DecodedFrameMeta meta{};
    if (raw_packet.size() < kEthHeaderLen) {
        return meta;
    }

    size_t l2_off = 0;
    uint16_t ethertype = static_cast<uint16_t>((uint16_t(raw_packet[12]) << 8) | raw_packet[13]);
    if (ethertype == kEtherTypeVlan) {
        if (raw_packet.size() < kEthHeaderLen + kVlanTagLen) {
            return meta;
        }
        meta.has_vlan = true;
        meta.vlan_tci = static_cast<uint16_t>((uint16_t(raw_packet[14]) << 8) | raw_packet[15]);
        l2_off = kVlanTagLen;
        ethertype = static_cast<uint16_t>((uint16_t(raw_packet[16]) << 8) | raw_packet[17]);
    }

    if (ethertype != kEtherTypeReac) {
        return meta;
    }

    const size_t payload_len = raw_packet.size() - l2_off;
    if (payload_len < kFrameOverhead + 2 * kBytesPerChannel) {
        return meta;
    }

    // Handle optional 2-byte or 4-byte Ethernet FCS capture residue (e.g. 1494 B or 1496 B instead of 1492 B)
    size_t clean_len = payload_len;
    const size_t rem = (clean_len - kFrameOverhead) % kBytesPerChannel;
    if (rem == 2) {
        clean_len -= 2;
    } else if (rem == 4 && clean_len >= kFrameOverhead + 2 * kBytesPerChannel + 4) {
        const size_t candidate_end = l2_off + (clean_len - 4) - kEndMarkerLen;
        if (raw_packet[candidate_end] == kEndMarker0 && raw_packet[candidate_end + 1] == kEndMarker1) {
            clean_len -= 4;
        }
    }

    if ((clean_len - kFrameOverhead) % kBytesPerChannel != 0) {
        return meta;
    }

    const size_t n_ch = (clean_len - kFrameOverhead) / kBytesPerChannel;
    if (n_ch < 2 || n_ch > kMaxChannels || (n_ch & 1u) != 0) {
        return meta;
    }

    // Validate 0xC2 0xEA end marker at exact frame end
    const uint8_t* f = raw_packet.data();
    const size_t end_off = l2_off + clean_len - kEndMarkerLen;
    if (f[end_off] != kEndMarker0 || f[end_off + 1] != kEndMarker1) {
        return meta;
    }

    std::memcpy(meta.dst_mac.data(), f + 0, 6);
    std::memcpy(meta.src_mac.data(), f + 6, 6);

    const size_t reac_off = kEthHeaderLen + l2_off;
    meta.l2_offset = l2_off;
    meta.clean_length = clean_len;
    meta.num_channels = static_cast<uint8_t>(n_ch);
    meta.counter = static_cast<uint16_t>(uint16_t(f[reac_off + 0]) | (uint16_t(f[reac_off + 1]) << 8));

    const uint16_t type_word = static_cast<uint16_t>((uint16_t(f[reac_off + 2]) << 8) | f[reac_off + 3]);
    switch (type_word) {
        case 0x0000: meta.frame_type = FrameType::Filler; break;
        case 0xCDEA: meta.frame_type = FrameType::Control; break;
        case 0xCFEA: meta.frame_type = FrameType::MasterAnnounce; break;
        case 0xCEEA: meta.frame_type = FrameType::SplitAnnounce; break;
        case 0xC2EA: meta.frame_type = FrameType::Ending; break;
        default:     meta.frame_type = FrameType::Unknown; break;
    }

    std::span<const uint8_t, kCtrlBlockLen> ctrl_span(f + reac_off + 4, kCtrlBlockLen);
    if (meta.frame_type == FrameType::Filler) {
        meta.checksum_ok = true; // FILLER frames are checksum-exempt
    } else {
        meta.checksum_ok = VerifyControlBlockChecksum(ctrl_span);
    }

    if (meta.frame_type == FrameType::MasterAnnounce && meta.checksum_ok) {
        if (ctrl_span[0] == 0xFF && ctrl_span[1] == 0xFF &&
            ctrl_span[4] == 0x01 && ctrl_span[5] == 0x03) {
            meta.announce.announce_kind = ctrl_span[6];
            std::memcpy(meta.announce.master_mac.data(), ctrl_span.data() + 9, 6);
            meta.announce.total_slots = ctrl_span[15];
            meta.announce.upstream_width = ctrl_span[16];
            meta.announce.pace_code = static_cast<PaceCode>(ctrl_span[17]);
            meta.announce.box_count = static_cast<uint16_t>((uint16_t(ctrl_span[18]) << 8) | ctrl_span[19]);
            meta.announce.valid = true;
        }
    }

    meta.valid = true;
    return meta;
}

void DecodeBraidedAudioToInt32LeftJustified(
    const uint8_t* audio_region,
    size_t n_ch,
    int32_t* const* out_channels,
    size_t out_offset) noexcept {
    const size_t stride = n_ch * kBytesPerSample;

    for (size_t ch = 0; ch < n_ch; ch += 2) {
        const uint8_t* pair_ptr = audio_region + ch * kBytesPerSample;
        int32_t* even_dst = out_channels[ch] ? (out_channels[ch] + out_offset) : nullptr;
        int32_t* odd_dst = (ch + 1 < n_ch && out_channels[ch + 1]) ? (out_channels[ch + 1] + out_offset) : nullptr;

        for (size_t s = 0; s < kSamplesPerPacket; ++s) {
            if (even_dst) {
                const uint32_t u =
                    (static_cast<uint32_t>(pair_ptr[3]) << 8) |
                    (static_cast<uint32_t>(pair_ptr[0]) << 16) |
                    (static_cast<uint32_t>(pair_ptr[1]) << 24);
                even_dst[s] = static_cast<int32_t>(u);
            }
            if (odd_dst) {
                const uint32_t u =
                    (static_cast<uint32_t>(pair_ptr[4]) << 8) |
                    (static_cast<uint32_t>(pair_ptr[5]) << 16) |
                    (static_cast<uint32_t>(pair_ptr[2]) << 24);
                odd_dst[s] = static_cast<int32_t>(u);
            }
            pair_ptr += stride;
        }
    }
}

void DecodeBraidedAudioToInt24Packed(
    const uint8_t* audio_region,
    size_t n_ch,
    uint8_t* const* out_channels,
    size_t out_sample_offset) noexcept {
    const size_t stride = n_ch * kBytesPerSample;

    for (size_t ch = 0; ch < n_ch; ch += 2) {
        const uint8_t* pair_ptr = audio_region + ch * kBytesPerSample;
        uint8_t* even_dst = out_channels[ch] ? (out_channels[ch] + out_sample_offset * 3) : nullptr;
        uint8_t* odd_dst = (ch + 1 < n_ch && out_channels[ch + 1]) ? (out_channels[ch + 1] + out_sample_offset * 3) : nullptr;

        for (size_t s = 0; s < kSamplesPerPacket; ++s) {
            if (even_dst) {
                even_dst[s * 3 + 0] = pair_ptr[3];
                even_dst[s * 3 + 1] = pair_ptr[0];
                even_dst[s * 3 + 2] = pair_ptr[1];
            }
            if (odd_dst) {
                odd_dst[s * 3 + 0] = pair_ptr[4];
                odd_dst[s * 3 + 1] = pair_ptr[5];
                odd_dst[s * 3 + 2] = pair_ptr[2];
            }
            pair_ptr += stride;
        }
    }
}

void EncodeInt32LeftJustifiedToBraidedAudio(
    const int32_t* const* in_channels,
    size_t in_offset,
    size_t n_ch,
    uint8_t* audio_region) noexcept {
    const size_t stride = n_ch * kBytesPerSample;

    for (size_t ch = 0; ch < n_ch; ch += 2) {
        uint8_t* pair_ptr = audio_region + ch * kBytesPerSample;
        const int32_t* even_src = in_channels[ch] ? (in_channels[ch] + in_offset) : nullptr;
        const int32_t* odd_src = (ch + 1 < n_ch && in_channels[ch + 1]) ? (in_channels[ch + 1] + in_offset) : nullptr;

        for (size_t s = 0; s < kSamplesPerPacket; ++s) {
            const uint32_t ev = even_src ? static_cast<uint32_t>(even_src[s]) : 0u;
            const uint32_t od = odd_src ? static_cast<uint32_t>(odd_src[s]) : 0u;

            pair_ptr[3] = static_cast<uint8_t>((ev >> 8) & 0xFFu);
            pair_ptr[0] = static_cast<uint8_t>((ev >> 16) & 0xFFu);
            pair_ptr[1] = static_cast<uint8_t>((ev >> 24) & 0xFFu);

            pair_ptr[4] = static_cast<uint8_t>((od >> 8) & 0xFFu);
            pair_ptr[5] = static_cast<uint8_t>((od >> 16) & 0xFFu);
            pair_ptr[2] = static_cast<uint8_t>((od >> 24) & 0xFFu);

            pair_ptr += stride;
        }
    }
}

void EncodeInt24PackedToBraidedAudio(
    const uint8_t* const* in_channels,
    size_t in_sample_offset,
    size_t n_ch,
    uint8_t* audio_region) noexcept {
    const size_t stride = n_ch * kBytesPerSample;

    for (size_t ch = 0; ch < n_ch; ch += 2) {
        uint8_t* pair_ptr = audio_region + ch * kBytesPerSample;
        const uint8_t* even_src = in_channels[ch] ? (in_channels[ch] + in_sample_offset * 3) : nullptr;
        const uint8_t* odd_src = (ch + 1 < n_ch && in_channels[ch + 1]) ? (in_channels[ch + 1] + in_sample_offset * 3) : nullptr;

        for (size_t s = 0; s < kSamplesPerPacket; ++s) {
            if (even_src) {
                pair_ptr[3] = even_src[s * 3 + 0];
                pair_ptr[0] = even_src[s * 3 + 1];
                pair_ptr[1] = even_src[s * 3 + 2];
            } else {
                pair_ptr[3] = pair_ptr[0] = pair_ptr[1] = 0;
            }
            if (odd_src) {
                pair_ptr[4] = odd_src[s * 3 + 0];
                pair_ptr[5] = odd_src[s * 3 + 1];
                pair_ptr[2] = odd_src[s * 3 + 2];
            } else {
                pair_ptr[4] = pair_ptr[5] = pair_ptr[2] = 0;
            }
            pair_ptr += stride;
        }
    }
}

size_t BuildReacFrameHeaderAndTrailer(
    uint8_t* frame_buf,
    size_t frame_buf_cap,
    std::span<const uint8_t, 6> dst_mac,
    std::span<const uint8_t, 6> src_mac,
    uint16_t counter,
    FrameType type,
    std::span<const uint8_t, kCtrlBlockLen> control_block,
    size_t n_ch) noexcept {
    if (n_ch < 2 || n_ch > kMaxChannels || (n_ch & 1u) != 0) {
        return 0;
    }
    const size_t total_len = kFrameOverhead + n_ch * kBytesPerChannel;
    if (frame_buf_cap < total_len) {
        return 0;
    }

    std::memcpy(frame_buf + 0, dst_mac.data(), 6);
    std::memcpy(frame_buf + 6, src_mac.data(), 6);
    frame_buf[12] = static_cast<uint8_t>((kEtherTypeReac >> 8) & 0xFFu);
    frame_buf[13] = static_cast<uint8_t>(kEtherTypeReac & 0xFFu);
    frame_buf[14] = static_cast<uint8_t>(counter & 0xFFu);
    frame_buf[15] = static_cast<uint8_t>((counter >> 8) & 0xFFu);

    const uint16_t tw = static_cast<uint16_t>(type);
    frame_buf[16] = static_cast<uint8_t>((tw >> 8) & 0xFFu);
    frame_buf[17] = static_cast<uint8_t>(tw & 0xFFu);

    std::memcpy(frame_buf + kCtrlBlockOffset, control_block.data(), kCtrlBlockLen);
    if (type != FrameType::Filler) {
        std::span<uint8_t, kCtrlBlockLen> out_ctrl(frame_buf + kCtrlBlockOffset, kCtrlBlockLen);
        StampControlBlockChecksum(out_ctrl);
    }

    frame_buf[total_len - 2] = kEndMarker0;
    frame_buf[total_len - 1] = kEndMarker1;
    return total_len;
}

std::array<uint8_t, kCtrlBlockLen> MakeSlaveCommitReportBlock(size_t in_channels, size_t out_channels) noexcept {
    std::array<uint8_t, kCtrlBlockLen> b{};
    b[0] = 0x01; // session class
    b[1] = 0x03; // FIRST | LAST
    b[2] = 0x00;
    b[3] = 0x10; // rec_len = 16
    b[4] = 0x82; // state-4 commit report (bit 7 = box/slave reply)
    // 12 inventory cells (4 channels per cell): 0x02=input, 0x01=output, 0x03=absent
    size_t in_cells = std::min<size_t>(12, (in_channels + 3) / 4);
    size_t out_cells = std::min<size_t>(12 - in_cells, (out_channels + 3) / 4);
    for (size_t i = 0; i < 12; ++i) {
        if (i < in_cells) {
            b[5 + i] = 0x02;
        } else if (i < in_cells + out_cells) {
            b[5 + i] = 0x01;
        } else {
            b[5 + i] = 0x03;
        }
    }
    StampControlBlockChecksum(b);
    return b;
}

std::array<uint8_t, kCtrlBlockLen> MakeSlaveHeartbeatBlock() noexcept {
    std::array<uint8_t, kCtrlBlockLen> b{};
    b[0] = 0x01; // session class
    b[1] = 0x03; // FIRST | LAST
    b[2] = 0x00;
    b[3] = 0x01; // rec_len = 1
    b[4] = 0x81; // link-check ack
    StampControlBlockChecksum(b);
    return b;
}

std::array<uint8_t, kCtrlBlockLen> MakeMasterAnnounceBlock(
    std::span<const uint8_t, 6> master_mac,
    uint8_t total_slots,
    uint8_t upstream_width,
    PaceCode pace_code,
    uint16_t box_count) noexcept {
    std::array<uint8_t, kCtrlBlockLen> b{};
    b[0] = 0xFF;
    b[1] = 0xFF;
    b[2] = 0x01;
    b[3] = 0x00;
    b[4] = 0x01;
    b[5] = 0x03;
    b[6] = 0x0D; // primary announce
    b[7] = 0x01;
    b[8] = 0x04;
    std::memcpy(b.data() + 9, master_mac.data(), 6);
    b[15] = total_slots;
    b[16] = upstream_width;
    b[17] = static_cast<uint8_t>(pace_code);
    b[18] = static_cast<uint8_t>((box_count >> 8) & 0xFFu);
    b[19] = static_cast<uint8_t>(box_count & 0xFFu);
    StampControlBlockChecksum(b);
    return b;
}

SampleRate InferSampleRateFromPps(double pps) noexcept {
    if (pps <= 0.0) {
        return SampleRate::Unknown;
    }
    const double d44 = std::abs(pps - 3675.0);
    const double d48 = std::abs(pps - 4000.0);
    const double d96 = std::abs(pps - 8000.0);
    if (d96 < 500.0 && d96 <= d48) {
        return SampleRate::Rate96000;
    }
    if (d44 < 160.0 && d44 < d48) {
        return SampleRate::Rate44100;
    }
    if (d48 < 300.0) {
        return SampleRate::Rate48000;
    }
    return SampleRate::Unknown;
}

} // namespace reac
