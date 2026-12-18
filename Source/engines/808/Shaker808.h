#pragma once

// WARM Maracas engine for the Shaker slot: rising swell -> tiny rounded crest -> crisp dry cutoff
// over band-limited noise. Constants in library/engines/warm.xml. Pure C++17 DSP; zero JUCE, zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../EngineCurve.h"
#include "RezaEngine808Data.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace reza::dsp
{

class Shaker808
{
public:
    struct TriggerInput
    {
        float decay01;
        float tone01;
        float punch01;
        float velGain;
        float velBright;
        float velDecScale;
        float attackScale;
        float decayScale;
        float filterScale;
        float pitchRatioVar;
    };

    struct ProcessInput
    {
        float decay01;
        float tone01;
        float drive01;
        float tuneSt;
    };

    static constexpr float baseFreqHz() noexcept { return kDefaultShaker808Data.baseFreqHz; }

    void setData (const Shaker808Data* newData) noexcept { engineData = newData != nullptr ? newData : &kDefaultShaker808Data; }

    void prepare (double sr, std::uint32_t voiceSeed) noexcept
    {
        sampleRate = sr > 1000.0 ? sr : 44100.0;
        seed = voiceSeed ^ 0x6d613830u;
        noiseGain = std::sqrt (static_cast<float> (sampleRate) / 48000.0f);
        hp.prepare (sampleRate);
        lp.prepare (sampleRate);
        toneSmooth.prepare (sampleRate, engineData->toneSmoothMs);
        reset();
    }

    void reset() noexcept
    {
        noise.seed (seed);
        hp.reset();
        lp.reset();
        toneSmooth.snap (0.5f);
        phase = Phase::Idle;
        envVal = 0.0f;
        risePos = 0.0f;
        riseInc = 1.0f;
        holdSamples = 0;
        cutMul = 0.0f;
        cachedDecay = -1.0f;
        samplesToUpdate = 0;
        velGain = 0.0f;
        velBright = 0.0f;
        velDecScale = 1.0f;
        decayScale = 1.0f;
        filterScale = 1.0f;
        pitchRatioVar = 1.0f;
    }

    void trigger (const TriggerInput& in) noexcept
    {
        const auto& d = *engineData;
        const bool wasActive = isActive();
        velGain = in.velGain;
        velBright = in.velBright;
        velDecScale = in.velDecScale;
        decayScale = in.decayScale;
        filterScale = in.filterScale;
        pitchRatioVar = in.pitchRatioVar;

        // MA808 rising swell (~19 ms at the default Punch) -> short flat crest -> crisp dry cutoff.
        const float attMs = clampf (d.riseMs.eval (in.punch01), 5.0f, 34.0f) * in.attackScale;
        const float attSamples = std::max (1.0f, static_cast<float> (sampleRate) * attMs * 0.001f);
        risePos = 0.0f;
        riseInc = 1.0f / attSamples;
        holdSamples = std::max (1, static_cast<int> (std::lround (sampleRate * d.holdMs * 0.001)));
        envVal = 0.0f;
        phase = Phase::Rise;
        cachedDecay = -1.0f;
        updateCutoff (in.decay01);

        if (! wasActive)
        {
            hp.reset();
            lp.reset();
            toneSmooth.snap (in.tone01);
        }
        samplesToUpdate = 0;
    }

    float process (const ProcessInput& in) noexcept
    {
        const auto& d = *engineData;
        updateCutoff (in.decay01);
        const float env = nextEnv();
        toneSmooth.setTarget (in.tone01);
        const float smTone = toneSmooth.next();

        if (--samplesToUpdate <= 0)
        {
            samplesToUpdate = 32;
            const float tuneRatio = semitonesToRatio (clampf (in.tuneSt, -24.0f, 24.0f)) * pitchRatioVar;
            const float smBright = clampf (0.65f * smTone + 0.35f * velBright, 0.0f, 1.0f);
            // MA808 band: HP ~8.5 kHz -> LP at its 16.2 kHz ceiling at the default Tone.
            const float hpHz = clampf (d.hpHz.eval (smBright) * std::sqrt (tuneRatio) * filterScale, 2000.0f, 11500.0f);
            const float maxLp = std::min (16200.0f, static_cast<float> (sampleRate) * 0.42f);
            const float lpHz = clampf (d.lpHz.eval (smBright) * filterScale, 5500.0f, maxLp);
            hp.setParams (hpHz, d.hpQ);
            lp.setParams (lpHz, d.lpQ);
        }

        const float wn = noise.nextWhite() * noiseGain;
        const float band = lp.processLP (hp.processHP (wn));
        // Gentle transistor/VCA saturation tames extreme random noise spikes.
        const float shaped = std::tanh (band * d.shapeDrive) * (1.0f / d.shapeDrive);
        float sig = shaped * env * d.level * velGain;
        if (in.drive01 > 1.0e-4f)
            sig = softClipSym (sig, in.drive01 * 0.80f);
        return sig;
    }

    bool isActive() const noexcept { return phase != Phase::Idle; }

private:
    const Shaker808Data* engineData = &kDefaultShaker808Data;
    enum class Phase { Idle, Rise, Hold, Cutoff };

    void updateCutoff (float decay01) noexcept
    {
        if (std::fabs (decay01 - cachedDecay) <= 1.0e-3f)
            return;
        cachedDecay = decay01;
        const float cutMs = engineData->cutMs.eval (decay01) * velDecScale * decayScale;
        const float cutSamples = std::max (4.0f, static_cast<float> (sampleRate) * cutMs * 0.001f);
        cutMul = std::exp (-6.907755f / cutSamples);
    }

    float nextEnv() noexcept
    {
        if (phase == Phase::Idle)
            return 0.0f;

        if (phase == Phase::Rise)
        {
            risePos += riseInc;
            if (risePos >= 1.0f)
            {
                risePos = 1.0f;
                envVal = 1.0f;
                phase = Phase::Hold;
            }
            else
            {
                // Smooth convex swell of the MA808 attack.
                const float u = risePos;
                envVal = u * (0.48f + 0.52f * u);
            }
            return envVal;
        }

        if (phase == Phase::Hold)
        {
            if (--holdSamples <= 0)
                phase = Phase::Cutoff;
            return envVal;
        }

        const float out = envVal;
        envVal *= cutMul;
        if (envVal < 1.5e-5f)
        {
            envVal = 0.0f;
            phase = Phase::Idle;
        }
        return out;
    }

    double sampleRate = 44100.0;
    std::uint32_t seed = 0x6d613830u;
    float noiseGain = 1.0f;
    NoiseGen noise;
    SvfFilter hp;
    SvfFilter lp;
    SmoothParam toneSmooth;

    Phase phase = Phase::Idle;
    float envVal = 0.0f;
    float risePos = 0.0f;
    float riseInc = 1.0f;
    int holdSamples = 0;
    float cutMul = 0.0f;
    float cachedDecay = -1.0f;
    int samplesToUpdate = 0;

    float velGain = 0.0f;
    float velBright = 0.0f;
    float velDecScale = 1.0f;
    float decayScale = 1.0f;
    float filterScale = 1.0f;
    float pitchRatioVar = 1.0f;
};

} // namespace reza::dsp
