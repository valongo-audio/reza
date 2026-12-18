#pragma once

// Lock-free, allocation-free SPSC ring buffer for the live voice oscilloscope.
// Pure C++17, zero JUCE dependency, safe for real-time audio thread writes and UI thread reads.

#include "../RezaParams.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace reza::dsp
{

class ScopeRingBuffer
{
public:
    static constexpr std::size_t kCapacity = 2048;
    static constexpr std::uint32_t kMask = static_cast<std::uint32_t> (kCapacity - 1);

    static_assert ((kCapacity & (kCapacity - 1)) == 0, "ScopeRingBuffer capacity must be a power of two");

    ScopeRingBuffer() noexcept
    {
        reset();
    }

    void setSampleRate (double sr) noexcept
    {
        sampleRate.store (sr > 1000.0 ? sr : 44100.0, std::memory_order_relaxed);
    }

    double getSampleRate() const noexcept
    {
        return sampleRate.load (std::memory_order_relaxed);
    }

    void setWatchedVoice (int voiceIndex) noexcept
    {
        const int clamped = std::clamp (voiceIndex, 0, kNumVoices - 1);
        watchedVoice.store (clamped, std::memory_order_release);
    }

    int getWatchedVoice() const noexcept
    {
        return watchedVoice.load (std::memory_order_acquire);
    }

    void reset() noexcept
    {
        for (auto& s : samples)
            s.store (0.0f, std::memory_order_relaxed);
        writeIndex.store (0u, std::memory_order_release);
    }

    /** Audio thread ONLY (lock-free, alloc-free): pushes one mono sample of the watched voice. */
    void push (float sample) noexcept
    {
        const float clean = std::isfinite (sample) ? sample : 0.0f;
        const std::uint32_t idx = writeIndex.load (std::memory_order_relaxed);
        samples[idx & kMask].store (clean, std::memory_order_relaxed);
        writeIndex.store (idx + 1u, std::memory_order_release);
    }

    /**
     * UI/non-audio thread: copies the latest `count` samples (oldest to newest) into `dest`.
     * Returns the number of samples copied (up to kCapacity).
     */
    std::size_t readLatest (float* dest, std::size_t count) const noexcept
    {
        if (dest == nullptr || count == 0)
            return 0;

        const std::size_t n = std::min (count, kCapacity);
        const std::uint32_t w = writeIndex.load (std::memory_order_acquire);
        const std::uint32_t start = w - static_cast<std::uint32_t> (n);

        for (std::size_t i = 0; i < n; ++i)
        {
            const std::uint32_t idx = (start + static_cast<std::uint32_t> (i)) & kMask;
            const float s = samples[idx].load (std::memory_order_relaxed);
            dest[i] = std::isfinite (s) ? s : 0.0f;
        }
        return n;
    }

    std::uint32_t getWriteIndex() const noexcept
    {
        return writeIndex.load (std::memory_order_acquire);
    }

private:
    std::array<std::atomic<float>, kCapacity> samples {};
    std::atomic<std::uint32_t> writeIndex { 0u };
    std::atomic<int> watchedVoice { 0 };
    std::atomic<double> sampleRate { 44100.0 };
};

} // namespace reza::dsp
