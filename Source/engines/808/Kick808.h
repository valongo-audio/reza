#pragma once

// WARM Kick A/B engine: warm bridged-T sub with a multi-scale pitch drop.
// Constants in library/engines/warm.xml.
// Pure C++17 DSP depending only on DspPrimitives.h and generated engine data; zero JUCE, zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../EngineCurve.h"
#include "RezaEngine808Data.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace reza::dsp
{

class Kick808
{
public:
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
        float phaseOffset;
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
        float gearBodyNoise;
        float decayScale;
        float pitchRatioVar;
    };

    static constexpr float baseFreqHz (bool isSecondary = false) noexcept
    {
        return isSecondary ? kDefaultKick808Data.baseFreqHzB : kDefaultKick808Data.baseFreqHzA;
    }

    void setData (const Kick808Data* engineData) noexcept { d = engineData != nullptr ? engineData : &kDefaultKick808Data; }

    void prepare (double sr, bool secondary) noexcept
    {
        sampleRate = sr > 1000.0 ? sr : 44100.0;
        isKickB = secondary;
        noiseRateScale = std::sqrt (static_cast<float> (sampleRate) / 48000.0f);
        clickNoiseLpCoeff = 1.0f - std::exp (-kTwoPi * d->clickNoiseLpHz / static_cast<float> (sampleRate));

        bodyOsc.prepare (sampleRate);
        bodyEnv.prepare (sampleRate);
        pitchEnv.prepare (sampleRate);
        pitchSlowEnv.prepare (sampleRate);
        impEnv.prepare (sampleRate);
        toneSmooth.prepare (sampleRate, d->toneSmoothMs);
        bodyLp.prepare (sampleRate);
        for (auto& c : clicks)
        {
            c.osc.prepare (sampleRate);
            c.env.prepare (sampleRate);
            c.noiseEnv.prepare (sampleRate);
            c.bp.prepare (sampleRate);
        }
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
        bodyLp.reset();
        for (auto& c : clicks)
        {
            c.osc.reset (0.0f);
            c.env.reset();
            c.noiseEnv.reset();
            c.bp.reset();
            c.noiseLpState = 0.0f;
            c.velAmp = 0.0f;
            c.velBright = 0.0f;
        }
        nextClickIdx = 0;
        prevBodySine = 0.0f;
        coeffCountdown = 0;
        velBright = 0.0f;
        cachedDecay = -1.0f;
        cachedTone = -1.0f;
        cachedTune = 999.0f;
        cachedPitchRatio = 1.0f;
    }

    bool isBodyRinging() const noexcept
    {
        return bodyEnv.isActive() && bodyEnv.current() > 1.0e-4f;
    }

    void trigger (const TriggerInput& in) noexcept
    {
        velBright = in.velBright;

        // Pick an idle click layer so overlapping flam clicks superimpose without cutting each other.
        int cIdx = nextClickIdx;
        for (int i = 0; i < static_cast<int> (clicks.size()); ++i)
        {
            if (! clicks[static_cast<std::size_t> (i)].isActive())
            {
                cIdx = i;
                break;
            }
        }
        nextClickIdx = (cIdx + 1) % static_cast<int> (clicks.size());
        auto& clk = clicks[static_cast<std::size_t> (cIdx)];
        clk.velAmp = in.velAmp;
        clk.velBright = in.velBright;
        clk.osc.reset (in.phaseOffset);
        clk.bp.reset();
        clk.noiseLpState = 0.0f;

        // Coherent initial phase from idle; free-running sub phase when re-charging on flams.
        if (! in.wasRinging)
        {
            bodyOsc.reset (d->coherentInitPhase);
            prevBodySine = std::sin (kTwoPi * bodyOsc.getPhase());
            toneSmooth.snap (in.tone01);
            bodyLp.reset();
        }
        else
        {
            toneSmooth.setTarget (in.tone01);
        }

        const float bodyDecayMs = d->bodyDecayMs.eval (in.decay01) * in.decayScale;
        const float flamHeadroom = in.wasRinging ? d->flamHeadroom : 0.0f;
        const float pTime = in.gearPitchTime;

        bodyEnv.recharge (std::max (d->minBodyAttMs, in.bodyAttMs), bodyDecayMs, in.velAmp, flamHeadroom, d->maxPeak);
        pitchEnv.recharge (0.20f, d->fastPitchDecayMs.eval (in.punch01) * pTime, in.velPitchTarget, 0.0f, 1.0f);
        pitchSlowEnv.recharge (0.20f, d->slowPitchDecayMs.eval (in.punch01) * pTime, in.velPitchTarget, 0.0f, 1.0f);
        impEnv.recharge (0.15f, d->impDecayMs.eval (in.punch01), 1.0f, 0.0f, 1.0f);
        clk.env.trigger (in.clickAttMs, d->clickDecayMs.eval (in.punch01));
        clk.noiseEnv.trigger (in.clickAttMs, d->clickNoiseDecayMs);

        cachedDecay = in.decay01;
        coeffCountdown = 0;
        updateFilters (toneSmooth.value(), in.tuneSt);
    }

    float process (const ProcessInput& in, NoiseGen& noise) noexcept
    {
        // Track live Decay knob movement without retriggering.
        if (std::fabs (in.decay01 - cachedDecay) > 1.0e-3f)
        {
            bodyEnv.setDecayMs (d->bodyDecayMs.eval (in.decay01) * in.decayScale);
            cachedDecay = in.decay01;
        }

        toneSmooth.setTarget (in.tone01);
        const float sTone = toneSmooth.next();
        if (coeffCountdown <= 0)
        {
            if (std::fabs (sTone - cachedTone) > 1.0e-4f || std::fabs (in.tuneSt - cachedTune) > 1.0e-3f)
                updateFilters (sTone, in.tuneSt);
            coeffCountdown = kCoeffUpdateInterval;
        }
        --coeffCountdown;

        // bodyEnv carries velocity amplitude continuously across retriggers (click-free flams).
        const float ampEnv = bodyEnv.next();
        const float pEnv = pitchEnv.next();
        const float pSlow = pitchSlowEnv.next();
        const float impE = impEnv.next();

        const float baseHz = (isKickB ? d->baseFreqHzB : d->baseFreqHzA) * cachedPitchRatio * in.pitchRatioVar;
        const float bodyScale = clampf (1.0f - 0.35f * in.gearBodyNoise, 0.45f, 1.45f);
        const float clickScale = clampf (1.0f + 0.55f * in.gearBodyNoise, 0.35f, 1.75f);
        const float punch = in.punch01;

        // Multi-scale pitch drop: fast onset (first half-cycles) + smooth glide toward the base pitch.
        const float fastDepth = d->fastDepth.eval (punch) * in.gearPitchDepth;
        const float slowDepth = d->slowDepth.eval (punch) * in.gearPitchDepth;
        const float instFreq = baseHz * (1.0f + fastDepth * pEnv * (0.35f + 0.65f * pEnv) + slowDepth * pSlow);

        const float sine = bodyOsc.nextSine (instFreq);
        const float bodyDiff = (sine - prevBodySine) * (static_cast<float> (sampleRate) / (kTwoPi * std::max (baseHz, 20.0f)));
        prevBodySine = sine;

        // Envelope-linked 2nd & 3rd harmonics (fade faster than the fundamental) + phase-coherent differentiated thud.
        const float envNorm = bodyEnv.normalized();
        const float velHarm = 0.45f + 0.55f * velBright;
        const float h2 = 2.0f * sine * sine - 1.0f;
        const float h3 = sine * (4.0f * sine * sine - 3.0f);
        const float h2Amt = d->h2Amt.eval (sTone) * envNorm * (0.50f + 0.50f * envNorm) * velHarm;
        // h3PitchWeight splits the 3rd harmonic between the body envelope and the fast pitch envelope.
        const float h3W = d->h3PitchWeight;
        const float h3Amt = d->h3Amt.eval (sTone) * ((1.0f - h3W) * envNorm * envNorm + h3W * pEnv) * velHarm;
        const float impAmt = d->impAmt.eval (punch) * (0.35f + 0.65f * velBright) * impE;

        const float bodyRaw = sine + h2 * h2Amt + h3 * h3Amt + bodyDiff * impAmt;
        const float body = bodyLp.processLP (bodyRaw) * ampEnv * bodyScale;

        float clickSum = 0.0f;
        for (auto& clk : clicks)
        {
            if (! clk.isActive())
                continue;
            const float cE = clk.env.next();
            const float nE = clk.noiseEnv.next();
            const float clickSine = clk.osc.nextSine (baseHz * d->clickRatio + d->clickToneHz * sTone);
            const float rawNoise = clk.bp.processBP (noise.nextWhite() * noiseRateScale);
            clk.noiseLpState = sanitize (clk.noiseLpState + clickNoiseLpCoeff * (rawNoise - clk.noiseLpState));
            const float clickNoise = clk.noiseLpState * nE;
            const float clickAmt = d->clickAmt.eval (punch) * (0.25f + 0.75f * clk.velBright) * clickScale * clk.velAmp;
            clickSum += (clickSine * cE * 0.68f + clickNoise * 0.40f) * clickAmt;
        }

        const float sample = body * d->bodyLevel + clickSum;
        return voiceSatSym (sample, in.drive01, velBright, d->satWarmth);
    }

    bool isActive() const noexcept
    {
        return bodyEnv.isActive() || clicks[0].isActive() || clicks[1].isActive();
    }

private:
    struct ClickLayer
    {
        PolyBlepOsc osc;
        ExpEnv env;
        ExpEnv noiseEnv;
        SvfFilter bp;
        float noiseLpState = 0.0f;
        float velAmp = 0.0f;
        float velBright = 0.0f;

        bool isActive() const noexcept { return env.isActive() || noiseEnv.isActive(); }
    };

    static constexpr int kCoeffUpdateInterval = 32;

    void updateFilters (float sTone, float tuneSt) noexcept
    {
        cachedTone = sTone;
        cachedTune = tuneSt;
        cachedPitchRatio = semitonesToRatio (clampf (tuneSt, -24.0f, 24.0f));

        const float brightScale = 0.58f + 0.42f * velBright;
        bodyLp.setParams (d->bodyLpHz.eval (sTone) * brightScale, d->bodyLpQ);
        const float bpHz = d->clickBpHz.eval (sTone);
        for (auto& clk : clicks)
            clk.bp.setParams (bpHz, d->clickBpQ);
    }

    const Kick808Data* d = &kDefaultKick808Data;
    double sampleRate = 44100.0;
    bool isKickB = false;
    float noiseRateScale = 1.0f;
    float clickNoiseLpCoeff = 0.75f;

    PolyBlepOsc bodyOsc;
    ExpEnv bodyEnv;
    ExpEnv pitchEnv;
    ExpEnv pitchSlowEnv;
    ExpEnv impEnv;
    SmoothParam toneSmooth;
    SvfFilter bodyLp;
    std::array<ClickLayer, 2> clicks {};
    int nextClickIdx = 0;

    float prevBodySine = 0.0f;
    int coeffCountdown = 0;
    float velBright = 0.0f;
    float cachedDecay = -1.0f;
    float cachedTone = -1.0f;
    float cachedTune = 999.0f;
    float cachedPitchRatio = 1.0f;
};

} // namespace reza::dsp
