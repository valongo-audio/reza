#pragma once

// WARM Cowbell engine: two squares (duty 0.38), resonant HP and a two-stage LP (short bright
// strike + long quieter ring). Constants in library/engines/warm.xml. Pure C++17 DSP; zero JUCE,
// zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../EngineCurve.h"
#include "RezaEngine808Data.h"

#include <cmath>

namespace reza::dsp
{

class Cowbell808
{
public:
    struct TriggerInput
    {
        float decay01;
        float tone01;
        float punch01;
        float gearPitchTime;
        float velGain;
        float velBright;
        float velDecScale;
        float mainAttMs;
        float snapAttMs;
        float decayScale;
        float filterScale;
        float pitchRatioVar;
        bool  wasRinging;
    };

    struct ProcessInput
    {
        float decay01;
        float tone01;
        float punch01;
        float drive01;
        float tuneSt;
    };

    static constexpr float baseFreqHz() noexcept { return kDefaultCowbell808Data.lowHz; }

    void setData (const Cowbell808Data* newData) noexcept { engineData = newData != nullptr ? newData : &kDefaultCowbell808Data; }

    void prepare (double sr) noexcept
    {
        const double sampleRate = sr > 1000.0 ? sr : 44100.0;
        osc1.prepare (sampleRate);
        osc2.prepare (sampleRate);
        mainEnv.prepare (sampleRate);
        snapEnv.prepare (sampleRate);
        atkLp.prepare (sampleRate);
        hp.prepare (sampleRate);
        ringLp.prepare (sampleRate);
        toneSmooth.prepare (sampleRate, engineData->toneSmoothMs);
        reset();
    }

    void reset() noexcept
    {
        osc1.reset (0.0f);
        osc2.reset (0.23f);
        mainEnv.reset();
        snapEnv.reset();
        atkLp.reset();
        hp.reset();
        ringLp.reset();
        toneSmooth.snap (0.5f);
        samplesToUpdate = 0;
        velGain = 0.0f;
        velBright = 0.0f;
        velDecScale = 1.0f;
        decayScale = 1.0f;
        filterScale = 1.0f;
        pitchRatioVar = 1.0f;
    }

    bool isRinging() const noexcept { return mainEnv.isActive() && mainEnv.current() > 1.0e-4f; }

    void trigger (const TriggerInput& in) noexcept
    {
        velGain = in.velGain;
        velBright = in.velBright;
        velDecScale = in.velDecScale;
        decayScale = in.decayScale;
        filterScale = in.filterScale;
        pitchRatioVar = in.pitchRatioVar;

        const auto& d = *engineData;
        mainEnv.trigger (in.mainAttMs, d.decayMs.eval (in.decay01) * velDecScale * decayScale);
        snapEnv.trigger (in.snapAttMs, d.strikeDecayMs.eval (in.punch01) * in.gearPitchTime);
        if (! in.wasRinging)
        {
            hp.reset();
            ringLp.reset();
            atkLp.reset();
            toneSmooth.snap (in.tone01);
        }
        samplesToUpdate = 0;
    }

    float process (const ProcessInput& in) noexcept
    {
        const auto& d = *engineData;
        mainEnv.setDecayMs (d.decayMs.eval (in.decay01) * velDecScale * decayScale);

        const float env = mainEnv.next();
        const float sEnv = snapEnv.next();

        const float tuneRatio = semitonesToRatio (clampf (in.tuneSt, -24.0f, 24.0f)) * pitchRatioVar;
        const float fScale = filterScale;
        const float velSnap = 0.18f + 0.82f * velBright;

        toneSmooth.setTarget (in.tone01);
        const float smTone = toneSmooth.next();
        const float smBright = clampf (0.56f * smTone + 0.44f * velBright, 0.0f, 1.0f);

        const float o1 = osc1.nextSquare (d.lowHz * tuneRatio, d.duty);
        const float o2 = osc2.nextSquare (d.highHz * tuneRatio, d.duty);
        const float sq = o1 * 0.46f + o2 * 0.54f;

        if (--samplesToUpdate <= 0)
        {
            samplesToUpdate = 16;
            // Resonant WARM HP (~850 Hz, Q ~3 at the default Tone); Q eases at high Tone so the upper harmonics bloom.
            const float hpQ = 3.15f - 0.35f * smTone;
            const float hpHz = clampf (d.hpHz.eval (smTone) * tuneRatio * fScale, 160.0f, 9500.0f);
            hp.setParams (hpHz, hpQ);

            // Stage 1 (fast metallic strike): gently resonant LP.
            const float atkLpHz = clampf (d.strikeLpHz.eval (smBright) * std::sqrt (tuneRatio) * fScale, 700.0f, 14500.0f);
            atkLp.setParams (atkLpHz, 1.45f);

            // Stage 2 (slower warm metallic ring): settles toward the hollow two-square body.
            const float ringLpHz = clampf (d.ringLpHz.eval (smBright) * std::sqrt (tuneRatio) * fScale * (0.72f + 0.28f * env),
                                           450.0f, 11000.0f);
            ringLp.setParams (ringLpHz, 0.80f);
        }

        const float hpSig = hp.processHP (sq);
        const float atkSig = atkLp.processLP (hpSig) * sEnv * (0.62f + 0.44f * in.punch01) * velSnap;
        const float ringSig = ringLp.processLP (hpSig) * env * d.ringGain;
        const float sig = (ringSig + atkSig) * d.level * velGain;
        return voiceSatSym (sig, in.drive01, velBright, d.satWarmth);
    }

    bool isActive() const noexcept
    {
        return mainEnv.isActive() || snapEnv.isActive();
    }

private:
    const Cowbell808Data* engineData = &kDefaultCowbell808Data;
    PolyBlepOsc osc1;
    PolyBlepOsc osc2;
    ExpEnv mainEnv;
    ExpEnv snapEnv;
    SvfFilter atkLp;
    SvfFilter hp;
    SvfFilter ringLp;
    SmoothParam toneSmooth;
    int samplesToUpdate = 0;

    float velGain = 0.0f;
    float velBright = 0.0f;
    float velDecScale = 1.0f;
    float decayScale = 1.0f;
    float filterScale = 1.0f;
    float pitchRatioVar = 1.0f;
};

} // namespace reza::dsp
