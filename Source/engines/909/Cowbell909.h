#pragma once

// Isolated CLUB-style Cowbell engine. The CLUB engine has no cowbell: this voice is invented in its style.
// Pure C++17 DSP depending only on DspPrimitives.h and VoiceBase.h; zero JUCE, zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../../dsp/VoiceBase.h"

#include <cmath>

namespace reza::dsp
{

class Cowbell909
{
public:
    /** Oscillators, filters and envelopes owned by PercVoice and passed by reference. */
    struct Shared
    {
        PolyBlepOsc& osc1;
        PolyBlepOsc& osc2;
        PolyBlepOsc& osc3;
        SvfFilter& bp1;
        SvfFilter& bp2;
        ExpEnv& mainEnv;
        ExpEnv& snapEnv;
        ExpEnv& pitchEnv;
    };

    struct TriggerInput
    {
        float decay01;
        float punch01;
        float gearPitchTime;
        float velGain;
        float velBright;
        float velDecScale;
        float microAttackScale;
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
        return 587.33f; // D5
    }

    static float computeDecayMs (float decay01) noexcept
    {
        return expRange (decay01, 65.0f, 420.0f);
    }

    static bool isActive (const ExpEnv& mainEnv, const ExpEnv& snapEnv) noexcept
    {
        return mainEnv.isActive() || snapEnv.isActive();
    }

    void reset() noexcept
    {
        velGain = 0.0f;
        velBright = 0.0f;
        velDecScale = 1.0f;
        microDecayScale = 1.0f;
        microFilterScale = 1.0f;
        microPitchRatio = 1.0f;
    }

    void trigger (const TriggerInput& in, Shared& shared) noexcept
    {
        velGain = in.velGain;
        velBright = in.velBright;
        velDecScale = in.velDecScale;
        microDecayScale = in.microDecayScale;
        microFilterScale = in.microFilterScale;
        microPitchRatio = in.microPitchRatio;

        const float punch = in.punch01;
        const float decMs = computeDecayMs (in.decay01) * velDecScale * microDecayScale;
        const float mainAtt = velocityAttackMs (velBright, 0.22f, 1.45f) * in.microAttackScale;
        const float snapAtt = velocityAttackMs (velBright, 0.16f, 1.15f) * in.microAttackScale;
        shared.mainEnv.trigger (mainAtt, decMs);
        shared.snapEnv.trigger (snapAtt, (14.0f + punch * 16.0f) * in.gearPitchTime);
        shared.pitchEnv.trigger (0.10f, 4.5f * in.gearPitchTime);
    }

    float process (const ProcessInput& in, Shared& shared) noexcept
    {
        const float curDecMs = computeDecayMs (in.decay01) * velDecScale * microDecayScale;
        shared.mainEnv.setDecayMs (curDecMs);

        const float env = shared.mainEnv.next();
        const float sEnv = shared.snapEnv.next();
        const float pEnv = shared.pitchEnv.next();

        const float tuneRatio = semitonesToRatio (clampf (in.tuneSt, -24.0f, 24.0f)) * microPitchRatio;
        const float tone = in.tone01;
        const float punch = in.punch01;
        const float drive = in.drive01;
        const float bright = clampf (0.56f * tone + 0.44f * velBright, 0.0f, 1.0f);
        const float fScale = microFilterScale;
        const float velSnap = 0.18f + 0.82f * velBright;
        const float velFlick = 0.28f + 0.72f * velBright;

        const float flick = 1.0f + pEnv * (0.04f + 0.08f * punch) * velFlick;
        const float sq = (shared.osc1.nextSquare (587.33f * tuneRatio * flick)
                        + shared.osc2.nextSquare (845.0f * tuneRatio * flick)) * 0.5f;
        const float ding = shared.osc3.nextTriangle (1720.0f * tuneRatio) * sEnv * (0.25f + 0.35f * punch) * velSnap;
        shared.bp1.setParams (expRange (bright, 1650.0f, 5200.0f) * std::sqrt (tuneRatio) * fScale, 2.2f + tone * 1.2f);
        shared.bp2.setParams (820.0f * tuneRatio * fScale, 2.0f);

        const float vca = clampf (env * 0.54f + sEnv * (0.46f + 0.38f * punch) * velSnap, 0.0f, 1.25f);
        const float filtered = shared.bp1.processBP (sq + ding) * (0.82f + 0.42f * tone)
                             + shared.bp2.processBP (sq) * 0.45f;
        const float sig = filtered * vca * 0.76f * velGain;
        return voiceSatAsym (sig, drive, velBright, 0.10f);
    }

private:
    float velGain = 0.0f;
    float velBright = 0.0f;
    float velDecScale = 1.0f;
    float microDecayScale = 1.0f;
    float microFilterScale = 1.0f;
    float microPitchRatio = 1.0f;
};

} // namespace reza::dsp
