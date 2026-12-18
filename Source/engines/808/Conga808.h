#pragma once

// WARM Conga engine: coherent single-phase bridged-T fundamental with its 3rd harmonic, a flat
// top before the decay, slow natural pitch drop, subtle skin click and a register colour that follows
// Tune upwards. Constants in
// library/engines/warm.xml.
// Pure C++17 DSP; zero JUCE, zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../EngineCurve.h"
#include "RezaEngine808Data.h"

#include <cmath>

namespace reza::dsp
{

class Conga808
{
public:
    struct TriggerInput
    {
        float decay01;
        float tone01;
        float punch01;
        float tuneSt;
        float gearPitchTime;
        float velGain;
        float velBright;
        float velDecScale;
        float ampAttMs;
        float velPitchTarget;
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
        float gearPitchDepth;
    };

    static constexpr float baseFreqHz() noexcept { return kDefaultConga808Data.baseFreqHz; }

    void setData (const Conga808Data* newData) noexcept { engineData = newData != nullptr ? newData : &kDefaultConga808Data; }

    void prepare (double sr) noexcept
    {
        const double sampleRate = sr > 1000.0 ? sr : 44100.0;
        noiseGain = std::sqrt (static_cast<float> (sampleRate) / 48000.0f);
        bodyOsc.prepare (sampleRate);
        skinOsc.prepare (sampleRate);
        ampEnv.prepare (sampleRate);
        pitchEnv.prepare (sampleRate);
        clickEnv.prepare (sampleRate);
        clickBp.prepare (sampleRate);
        bodyLp.prepare (sampleRate);
        toneSmooth.prepare (sampleRate, engineData->toneSmoothMs);
        reset();
    }

    void reset() noexcept
    {
        bodyOsc.reset (0.0f);
        skinOsc.reset (0.0f);
        ampEnv.reset();
        pitchEnv.reset();
        clickEnv.reset();
        clickBp.reset();
        bodyLp.reset();
        toneSmooth.snap (0.5f);
        samplesToUpdate = 0;
        velGain = 0.0f;
        velBright = 0.0f;
        velDecScale = 1.0f;
        decayScale = 1.0f;
        filterScale = 1.0f;
        pitchRatioVar = 1.0f;
        lastDecayMs = 200.0f;
        cachedDecay = -1.0f;
        cachedTuneSt = 0.0f;
    }

    bool isRinging() const noexcept { return ampEnv.isActive() && ampEnv.current() > 1.0e-4f; }

    void trigger (const TriggerInput& in) noexcept
    {
        const auto& d = *engineData;
        velGain = in.velGain;
        velBright = in.velBright;
        velDecScale = in.velDecScale;
        decayScale = in.decayScale;
        filterScale = in.filterScale;
        pitchRatioVar = in.pitchRatioVar;

        // Coherent single-phase start from silence; the phase keeps running through overlapping rolls.
        if (! in.wasRinging)
        {
            bodyOsc.reset (0.0f);
            skinOsc.reset (0.0f);
        }

        const float reg = register01 (in.tuneSt);
        const float rawDecMs = d.decayMs.eval (in.decay01) * regDecayScale (reg) * velDecScale * decayScale;
        const float decMs = (in.wasRinging && ampEnv.current() > velGain * 1.45f)
            ? (0.72f * lastDecayMs + 0.28f * rawDecMs)
            : rawDecMs;
        lastDecayMs = decMs;
        cachedDecay = in.decay01;

        const float headroom = in.wasRinging ? 0.14f : 0.0f;
        ampEnv.recharge (in.ampAttMs, d.holdMs, decMs, 0.0f, 0.0f, 1.0f, velGain, headroom, 1.16f);
        // Slower, natural WARM bridged-T pitch drop + subtle skin click.
        pitchEnv.recharge (0.15f, d.pitchDecayMs.eval (in.punch01) * in.gearPitchTime, in.velPitchTarget, 0.0f, 1.0f);
        if (! in.wasRinging)
        {
            bodyLp.reset();
            clickBp.reset();
            toneSmooth.snap (in.tone01);
        }
        clickEnv.trigger (0.08f, 2.4f + (1.0f - reg) * 1.4f + in.punch01 * 1.6f);
        cachedTuneSt = clampf (in.tuneSt, -24.0f, 24.0f);
        samplesToUpdate = 0;
    }

