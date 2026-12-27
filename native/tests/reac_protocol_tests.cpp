#include "reac_asio/reac_protocol.hpp"
#include "reac_asio/spsc_ring_buffer.hpp"

#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

void TestMasterAnnounceAndChecksum() {
    const std::array<uint8_t, 6> master_mac = {0x00, 0x40, 0xAB, 0xC9, 0xCC, 0x03};
    const auto ctrl = reac::MakeMasterAnnounceBlock(
        master_mac, 40, 16, reac::PaceCode::Rate96k, 1);
    assert(reac::VerifyControlBlockChecksum(ctrl));

    std::array<uint8_t, reac::kFrameBytes40Ch> frame{};
    const size_t built = reac::BuildReacFrameHeaderAndTrailer(
        frame.data(), frame.size(),
        reac::kBroadcastMac, master_mac,
        0x1234, reac::FrameType::MasterAnnounce, ctrl, 40);
    assert(built == 1492);

    const auto meta = reac::ParseFrameHeader(frame);
    assert(meta.valid);
    assert(meta.checksum_ok);
    assert(meta.num_channels == 40);
    assert(meta.counter == 0x1234);
    assert(meta.frame_type == reac::FrameType::MasterAnnounce);
    assert(meta.announce.valid);
    assert(meta.announce.pace_code == reac::PaceCode::Rate96k);
    assert(reac::SampleRateFromPaceCode(static_cast<uint8_t>(meta.announce.pace_code)) == reac::SampleRate::Rate96000);
    assert(meta.announce.master_mac == master_mac);
    assert(meta.announce.box_count == 1);
}

void TestFcsResidueAndVlanParsing() {
    const std::array<uint8_t, 6> master_mac = {0x00, 0x40, 0xAB, 0x01, 0x02, 0x03};
    std::array<uint8_t, reac::kFrameBytes40Ch + 2> residue_frame{};
    std::array<uint8_t, reac::kCtrlBlockLen> zero_ctrl{};
    const size_t built = reac::BuildReacFrameHeaderAndTrailer(
        residue_frame.data(), reac::kFrameBytes40Ch,
        reac::kBroadcastMac, master_mac,
        42, reac::FrameType::Filler, zero_ctrl, 40);
    assert(built == 1492);
    // Append 2-byte FCS capture residue (1494 B total)
    residue_frame[1492] = 0xDE;
    residue_frame[1493] = 0xAD;

    const auto meta = reac::ParseFrameHeader(residue_frame);
    assert(meta.valid);
    assert(meta.clean_length == 1492);
    assert(meta.num_channels == 40);
    assert(meta.counter == 42);
    assert(meta.frame_type == reac::FrameType::Filler);

    // Test 802.1Q VLAN tag (4 B) + 40ch REAC frame (1492 B) + 4-byte trailing FCS = 1500 B
    std::array<uint8_t, reac::kFrameBytes40Ch + reac::kVlanTagLen + 4> vlan_fcs_frame{};
    std::memcpy(vlan_fcs_frame.data(), residue_frame.data(), 12);
    vlan_fcs_frame[12] = 0x81;
    vlan_fcs_frame[13] = 0x00;
    vlan_fcs_frame[14] = 0x00;
    vlan_fcs_frame[15] = 0x0D; // VLAN 13
    std::memcpy(vlan_fcs_frame.data() + 16, residue_frame.data() + 12, reac::kFrameBytes40Ch - 12);
    vlan_fcs_frame[vlan_fcs_frame.size() - 4] = 0x12;
    vlan_fcs_frame[vlan_fcs_frame.size() - 3] = 0x34;
    vlan_fcs_frame[vlan_fcs_frame.size() - 2] = 0x56;
    vlan_fcs_frame[vlan_fcs_frame.size() - 1] = 0x78;

    const auto vlan_meta = reac::ParseFrameHeader(vlan_fcs_frame);
    assert(vlan_meta.valid);
    assert(vlan_meta.has_vlan);
    assert(vlan_meta.l2_offset == 4);
    assert(vlan_meta.vlan_tci == 13);
    assert(vlan_meta.clean_length == 1492);
    assert(vlan_meta.num_channels == 40);
    assert(vlan_meta.counter == 42);
}

