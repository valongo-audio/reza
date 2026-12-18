#pragma once

// Isolated CLUB Tom (Low / Mid / High) engine.
// Pure C++17 DSP depending only on DspPrimitives.h, VoiceBase.h, EngineCurve.h and generated engine data; zero JUCE, zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../../dsp/VoiceBase.h"
#include "../EngineCurve.h"
#include "RezaEngine909Data.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace reza::dsp
{

class Tom909
{
public:
    static constexpr int kNumRegisters = 3; // 0 = Low, 1 = Mid, 2 = High

    struct TriggerInput
    {
        float decay01;
        float tone01;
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
        float knobTuneSt;     // Tune knob (+ macro) only: goes through the linear tune law
        float chromaticSt;    // Note offset + pitch bend: exact 2^(st/12), outside the Tune law
        float gearPitchDepth;
    };

    static constexpr float baseFreqHz (int regIndex) noexcept
    {
        return kDefaultTom909Data.baseFreqHz[static_cast<std::size_t> (regIndex < 0 ? 0 : (regIndex >= kNumRegisters ? kNumRegisters - 1 : regIndex))];
    }

    static constexpr float decayScale (int regIndex) noexcept
    {
        return kDefaultTom909Data.decayScale[static_cast<std::size_t> (regIndex < 0 ? 0 : (regIndex >= kNumRegisters ? kNumRegisters - 1 : regIndex))];
    }

    static float computeDecayMs (float decay01, int regIndex) noexcept
    {
        return kDefaultTom909Data.decayMs.eval (decay01) * decayScale (regIndex);
    }

    void setRegister (int regIndex) noexcept
    {
        reg = std::clamp (regIndex, 0, kNumRegisters - 1);
    }

    void setData (const Tom909Data* engineData) noexcept
    {
        data = (engineData != nullptr) ? engineData : &kDefaultTom909Data;
        const float curTone = toneSmooth.value();
        toneSmooth.prepare (sampleRate, data->glideMs);
        toneSmooth.snap (curTone);
    }

    const Tom909Data* getData() const noexcept
    {
        return data;
    }

    void prepare (double sr, int regIndex = 0, const Tom909Data* engineData = &kDefaultTom909Data) noexcept
    {
        data = (engineData != nullptr) ? engineData : &kDefaultTom909Data;
        setRegister (regIndex);
        sampleRate = sr > 1000.0 ? sr : 44100.0;
        invSampleRate = static_cast<float> (1.0 / sampleRate);
        noiseRateScale = std::sqrt (static_cast<float> (sampleRate) / 48000.0f);

        toneSmooth.prepare (sampleRate, data->glideMs);
        ampEnv.prepare (sampleRate);
        pitchEnv.prepare (sampleRate);
        bodyLp.prepare (sampleRate);
        for (auto& a : attacks)
        {
            a.env.prepare (sampleRate);
            a.bp.prepare (sampleRate);
        }
        reset();
    }

    void reset() noexcept
    {
        const auto& d = *data;
        phaseMain = d.phaseMainInit;
        phaseLow = d.phaseLowInit;
        phaseHigh = d.phaseHighInit;
        toneSmooth.snap (0.5f);
        samplesToUpdate = 0;

        ampEnv.reset();
        pitchEnv.reset();
        bodyLp.reset();
        for (auto& a : attacks)
            a.reset();
        nextAttackIdx = 0;

        velGain = 0.0f;
        velBright = 0.0f;
        velDecScale = 1.0f;
        lastDecayMs = 260.0f;
        cachedDecay = -1.0f;
        microDecayScale = 1.0f;
        microFilterScale = 1.0f;
        microPitchRatio = 1.0f;
    }

    bool isActive() const noexcept
    {
        return ampEnv.isActive() || attacks[0].isActive() || attacks[1].isActive();
    }

    void trigger (const TriggerInput& in) noexcept
    {
        const auto& d = *data;
        const auto r = static_cast<std::size_t> (reg);
        const bool wasRinging = ampEnv.isActive() && ampEnv.current() > 1.0e-4f;

        velGain = in.velGain;
        velBright = in.velBright;
        velDecScale = in.velDecScale;
        microDecayScale = in.microDecayScale;
        microFilterScale = in.microFilterScale;
        microPitchRatio = in.microPitchRatio;

        // The 909 tom has three oscillators (main, low ~0.68x, upper mode) locked to fixed starting
        // phases on fresh hits (sigma ~ 0) while continuing smoothly on flams/rolls.
        if (! wasRinging)
        {
            phaseMain = d.phaseMainInit;
            phaseLow  = d.phaseLowInit;
            phaseHigh = d.phaseHighInit;
            toneSmooth.snap (in.tone01);
            bodyLp.reset();
        }
        samplesToUpdate = 0;

        const float rawDecMs = d.decayMs.eval (in.decay01) * d.decayScale[r] * velDecScale * microDecayScale;
        const float decMs = (wasRinging && ampEnv.current() > velGain * d.ghostDecayThreshold)
            ? (d.ghostDecayKeep * lastDecayMs + d.ghostDecayNew * rawDecMs)
            : rawDecMs;
        lastDecayMs = decMs;
        cachedDecay = in.decay01;

        const float ampAttMs = velocityAttackMs (velBright, d.ampAttAccentMs, d.ampAttGhostMs) * in.microAttackScale;
        const float atkAttMs = velocityAttackMs (velBright, d.atkAttAccentMs, d.atkAttGhostMs) * in.microAttackScale;
        const float velPitchTarget = d.velPitchBase + d.velPitchVel * velBright;
        const float headroom = wasRinging ? d.flamHeadroom : 0.0f;

        ampEnv.recharge (ampAttMs, decMs, velGain, headroom, d.maxPeak);

        int aIdx = nextAttackIdx;
        for (int i = 0; i < static_cast<int> (attacks.size()); ++i)
        {
            if (! attacks[static_cast<std::size_t> (i)].isActive())
            {
                aIdx = i;
                break;
            }
        }
        nextAttackIdx = (aIdx + 1) % static_cast<int> (attacks.size());
        auto& atk = attacks[static_cast<std::size_t> (aIdx)];
        atk.velGain = velGain;
        atk.velBright = velBright;
        atk.filterScale = microFilterScale;
        atk.bp.reset();
        atk.env.reset();

        pitchEnv.recharge (d.pitchAttMs, d.pitchDecayMs.eval (in.punch01) * in.gearPitchTime, velPitchTarget, 0.0f, 1.0f);
        atk.env.trigger (atkAttMs, d.atkDecayMs.eval (in.punch01));
    }

    /** MClub · Classic 3-oscillator CLUB tom (low sub-mode + main + upper mode) + rate-invariant stick transient. */
    float process (const ProcessInput& in, NoiseGen& noise) noexcept
    {
        const auto& d = *data;
        const auto r = static_cast<std::size_t> (reg);

        if (std::fabs (in.decay01 - cachedDecay) > 1.0e-3f)
        {
            const float decMs = d.decayMs.eval (in.decay01) * d.decayScale[r] * velDecScale * microDecayScale;
            ampEnv.setDecayMs (decMs);
            lastDecayMs = decMs;
            cachedDecay = in.decay01;
        }

        // ampEnv carries velocity amplitude continuously across retriggers.
        const float env = ampEnv.next();
        const float envNorm = ampEnv.normalized();
        const float pEnv = pitchEnv.next();

        // The linear tune law only shapes the Tune knob; the chromatic offset (note - root + bend)
        // multiplies on top as an exact equal-tempered ratio (exactly 1 when chromaticSt == 0).
        const float knobSt = clampf (in.knobTuneSt, -24.0f, 24.0f);
        const float tuneNorm = knobSt * (1.0f / 12.0f);
        const float knobRatio = d.tuneLinSpan > 1.0e-4f
            ? std::max (0.25f, 1.0f + d.tuneLinSpan * tuneNorm)
            : semitonesToRatio (knobSt);
        const float chromaRatio = in.chromaticSt == 0.0f ? 1.0f : semitonesToRatio (clampf (in.chromaticSt, -24.0f, 24.0f));
        const float tuneRatio = knobRatio * chromaRatio * microPitchRatio;
        const float f0 = d.baseFreqHz[r] * tuneRatio;

        // Frequency-Dependent Damping: upper overtones decay organically before fundamental.
        const float tailDamp = d.tailDampBase + d.tailDampEnv * std::sqrt (envNorm);

        toneSmooth.setTarget (in.tone01);
        const float smTone = toneSmooth.next();
        const float smBright = clampf (d.brightToneWeight * smTone + d.brightVelWeight * velBright, 0.0f, 1.0f);

        const float freq = f0 * (1.0f + pEnv * d.pitchSweepDepth.eval (in.punch01) * in.gearPitchDepth);
        const float lowRatio  = d.lowRatio[r];
        const float highRatio = d.highRatio[r];

        // Shaped CLUB triangle-core VCOs: odd harmonics (h3 ~ -16.5 dB, h5 ~ -30 dB) + subtle asymmetry (h2).
        const float oscDrive = d.oscDrive;
        const float oscAsym  = d.oscAsym[r];
        const float biasDc   = oscDrive > 0.01f ? std::tanh (oscAsym) : 0.0f;
        const auto shapeOsc = [oscDrive] (float phase, float asym, float dc) noexcept -> float
        {
            const float s = std::sin (kTwoPi * phase);
            if (oscDrive <= 0.01f)
                return s;
            return std::tanh (oscDrive * s + asym) - dc;
        };

        const float mainOsc = shapeOsc (phaseMain, oscAsym, biasDc);
        const float lowOsc  = shapeOsc (phaseLow,  oscAsym, biasDc);
        const float highOsc = shapeOsc (phaseHigh, 0.0f,    0.0f);

        phaseMain += clampf (freq * invSampleRate, 0.0f, 0.48f);
        if (phaseMain >= 1.0f) phaseMain -= 1.0f;
        phaseLow += clampf (freq * lowRatio * invSampleRate, 0.0f, 0.48f);
        if (phaseLow >= 1.0f) phaseLow -= 1.0f;
        phaseHigh += clampf (freq * highRatio * invSampleRate, 0.0f, 0.48f);
        if (phaseHigh >= 1.0f) phaseHigh -= 1.0f;

        const float lowAmp  = d.lowAmp[r] * d.lowAmpTone.eval (smTone);
        const float highAmp = d.highAmp[r] * d.highAmpTone.eval (smTone) * (d.highAmpPitchBase + d.highAmpPitchAmt * pEnv);
        const float body = mainOsc + lowOsc * lowAmp + highOsc * highAmp;

        float stickSum = 0.0f;
        for (auto& a : attacks)
        {
            if (! a.isActive())
                continue;
            const float aE = a.env.next();
            const float aBright = clampf (d.brightToneWeight * smTone + d.brightVelWeight * a.velBright, 0.0f, 1.0f);
            a.bp.setParams (d.stickBpHz.eval (aBright) * a.filterScale, d.stickBpQ);
            const float velStick = d.velStickBase + d.velStickVel * a.velBright;
            stickSum += a.bp.processBP (noise.nextWhite() * noiseRateScale) * aE * d.stickPunch.eval (in.punch01) * velStick * a.velGain;
        }

        if (--samplesToUpdate <= 0)
        {
            samplesToUpdate = 16;
            bodyLp.setParams (clampf (d.bodyLpHz.eval (smBright) * tailDamp * microFilterScale, d.bodyLpMinHz, d.bodyLpMaxHz), d.bodyLpQ);
        }

        float bodyEnv = body * env;
        if (d.vcaClipDrive > 0.01f)
            bodyEnv = std::tanh (bodyEnv * d.vcaClipDrive) / d.vcaClipDrive;

        const float regGain = d.regGain[r];
        const float sig = (bodyLp.processLP (bodyEnv) + stickSum * d.stickMixGain) * regGain;
        return voiceSatAsym (sig, in.drive01, velBright, d.satBaseWarmth);
    }

private:
    struct AttackLayer
    {
        ExpEnv env;
        SvfFilter bp;
        float velGain = 0.0f;
        float velBright = 0.0f;
        float filterScale = 1.0f;

        void reset() noexcept
        {
            env.reset();
            bp.reset();
            velGain = 0.0f;
            velBright = 0.0f;
            filterScale = 1.0f;
        }

        bool isActive() const noexcept { return env.isActive(); }
    };

    const Tom909Data* data = &kDefaultTom909Data;
    int reg = 0;
    double sampleRate = 44100.0;
    float invSampleRate = 1.0f / 44100.0f;
    float noiseRateScale = 1.0f;

    float phaseMain = 0.0f;
    float phaseLow = 0.0f;
    float phaseHigh = 0.12f;
    SmoothParam toneSmooth;
    int samplesToUpdate = 0;

    ExpEnv ampEnv;
    ExpEnv pitchEnv;
    SvfFilter bodyLp;
    std::array<AttackLayer, 2> attacks {};
    int nextAttackIdx = 0;

    float velGain = 0.0f;
    float velBright = 0.0f;
    float velDecScale = 1.0f;
    float lastDecayMs = 260.0f;
    float cachedDecay = -1.0f;
    float microDecayScale = 1.0f;
    float microFilterScale = 1.0f;
    float microPitchRatio = 1.0f;
};

} // namespace reza::dsp
