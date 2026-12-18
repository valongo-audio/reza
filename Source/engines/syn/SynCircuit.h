#pragma once

// SYN engine circuit ("Reza" in the UI): one circuit for the 16 slots, voiced by the profile of each
// family (library/engines/syn.xml -> RezaEngineSynData.h). Per hit: a tonal body (Sine / Tri / Saw, RMS-matched,
// starting on its rising zero crossing) whose pitch is modulated (Drop / Rise / Random as exponential FM, Sine as PM
// at audio rates), plus white noise through a TPT SVF (LP / BP / HP, Q-compensated) with an Exp or Clap envelope and
// an optional gate; both mixed at constant power. Tune, Decay, Tone, Reso and Body/Noise are read live with 5 ms of
// smoothing; everything else is latched at trigger. The voice adds its DC blocker after process().
// Pure C++17 DSP: zero JUCE, zero virtuals, zero allocations, zero locks.

#include "../../dsp/DspPrimitives.h"
#include "../EngineCurve.h"
#include "RezaEngineSynData.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace reza::dsp
{

enum class SynWave : std::uint8_t { Sine = 0, Tri = 1, Saw = 2 };
enum class SynMod : std::uint8_t { Drop = 0, Rise = 1, Sine = 2, Random = 3 };
enum class SynNoiseFilter : std::uint8_t { LP = 0, BP = 1, HP = 2 };

/** Linear attack (up or down) -> exponential decay, or -> hold -> 3 ms linear close. Floor at -100 dB. */
class SynEnv
{
public:
    enum class Stage : std::uint8_t { Idle, Attack, Decay, Hold, Release };

    static constexpr float kFloor = 1.0e-5f; // -100 dB

    void reset() noexcept
    {
        value = 0.0f;
        stage = Stage::Idle;
        holdCount = 0.0f;
    }

    /** Continuous recharge: a linear ramp from the current level to `target` over `samples`, then `after`. */
    void rampTo (float target, float samples, Stage after) noexcept
    {
        rampTarget = target;
        afterStage = after;
        holdCount = 0.0f;
        inc = (target - value) / std::max (1.0f, samples);
        stage = (inc == 0.0f) ? after : Stage::Attack;
    }

    /** Recharge that never pulls the level down: above the target the envelope just keeps decaying (no step). */
    void rechargeUp (float target, float samples, Stage after) noexcept
    {
        if (stage != Stage::Idle && value >= target)
        {
            stage = after;
            holdCount = 0.0f;
            return;
        }
        rampTo (target, samples, after);
    }

    void setDecayMul (float m) noexcept { decayMul = m; }
    void setHoldSamples (float n) noexcept { holdSamples = n; }
    void setReleaseSamples (float n) noexcept { releaseSamples = std::max (1.0f, n); }

    float next() noexcept
    {
        switch (stage)
        {
            case Stage::Idle:
                return 0.0f;
            case Stage::Attack:
                value += inc;
                if ((inc > 0.0f && value >= rampTarget) || (inc < 0.0f && value <= rampTarget))
                {
                    value = rampTarget;
                    stage = afterStage;
                    holdCount = 0.0f;
                }
                return value;
            case Stage::Decay:
            {
                const float out = value;
                value *= decayMul;
                if (value < kFloor)
                {
                    value = 0.0f;
                    stage = Stage::Idle;
                }
                return out;
            }
            case Stage::Hold:
                holdCount += 1.0f;
                if (holdCount >= holdSamples)
                {
                    stage = Stage::Release;
                    releaseDec = value / releaseSamples;
                }
                return value;
            case Stage::Release:
            {
                const float out = value;
                value -= releaseDec;
                if (value <= kFloor)
                {
                    value = 0.0f;
                    stage = Stage::Idle;
                }
                return out;
            }
        }
        return 0.0f;
    }

    bool isActive() const noexcept { return stage != Stage::Idle; }
    Stage currentStage() const noexcept { return stage; }
    float level() const noexcept { return value; }

private:
    float value = 0.0f;
    float rampTarget = 0.0f;
    float inc = 0.0f;
    float decayMul = 0.999f;
    float holdSamples = 1.0f;
    float holdCount = 0.0f;
    float releaseSamples = 132.0f;
    float releaseDec = 0.0f;
    Stage stage = Stage::Idle;
    Stage afterStage = Stage::Decay;
};

class SynCircuit
{
public:
    static constexpr float kMaxDepthOct   = 8.0f;
    static constexpr float kMaxPmIndex    = 8.0f;  // rad; provisional
    static constexpr float kMaxQ          = 8.0f;
    static constexpr float kMinFreqHz     = 8.0f;
    static constexpr float kMaxFreqRatio  = 0.45f; // of fs
    static constexpr float kSmoothMs      = 5.0f;
    static constexpr int   kCoeffInterval = 32;
    static constexpr float kWaveRmsGain   = 1.2247449f; // sqrt(3/2): Tri and Saw RMS = sine RMS
    static constexpr float kPmBlendLoHz   = 15.0f;
    static constexpr float kPmBlendHiHz   = 45.0f;
    static constexpr float kGateHoldRatio = 0.4f;
    static constexpr float kGateCloseMs   = 3.0f;
    static constexpr int   kClapBursts    = 4;
    static constexpr float kClapSpacingMs = 10.0f;
    static constexpr float kClapRiseMs    = 0.5f;
    static constexpr float kClapBurstT60Ms = 8.0f;
    static constexpr float kSatWarmth     = 0.08f; // provisional

    struct TriggerInput
    {
        float velAmp;       // curved velocity gain: target peak of the body and noise envelopes
        float vel01;        // velocity after Vel Curve: modulation depth and drive warmth
        float bodyAttackMs; // velocityAttackMs (common to every engine)
        float punch01;
        float pitchDepth;   // gearPitchDepth, 0 .. 2
        float pitchTime;    // gearPitchTime, 0.25 .. 2.5 (= Pitch Time / 100)
        SynWave wave;
        SynMod mod;
        SynNoiseFilter filter;
        bool gate;
        float decayScale = 1.0f;    // Humanize
        float filterScale = 1.0f;   // Humanize
        float pitchRatioVar = 1.0f; // Humanize
    };

    struct ProcessInput
    {
        float tuneSt;    // knob + chromatic offset + pitch bend + Global Tune, live
        float decay01;
        float tone01;
        float reso01;
        float bodyNoise; // -1 (body) .. +1 (noise)
        float drive01;
    };

    // ---- Pure laws, public for the tests ----

    /** Body T60: exponential between the profile points at Decay 0 / 50 / 100. */
    static float bodyT60Ms (const SynProfileData& p, float decay01) noexcept
    {
        const float x = clampf (decay01, 0.0f, 1.0f);
        const float a = std::max (1.0f, p.bodyT60Ms[0]);
        const float b = std::max (1.0f, p.bodyT60Ms[1]);
        const float c = std::max (1.0f, p.bodyT60Ms[2]);
        return x < 0.5f ? a * std::pow (b / a, 2.0f * x) : b * std::pow (c / b, 2.0f * x - 1.0f);
    }

    static float velDepthScale (float vel01) noexcept { return 0.4f + 0.6f * clampf (vel01, 0.0f, 1.0f); }

    /** Pitch modulation depth in octaves, capped at 8. */
    static float depthOct (const SynProfileData& p, float punch01, float pitchDepth, float vel01) noexcept
    {
        return clampf (clampf (punch01, 0.0f, 1.0f) * p.depthOct * clampf (pitchDepth, 0.0f, 2.0f) * velDepthScale (vel01),
                       0.0f, kMaxDepthOct);
    }

    /** PM index (rad) of Sine at audio rates, same law as the depth, capped at kMaxPmIndex. */
    static float pmIndex (const SynProfileData& p, float punch01, float pitchDepth, float vel01) noexcept
    {
        return clampf (clampf (punch01, 0.0f, 1.0f) * p.pmIndex * clampf (pitchDepth, 0.0f, 2.0f) * velDepthScale (vel01),
                       0.0f, kMaxPmIndex);
    }

    /** Sine / Random rate: r = rmax * (rmin / rmax)^u, u = (PT - 25) / 225. */
    static float modRateHz (const SynProfileData& p, float pitchTime) noexcept
    {
        const float u = clampf ((100.0f * pitchTime - 25.0f) / 225.0f, 0.0f, 1.0f);
        const float lo = std::max (0.01f, p.rateMinHz);
        const float hi = std::max (lo, p.rateMaxHz);
        return hi * std::pow (lo / hi, u);
    }

    /** Share of PM (vs. FM vibrato) in Sine mode: smoothstep over 15 .. 45 Hz. */
    static float pmBlend (float rateHz) noexcept
    {
        const float t = clampf ((rateHz - kPmBlendLoHz) / (kPmBlendHiHz - kPmBlendLoHz), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    static float noiseQ (const SynProfileData& p, float reso01) noexcept
    {
        const float q0 = clampf (p.noiseQ, 0.35f, kMaxQ);
        return std::min (kMaxQ, q0 * std::pow (kMaxQ / q0, clampf (reso01, 0.0f, 1.0f)));
    }

    /** Noise share n: n0 moved by Body/Noise (b < 0 -> n0 (1 + b), else n0 + (1 - n0) b). */
    static float noiseMix (const SynProfileData& p, float bodyNoise) noexcept
    {
        const float b = clampf (bodyNoise, -1.0f, 1.0f);
        const float n0 = clampf (p.noiseMix, 0.0f, 1.0f);
        return b < 0.0f ? n0 * (1.0f + b) : n0 + (1.0f - n0) * b;
    }

    // ---- Lifecycle ----

    /** Profile of the slot; `baseIndex` picks Kick/Snare B or the Tom register (falls back to the first base). */
    void setProfile (const SynProfileData* p, std::size_t baseIndex = 0) noexcept
    {
        profile = p != nullptr ? p : &kDefaultSynKickData;
        const std::size_t i = baseIndex < profile->baseHz.size() ? baseIndex : 0;
        baseHz = profile->baseHz[i] > 0.0f ? profile->baseHz[i] : profile->baseHz[0];
    }

    void prepare (double sr, std::uint32_t seed) noexcept
    {
        sampleRate = static_cast<float> (sr > 1000.0 ? sr : 44100.0);
        invSr = 1.0f / sampleRate;
        noiseSeed = seed;
        noiseGain = std::sqrt (sampleRate / 48000.0f);
        svf.prepare (sampleRate);
        tuneSm.prepare (sampleRate, kSmoothMs);
        decaySm.prepare (sampleRate, kSmoothMs);
        toneSm.prepare (sampleRate, kSmoothMs);
        resoSm.prepare (sampleRate, kSmoothMs);
        mixSm.prepare (sampleRate, kSmoothMs);
        clapBurstMul = decayMulFor (kClapBurstT60Ms);
        noiseEnv.setReleaseSamples (kGateCloseMs * 0.001f * sampleRate);
        reset();
    }

    void reset() noexcept
    {
        noise.seed (noiseSeed);
        rngState = (noiseSeed ^ 0x6d2b79f5u) != 0u ? (noiseSeed ^ 0x6d2b79f5u) : 0x2545f491u;
        bodyEnv.reset();
        noiseEnv.reset();
        svf.reset();
        phase = 0.0f;
        pmCycles = 0.0f;
        prevPmCycles = 0.0f;
        modEnv = 0.0f;
        modTheta = 0.0f;
        randHoldPhase = 0.0f;
        randHeld = 0.0f;
        randSmooth = 0.0f;
        clapCount = 0.0f;
        clapNext = kClapBursts;
        coeffCountdown = 0;
        snapPending = true;
        lastMix = -1.0f;
        freqHz = baseHz;
    }

    bool isActive() const noexcept { return bodyEnv.isActive() || noiseEnv.isActive() || clapNext < kClapBursts; }
    bool isRinging() const noexcept { return isActive() && std::max (bodyEnv.level(), noiseEnv.level()) > 1.0e-4f; }

    // Read-only probes for the tests.
    float bodyEnvLevel() const noexcept { return bodyEnv.level(); }
    float noiseEnvLevel() const noexcept { return noiseEnv.level(); }
    SynEnv::Stage noiseEnvStage() const noexcept { return noiseEnv.currentStage(); }
    float currentFreqHz() const noexcept { return freqHz; }

    void trigger (const TriggerInput& in) noexcept
    {
        const auto& p = *profile;
        const bool fromRest = ! isActive();
        wave = in.wave;
        mod = in.mod;
        filter = in.filter;
        gate = in.gate;
        velAmp = clampf (in.velAmp, 0.0f, 1.5f);
        vel01 = clampf (in.vel01, 0.0f, 1.0f);
        decayScale = in.decayScale;
        filterScale = in.filterScale;
        pitchRatioVar = in.pitchRatioVar;

        if (fromRest)
        {
            // Hits from rest are identical: body on its rising zero crossing, fresh filter and noise.
            phase = (wave == SynWave::Saw) ? 0.5f : 0.0f;
            noise.seed (noiseSeed);
            svf.reset();
            bodyEnv.reset();
            noiseEnv.reset();
            snapPending = true;
        }
        else
        {
            // Fold the running phase offset into the carrier so the waveform continues without a step.
            phase = wrap01 (phase + pmCycles);
        }
        pmCycles = 0.0f;
        prevPmCycles = 0.0f;

        // Modulation restarts at t = 0.
        depth = depthOct (p, in.punch01, in.pitchDepth, vel01);
        index = pmIndex (p, in.punch01, in.pitchDepth, vel01);
        rateHz = modRateHz (p, in.pitchTime);
        blend = pmBlend (rateHz);
        modEnv = 1.0f;
        modMul = std::exp (-1.0f / std::max (1.0f, std::max (0.05f, p.tauMs * in.pitchTime) * 0.001f * sampleRate));
        modTheta = 0.0f;
        randHoldPhase = 0.0f;
        randHeld = nextRandom();
        randSmooth = 0.0f;
        randCoeff = 1.0f - std::exp (-kTwoPi * rateHz * invSr);

        // Envelopes recharge from their current level (no reset on a continuous retrigger).
        bodyEnv.rechargeUp (velAmp, std::max (0.0f, in.bodyAttackMs) * 0.001f * sampleRate, SynEnv::Stage::Decay);
        clapMode = p.noiseClap >= 0.5f;
        clapCount = 0.0f;
        clapNext = clapMode ? 0 : kClapBursts;
        if (clapMode)
            fireClapBurst();
        else
            startNoise (std::max (0.0f, p.noiseAttackMs), gate ? SynEnv::Stage::Hold : SynEnv::Stage::Decay);
        coeffCountdown = 0;
    }

    float process (const ProcessInput& in) noexcept
    {
        const auto& p = *profile;
        const float toneLog2 = std::log2 (std::max (1.0f, p.noiseCutHz.eval (clampf (in.tone01, 0.0f, 1.0f))));
        const float mixTarget = noiseMix (p, in.bodyNoise);
        const float tuneTarget = clampf (in.tuneSt, -48.0f, 48.0f);
        if (snapPending)
        {
            tuneSm.snap (tuneTarget);
            decaySm.snap (in.decay01);
            toneSm.snap (toneLog2);
            resoSm.snap (in.reso01);
            mixSm.snap (mixTarget);
            snapPending = false;
            coeffCountdown = 0;
        }
        tuneSm.setTarget (tuneTarget);
        decaySm.setTarget (in.decay01);
        toneSm.setTarget (toneLog2);
        resoSm.setTarget (in.reso01);
        mixSm.setTarget (mixTarget);
        const float st = tuneSm.next();
        decaySm.next();
        toneSm.next();
        resoSm.next();
        const float n = mixSm.next();

        if (--coeffCountdown <= 0)
        {
            coeffCountdown = kCoeffInterval;
            updateCoefficients();
        }

        // Clap: the next burst at 10 / 20 / 30 ms.
        if (clapNext < kClapBursts)
        {
            clapCount += 1.0f;
            if (clapCount >= static_cast<float> (clapNext) * kClapSpacingMs * 0.001f * sampleRate)
                fireClapBurst();
        }

        // ---- Body ----
        float fmOct = 0.0f;
        switch (mod)
        {
            case SynMod::Drop:
                fmOct = depth * modEnv;
                modEnv *= modMul;
                break;
            case SynMod::Rise:
                fmOct = -depth * modEnv;
                modEnv *= modMul;
                break;
            case SynMod::Sine:
            {
                const float s = std::sin (kTwoPi * modTheta);
                fmOct = (1.0f - blend) * depth * s;
                pmCycles = blend * index * s * (1.0f / kTwoPi);
                modTheta += rateHz * invSr;
                modTheta -= std::floor (modTheta);
                break;
            }
            case SynMod::Random:
                randHoldPhase += rateHz * invSr;
                if (randHoldPhase >= 1.0f)
                {
                    randHoldPhase -= std::floor (randHoldPhase);
                    randHeld = nextRandom();
                }
                randSmooth += randCoeff * (randHeld - randSmooth);
                fmOct = depth * randSmooth;
                break;
        }
        if (modEnv < 1.0e-7f)
            modEnv = 0.0f;

        freqHz = clampf (baseHz * pitchRatioVar * std::exp2 (st * (1.0f / 12.0f) + fmOct),
                         kMinFreqHz, kMaxFreqRatio * sampleRate);
        const float dt = freqHz * invSr;
        const float effPhase = wrap01 (phase + pmCycles);
        const float effDt = clampf (std::fabs (dt + pmCycles - prevPmCycles), 1.0e-6f, 0.48f);
        prevPmCycles = pmCycles;

        float osc = 0.0f;
        switch (wave)
        {
            case SynWave::Sine: osc = std::sin (kTwoPi * effPhase); break;
            case SynWave::Tri:  osc = kWaveRmsGain * triBlamp (effPhase, effDt); break;
            case SynWave::Saw:  osc = kWaveRmsGain * (2.0f * effPhase - 1.0f - polyBlep (effPhase, effDt)); break;
        }
        phase = wrap01 (phase + dt);
        const float body = osc * bodyEnv.next();

        // ---- Noise ----
        const auto f = svf.process (noise.nextWhite() * noiseGain);
        const float filtered = (filter == SynNoiseFilter::LP) ? f.lp : (filter == SynNoiseFilter::BP ? f.bp : f.hp);
        const float noiseSig = filtered * qComp * noiseEnv.next();

        // ---- Constant-power mix and output ----
        if (! isUnchanged (n, lastMix))
        {
            lastMix = n;
            bodyGain = std::cos (n * kPi * 0.5f);
            noiseGainMix = std::sin (n * kPi * 0.5f);
        }
        const float sig = (body * bodyGain + noiseSig * noiseGainMix) * p.level;
        return sanitize (voiceSatSym (sig, in.drive01, vel01, kSatWarmth));
    }

private:
    static float wrap01 (float x) noexcept { return x - std::floor (x); }

    /** Saw step residual (step of 2 at phase 0), dt in phase units. */
    static float polyBlep (float t, float dt) noexcept
    {
        if (t < dt)
        {
            const float x = t / dt;
            return x + x - x * x - 1.0f;
        }
        if (t > 1.0f - dt)
        {
            const float x = (t - 1.0f) / dt;
            return x * x + x + x + 1.0f;
        }
        return 0.0f;
    }

    /** Triangle (0 at phase 0, rising) with 2-point polyBLAMP at the corners 0.25 (slope -8) and 0.75 (+8). */
    static float triBlamp (float t, float dt) noexcept
    {
        float out = t < 0.25f ? 4.0f * t : (t < 0.75f ? 2.0f - 4.0f * t : 4.0f * t - 4.0f);
        auto corner = [&] (float c, float slopeChange)
        {
            float d = t - c;
            d -= std::floor (d + 0.5f); // signed distance in [-0.5, 0.5)
            const float x = std::fabs (d) / dt;
            if (x < 1.0f)
            {
                const float r = 1.0f - x;
                out += slopeChange * dt * r * r * r * (1.0f / 6.0f);
            }
        };
        corner (0.25f, -8.0f);
        corner (0.75f, 8.0f);
        return out;
    }

    float decayMulFor (float t60Ms) const noexcept
    {
        return std::exp (-6.907755f / std::max (4.0f, t60Ms * 0.001f * sampleRate));
    }

    float nextRandom() noexcept
    {
        std::uint32_t x = rngState;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        rngState = x;
        return static_cast<float> (static_cast<std::int32_t> (x >> 8) - 8388608) * (1.0f / 8388608.0f);
    }

    /** Exp / gate start, and every Clap burst: gate retriggers may ramp down (3 ms), decays only recharge up. */
    void startNoise (float attackMs, SynEnv::Stage after) noexcept
    {
        const float attackSamples = attackMs * 0.001f * sampleRate;
        if (gate && noiseEnv.isActive() && noiseEnv.level() > velAmp)
            noiseEnv.rampTo (velAmp, kGateCloseMs * 0.001f * sampleRate, after);
        else if (gate)
            noiseEnv.rampTo (velAmp, attackSamples, after);
        else
            noiseEnv.rechargeUp (velAmp, attackSamples, after);
    }

    void fireClapBurst() noexcept
    {
        const bool last = clapNext == kClapBursts - 1;
        // The last burst opens the tail (or the gate plateau); the earlier ones die with their own 8 ms T60.
        noiseEnv.setDecayMul (last ? noiseDecayMul : clapBurstMul);
        startNoise (kClapRiseMs, last && gate ? SynEnv::Stage::Hold : SynEnv::Stage::Decay);
        ++clapNext;
    }

    void updateCoefficients() noexcept
    {
        const auto& p = *profile;
        const float bodyT60 = bodyT60Ms (p, decaySm.value()) * decayScale;
        const float noiseT60 = bodyT60 * std::max (0.01f, p.noiseDecayRatio);
        bodyEnv.setDecayMul (decayMulFor (bodyT60));
        noiseDecayMul = decayMulFor (noiseT60);
        if (! clapMode || clapNext >= kClapBursts)
            noiseEnv.setDecayMul (noiseDecayMul);
        noiseEnv.setHoldSamples (kGateHoldRatio * noiseT60 * 0.001f * sampleRate);

        const float q = noiseQ (p, resoSm.value());
        svf.setParams (std::exp2 (toneSm.value()) * filterScale, q);
        qComp = 1.0f / std::sqrt (std::max (1.0f, q));
    }

    const SynProfileData* profile = &kDefaultSynKickData;
    float baseHz = 50.0f;
    float sampleRate = 44100.0f;
    float invSr = 1.0f / 44100.0f;

    NoiseGen noise;
    std::uint32_t noiseSeed = 1u;
    std::uint32_t rngState = 0x2545f491u;
    float noiseGain = 1.0f;
    SvfFilter svf;
    float qComp = 1.0f;
    SynEnv bodyEnv;
    SynEnv noiseEnv;
    float noiseDecayMul = 0.999f;
    float clapBurstMul = 0.99f;

    SmoothParam tuneSm, decaySm, toneSm, resoSm, mixSm;
    int coeffCountdown = 0;
    bool snapPending = true;
    float lastMix = -1.0f;
    float bodyGain = 1.0f;
    float noiseGainMix = 0.0f;

    // Latched at trigger.
    SynWave wave = SynWave::Sine;
    SynMod mod = SynMod::Drop;
    SynNoiseFilter filter = SynNoiseFilter::BP;
    bool gate = false;
    bool clapMode = false;
    float velAmp = 0.0f;
    float vel01 = 0.0f;
    float decayScale = 1.0f;
    float filterScale = 1.0f;
    float pitchRatioVar = 1.0f;
    float depth = 0.0f;
    float index = 0.0f;
    float rateHz = 1.0f;
    float blend = 0.0f;

    // Running state.
    float phase = 0.0f;
    float pmCycles = 0.0f;
    float prevPmCycles = 0.0f;
    float freqHz = 50.0f;
    float modEnv = 0.0f;
    float modMul = 0.99f;
    float modTheta = 0.0f;
    float randHoldPhase = 0.0f;
    float randHeld = 0.0f;
    float randSmooth = 0.0f;
    float randCoeff = 0.01f;
    float clapCount = 0.0f;
    int clapNext = kClapBursts;
};

} // namespace reza::dsp
