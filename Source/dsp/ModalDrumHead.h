#pragma once

// Sine modes of a struck drum head; used by the 808 snare shell modes.
// Pure C++17 DSP (zero JUCE dependency, zero allocations, sample-rate agnostic).

#include "DspPrimitives.h"

namespace reza::dsp
{

/**
 * One oscillator and one envelope per mode, and never two oscillators on the same frequency.
 *
 * The weight of a mode lives in its envelope peak, so a new hit re-charges a ringing mode from its current level
 * and a different hit position or velocity cannot step its gain.
 */
template <int kNumModes>
class ModalDrumHead
{
public:
    static constexpr float kMaxPeak = 1.24f;         // Cap of a re-charged mode, relative to its weight.
    static constexpr float kMinDecayMs = 5.0f;
    static constexpr float kMaxHzRatio = 0.44f;      // Highest mode frequency, as a fraction of the sample rate.

    /** `startPhaseStep`: turns between the starting phases of consecutive modes (they set the peak of the first hit). */
    void prepare (double sr, float startPhaseStep) noexcept
    {
        phaseStep = startPhaseStep;
        const double safeSr = sr > 1000.0 ? sr : 44100.0;
        maxHz = static_cast<float> (safeSr) * kMaxHzRatio;
        for (auto& o : oscs)
            o.prepare (safeSr);
        for (auto& e : envs)
            e.prepare (safeSr);
        reset();
    }

    void reset() noexcept
    {
        restartPhases();
        for (auto& e : envs)
            e.reset();
    }

    /** Puts every mode back on its starting phase. Only for a silent head: it would click on a ringing one. */
    void restartPhases() noexcept
    {
        for (int i = 0; i < kNumModes; ++i)
            oscs[static_cast<std::size_t> (i)].reset (static_cast<float> (i) * phaseStep);
    }

    void strike (int mode, float attackMs, float decayMs, float velAmp, float weight, float headroom) noexcept
    {
        envs[static_cast<std::size_t> (mode)].recharge (attackMs, std::max (kMinDecayMs, decayMs), velAmp * weight,
                                                        headroom, kMaxPeak * weight);
    }

    void setDecayMs (int mode, float decayMs) noexcept
    {
        envs[static_cast<std::size_t> (mode)].setDecayMs (std::max (kMinDecayMs, decayMs));
    }

    /** Next sample of one mode; `extraEnv` is added to its own envelope on the same oscillator. */
    float next (int mode, float hz, float extraEnv = 0.0f) noexcept
    {
        const auto i = static_cast<std::size_t> (mode);
        if (! envs[i].isActive() && extraEnv <= 0.0f)
            return 0.0f;
        const float level = envs[i].next() + extraEnv;
        return oscs[i].nextSine (clampf (hz, 18.0f, maxHz)) * level;
    }

    float level (int mode) const noexcept { return envs[static_cast<std::size_t> (mode)].current(); }

    bool isActive() const noexcept
    {
        for (const auto& e : envs)
            if (e.isActive())
                return true;
        return false;
    }

    /** Rescales the ring so that a gain change downstream continues without a step. */
    void scaleState (float gain) noexcept
    {
        for (auto& e : envs)
            e.scaleState (gain);
    }

private:
    float maxHz = 44100.0f * kMaxHzRatio;
    float phaseStep = 0.0f;
    std::array<PolyBlepOsc, static_cast<std::size_t> (kNumModes)> oscs {};
    std::array<ExpEnv, static_cast<std::size_t> (kNumModes)> envs {};
};

} // namespace reza::dsp
