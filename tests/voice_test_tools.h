#pragma once

// Measurements shared by the single-voice DSP tests.

#include "audit/KitMetrics.h"
#include "dsp/VoiceBase.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <vector>

namespace reza::test
{

constexpr std::array<double, 3> kRates {{ 44100.0, 48000.0, 96000.0 }};

template <typename Voice>
std::vector<float> run (Voice& voice, const dsp::VoiceControl& c, double sr, double seconds)
{
    std::vector<float> out (static_cast<std::size_t> (sr * seconds));
    for (auto& v : out)
        v = voice.process (c);
    return out;
}

inline double rms (const std::vector<float>& x, std::size_t start, std::size_t length)
{
    double e = 0.0;
    const std::size_t end = std::min (x.size(), start + length);
    for (std::size_t i = start; i < end; ++i)
        e += static_cast<double> (x[i]) * static_cast<double> (x[i]);
    return std::sqrt (e / static_cast<double> (std::max<std::size_t> (1, end - start)));
}

inline double peakIn (const std::vector<float>& x, std::size_t start, std::size_t length)
{
    float p = 0.0f;
    for (std::size_t i = start; i < std::min (x.size(), start + length); ++i)
        p = std::max (p, std::fabs (x[i]));
    return static_cast<double> (p);
}

inline double toDb (double ratio) { return 20.0 * std::log10 (std::max (ratio, 1.0e-12)); }

/** Fourth difference: a step or slope break of any kind sticks out of a band-limited signal. */
inline std::vector<float> clickDetector (std::vector<float> x)
{
    for (int pass = 0; pass < 4; ++pass)
        for (std::size_t i = x.size(); i-- > 1;)
            x[i] -= x[i - 1];
    return x;
}

/** Largest click-detector value around an event compared with the 10 ms before it (1 = nothing stands out). */
inline double clickRatio (const std::vector<float>& x, std::size_t event, double sr, double windowMs)
{
    const auto d = clickDetector (x);
    const auto before = static_cast<std::size_t> (sr * 0.010);
    return peakIn (d, event, static_cast<std::size_t> (sr * windowMs * 0.001))
         / std::max (1.0e-12, peakIn (d, event - before, before));
}

/** Energy (per second) between consecutive edges. */
template <std::size_t N>
std::array<double, N - 1> bandEnergies (const std::vector<float>& x, double sr, const std::array<double, N>& edges)
{
    std::size_t size = 2;
    while (size < x.size())
        size <<= 1;
    std::vector<std::complex<double>> z (size);
    for (std::size_t i = 0; i < x.size(); ++i)
        z[i] = static_cast<double> (x[i]);
    audit::fftInPlace (z);
    std::array<double, N - 1> bands {};
    for (std::size_t k = 1; k < size / 2; ++k)
    {
        const double hz = static_cast<double> (k) * sr / static_cast<double> (size);
        for (std::size_t b = 0; b + 1 < N; ++b)
            if (hz >= edges[b] && hz < edges[b + 1])
                bands[b] += 2.0 * std::norm (z[k]) / static_cast<double> (size) / sr;
    }
    return bands;
}

inline double bandEnergy (const std::vector<float>& x, double sr, double lo, double hi)
{
    return bandEnergies (x, sr, std::array<double, 2> {{ lo, hi }})[0];
}

/** Spectral centroid from 64 log-spaced bands, 200 Hz .. 0.45 fs. */
inline double centroidHz (const std::vector<float>& x, double sr)
{
    std::array<double, 65> edges {};
    const double ratio = std::pow (sr * 0.45 / 200.0, 1.0 / 64.0);
    edges[0] = 200.0;
    for (std::size_t i = 1; i < edges.size(); ++i)
        edges[i] = edges[i - 1] * ratio;
    const auto bands = bandEnergies (x, sr, edges);
    double sum = 0.0;
    double weighted = 0.0;
    for (std::size_t b = 0; b < bands.size(); ++b)
    {
        sum += bands[b];
        weighted += bands[b] * std::sqrt (edges[b] * edges[b + 1]);
    }
    return weighted / std::max (sum, 1.0e-30);
}

/** Loudest 50 ms of a hit, in dB. */
inline double r50Db (const std::vector<float>& x, double sr)
{
    return audit::analyzeHit (x, x, sr, 1.0f).r50Db;
}

} // namespace reza::test
