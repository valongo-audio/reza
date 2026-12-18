#include "check.h"
#include "RezaChannelStripUi.h"

#include <cmath>

using namespace reza;

// Pure helpers of the MIXER channel strip UI: neutral/active predicates, the live EQ curve
// and the GR bar scale. The curve must match what ChannelEq does to the signal.

namespace
{
constexpr double kTwoPiD = 6.28318530717958647692;

float measuredGainDb (const dsp::ChannelEqSettings& s, double sr, double freq)
{
    dsp::ChannelEq eq;
    eq.prepare (sr);
    const int warm = static_cast<int> (sr * 0.5);
    const int measure = static_cast<int> (sr * 0.5);
    double sumIn = 0.0, sumOut = 0.0;
    for (int i = 0; i < warm + measure; ++i)
    {
        const float x = 0.25f * static_cast<float> (std::sin (kTwoPiD * freq * i / sr));
        const float y = eq.process (x, s);
        if (i >= warm)
        {
            sumIn += static_cast<double> (x) * x;
            sumOut += static_cast<double> (y) * y;
        }
    }
    return static_cast<float> (20.0 * std::log10 (std::sqrt (sumOut / sumIn)));
}
} // namespace

TEST (chanui_neutral_values_are_inactive)
{
    CHECK (! chanui::eqActive (chanui::kEqHpfOffHz, 0.0f, 0.0f, 0.0f));
    CHECK (! chanui::compActive (chanui::kCompOffThreshDb, chanui::kCompNeutralMakeupDb));
}

TEST (chanui_any_audible_change_is_active)
{
    CHECK (chanui::eqActive (60.0f, 0.0f, 0.0f, 0.0f));
    CHECK (chanui::eqActive (20.0f, -1.0f, 0.0f, 0.0f));
    CHECK (chanui::eqActive (20.0f, 0.0f, 2.0f, 0.0f));
    CHECK (chanui::eqActive (20.0f, 0.0f, 0.0f, -3.0f));
    CHECK (chanui::compActive (-12.0f, 0.0f));
    CHECK (chanui::compActive (0.0f, 2.5f));
    CHECK (chanui::compActive (-0.5f, 0.0f));
}

TEST (chanui_mid_frequency_alone_does_not_activate_the_eq)
{
    // Mid Freq moves nothing while Mid sits at 0 dB, and the power button off leaves it where it is.
    CHECK (! chanui::eqActive (20.0f, 0.0f, 0.0f, 0.0f));
    dsp::ChannelEqSettings s;
    s.midFreqHz = 3200.0f;
    CHECK (std::fabs (chanui::eqResponseDb (s, 3200.0f)) < 1.0e-6f);
}

TEST (chanui_curve_is_flat_when_neutral)
{
    const dsp::ChannelEqSettings s;
    for (float hz : { 30.0f, 100.0f, 1000.0f, 8000.0f, 18000.0f })
        CHECK (std::fabs (chanui::eqResponseDb (s, hz)) < 1.0e-6f);
}

TEST (chanui_curve_hits_the_band_gains)
{
    dsp::ChannelEqSettings s;
    s.lowDb = 6.0f;
    CHECK (std::fabs (chanui::eqResponseDb (s, 20.0f) - 6.0f) < 0.5f);
    s = {};
    s.midDb = -5.0f;
    s.midFreqHz = 800.0f;
    CHECK (std::fabs (chanui::eqResponseDb (s, 800.0f) + 5.0f) < 0.05f);
    s = {};
    s.highDb = 4.0f;
    CHECK (std::fabs (chanui::eqResponseDb (s, 16000.0f) - 4.0f) < 0.5f);
    s = {};
    s.hpfHz = 120.0f;
    CHECK (std::fabs (chanui::eqResponseDb (s, 120.0f) + 3.01f) < 0.1f);
    CHECK (chanui::eqResponseDb (s, 20.0f) < -20.0f);
}

TEST (chanui_curve_matches_the_dsp_at_three_rates)
{
    dsp::ChannelEqSettings s;
    s.hpfHz = 110.0f;
    s.lowDb = -1.8f;
    s.midDb = 3.5f;
    s.midFreqHz = 1400.0f;
    s.highDb = 2.8f;
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const double f : { 60.0, 250.0, 1400.0, 5000.0, 12000.0 })
        {
            const float curve = chanui::eqResponseDb (s, static_cast<float> (f), sr);
            const float dspDb = measuredGainDb (s, sr, f);
            CHECK (std::fabs (curve - dspDb) < 0.15f);
        }
}

TEST (chanui_comp_ballistics_and_gr_bar)
{
    CHECK (chanui::compAttackMs (false) == 12.0f && chanui::compReleaseMs (false) == 75.0f);
    CHECK (chanui::compAttackMs (true) == 1.5f && chanui::compReleaseMs (true) == 55.0f);
    CHECK (chanui::grBarNorm (0.0f) == 0.0f);
    CHECK (chanui::grBarNorm (6.0f) == 0.5f);
    CHECK (chanui::grBarNorm (40.0f) == 1.0f);
    CHECK (chanui::grBarNorm (-3.0f) == 0.0f);
}