    float process (const ProcessInput& in, NoiseGen& noise) noexcept
    {
        const auto& d = *engineData;
        const float clampedTuneSt = clampf (in.tuneSt, -24.0f, 24.0f);
        if (std::fabs (in.decay01 - cachedDecay) > 1.0e-3f || std::fabs (clampedTuneSt - cachedTuneSt) > 1.0e-3f)
        {
            const float decMs = d.decayMs.eval (in.decay01) * regDecayScale (register01 (clampedTuneSt)) * velDecScale * decayScale;
            ampEnv.setDecayTimes (decMs);
            lastDecayMs = decMs;
            cachedDecay = in.decay01;
            cachedTuneSt = clampedTuneSt;
        }

        const float env = ampEnv.next();
        const float envNorm = ampEnv.normalized();
        const float pEnv = pitchEnv.next();

        const float tuneRatio = semitonesToRatio (clampedTuneSt) * pitchRatioVar;
        const float f0 = engineData->baseFreqHz * tuneRatio;
        const float punch = in.punch01;
        const float fScale = filterScale;

        // Frequency-dependent damping: upper harmonics decay before the fundamental.
        const float tailDamp = 0.36f + 0.64f * std::sqrt (envNorm);

        toneSmooth.setTarget (in.tone01);
        const float smTone = toneSmooth.next();
        const float smBright = clampf (0.56f * smTone + 0.44f * velBright, 0.0f, 1.0f);
        const float reg01 = register01 (clampedTuneSt);

        const float bendDepth = d.bendDepth.eval (punch) * in.gearPitchDepth * (1.0f - 0.28f * reg01);
        const float freq = f0 * (1.0f + pEnv * bendDepth);
        const float sine = bodyOsc.nextSine (freq);
        // Phase-coherent bridged-T 2nd harmonic warmth (zero-mean) + a subtle upper skin mode.
        const float harm2 = (2.0f * sine * sine - 1.0f) * (0.025f + 0.055f * smTone + 0.035f * reg01) * (0.35f + 0.65f * envNorm)
                          * d.harm2Scale;
        // 3rd harmonic (sin 3x = 3 sin x - 4 sin^3 x) on the fundamental's phase.
        const float harm3 = sine * (3.0f - 4.0f * sine * sine) * d.h3Amt;
        const float overtone = skinOsc.nextSine (freq * (d.skinRatio + 0.10f * reg01))
                             * (0.045f + 0.11f * smTone + 0.055f * reg01) * (0.20f + 0.80f * pEnv);

        if (--samplesToUpdate <= 0)
        {
            samplesToUpdate = 16;
            const float lpBase = d.bodyLpHz.eval (smBright) * (1.0f + 0.85f * reg01);
            bodyLp.setParams (clampf (lpBase * tailDamp * fScale, 200.0f, 12000.0f), 0.84f);
            const float clickHz = clampf (f0 * (3.5f + 1.5f * reg01) * fScale, 550.0f, 3800.0f);
            clickBp.setParams (clickHz, 1.75f + 0.35f * reg01);
        }

        const float cEnv = clickEnv.next();
        const float velClick = 0.22f + 0.78f * velBright;
        const float clickExcite = (cEnv * cEnv * (0.90f + 0.45f * reg01) + noise.nextWhite() * noiseGain * 0.16f * cEnv)
                                * d.clickAmt.eval (punch) * velClick * velGain;
        const float skinClick = clickBp.processBP (clickExcite);

        const float sig = (bodyLp.processLP ((sine + harm2 + harm3 + overtone) * env) + skinClick * 0.70f) * d.level;
        return voiceSatSym (sig, in.drive01, velBright, d.satWarmth);
    }

    bool isActive() const noexcept
    {
        return ampEnv.isActive() || clickEnv.isActive();
    }

private:
    const Conga808Data* engineData = &kDefaultConga808Data;
    /** Register colour across Tune: 0 at 0 st and below, 1 at +12 st. Tune 0 is the machine's mid
        conga (the low and high ones sit near -7 and +5 st). */
    static float register01 (float tuneSt) noexcept { return clampf (tuneSt / 12.0f, 0.0f, 1.0f); }

    /** Decay tightens as Tune climbs from the low conga to the high bongo. */
    float regDecayScale (float reg01) const noexcept { return 1.0f - engineData->regDecayTighten * reg01; }

    PolyBlepOsc bodyOsc;
    PolyBlepOsc skinOsc;
    HoldDecayEnv ampEnv;
    ExpEnv pitchEnv;
    ExpEnv clickEnv;
    SvfFilter clickBp;
    SvfFilter bodyLp;
    SmoothParam toneSmooth;
    float noiseGain = 1.0f;
    int samplesToUpdate = 0;

    float velGain = 0.0f;
    float velBright = 0.0f;
    float velDecScale = 1.0f;
    float decayScale = 1.0f;
    float filterScale = 1.0f;
    float pitchRatioVar = 1.0f;
    float lastDecayMs = 200.0f;
    float cachedDecay = -1.0f;
    float cachedTuneSt = 0.0f;
};

} // namespace reza::dsp
