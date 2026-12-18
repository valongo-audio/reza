#pragma once

// Objective audio metrics for kit auditing. Pure C++17, no JUCE, no engine dependency:
// every function works on plain sample buffers so it can be unit-tested with synthetic signals.

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <vector>

namespace reza::audit
{

inline constexpr double kMinDb = -120.0;

inline double toDb (double lin) noexcept
{
    return lin > 1.0e-6 ? 20.0 * std::log10 (lin) : kMinDb;
}

/** Share of spectral energy per band, in percent (sums to 100 unless the signal is silent). */
struct BandBalance
{
    double subPct = 0.0; // < 120 Hz
    double midPct = 0.0; // 120 Hz .. 4 kHz
    double hiPct  = 0.0; // > 4 kHz
};

struct HitMetrics
{
    double peakDb   = kMinDb; // absolute sample peak of both channels
    double rmsDb    = kMinDb; // RMS from the first to the last sample within 60 dB of the peak
    double r50Db    = kMinDb; // loudest 50 ms RMS window: loudness reference, independent of tail length
    double crestDb  = 0.0;    // peakDb - r50Db
    double dc       = 0.0;    // largest per-channel mean over the active region (linear)
    double cliffDb  = 0.0;    // largest level drop across adjacent 2 ms windows
    double lengthMs = 0.0;    // end of the active region
    BandBalance bands;
    int nanInf      = 0;
    int ceilingSamples = 0;   // frames at or above the given ceiling
};

/** In-place iterative radix-2 FFT; size must be a power of two. */
inline void fftInPlace (std::vector<std::complex<double>>& a)
{
    const std::size_t n = a.size();
    for (std::size_t i = 1, j = 0; i < n; ++i)
    {
        std::size_t bit = n >> 1;
        for (; (j & bit) != 0; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap (a[i], a[j]);
    }

    constexpr double kTwoPiD = 6.283185307179586476925286766559;
    for (std::size_t len = 2; len <= n; len <<= 1)
    {
        // Direct twiddles (no running product) keep the error independent of the transform size.
        const std::size_t half = len / 2;
        std::vector<std::complex<double>> w (half);
        for (std::size_t k = 0; k < half; ++k)
        {
            const double ang = -kTwoPiD * static_cast<double> (k) / static_cast<double> (len);
            w[k] = { std::cos (ang), std::sin (ang) };
        }
        for (std::size_t i = 0; i < n; i += len)
        {
            for (std::size_t k = 0; k < half; ++k)
            {
                const auto u = a[i + k];
                const auto v = a[i + k + half] * w[k];
                a[i + k] = u + v;
                a[i + k + half] = u - v;
            }
        }
    }
}

/**
 * Energy split below 120 Hz / 120 Hz-4 kHz / above 4 kHz from the rectangular-window power spectrum of both
 * channels (orthogonal bins, so the three shares add up exactly; DC bin excluded).
 */
inline BandBalance computeBandBalance3 (const std::vector<float>& left, const std::vector<float>& right, double sampleRate)
{
    BandBalance b;
    const std::size_t frames = std::min (left.size(), right.size());
    if (frames == 0 || sampleRate <= 0.0)
        return b;

    std::size_t n = 2;
    while (n < frames)
        n <<= 1;

    // Pack L + iR: |X[k]|^2 + |X[n-k]|^2 = 2 (|L[k]|^2 + |R[k]|^2).
    std::vector<std::complex<double>> x (n);
    for (std::size_t i = 0; i < frames; ++i)
    {
        const double l = std::isfinite (left[i]) ? static_cast<double> (left[i]) : 0.0;
        const double r = std::isfinite (right[i]) ? static_cast<double> (right[i]) : 0.0;
        x[i] = { l, r };
    }
    fftInPlace (x);

    double sub = 0.0, mid = 0.0, hi = 0.0;
    for (std::size_t k = 1; k <= n / 2; ++k)
    {
        const double f = static_cast<double> (k) * sampleRate / static_cast<double> (n);
        const double e = (k == n / 2) ? std::norm (x[k]) : (std::norm (x[k]) + std::norm (x[n - k]));
        (f < 120.0 ? sub : (f <= 4000.0 ? mid : hi)) += e;
    }
    const double total = sub + mid + hi;
    if (total > 1.0e-18)
    {
        b.subPct = 100.0 * sub / total;
        b.midPct = 100.0 * mid / total;
        b.hiPct  = 100.0 * hi / total;
    }
    return b;
}

inline HitMetrics analyzeHit (const std::vector<float>& left,
                              const std::vector<float>& right,
                              double sampleRate,
                              double ceilingLin = 0.9332543) // -0.6 dBFS
{
    HitMetrics m;
    const std::size_t frames = std::min (left.size(), right.size());
    if (frames == 0 || sampleRate <= 0.0)
        return m;

    std::vector<double> env (frames); // |max(L, R)| with non-finite samples counted and zeroed
    std::vector<double> l (frames), r (frames);
    double peak = 0.0;
    for (std::size_t i = 0; i < frames; ++i)
    {
        const bool okL = std::isfinite (left[i]);
        const bool okR = std::isfinite (right[i]);
        m.nanInf += (okL ? 0 : 1) + (okR ? 0 : 1);
        l[i] = okL ? static_cast<double> (left[i]) : 0.0;
        r[i] = okR ? static_cast<double> (right[i]) : 0.0;
        env[i] = std::max (std::fabs (l[i]), std::fabs (r[i]));
        peak = std::max (peak, env[i]);
        if (env[i] >= ceilingLin)
            ++m.ceilingSamples;
    }
    m.peakDb = toDb (peak);
    if (peak <= 1.0e-6)
        return m;

    const double gate = peak * 1.0e-3;
    std::size_t first = 0, last = frames - 1;
    while (first < frames && env[first] <= gate)
        ++first;
    while (last > first && env[last] <= gate)
        --last;

    double sumSq = 0.0, sumL = 0.0, sumR = 0.0;
    for (std::size_t i = first; i <= last; ++i)
    {
        sumSq += 0.5 * (l[i] * l[i] + r[i] * r[i]);
        sumL += l[i];
        sumR += r[i];
    }
    const double active = static_cast<double> (last - first + 1);
    m.rmsDb = toDb (std::sqrt (sumSq / active));
    m.dc = std::max (std::fabs (sumL / active), std::fabs (sumR / active));
    m.lengthMs = 1000.0 * static_cast<double> (last + 1) / sampleRate;

    const std::size_t win = std::max<std::size_t> (1, static_cast<std::size_t> (std::lround (sampleRate * 0.050)));
    std::vector<double> prefix (frames + 1, 0.0);
    for (std::size_t i = 0; i < frames; ++i)
        prefix[i + 1] = prefix[i] + 0.5 * (l[i] * l[i] + r[i] * r[i]);
    double best = 0.0;
    for (std::size_t end = 1; end <= frames; ++end)
        best = std::max (best, prefix[end] - prefix[end > win ? end - win : 0]);
    m.r50Db = toDb (std::sqrt (best / static_cast<double> (win)));
    m.crestDb = m.peakDb - m.r50Db;

    const std::size_t step = std::max<std::size_t> (1, static_cast<std::size_t> (std::lround (sampleRate * 0.002)));
    std::vector<double> w;
    for (std::size_t i = 0; i + step <= frames; i += step)
        w.push_back (*std::max_element (env.begin() + static_cast<std::ptrdiff_t> (i),
                                        env.begin() + static_cast<std::ptrdiff_t> (i + step)));
    for (std::size_t i = 1; i + 2 < w.size(); ++i)
    {
        const double before = std::max (w[i - 1], w[i]);
        const double after  = std::max (w[i + 1], w[i + 2]);
        if (before > 1.0e-3)
            m.cliffDb = std::max (m.cliffDb, toDb (before) - toDb (after));
    }

    m.bands = computeBandBalance3 (left, right, sampleRate);
    return m;
}

inline double median (std::vector<double> v)
{
    if (v.empty())
        return 0.0;
    std::sort (v.begin(), v.end());
    const std::size_t h = v.size() / 2;
    return (v.size() % 2 == 1) ? v[h] : 0.5 * (v[h - 1] + v[h]);
}

/** Loudest 50 ms RMS (dBFS) inside [start, start + length): same definition as HitMetrics::r50Db. */
inline double windowR50Db (const std::vector<float>& left, const std::vector<float>& right, std::size_t start, std::size_t length, double sampleRate)
{
    const std::size_t frames = std::min (left.size(), right.size());
    const std::size_t end = std::min (frames, start + length);
    if (start >= end)
        return kMinDb;
    const std::size_t win = std::max<std::size_t> (1, static_cast<std::size_t> (std::lround (sampleRate * 0.050)));
    std::vector<double> prefix (end - start + 1, 0.0);
    for (std::size_t i = start; i < end; ++i)
    {
        const double l = std::isfinite (left[i]) ? static_cast<double> (left[i]) : 0.0;
        const double r = std::isfinite (right[i]) ? static_cast<double> (right[i]) : 0.0;
        prefix[i - start + 1] = prefix[i - start] + 0.5 * (l * l + r * r);
    }
    double best = 0.0;
    for (std::size_t e = 1; e < prefix.size(); ++e)
        best = std::max (best, prefix[e] - prefix[e > win ? e - win : 0]);
    return toDb (std::sqrt (best / static_cast<double> (win)));
}

/** Loudest 50 ms RMS (dBFS) of a mono signal. */
inline double monoR50Db (const std::vector<float>& x, double sampleRate)
{
    return windowR50Db (x, x, 0, x.size(), sampleRate);
}

} // namespace reza::audit
