#pragma once

#include <atomic>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <type_traits>

namespace reac {

// Cache-line size for false-sharing prevention on RT audio & Npcap MMCSS threads
#ifdef __cpp_lib_hardware_interference_size
inline constexpr size_t kCacheLineSize = std::hardware_destructive_interference_size;
#else
inline constexpr size_t kCacheLineSize = 64;
#endif

// Wait-free, lock-free Single-Producer Single-Consumer (SPSC) Ring Buffer.
// Capacity must be a power of 2; usable slots = Capacity - 1.
template <typename T, size_t Capacity>
class SpscRingBuffer {
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of 2");
    static_assert(Capacity >= 2, "Capacity must be >= 2");
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable for RT safety");

public:
    SpscRingBuffer() noexcept = default;
    SpscRingBuffer(const SpscRingBuffer&) = delete;
    SpscRingBuffer& operator=(const SpscRingBuffer&) = delete;

    void reset() noexcept {
        head_.store(0, std::memory_order_relaxed);
        tail_.store(0, std::memory_order_relaxed);
    }

    [[nodiscard]] size_t capacity() const noexcept {
        return Capacity - 1;
    }

    [[nodiscard]] size_t size_approx() const noexcept {
        const size_t h = head_.load(std::memory_order_acquire);
        const size_t t = tail_.load(std::memory_order_acquire);
        return (h - t) & kMask;
    }

    [[nodiscard]] bool push(const T& item) noexcept {
        const size_t h = head_.load(std::memory_order_relaxed);
        const size_t next_h = (h + 1) & kMask;
        if (next_h == tail_.load(std::memory_order_acquire)) {
            return false; // full
        }
        buffer_[h] = item;
        head_.store(next_h, std::memory_order_release);
        return true;
    }

    [[nodiscard]] bool pop(T& out) noexcept {
        const size_t t = tail_.load(std::memory_order_relaxed);
        if (t == head_.load(std::memory_order_acquire)) {
            return false; // empty
        }
        out = buffer_[t];
        tail_.store((t + 1) & kMask, std::memory_order_release);
        return true;
    }

    // Batch push/pop for multi-sample audio blocks
    size_t push_batch(const T* items, size_t count) noexcept {
        size_t h = head_.load(std::memory_order_relaxed);
        const size_t t = tail_.load(std::memory_order_acquire);
        const size_t free_slots = (t - h - 1) & kMask;
        const size_t to_write = (count < free_slots) ? count : free_slots;
        for (size_t i = 0; i < to_write; ++i) {
            buffer_[(h + i) & kMask] = items[i];
        }
        head_.store((h + to_write) & kMask, std::memory_order_release);
        return to_write;
    }

    size_t pop_batch(T* out, size_t count) noexcept {
        size_t t = tail_.load(std::memory_order_relaxed);
        const size_t h = head_.load(std::memory_order_acquire);
        const size_t avail = (h - t) & kMask;
        const size_t to_read = (count < avail) ? count : avail;
        for (size_t i = 0; i < to_read; ++i) {
            out[i] = buffer_[(t + i) & kMask];
        }
        tail_.store((t + to_read) & kMask, std::memory_order_release);
        return to_read;
    }

private:
    static constexpr size_t kMask = Capacity - 1;

    alignas(kCacheLineSize) std::atomic<size_t> head_{0};
    alignas(kCacheLineSize) std::atomic<size_t> tail_{0};
    alignas(kCacheLineSize) std::array<T, Capacity> buffer_{};
};

// Fixed-size 40-channel x 12-sample REAC audio block passed through SPSC ring buffers
struct alignas(64) ReacAudioBlock {
    uint16_t sequence = 0;
    uint32_t sample_rate = 48000;
    uint8_t  channels = 40;
    // Planar [channel][sample], left-justified 24-bit in int32_t (s24 << 8)
    std::array<std::array<int32_t, 12>, 40> pcm{};
};

} // namespace reac
