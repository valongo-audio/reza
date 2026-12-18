#pragma once

// WARM Clap engine: even 4-burst flam, two-slope darkening tail and a gentle soft limiter
// Constants in library/engines/warm.xml. Pure C++17 DSP; zero JUCE, zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../EngineCurve.h"
#include "RezaEngine808Data.h"

#include <array>
#include <cmath>

namespace reza::dsp
{

class Clap808
{
public:
    struct TriggerInput
    {
        float decay01;
        float tone01;
        float punch01;
        float tuneSt;
        float velAmp;
        float velBright;
        float velDecScale;
        float burstAttMs;
        float decayScale;
        float filterScale;
        float pitchRatioVar;
    };

    struct ProcessInput
    {
        float decay01;
        float tone01;
        float punch01;
        float drive01;
        float tuneSt;
    };

    static constexpr float baseFreqHz() noexcept { return kDefaultClap808Data.baseFreqHz; }

    void setData (const Clap808Data* engineData) noexcept { d = engineData != nullptr ? engineData : &kDefaultClap808Data; }

    void prepare (double sr) noexcept
    {
        sampleRate = sr > 1000.0 ? sr : 44100.0;
        noiseGain = std::sqrt (static_cast<float> (sampleRate) / 48000.0f);
        burstEnv.prepare (sampleRate);
        tailEnv.prepare (sampleRate);
        slowEnv.prepare (sampleRate);
        toneSmooth.prepare (sampleRate, kGlideMs);
        punchSmooth.prepare (sampleRate, kGlideMs);
        mainBp.prepare (sampleRate);
        airBp.prepare (sampleRate);
        tailLp.prepare (sampleRate);
        postHp.prepare (sampleRate);
        reset();
    }

    void reset() noexcept
    {
        burstEnv.reset();
        tailEnv.reset();
        slowEnv.reset();
        mainBp.reset();
        airBp.reset();
        tailLp.reset();
        postHp.reset();
        velAmp = 0.0f;
        velBright = 0.0f;
        velDecScale = 1.0f;
        decayScale = 1.0f;
        filterScale = 1.0f;
        pitchRatioVar = 1.0f;
        burstAttMs = 0.25f;
        burstDecayMs = 10.0f;
        baseTailLpHz = 12000.0f;
        lastTailLpHz = -1.0f;
        darkFloorHz = 1200.0f;
        sampleCounter = 0;
        nextBurstIndex = kNumBursts;
        burstSchedule = {};
        samplesToUpdate = 0;
        cachedDecay = -1.0f;
        cachedTone = -1.0f;
        cachedTune = 999.0f;
    }

    void trigger (const TriggerInput& in) noexcept
    {
        velAmp = in.velAmp;
        velBright = in.velBright;
        velDecScale = in.velDecScale;
        decayScale = in.decayScale;
        filterScale = in.filterScale;
        pitchRatioVar = in.pitchRatioVar;
        burstAttMs = in.burstAttMs;

        mainBp.reset();
        airBp.reset();
        tailLp.reset();
        postHp.reset();
        burstEnv.reset();
        tailEnv.reset();
        slowEnv.reset();

        // Measured WARM clap burst timings and tight burst decay.
        for (int i = 0; i < kNumBursts; ++i)
        {
            const auto u = static_cast<std::size_t> (i);
            burstSchedule[u] = static_cast<int> (std::lround (d->burstTimesMs[u] * 0.001f * static_cast<float> (sampleRate)));
        }
        burstDecayMs = d->burstDecayMs.eval (in.punch01);
        sampleCounter = 0;
        nextBurstIndex = 0;

        cachedDecay = in.decay01;
        cachedTone = -1.0f;
        cachedTune = 999.0f;
        toneSmooth.snap (in.tone01);
        punchSmooth.snap (in.punch01);
        postHp.setParams (d->postHpHz, 0.707f);
        updateControls (in.decay01, in.tone01, in.punch01, in.tuneSt);
        openTailFilter();

        // Burst 0 fires at once when scheduled at sample 0.
        fireScheduledBursts (in.decay01);
    }

    float process (const ProcessInput& in, NoiseGen& noise) noexcept
    {
        if (--samplesToUpdate <= 0)
            updateControls (in.decay01, in.tone01, in.punch01, in.tuneSt);
        if (nextBurstIndex < kNumBursts)
            fireScheduledBursts (in.decay01);

        const float bEnv = burstEnv.next();
        const float tEnv = tailEnv.next();
        const float sEnv = slowEnv.next();
        ++sampleCounter;

        const float tone = toneSmooth.next();
        const float punch = punchSmooth.next();

        // Rate-invariant white noise keeps the 44.1 / 48 / 96 kHz spectrum and level consistent.
        const float white = noise.nextWhite() * noiseGain;
        const float fastEnv = clampf (std::max (bEnv, tEnv), 0.0f, 1.0f);
        const float bpMain = mainBp.processBP (white);
        const float bpAir = airBp.processBP (white) * (0.20f + 0.80f * std::sqrt (fastEnv));

        const float burstLevel = (0.70f + 0.56f * punch) * (0.28f + 0.72f * velBright);
        const float burstSig = bEnv * burstLevel;
        const float tailEnvMix = tEnv * (1.0f - d->slowLevel) + sEnv * d->slowLevel;
        const float tailSig = tailEnvMix * (0.50f + 0.16f * (1.0f - punch));

        const float bodySrc = bpMain * 1.40f + bpAir * (0.30f + 0.42f * tone) * (0.45f + 0.55f * velBright);
        float sample = tailLp.processLP (bodySrc * (burstSig * 0.78f + tailSig * 0.72f));
        sample = postHp.processHP (sample) * velAmp * d->level;

        // Gentle post-velocity soft limiter of the WARM clap VCA/op-amp stage (unity below the knee).
        const float ax = std::fabs (sample);
        if (ax > d->limKnee)
        {
            const float lim = d->limKnee + d->limSpan * std::tanh ((ax - d->limKnee) / d->limSpan);
            sample = (sample >= 0.0f) ? lim : -lim;
        }

        return voiceSatSym (sample, in.drive01, velBright, d->satWarmth);
    }

