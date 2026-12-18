#pragma once

// Per-voice channel EQ: HPF -> Low Shelf -> Mid Peak -> High Shelf on TPT SVF filters.
// Pure C++17, zero JUCE dependency, zero allocations, sample-rate agnostic (44.1 .. 96 kHz).
// With every band neutral, process (x) returns x untouched (bit exact, no filter runs).

#include "DspPrimitives.h"

#include <cmath>

namespace reza::dsp
{

/** Targets for the five EQ controls (defaults are the neutral, bit-exact bypass). */
struct ChannelEqSettings
{
    float hpfHz     = 20.0f;   // 20 .. 400 Hz, <= 20.5 Hz = Off
    float lowDb     = 0.0f;    // -12 .. +12 dB, shelf at 95 Hz
    float midDb     = 0.0f;    // -12 .. +12 dB, bell Q 1.0
    float midFreqHz = 1000.0f; // 250 .. 4500 Hz
    float highDb    = 0.0f;    // -12 .. +12 dB, shelf at 7 kHz
};

/**
 * Cytomic/Simper linear trapezoidal SVF with the m0 v0 + m1 v1 + m2 v2 output mix
 * (same family as SvfFilter). Unconditionally stable while its coefficients move.
 */
class TptSvfBand
{
public:
    void reset() noexcept
    {
        ic1eq = 0.0f;
        ic2eq = 0.0f;
    }

    /** g = tan (pi fc / fs) already warped by the shape; k = damping; m0..m2 = output mix. */
    void setCoefficients (double g, double k, double m0In, double m1In, double m2In) noexcept
    {
        const double a1d = 1.0 / (1.0 + g * (g + k));
        a1 = static_cast<float> (a1d);
        a2 = static_cast<float> (g * a1d);
        a3 = static_cast<float> (g * g * a1d);
        m0 = static_cast<float> (m0In);
        m1 = static_cast<float> (m1In);
        m2 = static_cast<float> (m2In);
    }

    float process (float v0) noexcept
    {
        const float v3 = v0 - ic2eq;
        const float v1 = a1 * ic1eq + a2 * v3;
        const float v2 = ic2eq + a2 * ic1eq + a3 * v3;
        ic1eq = sanitize (2.0f * v1 - ic1eq);
        ic2eq = sanitize (2.0f * v2 - ic2eq);
        return m0 * v0 + m1 * v1 + m2 * v2;
    }

private:
    float a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;
    float m0 = 1.0f, m1 = 0.0f, m2 = 0.0f;
    float ic1eq = 0.0f, ic2eq = 0.0f;
};

class ChannelEq
{
public:
    static constexpr float kHpfMinHz      = 20.0f;
    static constexpr float kHpfMaxHz      = 400.0f;
    static constexpr float kHpfOffHz      = 20.5f;
    static constexpr float kGainRangeDb   = 12.0f;
    static constexpr float kMidMinHz      = 250.0f;
    static constexpr float kMidMaxHz      = 4500.0f;
    static constexpr float kLowShelfHz    = 95.0f;
    static constexpr float kHighShelfHz   = 7000.0f;
    static constexpr double kShelfQ       = 0.70710678118654752;
    static constexpr double kHpfQ         = 0.70710678118654752;
    static constexpr double kMidQ         = 1.0;
    static constexpr float kBandOffDb     = 1.0e-4f;
    static constexpr float kSmoothMs      = 5.0f;
    static constexpr float kRecalcEpsilon = 1.0e-5f;

    // Leaving Off crossfades the HPF in over its first few hertz, so the switch at 20.5 Hz has no step.
    static constexpr float kHpfFadeHz = 3.5f;

    void prepare (double sr) noexcept
    {
        sampleRate = sr > 1000.0 ? sr : 44100.0;
        hpfSmooth.prepare (sampleRate, kSmoothMs);
        lowSmooth.prepare (sampleRate, kSmoothMs);
        midSmooth.prepare (sampleRate, kSmoothMs);
        midFreqSmooth.prepare (sampleRate, kSmoothMs);
        highSmooth.prepare (sampleRate, kSmoothMs);
        reset();
    }

    void reset() noexcept
    {
        hpf.reset();
        lowShelf.reset();
        mid.reset();
        highShelf.reset();
        const ChannelEqSettings neutral;
        hpfSmooth.snap (neutral.hpfHz);
        lowSmooth.snap (neutral.lowDb);
        midSmooth.snap (neutral.midDb);
        midFreqSmooth.snap (neutral.midFreqHz);
        highSmooth.snap (neutral.highDb);
        lastHpfHz = lastLowDb = lastMidDb = lastMidFreqHz = lastHighDb = kUnset;
        initialized = false;
    }

