#pragma once

// Isolated CLUB Rimshot engine.
// Pure C++17 DSP depending only on DspPrimitives.h, VoiceBase.h, EngineCurve.h and generated engine data; zero JUCE, zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../../dsp/VoiceBase.h"
#include "../EngineCurve.h"
#include "RezaEngine909Data.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace reza::dsp
{

class Rim909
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
        return kDefaultRim909Data.baseFreqHz;
    }

    static float computeDecayMs (float decay01) noexcept
    {
        return kDefaultRim909Data.decayMs.eval (decay01);
    }

    void setData (const Rim909Data* engineData) noexcept
    {
        data = (engineData != nullptr) ? engineData : &kDefaultRim909Data;
        const float curTone = toneSmooth.value();
        toneSmooth.prepare (sampleRate, data->glideMs);
        toneSmooth.snap (curTone);
        airLp.setParams (data->airLpHz, data->airLpQ);
    }

    const Rim909Data* getData() const noexcept
    {
        return data;
    }

    void prepare (double sr, const Rim909Data* engineData = &kDefaultRim909Data) noexcept
    {
        data = (engineData != nullptr) ? engineData : &kDefaultRim909Data;
        sampleRate = sr > 1000.0 ? sr : 44100.0;
        noiseRateScale = std::sqrt (static_cast<float> (sampleRate) / 48000.0f);

        mainEnv.prepare (sampleRate);
        snapEnv.prepare (sampleRate);
        pulseEnv.prepare (sampleRate);
        for (auto& r : res)
            r.prepare (sampleRate);
        bp.prepare (sampleRate);
        hp.prepare (sampleRate);
        airLp.prepare (sampleRate);
        airLp.setParams (data->airLpHz, data->airLpQ);
        toneSmooth.prepare (sampleRate, data->glideMs);
        reset();
    }

    void reset() noexcept
    {
        mainEnv.reset();
        snapEnv.reset();
        pulseEnv.reset();
        for (auto& r : res)
            r.reset();
        bp.reset();
        hp.reset();
        airLp.reset();
        toneSmooth.snap (0.5f);

        samplesToUpdate = 0;
        cachedDecay = -1.0f;
        velGain = 0.0f;
        velBright = 0.0f;
        velDecScale = 1.0f;
        microDecayScale = 1.0f;
        microFilterScale = 1.0f;
        microPitchRatio = 1.0f;
    }

    bool isActive() const noexcept
    {
        return mainEnv.isActive() || snapEnv.isActive() || pulseEnv.isActive();
    }

    void trigger (const TriggerInput& in) noexcept
    {
        const auto& d = *data;
        const bool wasRimRinging = mainEnv.isActive() && mainEnv.current() > 1.0e-4f;

        velGain = in.velGain;
        velBright = in.velBright;
        velDecScale = in.velDecScale;
        microDecayScale = in.microDecayScale;
        microFilterScale = in.microFilterScale;
        microPitchRatio = in.microPitchRatio;

        const float decMs = d.decayMs.eval (in.decay01) * velDecScale * microDecayScale;
        const float mainAtt = velocityAttackMs (velBright, d.mainAttAccentMs, d.mainAttGhostMs) * in.microAttackScale;
        const float snapAtt = velocityAttackMs (velBright, d.snapAttAccentMs, d.snapAttGhostMs) * in.microAttackScale;
        mainEnv.trigger (mainAtt, decMs);
        snapEnv.trigger (snapAtt, d.snapDecayMs.eval (in.punch01));

        // CLUB struck bridged-T rimshot (~214.5 / 470.2 / 1667 Hz) excited by a tight trigger pulse.
        if (! wasRimRinging)
        {
            for (auto& r : res)
                r.reset();
            bp.reset();
            hp.reset();
            airLp.reset();
            toneSmooth.snap (in.tone01);
        }

        const float pulseAttMs = velocityAttackMs (velBright, d.pulseAttAccentMs, d.pulseAttGhostMs) * in.microAttackScale;
        const float pulseDecMs = d.pulseDecBaseMs + (1.0f - velBright) * d.pulseDecVelMs + (1.0f - in.punch01) * d.pulseDecPunchMs;
        pulseEnv.reset();
        pulseEnv.trigger (pulseAttMs, pulseDecMs);
        samplesToUpdate = 0;
        cachedDecay = -1.0f;
    }

    /** MClub · Classic CLUB struck bridged-T rimshot (~214.5 / 470.2 / 1667 Hz) + asymmetric diode clipper. */
    float process (const ProcessInput& in, NoiseGen& noise) noexcept
    {
        const auto& d = *data;
        const float curDecMs = d.decayMs.eval (in.decay01) * velDecScale * microDecayScale;
        mainEnv.setDecayMs (curDecMs);

        (void) mainEnv.next();
        const float sEnv = snapEnv.next();

        const float tuneRatio = semitonesToRatio (clampf (in.tuneSt, -24.0f, 24.0f)) * microPitchRatio;
        const float fScale = microFilterScale;
        const float velSnap = d.velSnapBase + d.velSnapVel * velBright;

        toneSmooth.setTarget (in.tone01);
        const float smTone = toneSmooth.next();
        const float smBright = clampf (d.brightToneWeight * smTone + d.brightVelWeight * velBright, 0.0f, 1.0f);

        if (--samplesToUpdate <= 0 || std::fabs (in.decay01 - cachedDecay) > 1.0e-3f)
        {
            samplesToUpdate = 16;
            cachedDecay = in.decay01;
            const float decSec = clampf (curDecMs * 0.001f, d.decSecMin, d.decSecMax);
            // Band-differentiated natural modal decay: ~214.5 Hz rings longest, ~470.2 Hz medium, ~1667 Hz crisp/short.
            const float maxResHz = static_cast<float> (sampleRate) * d.modeMaxSrRatio;
            for (std::size_t i = 0; i < 3; ++i)
            {
                const float fMode = clampf (d.modeHz[i] * tuneRatio, d.modeMinHz, maxResHz);
                // T60 = qTimeFactor * Q / f -> Q = f * T60 / qTimeFactor, clamped cleanly inside SVF stability range.
                const float qMode = clampf (fMode * (decSec * d.modeDecayScale[i]) / d.qTimeFactor, d.qMin, d.qMax);
                res[i].setParams (fMode, qMode);
            }
            bp.setParams (clampf (d.crackBpHz.eval (smBright) * fScale, d.crackBpMinHz, d.crackBpMaxHz), d.crackBpQ);
            if (d.hpBaseHz > 1.0f)
                hp.setParams (clampf (d.hpBaseHz * std::sqrt (tuneRatio), d.hpMinHz, d.hpMaxHz), d.hpQ);
        }

        // Continuous-time trigger pulse excites all 3 bridged-T resonators coherently (rate-invariant).
        const float pulse = pulseEnv.next() * d.pulsePunch.eval (in.punch01) * (d.pulseVelBase + d.pulseVelAmt * velBright);
        const float r0 = res[0].processBP (pulse);
        const float r1 = res[1].processBP (pulse);
        const float r2 = res[2].processBP (pulse);

        // Sum of the 3 bridged-T modes before the CLUB asymmetric diode/transistor clipping stage.
        const float body = r0 * d.mode0Gain.eval (smTone)
                         + r1 * d.mode1Gain.eval (smTone)
                         + r2 * d.mode2Gain.eval (smBright);

        float shapedBody = body;
        if (d.clipDrive > 0.0f)
        {
            const float driveScale = d.clipDrive * (0.45f + 0.55f * velBright);
            shapedBody = asymClip (body * driveScale, d.clipPosLimit, d.clipNegLimit, d.clipPosKnee, d.clipNegKnee);
        }

        float rimCrack = 0.0f;
        if (d.crackMixGain > 0.0f)
        {
            const float wn = noise.nextWhite() * noiseRateScale;
            rimCrack = bp.processBP (wn) * sEnv * d.crackPunch.eval (in.punch01) * velSnap;
        }

        // Post-clip optional HPF (disabled when hpBaseHz <= 1 Hz; PercVoice provides the 18 Hz 1-pole DC blocker) + air LP.
        const float mixed = shapedBody * d.bodyMixGain + rimCrack * d.crackMixGain;
        const float hpOut = (d.hpBaseHz > 1.0f) ? hp.processHP (mixed) : mixed;
        const float rawMix = airLp.processLP (hpOut);
        const float sig = rawMix * d.outGain * velGain;
        return voiceSatAsym (sig, in.drive01, velBright, d.satBaseWarmth);
    }

