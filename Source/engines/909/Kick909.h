#pragma once

// Isolated CLUB Kick A/B engine.
// Pure C++17 DSP depending only on DspPrimitives.h and generated engine data; zero JUCE, zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../EngineCurve.h"
#include "RezaEngine909Data.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace reza::dsp
{

/** Shared click transient layer owned by KickVoice and passed by reference to Kick909. */
struct KickClickLayer
{
    PolyBlepOsc clickOsc;
    ExpEnv clickEnv;
    ExpEnv noiseEnv;
    SvfFilter clickBp;
    float noiseLpState = 0.0f;
    float velAmp = 0.0f;
    float velBright = 0.0f;

    bool isActive() const noexcept { return clickEnv.isActive() || noiseEnv.isActive(); }
};

class Kick909
{
public:
    struct Shared
    {
        NoiseGen& noise;
        std::array<KickClickLayer, 2>& clicks;
    };

    struct TriggerInput
    {
        float decay01;
        float tone01;
        float punch01;
        float tuneSt;
        float gearPitchTime;
        float velAmp;
        float velBright;
        float decayScale;
        float bodyAttMs;
        float clickAttMs;
        float velPitchTarget;
        bool  wasRinging;
        int   clickIdx;
    };

    struct ProcessInput
    {
        float decay01;
        float tone01;
        float punch01;
        float drive01;
        float tuneSt;
        float gearPitchDepth;
        float gearBodyNoise;
        float velBright;
        float decayScale;
        float pitchRatioVar;
    };

    static constexpr float baseFreqHz (bool isSecondary = false) noexcept
    {
        return isSecondary ? kDefaultKick909Data.baseFreqHzB : kDefaultKick909Data.baseFreqHzA;
    }

    static float computeBodyDecayMs (float decay01) noexcept
    {
        return kDefaultKick909Data.bodyDecayMs.eval (decay01);
    }

    void setSecondary (bool secondary) noexcept
    {
        isKickB = secondary;
    }

    void setData (const Kick909Data* engineData) noexcept
    {
        data = (engineData != nullptr) ? engineData : &kDefaultKick909Data;
        clickNoiseLpCoeff = 1.0f - std::exp (-kTwoPi * data->clickNoiseLpHz / static_cast<float> (sampleRate));
        const float currentTone = toneSmooth.value();
        toneSmooth.prepare (sampleRate, data->toneSmoothMs);
        toneSmooth.snap (currentTone);
    }

    const Kick909Data* getData() const noexcept
    {
        return data;
    }

    void prepare (double sr, bool secondary = false, const Kick909Data* engineData = &kDefaultKick909Data) noexcept
    {
        data = (engineData != nullptr) ? engineData : &kDefaultKick909Data;
        isKickB = secondary;
        sampleRate = sr > 1000.0 ? sr : 44100.0;
        noiseRateScale = std::sqrt (static_cast<float> (sampleRate) / 48000.0f);
        clickNoiseLpCoeff = 1.0f - std::exp (-kTwoPi * data->clickNoiseLpHz / static_cast<float> (sampleRate));

        bodyOsc.prepare (sampleRate);
        bodyEnv.prepare (sampleRate);
        pitchEnv.prepare (sampleRate);
        pitchSlowEnv.prepare (sampleRate);
        impEnv.prepare (sampleRate);
        toneSmooth.prepare (sampleRate, data->toneSmoothMs);
        bodyLp.prepare (sampleRate);

        reset();
    }

    void reset() noexcept
    {
        bodyOsc.reset (0.0f);
        bodyEnv.reset();
        pitchEnv.reset();
        pitchSlowEnv.reset();
        impEnv.reset();
        toneSmooth.snap (0.5f);
        prevBodySine = 0.0f;
        coeffCountdown = 0;
        bodyLp.reset();
        cachedDecay = -1.0f;
        cachedTone = -1.0f;
        cachedTune = 999.0f;
        cachedPitchRatio = 1.0f;
    }

    bool isActive() const noexcept
    {
        return bodyEnv.isActive();
    }

    bool isBodyRinging() const noexcept
    {
        return bodyEnv.isActive() && bodyEnv.current() > 1.0e-4f;
    }

    void trigger (const TriggerInput& in, Shared& shared) noexcept
    {
        const auto& d = *data;

        // Coherent initial phase from idle; continuous free-running sub phase when re-charging on flams.
        if (! in.wasRinging)
        {
            bodyOsc.reset (d.coherentInitPhase);
            prevBodySine = std::sin (kTwoPi * bodyOsc.getPhase());
            toneSmooth.snap (in.tone01);
            bodyLp.reset();
        }
        else
        {
            toneSmooth.setTarget (in.tone01);
        }

        // Punchy 909 club kick: HoldDecayEnv plateau with protected attack/hold,
        // organic pitch drop, coherent phase + self-differentiated impulse, compact click.
        const float bodyDecayMs = d.bodyDecayMs.eval (in.decay01) * in.decayScale;
        const float pTimeScale  = in.gearPitchTime;
        const float holdMs      = isKickB ? d.holdMsB : d.holdMsA;
        const float decScale    = bodyDecayMs / d.refDecayMs;
        // During the hold plateau value == velAmp, so recharge() uses its 0.55x headroom branch.
        const float m909FlamHeadroom = in.wasRinging ? d.flamHeadroom : 0.0f;
        const float bodyAttMs = std::max (in.bodyAttMs, d.minBodyAttMs);
        bodyEnv.recharge (bodyAttMs, holdMs, d.decay1Ms, d.decay2Ms, d.decayKnee, decScale, in.velAmp, m909FlamHeadroom, d.maxPeak);

        auto& clk = shared.clicks[static_cast<std::size_t> (in.clickIdx)];
        if (in.wasRinging)
            clk.velAmp = in.velAmp * d.flamClickVelScale;

        // Wire BD TUNE (tone01) to the pitch-sweep decay time, modulated subtly by BD ATTACK (punch01).
        const float fastPitchDecayMs = d.fastPitchDecayMs.eval (in.tone01) * d.fastPitchPunchScale.eval (in.punch01) * pTimeScale;
        const float slowPitchDecayMs = d.slowPitchDecayMs.eval (in.tone01) * pTimeScale;
        pitchEnv.recharge (d.fastPitchAttMs, fastPitchDecayMs, in.velPitchTarget, 0.0f, 1.0f);
        pitchSlowEnv.recharge (d.slowPitchAttMs, slowPitchDecayMs, in.velPitchTarget, 0.0f, 1.0f);
        impEnv.recharge (d.impAttMs, d.impDecayMs.eval (in.punch01), in.wasRinging ? d.impFlamTarget : 1.0f, 0.0f, 1.0f);
        clk.clickEnv.trigger (in.clickAttMs, d.clickEnvDecayMs.eval (in.punch01));
        clk.noiseEnv.trigger (in.clickAttMs, d.noiseEnvDecayMs.eval (in.tone01));

        cachedDecay = in.decay01;
        cachedTone = -1.0f;
        cachedTune = 999.0f;
        coeffCountdown = 0;
        updateFilters (toneSmooth.value(), in.tuneSt, in.velBright, shared.clicks);
    }

    float process (const ProcessInput& in, Shared& shared) noexcept
    {
        const auto& d = *data;
        const float decay = in.decay01;
        const float tone  = in.tone01;
        const float punch = in.punch01;
        const float drive = in.drive01;

        // Track live Decay knob movement without retriggering.
        if (std::fabs (decay - cachedDecay) > 1.0e-3f)
        {
            const float bDec = d.bodyDecayMs.eval (decay) * in.decayScale;
            bodyEnv.setDecayScale (bDec / d.refDecayMs);
            cachedDecay = decay;
        }

        toneSmooth.setTarget (tone);
        const float sTone = toneSmooth.next();
        if (coeffCountdown <= 0)
        {
            if (std::fabs (sTone - cachedTone) > 1.0e-4f || std::fabs (in.tuneSt - cachedTune) > 1.0e-3f)
                updateFilters (sTone, in.tuneSt, in.velBright, shared.clicks);
            coeffCountdown = kCoeffUpdateInterval;
        }
        --coeffCountdown;

        const float ampEnv = bodyEnv.next();
        const float pEnv   = pitchEnv.next();

        const float baseHz      = (isKickB ? d.baseFreqHzB : d.baseFreqHzA) * cachedPitchRatio * in.pitchRatioVar;
        const float pDepthScale = in.gearPitchDepth;
        const float bodyScale   = clampf (1.0f - 0.35f * in.gearBodyNoise, 0.45f, 1.45f);
        const float clickScale  = clampf (1.0f + 0.55f * in.gearBodyNoise, 0.35f, 1.75f);

        const float pSlow = pitchSlowEnv.next();
        const float impE  = impEnv.next();
        const float sweepDepth = d.sweepDepth.eval (punch) * d.sweepToneScale.eval (sTone) * pDepthScale;
        const float slowDepth  = d.slowDepth.eval (punch) * pDepthScale;
        const float pCurve     = pEnv * (d.pitchCurveLin + d.pitchCurveQuad * pEnv);
        const float instFreq   = baseHz * (1.0f + sweepDepth * pCurve + slowDepth * pSlow);

        const float sine = bodyOsc.nextSine (instFreq);
        const float bodyDiff = (sine - prevBodySine) * (static_cast<float> (sampleRate) / (kTwoPi * std::max (baseHz, 20.0f)));
        prevBodySine = sine;

        const float envNorm = bodyEnv.normalized();
        const float velHarm = d.velHarmBase + d.velHarmVel * in.velBright;
        const float h2 = 2.0f * sine * sine - 1.0f;
        const float h3 = sine * (4.0f * sine * sine - 3.0f);
        const float h2Amt = d.h2Amt.eval (sTone) * (d.h2PitchBase + d.h2EnvWeight * envNorm + d.h2PitchAmt * pEnv) * velHarm;
        const float h3Amt = d.h3Amt.eval (sTone) * (d.h3SteadyWeight + d.h3EnvWeight * envNorm + d.h3PitchWeight * pEnv) * velHarm;
        const float impAmt = d.impAmt.eval (punch) * (d.impVelBase + d.impVelAmt * in.velBright) * impE;

        const float bodyRaw = sine + h2 * h2Amt + h3 * h3Amt + bodyDiff * impAmt;
        const float body = bodyLp.processLP (bodyRaw) * ampEnv * bodyScale;

        float transientSum = 0.0f;
        for (auto& clk : shared.clicks)
        {
            if (! clk.isActive())
                continue;
            const float cE = clk.clickEnv.next();
            const float nE = clk.noiseEnv.next();
            const float clickTone = clk.clickOsc.nextTriangle (d.clickToneHz.eval (sTone));
            const float rawNoise = clk.clickBp.processBP (shared.noise.nextWhite() * noiseRateScale);
            clk.noiseLpState = sanitize (clk.noiseLpState + clickNoiseLpCoeff * (rawNoise - clk.noiseLpState));
            const float beaterNoise = clk.noiseLpState * nE;
            const float clickAmt = d.clickAmt.eval (punch) * (d.clickVelBase + d.clickVelAmt * clk.velBright) * clickScale * clk.velAmp;
            transientSum += (clickTone * cE * d.clickToneGain + beaterNoise * d.beaterNoiseGain) * clickAmt;
        }

        const float sample = body * d.bodyOutGain + transientSum;
        return voiceSatAsym (sample, drive, in.velBright, d.satBaseWarmth);
    }

private:
    static constexpr int kCoeffUpdateInterval = 32;

    void updateFilters (float sTone, float tuneSt, float velBright, std::array<KickClickLayer, 2>& clicks) noexcept
    {
        const auto& d = *data;
        cachedTone = sTone;
        cachedTune = tuneSt;
        cachedPitchRatio = semitonesToRatio (clampf (tuneSt, -24.0f, 24.0f));

        const float brightScale = d.brightScaleBase + d.brightScaleVel * velBright;
        bodyLp.setParams (d.bodyLpHz.eval (sTone) * brightScale, d.bodyLpQ);
        const float bpHz = d.clickBpHz.eval (sTone) * brightScale;
        const float bpQ  = d.clickBpQ;

        for (auto& clk : clicks)
            clk.clickBp.setParams (bpHz, bpQ);
    }

    const Kick909Data* data = &kDefaultKick909Data;
    bool isKickB = false;
    double sampleRate = 44100.0;
    float noiseRateScale = 1.0f;
    float clickNoiseLpCoeff = 0.75f;

    PolyBlepOsc bodyOsc;
    HoldDecayEnv bodyEnv;
    ExpEnv pitchEnv;
    ExpEnv pitchSlowEnv;
    ExpEnv impEnv;
    SmoothParam toneSmooth;
    SvfFilter bodyLp;

    float prevBodySine = 0.0f;
    int coeffCountdown = 0;
    float cachedDecay = -1.0f;
    float cachedTone = -1.0f;
    float cachedTune = 999.0f;
    float cachedPitchRatio = 1.0f;
};

} // namespace reza::dsp
