#pragma once

// Pure C++17 DSP primitives for Reza (zero JUCE dependency, zero allocations, sample-rate agnostic).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace reza::dsp
{

inline constexpr float kPi    = 3.14159265358979323846f;
inline constexpr float kTwoPi = 6.28318530717958647692f;

/** Flushes NaN, Inf, and subnormals to zero. */
inline float sanitize (float x) noexcept
{
    if (! std::isfinite (x) || std::fabs (x) < 1.0e-18f)
        return 0.0f;
    return x;
}

inline float clampf (float x, float lo, float hi) noexcept
{
    return x < lo ? lo : (x > hi ? hi : x);
}

/** Exact comparison for "has this control moved since the last time" checks (a NaN never counts as a change). */
inline bool isUnchanged (float a, float b) noexcept
{
    return ! (a < b) && ! (a > b);
}

inline float dbToGain (float db) noexcept
{
    if (db <= -59.9f)
        return 0.0f;
    return std::pow (10.0f, db * 0.05f);
}

inline float expRange (float norm01, float minVal, float maxVal) noexcept
{
    const float t = clampf (norm01, 0.0f, 1.0f);
    return minVal * std::pow (maxVal / minVal, t);
}

inline float semitonesToRatio (float st) noexcept
{
    return std::pow (2.0f, st / 12.0f);
}

/** Fast deterministic xorshift32 PRNG (no global state, audio-thread safe). */
class NoiseGen
{
public:
    void seed (std::uint32_t s) noexcept
    {
        state = (s == 0u) ? 0x12345678u : s;
        pinkB0 = pinkB1 = pinkB2 = 0.0f;
    }

    /** White noise in [-1, 1]. */
    float nextWhite() noexcept
    {
        std::uint32_t x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x;
        // Map upper 24 bits to [-1, 1]
        return static_cast<float> (static_cast<std::int32_t> (x >> 8) - 8388608) * (1.0f / 8388608.0f);
    }

    /** Lightweight 3-pole approximate pink noise, normalized around [-1, 1]. */
    float nextPink() noexcept
    {
        const float w = nextWhite();
        pinkB0 = 0.99765f * pinkB0 + w * 0.0990460f;
        pinkB1 = 0.96300f * pinkB1 + w * 0.2965164f;
        pinkB2 = 0.57000f * pinkB2 + w * 1.0526913f;
        return clampf ((pinkB0 + pinkB1 + pinkB2 + w * 0.1848f) * 0.22f, -1.0f, 1.0f);
    }

private:
    std::uint32_t state = 0x9e3779b9u;
    float pinkB0 = 0.0f, pinkB1 = 0.0f, pinkB2 = 0.0f;
};

/** One-pole exponential smoother to prevent zipper noise. */
class SmoothParam
{
public:
    void prepare (double sr, float timeMs = 5.0f) noexcept
    {
        sampleRate = sr > 1000.0 ? sr : 44100.0;
        setTimeMs (timeMs);
    }

    void setTimeMs (float timeMs) noexcept
    {
        const float samples = std::max (1.0f, static_cast<float> (sampleRate) * timeMs * 0.001f);
        coeff = 1.0f - std::exp (-1.0f / samples);
    }

    void snap (float v) noexcept { current = target = v; }
    void setTarget (float v) noexcept { target = v; }

    float next() noexcept
    {
        current += coeff * (target - current);
        if (std::fabs (target - current) < 1.0e-7f)
            current = target;
        return current;
    }

    float value() const noexcept { return current; }

private:
    double sampleRate = 44100.0;
    float coeff = 0.01f;
    float current = 0.0f;
    float target = 0.0f;
};

/**
 * Pitch bend applied to one sub-voice, in semitones: one-pole toward the slot target with exact arrival.
 * The state is double so that rounding cannot stall it short of the snap threshold at high sample rates.
 */
class BendGlide
{
public:
    static constexpr float kTimeMs = 5.0f;
    static constexpr double kSnapSt = 1.0e-4;

    static double coeffFor (double sr) noexcept
    {
        const double samples = std::max (1.0, sr * static_cast<double> (kTimeMs) * 0.001);
        return 1.0 - std::exp (-1.0 / samples);
    }

    void snap (float semitones) noexcept { current = static_cast<double> (semitones); }

    void step (float targetSt, double coeff) noexcept
    {
        const double target = static_cast<double> (targetSt);
        current += coeff * (target - current);
        if (std::fabs (target - current) < kSnapSt)
            current = target;
    }

    float value() const noexcept { return static_cast<float> (current); }

private:
    double current = 0.0;
};

/** Fast click-free exponential envelope with clean -96 dB floor shutoff. */
class ExpEnv
{
public:
    void prepare (double sr) noexcept
    {
        sampleRate = sr > 1000.0 ? sr : 44100.0;
        reset();
    }

    void reset() noexcept
    {
        value = 0.0f;
        peakValue = 1.0f;
        phase = Phase::Idle;
    }

    void trigger (float attackMs, float decayMs) noexcept
    {
        peakValue = 1.0f;
        const float attSamples = std::max (1.0f, static_cast<float> (sampleRate) * attackMs * 0.001f);
        const float decSamples = std::max (4.0f, static_cast<float> (sampleRate) * decayMs * 0.001f);
        // Reach ~ -60 dB (0.001) at decayMs: exp(-6.907755 / decSamples)
        decayMul = std::exp (-6.907755f / decSamples);
        if (attackMs <= 0.02f)
        {
            value = peakValue;
            phase = Phase::Decay;
        }
        else if (value < peakValue)
        {
            attackInc = (peakValue - value) / attSamples;
            phase = Phase::Attack;
        }
        else
        {
            phase = Phase::Decay;
        }
    }

    /**
     * Analog capacitor-style continuous re-charge: ramps smoothly from current value up to targetPeak
     * without resetting to zero (click-free, continuous amplitude). When already active and
     * additiveHeadroom > 0, adds controlled flam punch capped cleanly at maxPeak.
     */
    void recharge (float attackMs,
                   float decayMs,
                   float targetPeak = 1.0f,
                   float additiveHeadroom = 0.0f,
                   float maxPeak = 1.30f) noexcept
    {
        const float safeTarget = clampf (targetPeak, 0.001f, maxPeak);
        const float attSamples = std::max (1.0f, static_cast<float> (sampleRate) * attackMs * 0.001f);
        const float decSamples = std::max (4.0f, static_cast<float> (sampleRate) * decayMs * 0.001f);
        decayMul = std::exp (-6.907755f / decSamples);

        float desired = safeTarget;
        if (phase != Phase::Idle && value > 1.0e-4f)
        {
            if (additiveHeadroom > 0.0f)
            {
                const float residRatio = clampf (value / std::max (safeTarget, 0.08f), 0.0f, 1.0f);
                const float boosted = (value >= safeTarget)
                    ? (value + safeTarget * additiveHeadroom * 0.55f)
                    : (safeTarget * (1.0f + residRatio * additiveHeadroom));
                desired = std::min (maxPeak, std::max (value, boosted));
            }
            else
            {
                desired = std::max (safeTarget, value);
            }
        }

        peakValue = desired;
        if (attackMs <= 0.02f)
        {
            value = peakValue;
            phase = Phase::Decay;
        }
        else if (value < peakValue)
        {
            attackInc = (peakValue - value) / attSamples;
            phase = Phase::Attack;
        }
        else
        {
            phase = Phase::Decay;
        }
    }

    /** Updates decay coefficient on the fly while sounding (e.g. live Decay knob move). */
    void setDecayMs (float decayMs) noexcept
    {
        const float decSamples = std::max (4.0f, static_cast<float> (sampleRate) * decayMs * 0.001f);
        decayMul = std::exp (-6.907755f / decSamples);
    }

    float next() noexcept
    {
        if (phase == Phase::Idle)
            return 0.0f;

        if (phase == Phase::Attack)
        {
            value += attackInc;
            if (value >= peakValue)
            {
                value = peakValue;
                phase = Phase::Decay;
            }
            return value;
        }

        const float out = value;
        value *= decayMul;
        if (value < 1.5e-5f) // ~ -96 dB
        {
            value = 0.0f;
            phase = Phase::Idle;
        }
        return out;
    }

    /** Rescales the running envelope so that a gain change downstream continues without a step. */
    void scaleState (float gain) noexcept
    {
        value = sanitize (value * gain);
        peakValue *= gain;
        attackInc *= gain;
    }

    bool isActive() const noexcept { return phase != Phase::Idle; }
    bool isDecaying() const noexcept { return phase == Phase::Decay; }
    float current() const noexcept { return value; }
    float peak() const noexcept { return peakValue; }
    float normalized() const noexcept { return peakValue > 1.0e-5f ? clampf (value / peakValue, 0.0f, 1.0f) : 0.0f; }

private:
    enum class Phase { Idle, Attack, Decay };
    double sampleRate = 44100.0;
    float value = 0.0f;
    float peakValue = 1.0f;
    float attackInc = 1.0f;
    float decayMul = 0.999f;
    Phase phase = Phase::Idle;
};

/**
 * Click-free Attack -> Hold -> Two-Slope Exponential Decay envelope.
 * Decay / Macro Decay scaling (setDecayScale / setDecayTimes) stretches ONLY the post-peak/post-hold
 * decay segments so initial transient attack and hold plateau stay protected.
 * Supports continuous capacitor-style recharge() for analog rolls and reusable kick/snare/hat gates.
 */
class HoldDecayEnv
{
public:
    enum class Phase { Idle, Attack, Hold, Decay1, Decay2 };

    void prepare (double sr) noexcept
    {
        sampleRate = sr > 1000.0 ? sr : 44100.0;
        reset();
    }

    void reset() noexcept
    {
        value = 0.0f;
        peakValue = 1.0f;
        attackInc = 1.0f;
        holdSamplesRemaining = 0;
        baseDecay1Ms = 60.0f;
        baseDecay2Ms = 120.0f;
        kneeRatio = 0.0f;
        decayScale = 1.0f;
        decay1Mul = 0.999f;
        decay2Mul = 0.999f;
        phase = Phase::Idle;
    }

    /**
     * Triggers from current state (or zero after reset).
     * attackMs and holdMs are protected from decayScale; decayScale stretches only decay1Ms and decay2Ms.
     * kneeRatio in [0, 0.999]: fraction of peakValue where slope switches from decay1Ms to decay2Ms (0 = single slope).
     */
    void trigger (float attackMs,
                  float holdMs,
                  float decay1Ms,
                  float decay2Ms = 0.0f,
                  float kneeRatio01 = 0.0f,
                  float postHoldDecayScale = 1.0f,
                  float targetPeak = 1.0f) noexcept
    {
        peakValue = clampf (targetPeak, 0.001f, 2.0f);
        baseDecay1Ms = std::max (0.5f, decay1Ms);
        baseDecay2Ms = decay2Ms > 0.0f ? std::max (0.5f, decay2Ms) : baseDecay1Ms;
        kneeRatio = (decay2Ms > 0.0f) ? clampf (kneeRatio01, 0.0f, 0.999f) : 0.0f;
        decayScale = clampf (postHoldDecayScale, 0.05f, 16.0f);
        updateDecayCoeffs();

        const float attSamples = std::max (1.0f, static_cast<float> (sampleRate) * attackMs * 0.001f);
        holdSamplesRemaining = std::max (0, static_cast<int> (std::lround (sampleRate * static_cast<double> (std::max (0.0f, holdMs)) * 0.001)));

        if (attackMs <= 0.02f)
        {
            value = peakValue;
            phase = (holdSamplesRemaining > 0) ? Phase::Hold : Phase::Decay1;
        }
        else if (value < peakValue)
        {
            attackInc = (peakValue - value) / attSamples;
            phase = Phase::Attack;
        }
        else
        {
            phase = (holdSamplesRemaining > 0) ? Phase::Hold : Phase::Decay1;
        }
    }

    /**
     * Analog capacitor-style continuous re-charge into Hold -> Decay1 -> Decay2 without resetting to zero.
     * attackMs and holdMs stay protected from postHoldDecayScale.
     */
    void recharge (float attackMs,
                   float holdMs,
                   float decay1Ms,
                   float decay2Ms = 0.0f,
                   float kneeRatio01 = 0.0f,
                   float postHoldDecayScale = 1.0f,
                   float targetPeak = 1.0f,
                   float additiveHeadroom = 0.0f,
                   float maxPeak = 1.30f) noexcept
    {
        const float safeTarget = clampf (targetPeak, 0.001f, maxPeak);
        baseDecay1Ms = std::max (0.5f, decay1Ms);
        baseDecay2Ms = decay2Ms > 0.0f ? std::max (0.5f, decay2Ms) : baseDecay1Ms;
        kneeRatio = (decay2Ms > 0.0f) ? clampf (kneeRatio01, 0.0f, 0.999f) : 0.0f;
        decayScale = clampf (postHoldDecayScale, 0.05f, 16.0f);
        updateDecayCoeffs();

        float desired = safeTarget;
        if (phase != Phase::Idle && value > 1.0e-4f)
        {
            if (additiveHeadroom > 0.0f)
            {
                const float residRatio = clampf (value / std::max (safeTarget, 0.08f), 0.0f, 1.0f);
                const float boosted = (value >= safeTarget)
                    ? (value + safeTarget * additiveHeadroom * 0.55f)
                    : (safeTarget * (1.0f + residRatio * additiveHeadroom));
                desired = std::min (maxPeak, std::max (value, boosted));
            }
            else
            {
                desired = std::max (safeTarget, value);
            }
        }

        peakValue = desired;
        const float attSamples = std::max (1.0f, static_cast<float> (sampleRate) * attackMs * 0.001f);
        holdSamplesRemaining = std::max (0, static_cast<int> (std::lround (sampleRate * static_cast<double> (std::max (0.0f, holdMs)) * 0.001)));

        if (attackMs <= 0.02f)
        {
            value = peakValue;
            phase = (holdSamplesRemaining > 0) ? Phase::Hold : Phase::Decay1;
        }
        else if (value < peakValue)
        {
            attackInc = (peakValue - value) / attSamples;
            phase = Phase::Attack;
        }
        else
        {
            phase = (holdSamplesRemaining > 0) ? Phase::Hold : Phase::Decay1;
        }
    }

    /** Live Decay / Macro Decay update: stretches ONLY post-hold decay slopes, never attack or hold. */
    void setDecayScale (float postHoldDecayScale) noexcept
    {
        const float clamped = clampf (postHoldDecayScale, 0.05f, 16.0f);
        if (std::fabs (clamped - decayScale) <= 1.0e-5f)
            return;
        decayScale = clamped;
        updateDecayCoeffs();
    }

    /** Live post-hold decay time update: updates decay1Ms / decay2Ms only, never attack or hold. */
    void setDecayTimes (float decay1Ms, float decay2Ms = 0.0f) noexcept
    {
        baseDecay1Ms = std::max (0.5f, decay1Ms);
        baseDecay2Ms = decay2Ms > 0.0f ? std::max (0.5f, decay2Ms) : baseDecay1Ms;
        updateDecayCoeffs();
    }

    float next() noexcept
    {
        if (phase == Phase::Idle)
            return 0.0f;

        if (phase == Phase::Attack)
        {
            value += attackInc;
            if (value >= peakValue)
            {
                value = peakValue;
                phase = (holdSamplesRemaining > 0) ? Phase::Hold : Phase::Decay1;
            }
            return value;
        }

        if (phase == Phase::Hold)
        {
            const float out = value;
            if (--holdSamplesRemaining <= 0)
            {
                phase = Phase::Decay1;
                value *= decay1Mul;
                if (kneeRatio > 0.0f && value <= peakValue * kneeRatio)
                    phase = Phase::Decay2;
            }
            return out;
        }

        if (phase == Phase::Decay1)
        {
            const float out = value;
            value *= decay1Mul;
            if (kneeRatio > 0.0f && value <= peakValue * kneeRatio)
                phase = Phase::Decay2;
            if (value < 1.5e-5f) // ~ -96 dB
            {
                value = 0.0f;
                phase = Phase::Idle;
            }
            return out;
        }

        const float out = value;
        value *= decay2Mul;
        if (value < 1.5e-5f) // ~ -96 dB
        {
            value = 0.0f;
            phase = Phase::Idle;
        }
        return out;
    }

    /** Rescales running state continuously for voice-steal crossfades. */
    void scaleState (float gain) noexcept
    {
        value = sanitize (value * gain);
        peakValue *= gain;
        attackInc *= gain;
    }

    bool isActive() const noexcept { return phase != Phase::Idle; }
    Phase currentPhase() const noexcept { return phase; }
    float current() const noexcept { return value; }
    float peak() const noexcept { return peakValue; }
    float normalized() const noexcept { return peakValue > 1.0e-5f ? clampf (value / peakValue, 0.0f, 1.0f) : 0.0f; }

private:
    void updateDecayCoeffs() noexcept
    {
        const float d1Samples = std::max (4.0f, static_cast<float> (sampleRate) * (baseDecay1Ms * decayScale) * 0.001f);
        const float d2Samples = std::max (4.0f, static_cast<float> (sampleRate) * (baseDecay2Ms * decayScale) * 0.001f);
        // Reach ~ -60 dB (0.001) at decayMs: exp(-6.907755 / samples)
        decay1Mul = std::exp (-6.907755f / d1Samples);
        decay2Mul = std::exp (-6.907755f / d2Samples);
    }

    double sampleRate = 44100.0;
    float value = 0.0f;
    float peakValue = 1.0f;
    float attackInc = 1.0f;
    int holdSamplesRemaining = 0;
    float baseDecay1Ms = 60.0f;
    float baseDecay2Ms = 120.0f;
    float kneeRatio = 0.0f;
    float decayScale = 1.0f;
    float decay1Mul = 0.999f;
    float decay2Mul = 0.999f;
    Phase phase = Phase::Idle;
};

/** Anti-aliased PolyBLEP oscillator (sine, triangle, saw, square). */
class PolyBlepOsc
{
public:
    void prepare (double sr) noexcept
    {
        invSr = 1.0f / static_cast<float> (sr > 1000.0 ? sr : 44100.0);
        phase = 0.0f;
    }

    void reset (float startPhase = 0.0f) noexcept
    {
        phase = startPhase - std::floor (startPhase);
    }

    float getPhase() const noexcept { return phase; }

    float nextSine (float freqHz) noexcept
    {
        const float dt = clampf (freqHz * invSr, 0.0f, 0.48f);
        const float out = std::sin (kTwoPi * phase);
        advance (dt);
        return out;
    }

    float nextTriangle (float freqHz) noexcept
    {
        const float dt = clampf (freqHz * invSr, 0.0f, 0.48f);
        float out = 4.0f * phase;
        if (phase < 0.25f)
            out = 4.0f * phase;
        else if (phase < 0.75f)
            out = 2.0f - 4.0f * phase;
        else
            out = 4.0f * phase - 4.0f;
        advance (dt);
        return out;
    }

    float nextSquare (float freqHz, float duty = 0.5f) noexcept
    {
        const float dt = clampf (freqHz * invSr, 0.0f, 0.48f);
        if (duty == 0.5f)
        {
            float out = phase < 0.5f ? 1.0f : -1.0f;
            out += polyBlep (phase, dt);
            float p2 = phase + 0.5f;
            if (p2 >= 1.0f) p2 -= 1.0f;
            out -= polyBlep (p2, dt);
            advance (dt);
            return out;
        }
        const float d = clampf (duty, 0.05f, 0.95f);
        float out = phase < d ? 1.0f : -1.0f;
        out += polyBlep (phase, dt);
        float p2 = phase - d;
        if (p2 < 0.0f) p2 += 1.0f;
        out -= polyBlep (p2, dt);
        // Zero-mean DC offset removal for asymmetric duty cycle (0 at duty == 0.5)
        out -= (2.0f * d - 1.0f);
        advance (dt);
        return out;
    }

    float nextSaw (float freqHz) noexcept
    {
        const float dt = clampf (freqHz * invSr, 0.0f, 0.48f);
        float out = 2.0f * phase - 1.0f;
        out -= polyBlep (phase, dt);
        advance (dt);
        return out;
    }

private:
    static float polyBlep (float t, float dt) noexcept
    {
        if (dt <= 1.0e-7f)
            return 0.0f;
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

    void advance (float dt) noexcept
    {
        phase += dt;
        if (phase >= 1.0f)
            phase -= 1.0f;
    }

    float invSr = 1.0f / 44100.0f;
    float phase = 0.0f;
};

/** 6-oscillator inharmonic metallic square-wave bank (classic 808/909 cymbal & hat core). */
class MetallicBank6
{
public:
    // Classic WARM metallic frequencies (Hz)
    static constexpr std::array<float, 6> kFreqs808 {{ 205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f }};
    // Measured WARM hi-hat metallic oscillator frequencies (Hz)
    static constexpr std::array<float, 6> kFreqs808Measured {{ 345.45f, 486.2f, 558.45f, 630.55f, 823.85f, 852.0f }};
    // Brighter, wider spread for 909 character
    static constexpr std::array<float, 6> kFreqs909 {{ 241.0f, 349.0f, 467.0f, 619.0f, 787.0f, 1087.0f }};
    //Tighter mid-bright metallic cluster for 707
    static constexpr std::array<float, 6> kFreqs707 {{ 263.0f, 389.0f, 509.0f, 677.0f, 853.0f, 1181.0f }};
    // Acoustic B20 bronze cymbal modal ratios (Chladni circular plate modes), only for the generated factory samples
    static constexpr std::array<float, 6> kFreqsAco {{ 311.0f, 487.0f, 683.0f, 941.0f, 1279.0f, 1733.0f }};

    void prepare (double sr) noexcept
    {
        for (auto& o : oscs)
            o.prepare (sr);
    }

    void reset (bool staggerPhases = true) noexcept
    {
        for (std::size_t i = 0; i < oscs.size(); ++i)
            oscs[i].reset (staggerPhases ? static_cast<float> (i) * 0.173f : 0.0f);
    }

    float next (const std::array<float, 6>& baseFreqs, float pitchScale) noexcept
    {
        float sum = 0.0f;
        for (std::size_t i = 0; i < 6; ++i)
            sum += oscs[i].nextSquare (baseFreqs[i] * pitchScale);
        // Subtle ring-like cross-shaping without harshness, normalized
        return sum * (1.0f / 3.6f);
    }

    float nextWithDuty (const std::array<float, 6>& baseFreqs, float pitchScale, float duty) noexcept
    {
        float sum = 0.0f;
        for (std::size_t i = 0; i < 6; ++i)
            sum += oscs[i].nextSquare (baseFreqs[i] * pitchScale, duty);
        return sum * (1.0f / 3.6f);
    }

private:
    std::array<PolyBlepOsc, 6> oscs;
};

/** Cytomic / Andrew Simper TPT State Variable Filter: unconditionally stable, smooth under modulation. */
class SvfFilter
{
public:
    struct Outputs
    {
        float lp = 0.0f;
        float bp = 0.0f;
        float hp = 0.0f;
    };

    void prepare (double sr) noexcept
    {
        sampleRate = static_cast<float> (sr > 1000.0 ? sr : 44100.0);
        reset();
        setParams (1000.0f, 0.707f);
    }

    void reset() noexcept
    {
        ic1eq = 0.0f;
        ic2eq = 0.0f;
    }

    void setParams (float cutoffHz, float q) noexcept
    {
        const float maxCut = sampleRate * 0.45f;
        const float fc = clampf (cutoffHz, 15.0f, maxCut);
        const float safeQ = clampf (q, 0.35f, 20.0f);
        g = std::tan (kPi * fc / sampleRate);
        k = 1.0f / safeQ;
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    Outputs process (float v0) noexcept
    {
        const float v3 = v0 - ic2eq;
        const float v1 = a1 * ic1eq + a2 * v3;
        const float v2 = ic2eq + a2 * ic1eq + a3 * v3;
        ic1eq = sanitize (2.0f * v1 - ic1eq);
        ic2eq = sanitize (2.0f * v2 - ic2eq);
        const float lp = v2;
        const float bp = v1;
        const float hp = v0 - k * v1 - v2;
        return { lp, bp, hp };
    }

    float processLP (float x) noexcept { return process (x).lp; }
    float processBP (float x) noexcept { return process (x).bp; }
    float processHP (float x) noexcept { return process (x).hp; }

    /** Rescales the memory so that a gain change upstream continues without a step. */
    void scaleState (float gain) noexcept
    {
        ic1eq *= gain;
        ic2eq *= gain;
    }

private:
    float sampleRate = 44100.0f;
    float g = 0.1f, k = 1.414f, a1 = 0.5f, a2 = 0.1f, a3 = 0.01f;
    float ic1eq = 0.0f, ic2eq = 0.0f;
};

/** 1-pole DC blocker (~18 Hz high-pass). */
class DcBlocker
{
public:
    void prepare (double sr) noexcept
    {
        const float fs = static_cast<float> (sr > 1000.0 ? sr : 44100.0);
        r = 1.0f - (kTwoPi * 18.0f / fs);
        r = clampf (r, 0.990f, 0.9997f);
        reset();
    }

    void reset() noexcept { x1 = 0.0f; y1 = 0.0f; }

    /** Rescales the memory so that a gain change upstream continues without a step. */
    void scaleState (float gain) noexcept
    {
        x1 *= gain;
        y1 *= gain;
    }

    float process (float x) noexcept
    {
        const float y = sanitize (x - x1 + r * y1);
        x1 = x;
        y1 = y;
        return y;
    }

private:
    float r = 0.9975f;
    float x1 = 0.0f;
    float y1 = 0.0f;
};

/** Musical 1-pole Tilt EQ pivoted around ~950 Hz (tilt in [-1, 1] -> +/-6.5 dB shelf tilt). */
class TiltFilter
{
public:
    void prepare (double sr) noexcept
    {
        const float fs = static_cast<float> (sr > 1000.0 ? sr : 44100.0);
        const float omega = kTwoPi * 950.0f / fs;
        coeff = clampf (omega / (1.0f + omega), 0.001f, 0.95f);
        reset();
    }

    void reset() noexcept { lpState = 0.0f; }

    float process (float x, float tiltNeg1To1) noexcept
    {
        lpState = sanitize (lpState + coeff * (x - lpState));
        const float hp = x - lpState;
        const float t = clampf (tiltNeg1To1, -1.0f, 1.0f);
        // At t = 0: lp + hp = x (exact bypass). At t = +1: brighten highs (+6.5 dB), tame lows (-6.5 dB).
        const float hiGain = std::pow (10.0f, (6.5f * t) * 0.05f);
        const float loGain = std::pow (10.0f, (-6.5f * t) * 0.05f);
        return lpState * loGain + hp * hiGain;
    }

private:
    float coeff = 0.12f;
    float lpState = 0.0f;
};

/** Gain-compensated symmetric tanh saturation (warm 808 / tape feel). drive01 in [0, 1]. */
inline float softClipSym (float x, float drive01) noexcept
{
    const float d = clampf (drive01, 0.0f, 1.0f);
    if (d <= 1.0e-4f)
        return x;
    const float pre = 1.0f + d * 4.5f;
    const float y = std::tanh (x * pre);
    // Compensate perceived gain smoothly so dialing drive doesn't blast the mix
    const float comp = 1.0f / (1.0f + d * 1.45f);
    return y * comp * (1.0f + 0.25f * d);
}

/** Gain-compensated asymmetric soft clip (even + odd harmonics, punchy 909 feel). */
inline float softClipAsym (float x, float drive01) noexcept
{
    const float d = clampf (drive01, 0.0f, 1.0f);
    if (d <= 1.0e-4f)
        return x;
    const float pre = 1.0f + d * 5.0f;
    const float bias = 0.14f * d;
    const float y = std::tanh (x * pre + bias) - std::tanh (bias);
    const float comp = 1.0f / (1.0f + d * 1.55f);
    return y * comp * (1.0f + 0.28f * d);
}

/**
 * User Drive stage shared by voiceSatSym / voiceSatAsym: y = makeup * (R / g) * tanh(g * x / R).
 * R is the level voice transients really reach (~0.25 .. 0.65 peak), so saturation does not depend on hot
 * peaks. g grows from 0 (identity, so the stage is continuous from drive = 0) to 6 at full Drive. makeup
 * grows with g to hold loudness: quiet material comes up, loud peaks round down. negCeil > 1 lets the
 * negative half clip later (even harmonics) while keeping the same slope through zero.
 */
inline float voiceDriveStage (float x, float drive01, float negCeil) noexcept
{
    constexpr float kRef = 0.34f;
    constexpr float kMaxPre = 6.0f;
    const float g = kMaxPre * drive01 * std::sqrt (std::sqrt (drive01));
    const float makeup = std::pow (1.0f + g * g, 0.31f);
    const float ceil = (x >= 0.0f) ? 1.0f : negCeil;
    const float u = g * x / (kRef * ceil);
    return makeup * ceil * (kRef / g) * std::tanh (u);
}

/**
 * Post-velocity symmetric analog saturation (user Drive):
 * At drive = 0, exact 1.0x small-signal slope below the knee so ghost notes pass untouched (never boosted
 * or crushed) and accents keep an open crest factor. User Drive then runs voiceDriveStage on that signal.
 */
inline float voiceSatSym (float x, float userDrive01, float velBright01, float baseWarmth = 0.08f) noexcept
{
    const float d = clampf (userDrive01, 0.0f, 1.0f);
    const float v = clampf (velBright01, 0.0f, 1.0f);
    const bool driven = d > 1.0e-4f;
    const float idle = driven ? 0.0f : d; // the warmth knee stays put once user Drive takes over
    const float eff = clampf (d + baseWarmth * v * (1.0f - d * 0.5f), 0.0f, 1.0f);
    if (eff <= 1.0e-4f)
        return x;

    // C1-continuous unity-slope soft-knee shaper: high knee preserves open transient crest factor.
    const float knee = 0.62f * (1.0f - 0.78f * idle) * (1.0f - 0.14f * baseWarmth * v);
    const float ceil = 1.24f - 0.44f * idle - 0.06f * baseWarmth * v;
    const float ax = std::fabs (x);
    float y = x;
    if (ax > knee)
    {
        const float span = std::max (0.08f, ceil - knee);
        const float shaped = knee + span * std::tanh ((ax - knee) / span);
        y = (x >= 0.0f) ? shaped : -shaped;
    }

    return driven ? voiceDriveStage (y, d, 1.0f) : y;
}

/**
 * Post-velocity asymmetric analog saturation (analog punch; user Drive):
 * At drive = 0, exact 1.0x small-signal slope below the knee; positive half rounds slightly earlier than
 * negative half on loud accents for natural 2nd+3rd harmonics. User Drive keeps that asymmetry.
 */
inline float voiceSatAsym (float x, float userDrive01, float velBright01, float baseWarmth = 0.10f) noexcept
{
    const float d = clampf (userDrive01, 0.0f, 1.0f);
    const float v = clampf (velBright01, 0.0f, 1.0f);
    const bool driven = d > 1.0e-4f;
    const float idle = driven ? 0.0f : d;
    const float eff = clampf (d + baseWarmth * v * (1.0f - d * 0.5f), 0.0f, 1.0f);
    if (eff <= 1.0e-4f)
        return x;

    const float kneePos = 0.56f * (1.0f - 0.76f * idle) * (1.0f - 0.18f * baseWarmth * v);
    const float ceilPos = 1.20f - 0.44f * idle - 0.08f * baseWarmth * v;
    const float kneeNeg = 0.66f * (1.0f - 0.72f * idle) * (1.0f - 0.12f * baseWarmth * v);
    const float ceilNeg = 1.30f - 0.40f * idle - 0.05f * baseWarmth * v;

    float y = x;
    if (x > kneePos)
    {
        const float span = std::max (0.08f, ceilPos - kneePos);
        y = kneePos + span * std::tanh ((x - kneePos) / span);
    }
    else if (x < -kneeNeg)
    {
        const float span = std::max (0.08f, ceilNeg - kneeNeg);
        y = -(kneeNeg + span * std::tanh ((-x - kneeNeg) / span));
    }

    return driven ? voiceDriveStage (y, d, 1.22f) : y;
}

/**
 * Smooth modern analog wavefolder for SCULPT COLOR Fold:
 * warm tanh saturation blended with sinusoidal folding, level roughly compensated. fold01 in [0, 1].
 */
inline float wavefoldTek (float x, float fold01) noexcept
{
    const float f = clampf (fold01, 0.0f, 1.0f);
    if (f <= 1.0e-4f)
        return x;
    const float u = clampf (x, -2.5f, 2.5f) * (1.0f + f * 2.10f);
    const float sat = std::tanh (u);
    const float fold = std::sin (u * 1.42f);
    const float mix = (1.0f - f * 0.54f) * sat + (f * 0.54f) * fold;
    return mix * (1.0f / (1.0f + f * 0.48f));
}

/** Transparent mastering soft clipper with unity small-signal gain into a smooth -0.5 dBFS ceiling (0.944 linear). */
inline float masterSoftClip (float x, float pushGain = 1.0f) noexcept
{
    constexpr float kCeiling   = 0.944f; // -0.5 dBFS
    constexpr float kKneeStart = 0.68f;  // ~ -3.35 dBFS: preserves ghost notes and single-hit crest factor
    const float pushed = x * pushGain;
    const float ax = std::fabs (pushed);
    if (ax <= kKneeStart)
        return pushed;
    const float excess = (ax - kKneeStart) / (kCeiling - kKneeStart);
    const float shaped = kKneeStart + (kCeiling - kKneeStart) * std::tanh (excess);
    return pushed >= 0.0f ? shaped : -shaped;
}

/**
 * Sample-rate-invariant stochastic granular exciter (Plaits Particle / Dust inspired).
 * Generates a continuous-time-normalized Poisson micro-impulse train feeding a bank of 3 resonant
 * TPT bandpass grain resonators whose frequencies scatter per grain.
 * Pure C++17, zero allocations, deterministic from seed, reusable across ACO / 909 / TEK shakers.
 */
class GranularExciter
{
public:
    static constexpr int kNumResonators = 3;

    struct Params
    {
        float densityHz      = 2200.0f; // Mean grain arrival rate in grains/sec (60 .. 18000 Hz)
        float centerHz       = 5500.0f; // Nominal grain resonance frequency (Hz)
        float q              = 3.0f;    // Grain resonator Q (0.8 .. 14.0)
        float freqScatterOct = 0.30f;   // Per-grain pitch scatter in +/- octaves (0 .. 1.0)
        float ampVariance    = 0.50f;   // Per-grain amplitude irregularity (0 = uniform, 1 = organic/bursty)
    };

    void prepare (double sr, std::uint32_t seedValue = 0x6772616eu) noexcept
    {
        sampleRate = static_cast<float> (sr > 1000.0 ? sr : 44100.0);
        invSampleRate = 1.0f / sampleRate;
        baseSeed = (seedValue == 0u) ? 0x6772616eu : seedValue;
        for (auto& r : resonators)
            r.prepare (sr);
        reset();
    }

    void seed (std::uint32_t seedValue) noexcept
    {
        baseSeed = (seedValue == 0u) ? 0x6772616eu : seedValue;
        rngState = baseSeed;
    }

    void reset() noexcept
    {
        rngState = baseSeed;
        nextRes = 0;
        initialized = false;
        lastCenterHz = -1.0f;
        lastQ = -1.0f;
        resHz.fill (5500.0f);
        for (auto& r : resonators)
            r.reset();
    }

    float next (const Params& params) noexcept
    {
        const float maxHz   = sampleRate * 0.43f;
        const float density = clampf (params.densityHz, 60.0f, 18000.0f);
        const float center  = clampf (params.centerHz, 120.0f, maxHz);
        const float q       = clampf (params.q, 0.8f, 14.0f);
        const float scatter = clampf (params.freqScatterOct, 0.0f, 1.0f);
        const float ampVar  = clampf (params.ampVariance, 0.0f, 1.0f);

        if (! initialized)
        {
            static constexpr std::array<float, kNumResonators> kInitOffsets {{ -0.45f, 0.0f, 0.45f }};
            for (int i = 0; i < kNumResonators; ++i)
            {
                const auto u = static_cast<std::size_t> (i);
                resHz[u] = clampf (center * std::exp2 (kInitOffsets[u] * scatter), 120.0f, maxHz);
                resonators[u].setParams (resHz[u], q);
            }
            lastCenterHz = center;
            lastQ = q;
            initialized = true;
        }
        else if (std::fabs (center - lastCenterHz) > center * 0.08f || std::fabs (q - lastQ) > 0.15f)
        {
            const float ratio = center / std::max (lastCenterHz, 120.0f);
            for (int i = 0; i < kNumResonators; ++i)
            {
                const auto u = static_cast<std::size_t> (i);
                resHz[u] = clampf (resHz[u] * ratio, 120.0f, maxHz);
                resonators[u].setParams (resHz[u], q);
            }
            lastCenterHz = center;
            lastQ = q;
        }

        // Continuous-time Poisson impulse probability p = density / sampleRate.
        const float prob = clampf (density * invSampleRate, 0.0f, 0.48f);
        const float uTrig = nextUniform01();

        std::array<float, kNumResonators> impulse {};
        if (uTrig < prob)
        {
            const auto u = static_cast<std::size_t> (nextRes);
            nextRes = (nextRes + 1) % kNumResonators;

            const float uFreq = nextUniform01() * 2.0f - 1.0f;
            const float grainHz = clampf (center * std::exp2 (uFreq * scatter), 120.0f, maxHz);
            resHz[u] = grainHz;
            resonators[u].setParams (grainHz, q);

            const float uAmp = nextUniform01();
            const float sign = (nextRaw() & 1u) ? 1.0f : -1.0f;
            const float rawEnv = (1.0f - ampVar) + ampVar * (uAmp * (0.45f + 1.10f * uAmp));
            const float varRms = std::sqrt (std::max (0.15f, 1.0f - 0.8166f * ampVar + 0.3736f * ampVar * ampVar));

            // Continuous-time energy normalization: E[y^2] stays invariant across fs, density, Q, and centerHz.
            // 0.57735f matches NoiseGen::nextWhite() RMS (1 / sqrt(3)).
            const float energyNorm = sampleRate / std::sqrt (std::max (density * kPi * q * center, 1.0f));
            const float w = kPi * center * invSampleRate;
            const float warpRatio = std::tan (w) / std::max (w, 1.0e-5f);
            const float warpComp = 1.0f / std::sqrt (std::max (warpRatio, 1.0f));
            impulse[u] = sign * (rawEnv / varRms) * energyNorm * warpComp * 0.57735f;
        }

        float sum = 0.0f;
        for (int i = 0; i < kNumResonators; ++i)
            sum += resonators[static_cast<std::size_t> (i)].processBP (impulse[static_cast<std::size_t> (i)]);
        return sanitize (sum);
    }

private:
    std::uint32_t nextRaw() noexcept
    {
        std::uint32_t x = rngState;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        rngState = x;
        return x;
    }

    float nextUniform01() noexcept
    {
        return static_cast<float> (nextRaw() >> 8) * (1.0f / 16777216.0f);
    }

    float sampleRate = 48000.0f;
    float invSampleRate = 1.0f / 48000.0f;
    std::uint32_t baseSeed = 0x6772616eu;
    std::uint32_t rngState = 0x6772616eu;
    int nextRes = 0;
    bool initialized = false;
    float lastCenterHz = -1.0f;
    float lastQ = -1.0f;
    std::array<float, kNumResonators> resHz {{ 5500.0f, 5500.0f, 5500.0f }};
    std::array<SvfFilter, kNumResonators> resonators {};
};

/**
 * 3-stage cascaded short allpass dispersion diffuser for ACO shaker & clap and the factory samples.
 * Transforms raw metallic oscillator clusters and stick noise into realistic bronze plate phase dispersion
 * with zero allocations and fixed prime delay lines up to 96 kHz.
 */
class ModalCymbalDiffuser
{
public:
    static constexpr int kBufSize = 256;
    static constexpr int kBufMask = kBufSize - 1;

    void prepare (double sr) noexcept
    {
        sampleRate = static_cast<float> (sr > 1000.0 ? sr : 44100.0);
        const float rateScale = sampleRate / 48000.0f;
        delays[0] = std::clamp (static_cast<int> (std::lround (29.0f * rateScale)), 4, kBufSize - 4);
        delays[1] = std::clamp (static_cast<int> (std::lround (67.0f * rateScale)), 8, kBufSize - 4);
        delays[2] = std::clamp (static_cast<int> (std::lround (113.0f * rateScale)), 12, kBufSize - 4);
        reset();
    }

    void reset() noexcept
    {
        for (auto& b : bufs)
            b.fill (0.0f);
        writePos.fill (0);
    }

    float process (float x, float dispersion01 = 0.55f) noexcept
    {
        const float g = clampf (0.32f + 0.36f * clampf (dispersion01, 0.0f, 1.0f), 0.20f, 0.70f);
        float sig = x;
        for (std::size_t s = 0; s < 3; ++s)
        {
            const int wp = writePos[s];
            const int rp = (wp - delays[s]) & kBufMask;
            const float delayed = bufs[s][static_cast<std::size_t> (rp)];
            const float v = sanitize (sig - g * delayed);
            bufs[s][static_cast<std::size_t> (wp)] = v;
            writePos[s] = (wp + 1) & kBufMask;
            sig = delayed + g * v;
        }
        return sanitize (sig);
    }

private:
    float sampleRate = 48000.0f;
    std::array<std::array<float, kBufSize>, 3> bufs {};
    std::array<int, 3> delays {{ 29, 67, 113 }};
    std::array<int, 3> writePos {{ 0, 0, 0 }};
};

} // namespace reza::dsp
