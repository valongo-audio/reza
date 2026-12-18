#pragma once

// Lock-free per-voice peak meters and watched-voice oscilloscope ring buffer.
// Pure C++17, zero JUCE dependency, zero allocations, zero locks in audio path.

#include "../RezaParams.h"
#include "DspPrimitives.h"
#include "ScopeRingBuffer.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>

namespace reza::dsp
{

/** Aggregates per-voice atomic peak metering and live watched-voice oscilloscope capture. */
class MeterBank
{
public:
    void prepare (double sr) noexcept
    {
        scopeRing.setSampleRate (sr);
    }

    void reset() noexcept
    {
        for (auto& p : voicePeaks)
            p.store (0.0f, std::memory_order_relaxed);
        for (auto& g : voiceGainReductionDb)
            g.store (0.0f, std::memory_order_relaxed);

        scopeRing.reset();
        lastScopeVoice = scopeRing.getWatchedVoice();
    }

    /** Syncs watched scope voice at the start of a sample tick, resetting the ring buffer on voice change. */
    int syncScopeVoice() noexcept
    {
        const int scopeVoice = scopeRing.getWatchedVoice();
        if (scopeVoice != lastScopeVoice)
        {
            scopeRing.reset();
            lastScopeVoice = scopeVoice;
        }
        return scopeVoice;
    }

    /** Records post-fader mono level for voice `v` into its peak meter and (if watched) the oscilloscope ring buffer. */
    void recordVoiceSample (int v, float postLevel, int scopeVoice) noexcept
    {
        updatePeak (voicePeaks[static_cast<std::size_t> (v)], std::fabs (postLevel));
        if (v == scopeVoice)
            scopeRing.push (sanitize (postLevel));
    }

    /** Records the compressor gain reduction (dB, >= 0) of voice `v`, keeping the largest value until it is consumed. */
    void recordVoiceGainReduction (int v, float grDb) noexcept
    {
        updatePeak (voiceGainReductionDb[static_cast<std::size_t> (v)], grDb);
    }

    /** Peak-hold gain reduction in dB since the last consume (read-only; the GUI timer calls consume). */
    float getVoiceGainReductionDb (int voiceIndex) const noexcept
    {
        if (voiceIndex < 0 || voiceIndex >= kNumVoices)
            return 0.0f;
        return voiceGainReductionDb[static_cast<std::size_t> (voiceIndex)].load (std::memory_order_relaxed);
    }

    float consumeVoiceGainReductionDb (int voiceIndex) noexcept
    {
        if (voiceIndex < 0 || voiceIndex >= kNumVoices)
            return 0.0f;
        return voiceGainReductionDb[static_cast<std::size_t> (voiceIndex)].exchange (0.0f, std::memory_order_relaxed);
    }

    float getVoicePeak (int voiceIndex) const noexcept
    {
        if (voiceIndex < 0 || voiceIndex >= kNumVoices)
            return 0.0f;
        return voicePeaks[static_cast<std::size_t> (voiceIndex)].load (std::memory_order_relaxed);
    }

    float consumeVoicePeak (int voiceIndex) noexcept
    {
        if (voiceIndex < 0 || voiceIndex >= kNumVoices)
            return 0.0f;
        return voicePeaks[static_cast<std::size_t> (voiceIndex)].exchange (0.0f, std::memory_order_relaxed);
    }

    void setScopeVoice (int voiceIndex) noexcept { scopeRing.setWatchedVoice (voiceIndex); }
    int getScopeVoice() const noexcept { return scopeRing.getWatchedVoice(); }
    std::size_t readScopeSamples (float* dest, std::size_t count) const noexcept { return scopeRing.readLatest (dest, count); }
    double getScopeSampleRate() const noexcept { return scopeRing.getSampleRate(); }

private:
    static void updatePeak (std::atomic<float>& atom, float val) noexcept
    {
        float prev = atom.load (std::memory_order_relaxed);
        while (val > prev && ! atom.compare_exchange_weak (prev, val, std::memory_order_relaxed))
        {
        }
    }

    std::array<std::atomic<float>, kNumVoices> voicePeaks {};
    std::array<std::atomic<float>, kNumVoices> voiceGainReductionDb {}; // ChannelComp gain reduction, peak-hold
    ScopeRingBuffer scopeRing;
    int lastScopeVoice = 0;
};

} // namespace reza::dsp