void TestBraidRoundTripInt32AndInt24() {
    std::array<std::array<int32_t, 12>, 40> src_pcm{};
    std::array<std::array<int32_t, 12>, 40> dst_pcm{};
    const int32_t* src_ptrs[40]{};
    int32_t* dst_ptrs[40]{};

    for (size_t ch = 0; ch < 40; ++ch) {
        src_ptrs[ch] = src_pcm[ch].data();
        dst_ptrs[ch] = dst_pcm[ch].data();
        for (size_t s = 0; s < 12; ++s) {
            // 24-bit signed value left-justified in int32_t (low 8 bits = 0)
            const int32_t val24 = static_cast<int32_t>(((ch * 31337 + s * 997) % 16000000) - 8000000);
            src_pcm[ch][s] = static_cast<int32_t>(static_cast<uint32_t>(val24) << 8);
        }
    }

    std::array<uint8_t, reac::kAudioBytes40Ch> wire_audio{};
    reac::EncodeInt32LeftJustifiedToBraidedAudio(src_ptrs, 0, 40, wire_audio.data());
    reac::DecodeBraidedAudioToInt32LeftJustified(wire_audio.data(), 40, dst_ptrs, 0);

    for (size_t ch = 0; ch < 40; ++ch) {
        for (size_t s = 0; s < 12; ++s) {
            assert(src_pcm[ch][s] == dst_pcm[ch][s]);
        }
    }

    // Verify exact even/odd braid byte offsets at s=0, ch=0 & ch=1
    // ch=0: val = 0xAABBCC00 -> lo=0xCC, mid=0xBB, hi=0xAA -> wire[3]=0xCC, wire[0]=0xBB, wire[1]=0xAA
    // ch=1: val = 0x11223300 -> lo=0x33, mid=0x22, hi=0x11 -> wire[4]=0x33, wire[5]=0x22, wire[2]=0x11
    std::array<std::array<int32_t, 12>, 2> pair_in{};
    pair_in[0][0] = static_cast<int32_t>(0xAABBCC00u);
    pair_in[1][0] = static_cast<int32_t>(0x11223300u);
    const int32_t* pair_ptrs[2] = {pair_in[0].data(), pair_in[1].data()};
    std::array<uint8_t, 2 * 36> pair_wire{};
    reac::EncodeInt32LeftJustifiedToBraidedAudio(pair_ptrs, 0, 2, pair_wire.data());
    assert(pair_wire[0] == 0xBB);
    assert(pair_wire[1] == 0xAA);
    assert(pair_wire[2] == 0x11);
    assert(pair_wire[3] == 0xCC);
    assert(pair_wire[4] == 0x33);
    assert(pair_wire[5] == 0x22);
}

void TestSpscRingBufferWraparound() {
    reac::SpscRingBuffer<reac::ReacAudioBlock, 16> ring;
    assert(ring.capacity() == 15);
    for (uint16_t i = 0; i < 15; ++i) {
        reac::ReacAudioBlock b{};
        b.sequence = i;
        assert(ring.push(b));
    }
    reac::ReacAudioBlock overflow{};
    assert(!ring.push(overflow));

    for (uint16_t i = 0; i < 15; ++i) {
        reac::ReacAudioBlock out{};
        assert(ring.pop(out));
        assert(out.sequence == i);
    }
    reac::ReacAudioBlock empty{};
    assert(!ring.pop(empty));
}

} // namespace

int main() {
    TestMasterAnnounceAndChecksum();
    TestFcsResidueAndVlanParsing();
    TestBraidRoundTripInt32AndInt24();
    TestSpscRingBufferWraparound();
    std::printf("All REAC C++20 protocol & SPSC ring buffer unit tests PASSED.\n");
    return 0;
}
