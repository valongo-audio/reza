#pragma once

// WARM Low / Mid / High Tom engine: bridged-T sine + in-phase harmonics on one phase, a flat top
// per register before the decay, slow pitch drop and a pink-noise stick knock. Constants in library/engines/warm.xml. Pure C++17
// DSP; zero JUCE, zero allocations.

#include "../../dsp/DspPrimitives.h"
#include "../EngineCurve.h"
#include "RezaEngine808Data.h"

#include <array>
#include <cmath>
#include <cstddef>

namespace reza::dsp
{

class Tom808
{
public:
    static constexpr int kNumRegisters = 3;

    struct TriggerInput
    {
        float decay01;
        float punch01;
        float gearPitchTime;
        float velGain;
        float velBright;
        float velDecScale;
        float ampAttMs;
        float atkAttMs;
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

    static constexpr int clampRegister (int regIndex) noexcept
    {
        return regIndex < 0 ? 0 : (regIndex >= kNumRegisters ? kNumRegisters - 1 : regIndex);
    }

    static constexpr float baseFreqHz (int regIndex) noexcept
    {
        return kDefaultTom808Data.baseFreqHz[static_cast<std::size_t> (clampRegister (regIndex))];
    }

    void setRegister (int regIndex) noexcept { reg = clampRegister (regIndex); }
    void setData (const Tom808Data* engineData) noexcept { d = engineData != nullptr ? engineData : &kDefaultTom808Data; }

    void prepare (double sr, int regIndex) noexcept
    {
        const double sampleRate = sr > 1000.0 ? sr : 44100.0;
        reg = clampRegister (regIndex);
        invSampleRate = static_cast<float> (1.0 / sampleRate);
        ampEnv.prepare (sampleRate);
        pitchEnv.prepare (sampleRate);
        floorEnv.prepare (sampleRate);
        floorLp.prepare (sampleRate);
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
        phase = 0.0f;
        ampEnv.reset();
        pitchEnv.reset();
        bodyLp.reset();
        for (auto& a : attacks)
            a.reset();
        floorEnv.reset();
        floorLp.reset();
        floorVel = 0.0f;
        floorAgeMs = 0.0f;
        nextAttackIdx = 0;
        velBright = 0.0f;
        velDecScale = 1.0f;
        decayScale = 1.0f;
        filterScale = 1.0f;
        pitchRatioVar = 1.0f;
        lastDecayMs = 260.0f;
        cachedDecay = -1.0f;
    }

    bool isRinging() const noexcept { return ampEnv.isActive() && ampEnv.current() > 1.0e-4f; }

    void trigger (const TriggerInput& in) noexcept
    {
        velBright = in.velBright;
        velDecScale = in.velDecScale;
        decayScale = in.decayScale;
        filterScale = in.filterScale;
        pitchRatioVar = in.pitchRatioVar;

        // One phase for the fundamental and its triangle harmonics: a first hit always starts on the same phase,
        // a roll keeps it running.
        if (! in.wasRinging)
            phase = 0.0f;

        const float rawDecMs = computeDecayMs (in.decay01) * velDecScale * decayScale;
        const float decMs = (in.wasRinging && ampEnv.current() > in.velGain * 1.45f)
            ? (0.72f * lastDecayMs + 0.28f * rawDecMs)
            : rawDecMs;
        lastDecayMs = decMs;
        cachedDecay = in.decay01;

        const float headroom = in.wasRinging ? 0.14f : 0.0f;
        const float holdMs = d->holdMs[static_cast<std::size_t> (reg)];
        ampEnv.recharge (in.ampAttMs, holdMs, decMs, 0.0f, 0.0f, 1.0f, in.velGain, headroom, 1.18f);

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
        atk.velGain = in.velGain;
        atk.velBright = in.velBright;
        atk.filterScale = in.filterScale;
        atk.bp.reset();
        atk.env.reset();

        pitchEnv.recharge (0.20f, d->pitchDecayMs.eval (in.punch01) * in.gearPitchTime * d->pitchDecayScale[static_cast<std::size_t> (reg)], in.velPitchTarget, 0.0f, 1.0f);
        atk.env.trigger (in.atkAttMs, d->knockDecayMs.eval (in.punch01));

        // Broadband floor under the body (808: noiseFloor 0, no RNG call).
        if (d->noiseFloor > 0.0f)
        {
            floorVel = in.velGain;
            floorAgeMs = 0.0f;
            if (d->noiseLpHz > 0.0f)
                floorLp.setParams (d->noiseLpHz, 0.70f);
            floorEnv.trigger (in.atkAttMs, d->noiseDecayMs);
        }
    }

