#pragma once

// Isolated CLUB-style Shaker engine. The CLUB engine has no shaker: this voice is invented in its style.
// Tight studio-machine cabasa/shaker: crisp high-density GranularExciter + focused sheen.
// Pure C++17 DSP depending only on DspPrimitives.h and VoiceBase.h; zero JUCE, zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../../dsp/VoiceBase.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace reza::dsp
{

class Shaker909
{
public:
    /** Filters and envelopes owned by ShakerVoice and passed by reference. */
    struct Shared
    {
        SvfFilter& bpFilter;
        SvfFilter& hpFilter;
        ExpEnv& ampEnv;
        ExpEnv& accentEnv;
    };

    struct TriggerInput
    {
        float decay01;
        float tone01;
        float punch01;
        float velGain;
        float velBright;
        float velDecScale;
        float microDecayScale;
        float microFilterScale;
        float microPitchRatio;
    };

    struct ProcessInput
    {
        float decay01;
        float tone01;
        float punch01;
        float drive01;
        float tuneSt;
    };

    static constexpr float baseFreqHz() noexcept
    {
        return 6200.0f;
    }

    static float computeDecayMs (float decay01) noexcept
    {
        return expRange (decay01, 28.0f, 210.0f);
    }

    static bool isActive (const ExpEnv& ampEnv, const ExpEnv& accentEnv) noexcept
    {
        return ampEnv.isActive() || accentEnv.isActive();
    }

    void prepare (double sr, std::uint32_t voiceSeed) noexcept
    {
        sampleRate = sr;
        grainExciter.prepare (sampleRate, voiceSeed ^ 0x39303947u);
        toneSmooth.prepare (sampleRate, kGlideMs);
        airLp.prepare (sampleRate);
        airLp.setParams (kAirLpHz, 0.74f);
    }

    void reset() noexcept
    {
        grainExciter.reset();
        toneSmooth.snap (0.5f);
        airLp.reset();
        samplesToUpdate = 0;
        grainCenterHz = 7600.0f;
        velGain = 0.0f;
        velBright = 0.0f;
        velDecScale = 1.0f;
        microDecayScale = 1.0f;
        microFilterScale = 1.0f;
        microPitchRatio = 1.0f;
    }

    void trigger (const TriggerInput& in, Shared& shared) noexcept
    {
        const bool wasRinging = shared.ampEnv.isActive();

        velGain = in.velGain;
        velBright = in.velBright;
        velDecScale = in.velDecScale;
        microDecayScale = in.microDecayScale;
        microFilterScale = in.microFilterScale;
        microPitchRatio = in.microPitchRatio;

        const float punch = in.punch01;
        const float decMs = computeDecayMs (in.decay01) * velDecScale * microDecayScale;

        // Characteristic shaker swell-attack: high Punch = crisp maraca attack, low Punch = soft shaker swish
        const float attMs = 3.5f + (1.0f - punch) * 14.0f;

        shared.ampEnv.trigger (attMs, decMs);
        shared.accentEnv.trigger (0.30f, 7.5f + punch * 11.0f);

        if (! wasRinging)
        {
            toneSmooth.snap (in.tone01);
            shared.bpFilter.reset();
            shared.hpFilter.reset();
            airLp.reset();
        }
        samplesToUpdate = 0;
    }

    float process (const ProcessInput& in, Shared& shared) noexcept
    {
        shared.ampEnv.setDecayMs (computeDecayMs (in.decay01) * velDecScale * microDecayScale);

        const float env   = shared.ampEnv.next();
        const float acc   = shared.accentEnv.next();
        const float tone  = in.tone01;
        const float punch = in.punch01;
        const float drive = in.drive01;

        toneSmooth.setTarget (tone);
        const float smTone = toneSmooth.next();

        if (--samplesToUpdate <= 0)
        {
            samplesToUpdate = kUpdateInterval;
            const float tuneRatio = semitonesToRatio (clampf (in.tuneSt, -24.0f, 24.0f)) * microPitchRatio;
            const float smBright  = clampf (0.65f * smTone + 0.35f * velBright, 0.0f, 1.0f);
            const float fScale    = microFilterScale;
            const float maxLp     = std::min (kAirLpHz, static_cast<float> (sampleRate) * 0.42f);

            grainCenterHz = clampf (expRange (smBright, 5600.0f, 10800.0f) * std::sqrt (tuneRatio) * fScale,
                                    3200.0f, std::min (12800.0f, maxLp * 0.90f));
            shared.bpFilter.setParams (clampf (grainCenterHz * 1.05f, 3400.0f, maxLp * 0.95f), 1.20f);
            shared.hpFilter.setParams (clampf (grainCenterHz * 0.58f, 3200.0f, 9500.0f), 0.80f);
            airLp.setParams (clampf (expRange (smBright, 10200.0f, kAirLpHz) * fScale, 6800.0f, maxLp), 0.74f);
        }

        const float pulse = 0.55f + 0.45f * clampf (env * 0.72f + acc * 0.48f, 0.0f, 1.0f);
        GranularExciter::Params gp;
        gp.densityHz      = (3400.0f + 4200.0f * punch) * pulse;
        gp.centerHz       = grainCenterHz;
        gp.q              = 3.0f + 1.5f * smTone;
        gp.freqScatterOct = 0.22f + 0.10f * (1.0f - punch);
        gp.ampVariance    = 0.22f + 0.14f * (1.0f - punch);

        const float grains = grainExciter.next (gp);
        const float cabasa = grains * 0.62f + shared.bpFilter.processBP (grains) * 0.58f;
        const float shaped = airLp.processLP (shared.hpFilter.processHP (cabasa));
        const float tamed  = std::tanh (shaped * 1.35f) * (1.0f / 1.35f);

        const float vca = (env * 0.86f + acc * (0.16f + 0.30f * punch)) * kOutputGain;
        const float sig = tamed * vca * velGain;
        return voiceSatAsym (sig, drive, velBright, 0.06f);
    }

private:
    static constexpr int   kUpdateInterval = 32;
    static constexpr float kGlideMs = 5.0f;
    static constexpr float kAirLpHz = 14800.0f;
    static constexpr float kOutputGain = 1.05f;

    double sampleRate = 44100.0;

    GranularExciter grainExciter;
    SmoothParam toneSmooth;
    SvfFilter airLp;

    float grainCenterHz = 7600.0f;
    int samplesToUpdate = 0;
    float velGain = 0.0f;
    float velBright = 0.0f;
    float velDecScale = 1.0f;
    float microDecayScale = 1.0f;
    float microFilterScale = 1.0f;
    float microPitchRatio = 1.0f;
};

} // namespace reza::dsp
