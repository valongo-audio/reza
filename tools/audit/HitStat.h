#pragma once

// hitstat: descriptive metrics of one hit, shared by the tests that check the shape of a rendered voice.
// Pure C++17, no JUCE, no engine dependency. Measurement only.
//
// Columns: peakDb, t20/t40 (ms from the loudest 5 ms RMS window to -20/-40 dB), f0/f10/f30/f80/f200 (dominant Hz
// at those ms after the onset), sweepOct (log2 f0/f200), cenA (centroid 0-30 ms), cenB (30-300 ms), npk (spectral
// peaks within 20 dB of the max, 30-300 ms), harm (share of those peaks near an integer multiple of the lowest),
// crest (dB, global peak vs RMS of 0-300 ms), flat (share of samples >= 0.95 peak), hold (share of consecutive equal
// samples), lvl (distinct normalised 16-bit levels / 1000), hf (dB of > 8 kHz against the whole spectrum, 0-300 ms).

#include "KitMetrics.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_set>
#include <vector>

namespace reza::audit
{

struct HitStats
{
    double peakDb = kMinDb;
    int t20 = 0, t40 = 0;
    double f0 = 0.0, f10 = 0.0, f30 = 0.0, f80 = 0.0, f200 = 0.0;
    double sweepOct = 0.0;
    double cenA = 0.0, cenB = 0.0;
    int npk = 0;
    double harm = 0.0;
    double crest = 0.0;
    double flat = 0.0;
    double hold = 0.0;
    double lvl = 0.0;
    double hf = 0.0;
    bool valid = false;
};

namespace hitstat_detail
{
inline constexpr std::size_t kN = 16384;

/** Hann-windowed power spectrum of `len` samples from `start`, zero padded to kN; bin 0 cleared. */
inline std::vector<double> spectrum (const std::vector<float>& x, std::size_t start, std::size_t len)
{
    std::vector<std::complex<double>> buf (kN);
    constexpr double kTwoPiD = 6.283185307179586476925286766559;
    len = std::min (len, kN);
    for (std::size_t i = 0; i < len && start + i < x.size(); ++i)
    {
        const double w = 0.5 * (1.0 - std::cos (kTwoPiD * static_cast<double> (i) / static_cast<double> (len)));
        buf[i] = { static_cast<double> (x[start + i]) * w, 0.0 };
    }
    fftInPlace (buf);
    std::vector<double> mag (kN / 2);
    for (std::size_t k = 1; k < kN / 2; ++k)
        mag[k] = std::norm (buf[k]);
    return mag;
}
} // namespace hitstat_detail

/** Metrics of a mono hit; `valid` is false for buffers of 1000 samples or fewer or silent ones. */
inline HitStats computeHitStats (const std::vector<float>& x, double sr)
{
    using hitstat_detail::kN;
    using hitstat_detail::spectrum;
    HitStats s;
    if (x.size() <= 1000 || sr <= 0.0)
        return s;

    const double ms = sr / 1000.0;
    float pk = 0.0f;
    for (float v : x)
        pk = std::max (pk, std::fabs (v));
    if (! (pk > 0.0f) || ! std::isfinite (pk))
        return s;

    std::size_t on = 0;
    while (on < x.size() && ! (std::fabs (x[on]) > pk * 0.0316f))
        ++on;
    if (on >= x.size())
        on = 0;

    // 5 ms RMS envelope, 1 ms hop, from the onset
    const std::size_t hop = static_cast<std::size_t> (ms), win = static_cast<std::size_t> (5.0 * ms);
    std::vector<float> env;
    for (std::size_t i = on; i + win < x.size(); i += hop)
    {
        double e = 0.0;
        for (std::size_t k = i; k < i + win; ++k)
            e += static_cast<double> (x[k]) * x[k];
        env.push_back (static_cast<float> (std::sqrt (e / static_cast<double> (win))));
    }
    float emax = 1.0f;
    std::size_t emi = 0;
    if (! env.empty())
    {
        emi = static_cast<std::size_t> (std::max_element (env.begin(), env.end()) - env.begin());
        emax = env[emi];
    }
    auto tdrop = [&] (float db)
    {
        const float thr = emax * std::pow (10.0f, -db / 20.0f);
        for (std::size_t k = emi; k < env.size(); ++k)
            if (env[k] < thr)
                return static_cast<int> (k);
        return static_cast<int> (env.size());
    };

    auto dom = [&] (double tms, std::size_t len)
    {
        const std::size_t st = on + static_cast<std::size_t> (tms * ms);
        if (st + 64 > x.size())
            return 0.0;
        const auto m = spectrum (x, st, len);
        const std::size_t lo = static_cast<std::size_t> (25.0 / sr * static_cast<double> (kN));
        std::size_t best = lo;
        for (std::size_t k = lo; k < kN / 2; ++k)
            if (m[k] > m[best])
                best = k;
        return static_cast<double> (best) * sr / static_cast<double> (kN);
    };

    auto centroid = [&] (double a, double b, std::vector<double>& m)
    {
        const std::size_t st = on + static_cast<std::size_t> (a * ms);
        const std::size_t len = std::min (static_cast<std::size_t> ((b - a) * ms), kN);
        m = spectrum (x, st, len);
        double num = 0.0, den = 0.0;
        for (std::size_t k = 1; k < kN / 2; ++k)
        {
            num += static_cast<double> (k) * sr / static_cast<double> (kN) * m[k];
            den += m[k];
        }
        return den > 0.0 ? num / den : 0.0;
    };

    s.peakDb = 20.0 * std::log10 (static_cast<double> (pk));
    s.t20 = tdrop (20.0f);
    s.t40 = tdrop (40.0f);
    s.f0 = dom (0.0, 512);
    s.f10 = dom (10.0, 1024);
    s.f30 = dom (30.0, 2048);
    s.f80 = dom (80.0, 4096);
    s.f200 = dom (200.0, 4096);
    s.sweepOct = (s.f0 > 0.0 && s.f200 > 0.0) ? std::log2 (s.f0 / s.f200) : 0.0;

    std::vector<double> mA, mB, mAll;
    s.cenA = centroid (0.0, 30.0, mA);
    s.cenB = centroid (30.0, 300.0, mB);

    // spectral peaks within 20 dB of the max, 40 Hz .. 16 kHz, at least 25 Hz apart
    const double mmax = *std::max_element (mB.begin(), mB.end());
    const double thr = mmax * 0.01;
    std::vector<double> peaks;
    const std::size_t lo = static_cast<std::size_t> (40.0 / sr * static_cast<double> (kN));
    const std::size_t hi = static_cast<std::size_t> (16000.0 / sr * static_cast<double> (kN));
    for (std::size_t k = std::max<std::size_t> (lo, 3); k < std::min (hi, kN / 2 - 3); ++k)
    {
        if (mB[k] > thr && mB[k] >= mB[k - 1] && mB[k] >= mB[k + 1] && mB[k] >= mB[k - 2] && mB[k] >= mB[k + 2])
        {
            const double f = static_cast<double> (k) * sr / static_cast<double> (kN);
            if (! peaks.empty() && f - peaks.back() < 25.0)
                continue;
            peaks.push_back (f);
        }
    }
    s.npk = static_cast<int> (peaks.size());
    if (peaks.size() > 1)
    {
        int h = 0;
        for (std::size_t i = 1; i < peaks.size(); ++i)
        {
            const double r = peaks[i] / peaks.front();
            if (std::fabs (r - std::round (r)) < 0.04 * std::round (r))
                ++h;
        }
        s.harm = static_cast<double> (h) / static_cast<double> (peaks.size() - 1);
    }

    const std::size_t segEnd = std::min (x.size(), on + static_cast<std::size_t> (300.0 * ms));
    double sq = 0.0;
    std::size_t nflat = 0, same = 0, act = 0;
    std::unordered_set<std::int32_t> levels;
    for (std::size_t k = on; k < segEnd; ++k)
    {
        const float v = x[k];
        sq += static_cast<double> (v) * v;
        if (std::fabs (v) >= 0.95f * pk)
            ++nflat;
        if (k > on && std::fabs (v) > pk * 0.01f)
        {
            ++act;
            if (v == x[k - 1])
                ++same;
        }
        levels.insert (static_cast<std::int32_t> (std::lround (v / pk * 32767.0f)));
    }
    const std::size_t segLen = std::max<std::size_t> (1, segEnd - on);
    const double rms = std::sqrt (sq / static_cast<double> (segLen));
    s.crest = 20.0 * std::log10 (static_cast<double> (pk) / std::max (rms, 1.0e-9));
    s.flat = static_cast<double> (nflat) / static_cast<double> (segLen);
    s.hold = act > 0 ? static_cast<double> (same) / static_cast<double> (act) : 0.0;
    s.lvl = static_cast<double> (levels.size()) / 1000.0;

    centroid (0.0, 300.0, mAll);
    const std::size_t k8 = static_cast<std::size_t> (8000.0 / sr * static_cast<double> (kN));
    double tot = 0.0, hfE = 0.0;
    for (std::size_t k = 1; k < kN / 2; ++k)
    {
        tot += mAll[k];
        if (k >= k8)
            hfE += mAll[k];
    }
    s.hf = 10.0 * std::log10 (std::max (hfE, 1.0e-12) / std::max (tot, 1.0e-12));
    s.valid = true;
    return s;
}

inline const char* hitStatsCsvHeader() noexcept
{
    return "name,peakDb,t20ms,t40ms,f0,f10,f30,f80,f200,sweepOct,cenA,cenB,npk,harm,crest,flat,hold,lvl,hf";
}

inline std::string hitStatsCsvRow (const std::string& name, const HitStats& s)
{
    char buf[512];
    std::snprintf (buf, sizeof (buf), "%s,%.1f,%d,%d,%.0f,%.0f,%.0f,%.0f,%.0f,%.2f,%.0f,%.0f,%d,%.2f,%.1f,%.4f,%.3f,%.1f,%.1f",
                   name.c_str(), s.peakDb, s.t20, s.t40, s.f0, s.f10, s.f30, s.f80, s.f200, s.sweepOct, s.cenA, s.cenB,
                   s.npk, s.harm, s.crest, s.flat, s.hold, s.lvl, s.hf);
    return buf;
}

} // namespace reza::audit