    float process (const ProcessInput& in, NoiseGen& noise) noexcept
    {
        if (std::fabs (in.decay01 - cachedDecay) > 1.0e-3f)
        {
            const float decMs = computeDecayMs (in.decay01) * velDecScale * decayScale;
            ampEnv.setDecayTimes (decMs);
            lastDecayMs = decMs;
            cachedDecay = in.decay01;
        }

        // ampEnv carries velocity amplitude continuously across retriggers.
        const float env = ampEnv.next();
        const float envNorm = ampEnv.normalized();
        const float pEnv = pitchEnv.next();

        const float tuneRatio = semitonesToRatio (clampf (in.tuneSt, -24.0f, 24.0f)) * pitchRatioVar;
        const float f0 = d->baseFreqHz[static_cast<std::size_t> (reg)] * tuneRatio;
        const float tone = in.tone01;
        const float punch = in.punch01;
        const float bright = clampf (0.55f * tone + 0.45f * velBright, 0.0f, 1.0f);

        // Frequency-dependent damping: upper overtones decay before the fundamental.
        const float tailDamp = 0.34f + 0.66f * std::sqrt (envNorm);

        const float freq = f0 * (1.0f + pEnv * d->pitchDepth.eval (punch) * d->pitchDepthScale[static_cast<std::size_t> (reg)] * in.gearPitchDepth);
        // One phase: the sine and the triangle (whose fundamental is in phase with it) can neither add up nor cancel
        // from one hit to the next.
        const float sine = std::sin (kTwoPi * phase);
        const float tri = phase < 0.25f ? 4.0f * phase
                        : phase < 0.75f ? 2.0f - 4.0f * phase
                                        : 4.0f * phase - 4.0f;
        phase += clampf (freq * invSampleRate, 0.0f, 0.48f);
        if (phase >= 1.0f)
            phase -= 1.0f;
        // Zero-mean 2nd harmonic on the same phase; its amount grows with the register, as on the machine.
        const float second = (2.0f * sine * sine - 1.0f) * d->h2Amt[static_cast<std::size_t> (reg)];
        float body = sine * (0.85f - 0.25f * tone) + tri * d->triAmt.eval (tone) + second;
        // In-phase 3rd harmonic (sin 3p = 3 sin p - 4 sin^3 p) for a squarer wave (808: h3Amt 0).
        if (d->h3Amt != 0.0f)
            body += d->h3Amt * sine * (3.0f - 4.0f * sine * sine);

        float knockSum = 0.0f;
        for (auto& a : attacks)
        {
            if (! a.isActive())
                continue;
            const float aE = a.env.next();
            a.bp.setParams (clampf (f0 * d->knockRatio * a.filterScale, 250.0f, 2200.0f), 1.20f);
            const float velStick = 0.18f + 0.82f * a.velBright;
            knockSum += a.bp.processBP (noise.nextPink()) * aE * d->knockAmt.eval (punch) * velStick * a.velGain;
        }

        bodyLp.setParams (clampf (d->bodyLpHz.eval (bright) * tailDamp * filterScale, 160.0f, 10000.0f), 0.85f);
        float sig = bodyLp.processLP (body * env + knockSum) * d->level;
        if (d->noiseFloor > 0.0f && floorEnv.isActive())
        {
            // Pink noise that follows its own decay and is cut at noiseEndMs (a 10 ms fade), as on the machine.
            float gate = 1.0f;
            if (d->noiseEndMs > 0.0f)
            {
                floorAgeMs += 1000.0f * invSampleRate;
                gate = clampf ((d->noiseEndMs + 10.0f - floorAgeMs) * 0.1f, 0.0f, 1.0f);
            }
            const float n = d->noiseLpHz > 0.0f ? floorLp.processLP (noise.nextPink()) : noise.nextPink();
            sig += n * floorEnv.next() * gate * d->noiseFloor * floorVel;
        }
        return voiceSatSym (sig, in.drive01, velBright, d->satWarmth);
    }

    bool isActive() const noexcept
    {
        return ampEnv.isActive() || attacks[0].isActive() || attacks[1].isActive() || floorEnv.isActive();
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

    float computeDecayMs (float decay01) const noexcept
    {
        return d->decayMs.eval (decay01) * d->decayScale[static_cast<std::size_t> (reg)];
    }

    const Tom808Data* d = &kDefaultTom808Data;
    int reg = 0;
    float invSampleRate = 1.0f / 44100.0f;
    float phase = 0.0f;

    HoldDecayEnv ampEnv;
    ExpEnv pitchEnv;
    SvfFilter bodyLp;
    std::array<AttackLayer, 2> attacks {};
    ExpEnv floorEnv;
    SvfFilter floorLp;
    float floorVel = 0.0f;
    float floorAgeMs = 0.0f;
    int nextAttackIdx = 0;

    float velBright = 0.0f;
    float velDecScale = 1.0f;
    float decayScale = 1.0f;
    float filterScale = 1.0f;
    float pitchRatioVar = 1.0f;
    float lastDecayMs = 260.0f;
    float cachedDecay = -1.0f;
};

} // namespace reza::dsp