private:
    // Piecewise silicon diode clipper: strictly linear below knee*limit, smooth tanh ceiling above.
    // Matches CLUB asymmetric rail clipping without generating spurious harmonics in the unclipped tail.
    static inline float asymClip (float x, float posLim, float negLim, float posKnee, float negKnee) noexcept
    {
        if (x >= 0.0f)
        {
            if (posLim <= 1.0e-5f)
                return 0.0f;
            const float k = clampf (posKnee, 0.05f, 0.99f);
            const float thr = posLim * k;
            if (x <= thr)
                return x;
            const float span = posLim - thr;
            return thr + span * std::tanh ((x - thr) / span);
        }
        if (negLim <= 1.0e-5f)
            return 0.0f;
        const float k = clampf (negKnee, 0.05f, 0.99f);
        const float thr = negLim * k;
        const float ax = -x;
        if (ax <= thr)
            return x;
        const float span = negLim - thr;
        return -(thr + span * std::tanh ((ax - thr) / span));
    }
    const Rim909Data* data = &kDefaultRim909Data;
    double sampleRate = 44100.0;
    float noiseRateScale = 1.0f;

    ExpEnv mainEnv;
    ExpEnv snapEnv;
    ExpEnv pulseEnv;
    std::array<SvfFilter, 3> res {};
    SvfFilter bp;
    SvfFilter hp;
    SvfFilter airLp;
    SmoothParam toneSmooth;

    int samplesToUpdate = 0;
    float cachedDecay = -1.0f;
    float velGain = 0.0f;
    float velBright = 0.0f;
    float velDecScale = 1.0f;
    float microDecayScale = 1.0f;
    float microFilterScale = 1.0f;
    float microPitchRatio = 1.0f;
};

} // namespace reza::dsp