    /** One mono sample. Settings are targets; each control glides over 5 ms. */
    float process (float in, const ChannelEqSettings& s) noexcept
    {
        const float tHpf  = clampf (s.hpfHz, kHpfMinHz, kHpfMaxHz);
        const float tLow  = clampf (s.lowDb, -kGainRangeDb, kGainRangeDb);
        const float tMid  = clampf (s.midDb, -kGainRangeDb, kGainRangeDb);
        const float tFreq = clampf (s.midFreqHz, kMidMinHz, kMidMaxHz);
        const float tHigh = clampf (s.highDb, -kGainRangeDb, kGainRangeDb);

        if (! initialized)
        {
            hpfSmooth.snap (tHpf);
            lowSmooth.snap (tLow);
            midSmooth.snap (tMid);
            midFreqSmooth.snap (tFreq);
            highSmooth.snap (tHigh);
            initialized = true;
        }
        else
        {
            hpfSmooth.setTarget (tHpf);
            lowSmooth.setTarget (tLow);
            midSmooth.setTarget (tMid);
            midFreqSmooth.setTarget (tFreq);
            highSmooth.setTarget (tHigh);
        }

        const float hpfHz  = hpfSmooth.next();
        const float lowDb  = lowSmooth.next();
        const float midDb  = midSmooth.next();
        const float freqHz = midFreqSmooth.next();
        const float highDb = highSmooth.next();

        float x = in;

        if (hpfHz > kHpfOffHz)
        {
            if (std::fabs (hpfHz - lastHpfHz) > kRecalcEpsilon)
            {
                const double g = warp (hpfHz);
                const double k = 1.0 / kHpfQ;
                hpf.setCoefficients (g, k, 1.0, -k, -1.0);
                lastHpfHz = hpfHz;
            }
            const float hp = hpf.process (x);
            const float wet = clampf ((hpfHz - kHpfOffHz) / kHpfFadeHz, 0.0f, 1.0f);
            x = (wet >= 1.0f) ? hp : x + wet * (hp - x);
        }
        else if (lastHpfHz != kUnset)
        {
            hpf.reset();
            lastHpfHz = kUnset;
        }

        if (std::fabs (lowDb) > kBandOffDb)
        {
            if (std::fabs (lowDb - lastLowDb) > kRecalcEpsilon)
            {
                const double A = shelfA (lowDb);
                const double g = warp (kLowShelfHz) / std::sqrt (A);
                const double k = 1.0 / kShelfQ;
                lowShelf.setCoefficients (g, k, 1.0, k * (A - 1.0), A * A - 1.0);
                lastLowDb = lowDb;
            }
            x = lowShelf.process (x);
        }
        else if (lastLowDb != kUnset)
        {
            lowShelf.reset();
            lastLowDb = kUnset;
        }

        if (std::fabs (midDb) > kBandOffDb)
        {
            if (std::fabs (midDb - lastMidDb) > kRecalcEpsilon
                || std::fabs (freqHz - lastMidFreqHz) > kRecalcEpsilon)
            {
                const double A = shelfA (midDb);
                const double g = warp (freqHz);
                const double k = 1.0 / (kMidQ * A);
                mid.setCoefficients (g, k, 1.0, k * (A * A - 1.0), 0.0);
                lastMidDb = midDb;
                lastMidFreqHz = freqHz;
            }
            x = mid.process (x);
        }
        else if (lastMidDb != kUnset)
        {
            mid.reset();
            lastMidDb = lastMidFreqHz = kUnset;
        }

        if (std::fabs (highDb) > kBandOffDb)
        {
            if (std::fabs (highDb - lastHighDb) > kRecalcEpsilon)
            {
                const double A = shelfA (highDb);
                const double g = warp (kHighShelfHz) * std::sqrt (A);
                const double k = 1.0 / kShelfQ;
                highShelf.setCoefficients (g, k, A * A, k * (1.0 - A) * A, 1.0 - A * A);
                lastHighDb = highDb;
            }
            x = highShelf.process (x);
        }
        else if (lastHighDb != kUnset)
        {
            highShelf.reset();
            lastHighDb = kUnset;
        }

        return (x == in) ? in : sanitize (x);
    }

    /** True when no band runs (the smoothed controls all sit on their neutral values). */
    bool isBypassed() const noexcept
    {
        return hpfSmooth.value() <= kHpfOffHz && std::fabs (lowSmooth.value()) <= kBandOffDb
            && std::fabs (midSmooth.value()) <= kBandOffDb && std::fabs (highSmooth.value()) <= kBandOffDb;
    }

private:
    static constexpr float kUnset = -1.0e9f;

    /** Amplitude for the Simper shelf/bell shapes: the band reaches A^2 = the requested gain. */
    static double shelfA (float gainDb) noexcept { return std::pow (10.0, static_cast<double> (gainDb) / 40.0); }

    double warp (double fc) const noexcept
    {
        const double safe = std::min (fc, sampleRate * 0.45);
        return std::tan (3.14159265358979323846 * safe / sampleRate);
    }

    double sampleRate = 44100.0;
    TptSvfBand hpf, lowShelf, mid, highShelf;
    SmoothParam hpfSmooth, lowSmooth, midSmooth, midFreqSmooth, highSmooth;
    float lastHpfHz = kUnset, lastLowDb = kUnset, lastMidDb = kUnset, lastMidFreqHz = kUnset, lastHighDb = kUnset;
    bool initialized = false;
};

} // namespace reza::dsp
