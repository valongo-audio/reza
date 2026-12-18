#pragma once

// Isolated CLUB Handclap engine.
// Pure C++17 DSP depending only on DspPrimitives.h, EngineCurve.h and generated engine data; zero JUCE, zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../EngineCurve.h"
#include "RezaEngine909Data.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace reza::dsp
{

class Clap909
{
public:
    static constexpr int kMaxBursts = 8;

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
        return kDefaultClap909Data.baseFreqHz;
    }

    static float computeTailDecayMs (float decay01) noexcept
    {
        return kDefaultClap909Data.tailDecayMs.eval (decay01);
    }

    void setData (const Clap909Data* engineData) noexcept
    {
        data = (engineData != nullptr) ? engineData : &kDefaultClap909Data;
        const float curTone = toneSmooth.value();
        const float curPunch = punchSmooth.value();
        toneSmooth.prepare (sampleRate, data->glideMs);
        punchSmooth.prepare (sampleRate, data->glideMs);
        toneSmooth.snap (curTone);
        punchSmooth.snap (curPunch);
    }

    const Clap909Data* getData() const noexcept
    {
        return data;
    }

    void prepare (double sr, const Clap909Data* engineData = &kDefaultClap909Data) noexcept
    {
        data = (engineData != nullptr) ? engineData : &kDefaultClap909Data;
        sampleRate = sr > 1000.0 ? sr : 44100.0;
        noiseRateScale = std::sqrt (static_cast<float> (sampleRate) / 48000.0f);

        burstEnv.prepare (sampleRate);
        tailEnv.prepare (sampleRate);
        slowEnv.prepare (sampleRate);
        toneSmooth.prepare (sampleRate, data->glideMs);
        punchSmooth.prepare (sampleRate, data->glideMs);

        mainBp.prepare (sampleRate);
        airBp.prepare (sampleRate);
        tailBp.prepare (sampleRate);
        tailLp.prepare (sampleRate);
        postHp.prepare (sampleRate);

        reset();
    }

    void reset() noexcept
    {
        burstEnv.reset();
        tailEnv.reset();
        slowEnv.reset();
        toneSmooth.snap (0.5f);
        punchSmooth.snap (0.5f);

        mainBp.reset();
        airBp.reset();
        tailBp.reset();
        tailLp.reset();
        postHp.reset();

        velAmp = 0.0f;
        velBright = 0.0f;
        velDecScale = 1.0f;
        burstAttMs = 0.25f;
        microDecayScale = 1.0f;
        microFilterScale = 1.0f;
        microPitchRatio = 1.0f;

        baseTailLpHz = 12000.0f;
        lastTailLpHz = -1.0f;
        darkFloorHz = 1800.0f;
        samplesToUpdate = 0;

        sampleCounter = 0;
        activeNumBursts = std::clamp (static_cast<int> (std::lround (data->numBursts)), 1, kMaxBursts);
        nextBurstIndex = activeNumBursts;
        burstDecayMs = 10.0f;
        burstScheduleSamples.fill (0);

        cachedDecay = -1.0f;
        cachedTone = -1.0f;
        cachedTune = 999.0f;
        cachedPitchRatio = 1.0f;
    }

    bool isActive() const noexcept
    {
        return nextBurstIndex < activeNumBursts || burstEnv.isActive() || tailEnv.isActive() || slowEnv.isActive();
    }

    void trigger (const TriggerInput& in) noexcept
    {
        const auto& d = *data;
        velAmp = in.velAmp;
        velBright = in.velBright;
        velDecScale = in.velDecScale;
        burstAttMs = in.burstAttMs;
        microDecayScale = in.microDecayScale;
        microFilterScale = in.microFilterScale;
        microPitchRatio = in.microPitchRatio;

        mainBp.reset();
        airBp.reset();
        tailBp.reset();
        tailLp.reset();
        postHp.reset();
        burstEnv.reset();
        tailEnv.reset();
        slowEnv.reset();

        // Measured CLUB multi-burst clap scheduler (up to kMaxBursts = 8).
        activeNumBursts = std::clamp (static_cast<int> (std::lround (d.numBursts)), 1, kMaxBursts);
        for (int i = 0; i < activeNumBursts; ++i)
        {
            const float tMs = d.burstTimesMs[static_cast<std::size_t> (i)];
            burstScheduleSamples[static_cast<std::size_t> (i)] =
                static_cast<int> (std::lround (tMs * 0.001f * static_cast<float> (sampleRate)));
        }
        burstDecayMs = d.burstDecayMs.eval (in.punch01);

        sampleCounter = 0;
        nextBurstIndex = 0;

        cachedDecay = in.decay01;
        cachedTone = -1.0f;
        cachedTune = 999.0f;

        toneSmooth.snap (in.tone01);
        punchSmooth.snap (in.punch01);
        postHp.setParams (d.postHpHz, d.postHpQ);
        updateControls (in.decay01, in.tone01, in.punch01, in.tuneSt);
        openTailFilter();

        fireScheduledBursts (in.decay01);
    }

    /** MClub · Classic CLUB handclap: multi-burst slap + ~860 Hz club reverb tail + rate-invariant noise. */
    float process (const ProcessInput& in, NoiseGen& noise) noexcept
    {
        const auto& d = *data;
        if (--samplesToUpdate <= 0)
            updateControls (in.decay01, in.tone01, in.punch01, in.tuneSt);
        if (nextBurstIndex < activeNumBursts)
            fireScheduledBursts (in.decay01);

        const float bEnv = burstEnv.next();
        const float tEnv = tailEnv.next();
        const float sEnv = slowEnv.next();
        ++sampleCounter;

        const float tone  = toneSmooth.next();
        const float punch = punchSmooth.next();

        // Rate-invariant white noise keeps 44.1 / 48 / 96 kHz spectrum and level consistent.
        const float white  = noise.nextWhite() * noiseRateScale;
        const float bpMain = mainBp.processBP (white);
        const float bpAir  = airBp.processBP (white) * (d.airEnvBase + d.airEnvAmt * std::sqrt (clampf (bEnv, 0.0f, 1.0f)));
        const float bpTail = tailBp.processBP (white);

        const float burstLevel = d.burstLevelPunch.eval (punch) * (d.burstVelBase + d.burstVelAmt * velBright);
        const float burstSig   = bEnv * burstLevel;
        const float tailEnvMix = tEnv * (1.0f - d.slowLevel) + sEnv * d.slowLevel;
        const float tailSig    = tailEnvMix * (d.tailPunchBase + d.tailPunchInv * (1.0f - punch));

        const float slapSrc   = bpMain * d.slapMainGain + bpAir * d.slapAirTone.eval (tone) * (d.slapAirVelBase + d.slapAirVelAmt * velBright);
        const float reverbSrc = bpTail * d.reverbTailGain + bpMain * d.reverbMainGain;
        float sample = tailLp.processLP (slapSrc * burstSig * d.slapMixGain + reverbSrc * tailSig * d.reverbMixGain);
        sample = postHp.processHP (sample) * velAmp * d.outGain;

        return voiceSatAsym (sample, in.drive01, velBright, d.satBaseWarmth);
    }

private:
    static constexpr int kUpdateInterval = 32;

    void openTailFilter() noexcept
    {
        const auto& d = *data;
        lastTailLpHz = clampf (baseTailLpHz, d.tailLpMinHz, d.openTailLpMaxHz);
        tailLp.setParams (lastTailLpHz, d.tailLpQ);
        samplesToUpdate = kUpdateInterval;
    }

    void fireScheduledBursts (float decay01) noexcept
    {
        const auto& d = *data;
        while (nextBurstIndex < activeNumBursts &&
               sampleCounter >= burstScheduleSamples[static_cast<std::size_t> (nextBurstIndex)])
        {
            const float weight = d.burstWeights[static_cast<std::size_t> (nextBurstIndex)];
            burstEnv.recharge (burstAttMs, burstDecayMs, weight, 0.0f, weight);
            openTailFilter();

            // Launch the diffuse tail on the final (main) burst, scaled by velocity decay.
            if (nextBurstIndex == activeNumBursts - 1)
            {
                const float tailAttMs = d.tailAttBaseMs + (1.0f - velBright) * d.tailAttVelMs;
                const float tailDecayMs = d.tailDecayMs.eval (decay01) * velDecScale * microDecayScale;
                tailEnv.trigger (tailAttMs, tailDecayMs * d.fastDecayScale);
                slowEnv.trigger (tailAttMs, tailDecayMs * d.slowDecayScale);
            }
            ++nextBurstIndex;
        }
    }

    /** Control-rate update for CLUB clap (runs on hit and every 32 samples). */
    void updateControls (float decay01, float tone01, float punch01, float tuneSt) noexcept
    {
        const auto& d = *data;
        samplesToUpdate = kUpdateInterval;

        if (std::fabs (decay01 - cachedDecay) > 1.0e-3f)
        {
            const float decayMs = d.tailDecayMs.eval (decay01) * velDecScale * microDecayScale;
            if (tailEnv.isActive())
                tailEnv.setDecayMs (decayMs * d.fastDecayScale);
            if (slowEnv.isActive())
                slowEnv.setDecayMs (decayMs * d.slowDecayScale);
            cachedDecay = decay01;
        }

        toneSmooth.setTarget (tone01);
        punchSmooth.setTarget (punch01);

        const float tone = toneSmooth.value();
        if (std::fabs (tone - cachedTone) > 1.0e-4f || std::fabs (tuneSt - cachedTune) > 1.0e-3f)
        {
            cachedTone = tone;
            cachedTune = tuneSt;
            cachedPitchRatio = semitonesToRatio (clampf (tuneSt, -24.0f, 24.0f));
            const float velScale = (d.velScaleBase + d.velScaleVel * velBright) * microFilterScale;
            const float pitchScale = cachedPitchRatio * microPitchRatio;
            // Crisp slap burst bandpass (~1.12 kHz) + distinct lower club reverb bandpass (~860 Hz).
            const float slapHz = d.slapCenterHz * pitchScale * d.slapToneRatio.eval (tone) * velScale;
            const float tailHz = d.tailCenterHz * pitchScale * d.tailToneRatio.eval (tone) * velScale;
            mainBp.setParams (slapHz, d.slapBpQ);
            airBp.setParams (slapHz * d.airFreqRatio, d.airBpQ);
            tailBp.setParams (tailHz, d.tailBpQ);
            baseTailLpHz = clampf (d.baseTailLpHz.eval (tone) * velScale, d.baseTailLpMinHz, d.baseTailLpMaxHz);
            darkFloorHz = clampf (tailHz * d.darkFloorRatio, d.darkFloorMinHz, d.darkFloorMaxHz);
        }

        // Dynamic tail LP keeps slap bursts crisp while the ~860 Hz club reverb tail darkens smoothly.
        const float fastEnv = clampf (std::max (burstEnv.current(), tailEnv.current()), 0.0f, 1.0f);
        const float darkCurve = std::sqrt (fastEnv) * (d.darkCurveBase + d.darkCurveEnv * fastEnv);
        const float lpHz = clampf (darkFloorHz + (baseTailLpHz - darkFloorHz) * darkCurve, d.tailLpMinHz, d.tailLpMaxHz);
        if (std::fabs (lpHz - lastTailLpHz) > lastTailLpHz * 0.015f)
        {
            tailLp.setParams (lpHz, d.tailLpQ);
            lastTailLpHz = lpHz;
        }
    }

    const Clap909Data* data = &kDefaultClap909Data;
    double sampleRate = 44100.0;
    float noiseRateScale = 1.0f;

    ExpEnv burstEnv;
    ExpEnv tailEnv;
    ExpEnv slowEnv;
    SmoothParam toneSmooth;
    SmoothParam punchSmooth;

    SvfFilter mainBp;
    SvfFilter airBp;
    SvfFilter tailBp;
    SvfFilter tailLp;
    SvfFilter postHp;

    float velAmp = 0.0f;
    float velBright = 0.0f;
    float velDecScale = 1.0f;
    float burstAttMs = 0.25f;
    float microDecayScale = 1.0f;
    float microFilterScale = 1.0f;
    float microPitchRatio = 1.0f;

    float baseTailLpHz = 12000.0f;
    float lastTailLpHz = -1.0f;
    float darkFloorHz = 1800.0f;
    int samplesToUpdate = 0;

    int sampleCounter = 0;
    int activeNumBursts = 5;
    int nextBurstIndex = 5;
    float burstDecayMs = 10.0f;
    std::array<int, kMaxBursts> burstScheduleSamples {};

    float cachedDecay = -1.0f;
    float cachedTone = -1.0f;
    float cachedTune = 999.0f;
    float cachedPitchRatio = 1.0f;
};

} // namespace reza::dsp