    bool isActive() const noexcept
    {
        return nextBurstIndex < kNumBursts || burstEnv.isActive() || tailEnv.isActive() || slowEnv.isActive();
    }

private:
    static constexpr int kNumBursts = 4;
    static constexpr int kUpdateInterval = 32;
    static constexpr float kGlideMs = 5.0f;

    void fireScheduledBursts (float decay01) noexcept
    {
        while (nextBurstIndex < kNumBursts && sampleCounter >= burstSchedule[static_cast<std::size_t> (nextBurstIndex)])
        {
            const float weight = d->burstWeights[static_cast<std::size_t> (nextBurstIndex)];
            burstEnv.recharge (burstAttMs, burstDecayMs, weight, 0.0f, weight);
            openTailFilter();

            // The diffuse tail starts on the final (main) burst, scaled by velocity decay.
            if (nextBurstIndex == kNumBursts - 1)
            {
                const float tailAttMs = 2.2f + (1.0f - velBright) * 1.4f;
                const float tailDecayMs = d->tailDecayMs.eval (decay01) * velDecScale * decayScale;
                tailEnv.trigger (tailAttMs, tailDecayMs * d->fastDecayScale);
                slowEnv.trigger (tailAttMs, tailDecayMs * d->slowDecayScale);
            }
            ++nextBurstIndex;
        }
    }

    void openTailFilter() noexcept
    {
        lastTailLpHz = clampf (baseTailLpHz, 1200.0f, 18500.0f);
        tailLp.setParams (lastTailLpHz, 0.707f);
        samplesToUpdate = kUpdateInterval;
    }

    /** Control-rate update (on the hit and every 32 samples). */
    void updateControls (float decay01, float tone01, float punch01, float tuneSt) noexcept
    {
        samplesToUpdate = kUpdateInterval;

        if (std::fabs (decay01 - cachedDecay) > 1.0e-3f)
        {
            const float decayMs = d->tailDecayMs.eval (decay01) * velDecScale * decayScale;
            if (tailEnv.isActive())
                tailEnv.setDecayMs (decayMs * d->fastDecayScale);
            if (slowEnv.isActive())
                slowEnv.setDecayMs (decayMs * d->slowDecayScale);
            cachedDecay = decay01;
        }

        toneSmooth.setTarget (tone01);
        punchSmooth.setTarget (punch01);

        const float tone = toneSmooth.value();
        if (std::fabs (tone - cachedTone) > 1.0e-4f || std::fabs (tuneSt - cachedTune) > 1.0e-3f)
        {
            cachedTone = tone;
            cachedTune = tuneSt;
            const float pitchRatio = semitonesToRatio (clampf (tuneSt, -24.0f, 24.0f));
            const float velScale = (0.56f + 0.44f * velBright) * filterScale;
            const float centerHz = d->baseFreqHz * pitchRatio * pitchRatioVar * d->centerToneScale.eval (tone) * velScale;
            mainBp.setParams (centerHz, d->mainBpQ);
            airBp.setParams (centerHz * d->airRatio, d->airBpQ);
            baseTailLpHz = clampf (d->tailLpHz.eval (tone) * velScale, 2400.0f, d->tailLpMaxHz);
            darkFloorHz = clampf (centerHz * d->darkFloorRatio, 1300.0f, 2900.0f);
        }

        // Two-slope darkening tail: track burst + primary tail so the lingering second slope darkens smoothly.
        const float fastEnv = clampf (std::max (burstEnv.current(), tailEnv.current()), 0.0f, 1.0f);
        const float darkCurve = std::sqrt (fastEnv) * (0.35f + 0.65f * fastEnv);
        const float lpHz = clampf (darkFloorHz + (baseTailLpHz - darkFloorHz) * darkCurve, 1200.0f, d->tailLpMaxHz);
        if (std::fabs (lpHz - lastTailLpHz) > lastTailLpHz * 0.015f)
        {
            tailLp.setParams (lpHz, 0.707f);
            lastTailLpHz = lpHz;
        }
    }

    const Clap808Data* d = &kDefaultClap808Data;
    double sampleRate = 44100.0;
    float noiseGain = 1.0f;

    ExpEnv burstEnv;
    ExpEnv tailEnv;
    ExpEnv slowEnv;
    SmoothParam toneSmooth;
    SmoothParam punchSmooth;
    SvfFilter mainBp;
    SvfFilter airBp;
    SvfFilter tailLp;
    SvfFilter postHp;

    float velAmp = 0.0f;
    float velBright = 0.0f;
    float velDecScale = 1.0f;
    float decayScale = 1.0f;
    float filterScale = 1.0f;
    float pitchRatioVar = 1.0f;
    float burstAttMs = 0.25f;
    float burstDecayMs = 10.0f;
    float baseTailLpHz = 12000.0f;
    float lastTailLpHz = -1.0f;
    float darkFloorHz = 1200.0f;
    int sampleCounter = 0;
    int nextBurstIndex = kNumBursts;
    std::array<int, kNumBursts> burstSchedule {};
    int samplesToUpdate = 0;
    float cachedDecay = -1.0f;
    float cachedTone = -1.0f;
    float cachedTune = 999.0f;
};

} // namespace reza::dsp
