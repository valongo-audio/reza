#pragma once

// Pure helpers behind the MIXER channel strip UI. No JUCE: unit-tested in reza_tests.
// The power buttons of CHANNEL EQ and CHANNEL COMP are not parameters: "off" writes the neutral values below
// and the editor remembers the previous ones while it stays open.

#include "dsp/ChannelEq.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace reza::chanui
{

inline constexpr float kEqHpfOffHz      = 20.0f;   // eq_hpf default; <= 20.5 Hz is Off (ChannelEq::kHpfOffHz)
inline constexpr float kEqBandNeutralDb = 0.0f;
inline constexpr float kCompOffThreshDb = 0.0f;    // comp_thresh default; >= -0.05 dB is Off
inline constexpr float kCompNeutralMakeupDb = 0.0f;

/** True when the HPF or any gain band of the Channel EQ changes the signal (mid frequency alone never does). */
inline bool eqActive (float hpfHz, float lowDb, float midDb, float highDb) noexcept
{
    return hpfHz > dsp::ChannelEq::kHpfOffHz
        || std::fabs (lowDb) > dsp::ChannelEq::kBandOffDb
        || std::fabs (midDb) > dsp::ChannelEq::kBandOffDb
        || std::fabs (highDb) > dsp::ChannelEq::kBandOffDb;
}

/** True when the Channel Comp compresses (Thresh below -0.05 dB) or adds makeup gain. */
inline bool compActive (float threshDb, float makeupDb) noexcept
{
    return threshDb < -0.05f || makeupDb > 1.0e-4f;
}

/** Magnitude (dB) of the TPT SVF Channel EQ chain at `hz`, for the live curve. Uses the same bilinear
 *  pre-warp and band coefficients as ChannelEq::process, so the drawing matches what the signal gets. */
inline float eqResponseDb (const dsp::ChannelEqSettings& s, float hz, double sampleRate = 48000.0) noexcept
{
    using Cx = std::complex<double>;
    constexpr double kPi = 3.14159265358979323846;

    const double fMax = sampleRate * 0.45;
    const auto warp = [&] (double fc) { return std::tan (kPi * std::min (fc, fMax) / sampleRate); };
    const double wTarget = warp (std::min (static_cast<double> (hz), fMax));

    // Analog prototype evaluated at the normalised frequency wTarget / g (cutoff = 1).
    const auto band = [&] (double g, double k, double m0, double m1, double m2) -> Cx
    {
        const Cx sv (0.0, wTarget / g);
        const Cx den = sv * sv + k * sv + 1.0;
        return m0 + m1 * sv / den + m2 / den;
    };

    Cx h (1.0, 0.0);

    const double hpf = std::clamp (static_cast<double> (s.hpfHz), 20.0, 400.0);
    if (hpf > dsp::ChannelEq::kHpfOffHz)
    {
        const double k = 1.0 / dsp::ChannelEq::kHpfQ;
        h *= band (warp (hpf), k, 1.0, -k, -1.0);
    }

    const auto shelfA = [] (double db) { return std::pow (10.0, db / 40.0); };

    const double low = std::clamp (static_cast<double> (s.lowDb), -12.0, 12.0);
    if (std::fabs (low) > dsp::ChannelEq::kBandOffDb)
    {
        const double A = shelfA (low);
        const double k = 1.0 / dsp::ChannelEq::kShelfQ;
        h *= band (warp (dsp::ChannelEq::kLowShelfHz) / std::sqrt (A), k, 1.0, k * (A - 1.0), A * A - 1.0);
    }

    const double mid = std::clamp (static_cast<double> (s.midDb), -12.0, 12.0);
    if (std::fabs (mid) > dsp::ChannelEq::kBandOffDb)
    {
        const double A = shelfA (mid);
        const double k = 1.0 / (dsp::ChannelEq::kMidQ * A);
        const double fc = std::clamp (static_cast<double> (s.midFreqHz), 250.0, 4500.0);
        h *= band (warp (fc), k, 1.0, k * (A * A - 1.0), 0.0);
    }

    const double high = std::clamp (static_cast<double> (s.highDb), -12.0, 12.0);
    if (std::fabs (high) > dsp::ChannelEq::kBandOffDb)
    {
        const double A = shelfA (high);
        const double k = 1.0 / dsp::ChannelEq::kShelfQ;
        h *= band (warp (dsp::ChannelEq::kHighShelfHz) * std::sqrt (A), k, A * A, k * (1.0 - A) * A, 1.0 - A * A);
    }

    const double mag = std::abs (h);
    return static_cast<float> (20.0 * std::log10 (std::max (mag, 1.0e-6)));
}

/** Ballistics shown under the Comp (Punch 12/75 ms, Fast 1.5/55 ms, ChannelComp). */
inline float compAttackMs (bool fast) noexcept  { return fast ? 1.5f : 12.0f; }
inline float compReleaseMs (bool fast) noexcept { return fast ? 55.0f : 75.0f; }

/** Gain reduction (dB, >= 0) to a 0..1 bar height; the bar spans 0..12 dB. */
inline float grBarNorm (float grDb) noexcept
{
    return std::clamp (grDb / 12.0f, 0.0f, 1.0f);
}

} // namespace reza::chanui
