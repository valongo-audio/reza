#pragma once

// Isolated CLUB-style Conga engine. The CLUB engine has no conga: this voice is invented in its style.
// Pure C++17 DSP depending only on DspPrimitives.h and VoiceBase.h; zero JUCE, zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../../dsp/VoiceBase.h"

#include <array>
#include <cmath>
#include <cstddef>

namespace reza::dsp
{

/** Shared hand-slap transient layer owned by CongaVoice and passed by reference to Conga909. */
struct CongaSlapLayer
{
    ExpEnv env;
    SvfFilter bp;
    float velGain = 0.0f;
    float velBright = 0.0f;
    MicroVariation microVar {};

    void reset() noexcept
    {
        env.reset();
        bp.reset();
        velGain = 0.0f;
        velBright = 0.0f;
        microVar = {};
    }

    bool isActive() const noexcept { return env.isActive(); }
};

class Conga909
{
public:
    struct Shared
    {
        NoiseGen& noise;
        PolyBlepOsc& bodyOsc;
        PolyBlepOsc& rimOsc;
        SvfFilter& bodyLp;
        ExpEnv& ampEnv;
        ExpEnv& pitchEnv;
        std::array<CongaSlapLayer, 2>& slaps;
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
        int   slapIdx;
    };

    struct ProcessInput
    {
        float decay01;
        float tone01;
        float punch01;
        float drive01;
        float tuneSt;
        float gearPitchDepth;
    };

    static constexpr float baseFreqHz() noexcept
    {
        return 207.65f; // G#3 punchy bongo/conga
    }

    static float computeDecayMs (float decay01) noexcept
    {
        return expRange (decay01, 68.0f, 350.0f);
    }

    static bool isActive (const ExpEnv& ampEnv, const std::array<CongaSlapLayer, 2>& slaps) noexcept
    {
        return ampEnv.isActive() || slaps[0].isActive() || slaps[1].isActive();
    }

    void reset() noexcept
    {
        velGain = 0.0f;
        velBright = 0.0f;
        velDecScale = 1.0f;
        microDecayScale = 1.0f;
        microFilterScale = 1.0f;
        microPitchRatio = 1.0f;
        lastDecayMs = 180.0f;
        cachedDecay = -1.0f;
    }

    void trigger (const TriggerInput& in, Shared& shared) noexcept
    {
        const bool wasRinging = shared.ampEnv.isActive() && shared.ampEnv.current() > 1.0e-4f;

        velGain = in.velGain;
        velBright = in.velBright;
        velDecScale = in.velDecScale;
        microDecayScale = in.microDecayScale;
        microFilterScale = in.microFilterScale;
        microPitchRatio = in.microPitchRatio;

        // Free-running oscillators (no phase reset) avoid rigid retriggers and comb filtering.
        const float punch = in.punch01;
        const float rawDecMs = computeDecayMs (in.decay01) * velDecScale * microDecayScale;
        const float decMs = (wasRinging && shared.ampEnv.current() > velGain * 1.45f)
            ? (0.72f * lastDecayMs + 0.28f * rawDecMs)
            : rawDecMs;
        lastDecayMs = decMs;
        cachedDecay = in.decay01;

        const float ampAttMs  = velocityAttackMs (velBright, 0.25f, 1.50f) * in.microAttackScale;
        const float slapAttMs = velocityAttackMs (velBright, 0.15f, 1.20f) * in.microAttackScale;
        const float velPitchTarget = 0.30f + 0.70f * velBright;
        const float headroom = wasRinging ? 0.14f : 0.0f;

        shared.ampEnv.recharge (ampAttMs, decMs, velGain, headroom, 1.16f);
        shared.pitchEnv.recharge (0.15f, (10.0f + punch * 14.0f) * in.gearPitchTime, velPitchTarget, 0.0f, 1.0f);
        shared.slaps[static_cast<std::size_t> (in.slapIdx)].env.trigger (slapAttMs, 4.5f + punch * 4.5f);
    }

    float process (const ProcessInput& in, Shared& shared) noexcept
    {
        if (std::fabs (in.decay01 - cachedDecay) > 1.0e-3f)
        {
            const float decMs = computeDecayMs (in.decay01) * velDecScale * microDecayScale;
            shared.ampEnv.setDecayMs (decMs);
            lastDecayMs = decMs;
            cachedDecay = in.decay01;
        }

        const float env = shared.ampEnv.next();
        const float envNorm = shared.ampEnv.normalized();
        const float pEnv = shared.pitchEnv.next();

        const float tuneRatio = semitonesToRatio (clampf (in.tuneSt, -24.0f, 24.0f)) * microPitchRatio;
        const float f0 = baseFreqHz() * tuneRatio;
        const float tone = in.tone01;
        const float punch = in.punch01;
        const float drive = in.drive01;
        const float bright = clampf (0.56f * tone + 0.44f * velBright, 0.0f, 1.0f);
        const float fScale = microFilterScale;
        const float pDepth = in.gearPitchDepth;

        // Frequency-Dependent Damping: upper harmonics decay organically faster than fundamental.
        const float tailDamp = 0.36f + 0.64f * std::sqrt (envNorm);

        const float bend = 1.0f + pEnv * (0.30f + 0.58f * punch) * pDepth;
        const float sine = shared.bodyOsc.nextSine (f0 * bend);
        const float skinMode = shared.rimOsc.nextTriangle (f0 * 1.62f * bend) * (0.16f + 0.26f * tone) * (0.35f + 0.65f * pEnv);

        float slapSum = 0.0f;
        for (auto& sl : shared.slaps)
        {
            if (! sl.isActive())
                continue;
            const float sE = sl.env.next();
            const float sBright = clampf (0.56f * tone + 0.44f * sl.velBright, 0.0f, 1.0f);
            sl.bp.setParams (expRange (sBright, 1100.0f, 3600.0f) * sl.microVar.filterScale, 1.45f);
            const float velSlap = 0.18f + 0.82f * sl.velBright;
            slapSum += sl.bp.processBP (shared.noise.nextWhite()) * sE * (0.22f + 0.40f * punch) * velSlap * sl.velGain;
        }

        shared.bodyLp.setParams (clampf (expRange (bright, 750.0f, 4400.0f) * tailDamp * fScale, 220.0f, 12000.0f), 0.82f);
        const float sig = (shared.bodyLp.processLP ((sine + skinMode) * env) + slapSum * 0.75f) * 0.76f;
        return voiceSatAsym (sig, drive, velBright, 0.09f);
    }

private:
    float velGain = 0.0f;
    float velBright = 0.0f;
    float velDecScale = 1.0f;
    float microDecayScale = 1.0f;
    float microFilterScale = 1.0f;
    float microPitchRatio = 1.0f;
    float lastDecayMs = 180.0f;
    float cachedDecay = -1.0f;
};

} // namespace reza::dsp
