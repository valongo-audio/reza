#include "check.h"
#include "dsp/ChannelComp.h"
#include "dsp/ChannelEq.h"
#include "dsp/ChannelStrip.h"
#include "dsp/DrumEngine.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

using namespace reza;
using namespace reza::dsp;

// Tests of the channel strip EQ and compressor: the modules in isolation and
// their wiring into ChannelStrip, MeterBank and DrumEngine.

namespace
{
constexpr double kTwoPiD = 6.28318530717958647692;
constexpr double kRates[] = { 44100.0, 48000.0, 96000.0 };

float dbOf (double ratio) { return static_cast<float> (20.0 * std::log10 (std::max (ratio, 1.0e-12))); }

/** Steady-state gain of the EQ at `freq`, from the RMS of input and output over the same window. */
float eqGainDb (const ChannelEqSettings& s, double sr, double freq)
{
    ChannelEq eq;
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
    return dbOf (std::sqrt (sumOut / sumIn));
}

bool near (float value, float expected, float tol) { return std::fabs (value - expected) <= tol; }

/** Synthetic kick: pitch falls from `fund + sweep` to `fund`, amplitude decays with `tau` (s). */
std::vector<float> makeKick (double sr, float peak, double fund, double sweep, double tau, double seconds)
{
    std::vector<float> out (static_cast<std::size_t> (sr * seconds), 0.0f);
    double phase = 0.0;
    for (std::size_t i = 0; i < out.size(); ++i)
    {
        const double t = static_cast<double> (i) / sr;
        phase += kTwoPiD * (fund + sweep * std::exp (-t / 0.010)) / sr;
        out[i] = peak * static_cast<float> (std::exp (-t / tau) * std::sin (phase));
    }
    return out;
}

/** Hat-like burst: high-passed noise with a fast decay, normalised to `peak`. Crest ~12-17 dB. */
std::vector<float> makeHat (double sr, float peak, double tau, double seconds, std::uint32_t seed)
{
    std::vector<float> out (static_cast<std::size_t> (sr * seconds), 0.0f);
    NoiseGen noise;
    noise.seed (seed);
    SvfFilter hp;
    hp.prepare (sr);
    hp.setParams (7000.0f, 0.707f);
    float maxAbs = 0.0f;
    for (std::size_t i = 0; i < out.size(); ++i)
    {
        const double t = static_cast<double> (i) / sr;
        out[i] = hp.processHP (noise.nextWhite()) * static_cast<float> (std::exp (-t / tau));
        maxAbs = std::max (maxAbs, std::fabs (out[i]));
    }
    for (auto& v : out)
        v *= peak / maxAbs;
    return out;
}

float dbfsToLin (float db) { return std::pow (10.0f, db / 20.0f); }

/** Runs a buffer through a compressor and returns the GR per sample. */
std::vector<float> runComp (ChannelComp& comp, const std::vector<float>& in, const ChannelCompSettings& s,
                            std::vector<float>* out = nullptr)
{
    std::vector<float> gr (in.size(), 0.0f);
    if (out != nullptr)
        out->assign (in.size(), 0.0f);
    for (std::size_t i = 0; i < in.size(); ++i)
    {
        const float y = comp.process (in[i], s);
        if (out != nullptr)
            (*out)[i] = y;
        gr[i] = comp.gainReductionDb();
    }
    return gr;
}

float maxOf (const std::vector<float>& v, std::size_t from = 0, std::size_t to = 0)
{
    if (to == 0 || to > v.size())
        to = v.size();
    float m = 0.0f;
    for (std::size_t i = from; i < to; ++i)
        m = std::max (m, v[i]);
    return m;
}

std::vector<float> makeTestSignal (double sr, double seconds, std::uint32_t seed)
{
    auto sig = makeKick (sr, 0.4f, 50.0, 110.0, 0.25, seconds);
    NoiseGen noise;
    noise.seed (seed);
    for (std::size_t i = 0; i < sig.size(); ++i)
        sig[i] += 0.05f * noise.nextWhite();
    return sig;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------
// ChannelEq

TEST (channel_eq_neutral_is_bit_exact)
{
    for (const double sr : kRates)
    {
        const auto sig = makeTestSignal (sr, 0.5, 11u);
        ChannelEq eq;
        eq.prepare (sr);
        const ChannelEqSettings neutral;
        bool exact = true;
        for (const float x : sig)
            exact = exact && (eq.process (x, neutral) == x);
        CHECK (exact);
        CHECK (eq.isBypassed());

        // Engage every band, then return to neutral: once the 5 ms glides land, it is bit exact again.
        ChannelEqSettings active;
        active.hpfHz = 120.0f;
        active.lowDb = 6.0f;
        active.midDb = -5.0f;
        active.midFreqHz = 600.0f;
        active.highDb = 4.0f;
        for (int i = 0; i < static_cast<int> (sr * 0.05); ++i)
            eq.process (sig[static_cast<std::size_t> (i)], active);
        CHECK (! eq.isBypassed());
        for (int i = 0; i < static_cast<int> (sr * 0.2); ++i)
            eq.process (sig[static_cast<std::size_t> (i)], neutral);
        CHECK (eq.isBypassed());
        exact = true;
        for (const float x : sig)
            exact = exact && (eq.process (x, neutral) == x);
        CHECK (exact);
    }
}

TEST (channel_eq_frequency_response_at_44k_48k_96k)
{
    for (const double sr : kRates)
    {
        ChannelEqSettings s;

        // HPF: 12 dB/oct Butterworth.
        s.hpfHz = 100.0f;
        CHECK (near (eqGainDb (s, sr, 100.0), -3.01f, 0.25f));
        CHECK (near (eqGainDb (s, sr, 50.0), -12.30f, 0.4f));
        CHECK (near (eqGainDb (s, sr, 1000.0), 0.0f, 0.1f));
        s.hpfHz = 400.0f;
        CHECK (near (eqGainDb (s, sr, 400.0), -3.01f, 0.25f));
        CHECK (near (eqGainDb (s, sr, 200.0), -12.30f, 0.4f));
        s = {};

        // Low shelf at 95 Hz: half the gain at the corner, all of it in the sub, nothing in the mids.
        s.lowDb = 12.0f;
        CHECK (near (eqGainDb (s, sr, 95.0), 6.0f, 0.25f));
        CHECK (eqGainDb (s, sr, 20.0) > 10.5f);
        CHECK (near (eqGainDb (s, sr, 2000.0), 0.0f, 0.25f));
        s.lowDb = -12.0f;
        CHECK (near (eqGainDb (s, sr, 95.0), -6.0f, 0.25f));
        CHECK (eqGainDb (s, sr, 20.0) < -10.5f);
        s = {};

        // Mid bell, Q 1.0: full gain at the centre over the whole Mid Freq range.
        s.midDb = 12.0f;
        s.midFreqHz = 1000.0f;
        CHECK (near (eqGainDb (s, sr, 1000.0), 12.0f, 0.25f));
        CHECK (eqGainDb (s, sr, 125.0) < 1.0f);
        CHECK (eqGainDb (s, sr, 8000.0) < 1.0f);
        s.midDb = -12.0f;
        s.midFreqHz = 250.0f;
        CHECK (near (eqGainDb (s, sr, 250.0), -12.0f, 0.25f));
        s.midFreqHz = 4500.0f;
        CHECK (near (eqGainDb (s, sr, 4500.0), -12.0f, 0.25f));
        s = {};

        // High shelf at 7 kHz.
        s.highDb = 12.0f;
        CHECK (near (eqGainDb (s, sr, 7000.0), 6.0f, 0.25f));
        CHECK (eqGainDb (s, sr, 16000.0) > 10.0f);
        CHECK (near (eqGainDb (s, sr, 500.0), 0.0f, 0.25f));
        s.highDb = -12.0f;
        CHECK (near (eqGainDb (s, sr, 7000.0), -6.0f, 0.25f));
        s = {};

        // The 808 (47.7 Hz) and 909 (52.75 Hz) fundamentals sit inside the Low shelf.
        s.lowDb = 6.0f;
        CHECK (eqGainDb (s, sr, 47.7) > 4.5f);
        CHECK (eqGainDb (s, sr, 52.75) > 4.3f);
    }
}

TEST (channel_eq_stable_under_modulation)
{
    for (const double sr : kRates)
    {
        ChannelEq eq;
        eq.prepare (sr);
        NoiseGen noise, ctrl;
        noise.seed (3u);
        ctrl.seed (77u);
        const int n = static_cast<int> (sr * 2.0);
        ChannelEqSettings s;
        bool finite = true;
        float maxAbs = 0.0f;
        double tailSq = 0.0;
        for (int i = 0; i < n; ++i)
        {
            if ((i & 31) == 0)
            {
                // Random jumps across the full ranges every 32 samples, extremes included.
                s.hpfHz = expRange (0.5f + 0.5f * ctrl.nextWhite(), ChannelEq::kHpfMinHz, ChannelEq::kHpfMaxHz);
                s.lowDb = 12.0f * ctrl.nextWhite();
                s.midDb = 12.0f * ctrl.nextWhite();
                s.highDb = 12.0f * ctrl.nextWhite();
            }
            // Mid Freq swept at 30 Hz end to end on top of the jumps.
            const double lfo = 0.5 + 0.5 * std::sin (kTwoPiD * 30.0 * i / sr);
            s.midFreqHz = expRange (static_cast<float> (lfo), ChannelEq::kMidMinHz, ChannelEq::kMidMaxHz);

            const float y = eq.process (0.5f * noise.nextWhite(), s);
            finite = finite && std::isfinite (y);
            maxAbs = std::max (maxAbs, std::fabs (y));
            if (i >= n - static_cast<int> (sr * 0.25))
                tailSq += static_cast<double> (y) * y;
        }
        CHECK (finite);
        CHECK (maxAbs < 12.0f);
        CHECK (std::sqrt (tailSq / (sr * 0.25)) < 2.0);

        // Settles back to silence once the input stops.
        float last = 1.0f;
        for (int i = 0; i < static_cast<int> (sr * 0.5); ++i)
            last = eq.process (0.0f, s);
        CHECK (std::fabs (last) < 1.0e-6f);
    }
}

TEST (channel_eq_hpf_leaves_off_without_a_step)
{
    // Sweeping the HPF out of Off on a steady 200 Hz tone (where the filter barely acts) must not jump.
    const double sr = 48000.0;
    ChannelEq eq;
    eq.prepare (sr);
    ChannelEqSettings s;
    float prev = 0.0f;
    float maxDelta = 0.0f;
    for (int i = 0; i < static_cast<int> (sr * 0.4); ++i)
    {
        s.hpfHz = (i < static_cast<int> (sr * 0.1)) ? 20.0f : 30.0f;
        const float x = 0.5f * static_cast<float> (std::sin (kTwoPiD * 200.0 * i / sr));
        const float y = eq.process (x, s);
        if (i > 0)
            maxDelta = std::max (maxDelta, std::fabs ((y - x) - prev));
        prev = y - x;
    }
    CHECK (maxDelta < 0.01f);
}

TEST (channel_eq_no_nan_inf_or_dc)
{
    for (const double sr : kRates)
    {
        // Hostile input (NaN, +-Inf, DC offset) with every band at full boost: finite, and the HPF removes
        // the offset.
        ChannelEq eq;
        eq.prepare (sr);
        ChannelEqSettings s;
        s.hpfHz = 60.0f;
        s.lowDb = 12.0f;
        s.midDb = 12.0f;
        s.midFreqHz = 300.0f;
        s.highDb = 12.0f;
        NoiseGen noise;
        noise.seed (5u);
        const int n = static_cast<int> (sr * 1.0);
        bool finite = true;
        double tailSum = 0.0;
        for (int i = 0; i < n; ++i)
        {
            float x = 0.1f + 0.3f * noise.nextWhite();
            if (i == 1000)
                x = std::numeric_limits<float>::quiet_NaN();
            if (i == 2000)
                x = std::numeric_limits<float>::infinity();
            if (i == 3000)
                x = -std::numeric_limits<float>::infinity();
            const float y = eq.process (x, s);
            finite = finite && std::isfinite (y);
            if (i >= n / 2)
                tailSum += y;
        }
        CHECK (finite);
        CHECK (std::fabs (tailSum / (n / 2)) < 1.0e-3);

        // Without the HPF the shelves and bell add no offset of their own to a zero-mean input.
        ChannelEq eq2;
        eq2.prepare (sr);
        s.hpfHz = ChannelEq::kHpfMinHz;
        double sum = 0.0;
        for (int i = 0; i < n; ++i)
            sum += eq2.process (0.3f * noise.nextWhite(), s);
        CHECK (std::fabs (sum / n) < 3.0e-3);
    }
}

// ---------------------------------------------------------------------------------------------------------
// ChannelComp

TEST (channel_comp_neutral_is_bit_exact)
{
    for (const double sr : kRates)
    {
        const auto sig = makeTestSignal (sr, 0.5, 21u);
        ChannelComp comp;
        comp.prepare (sr);
        ChannelCompSettings neutral;
        bool exact = true;
        bool zeroGr = true;
        for (const float x : sig)
        {
            exact = exact && (comp.process (x, neutral) == x);
            zeroGr = zeroGr && (comp.gainReductionDb() == 0.0f);
        }
        CHECK (exact);
        CHECK (zeroGr);

        // Just inside Off (-0.04 dB) still bypasses; Fast mode too.
        neutral.threshDb = -0.04f;
        neutral.mode = ChannelCompMode::Fast;
        exact = true;
        for (const float x : sig)
            exact = exact && (comp.process (x, neutral) == x);
        CHECK (exact);

        // Compress hard, return to Off: once the release lands, bit exact and GR 0 again.
        ChannelCompSettings active;
        active.threshDb = -30.0f;
        active.ratio = 8.0f;
        active.makeupDb = 3.0f;
        runComp (comp, sig, active);
        CHECK (comp.gainReductionDb() > 1.0f);
        const ChannelCompSettings off;
        const std::vector<float> silence (static_cast<std::size_t> (sr * 2.0), 0.0f);
        runComp (comp, silence, off);
        exact = true;
        zeroGr = true;
        for (const float x : sig)
        {
            exact = exact && (comp.process (x, off) == x);
            zeroGr = zeroGr && (comp.gainReductionDb() == 0.0f);
        }
        CHECK (exact);
        CHECK (zeroGr);
    }
}

TEST (channel_comp_static_curve_and_makeup)
{
    for (const double sr : kRates)
    {
        // 1 kHz at -6 dBFS: the sidechain HPF barely touches it and the detector reads
        // 0.85 A + 0.15 A/sqrt(2) = -6.39 dBFS. Thresh -20, ratio 4 -> 13.6 dB over x 0.75 = 10.2 dB GR.
        const int n = static_cast<int> (sr * 1.0);
        std::vector<float> tone (static_cast<std::size_t> (n));
        for (int i = 0; i < n; ++i)
            tone[static_cast<std::size_t> (i)] = 0.5f * static_cast<float> (std::sin (kTwoPiD * 1000.0 * i / sr));

        for (const auto mode : { ChannelCompMode::Punch, ChannelCompMode::Fast })
        {
            ChannelComp comp;
            comp.prepare (sr);
            ChannelCompSettings s;
            s.threshDb = -20.0f;
            s.ratio = 4.0f;
            s.mode = mode;
            std::vector<float> out;
            const auto gr = runComp (comp, tone, s, &out);
            CHECK (near (gr.back(), 10.2f, 0.4f));
            const float outPeak = maxOf (out, out.size() / 2);
            CHECK (near (dbOf (outPeak / 0.5), -10.2f, 0.5f));
        }

        // Makeup alone (Thresh Off) is a clean gain.
        ChannelComp comp;
        comp.prepare (sr);
        ChannelCompSettings s;
        s.makeupDb = 6.0f;
        std::vector<float> out;
        const auto gr = runComp (comp, tone, s, &out);
        CHECK (gr.back() == 0.0f);
        CHECK (near (out.back() / tone.back(), dbfsToLin (6.0f), 1.0e-4f));
    }

    // Knee: 4 dB wide, centred on the threshold.
    CHECK (ChannelComp::staticReductionDb (-2.01f, 0.75f) == 0.0f);
    CHECK (near (ChannelComp::staticReductionDb (0.0f, 0.75f), 0.375f, 1.0e-5f));
    CHECK (near (ChannelComp::staticReductionDb (2.0f, 0.75f), 1.5f, 1.0e-5f));
    CHECK (near (ChannelComp::staticReductionDb (10.0f, 0.75f), 7.5f, 1.0e-5f));
}

TEST (channel_comp_808_kick_has_no_ripple)
{
    // 808 kick at its real strip level (-10 dBFS peak, 47.7 Hz, long decay), compressed hard. The GR must
    // follow the decay smoothly: no wobble at the 21 ms cycle or at twice the fundamental.
    for (const double sr : kRates)
    {
        const auto kick = makeKick (sr, dbfsToLin (-10.0f), 47.7, 60.0, 0.45, 0.6);
        for (const auto mode : { ChannelCompMode::Punch, ChannelCompMode::Fast })
        {
            ChannelComp comp;
            comp.prepare (sr);
            ChannelCompSettings s;
            s.threshDb = -26.0f;
            s.ratio = 6.0f;
            s.mode = mode;
            const auto gr = runComp (comp, kick, s);

            CHECK (maxOf (gr) > 6.0f);
            CHECK (maxOf (gr) < 16.0f);

            // Ripple: deviation from the mean of the GR half a ripple period (twice the fundamental)
            // either side, over 120 .. 450 ms, where the body decays.
            const auto lag = static_cast<std::size_t> (std::lround (sr / (4.0 * 47.7)));
            const auto from = static_cast<std::size_t> (sr * 0.12);
            const auto to = static_cast<std::size_t> (sr * 0.45);
            float ripple = 0.0f;
            for (std::size_t i = from; i < to; ++i)
                ripple = std::max (ripple, std::fabs (gr[i] - 0.5f * (gr[i - lag] + gr[i + lag])));
            CHECK (ripple < 0.05f);

            // And it only falls while the kick decays (release, never re-attacks).
            float maxRise = 0.0f;
            for (std::size_t i = from + 1; i < to; ++i)
                maxRise = std::max (maxRise, gr[i] - gr[i - 1]);
            CHECK (maxRise < 0.01f);
        }
    }
}

TEST (channel_comp_real_909_808_and_hat_levels)
{
    for (const double sr : kRates)
    {
        // 909 kick (52.75 Hz, -9 dBFS peak) with a moderate setting: a few dB, not crushed.
        {
            const auto kick = makeKick (sr, dbfsToLin (-9.0f), 52.75, 110.0, 0.18, 0.5);
            ChannelComp comp;
            comp.prepare (sr);
            ChannelCompSettings s;
            s.threshDb = -18.0f;
            s.ratio = 4.0f;
            const float peakGr = maxOf (runComp (comp, kick, s));
            CHECK (peakGr > 2.0f);
            CHECK (peakGr < 9.0f);
        }

        // Hat at -25 dBFS peak: a threshold set for kicks leaves it alone...
        const auto hat = makeHat (sr, dbfsToLin (-25.0f), 0.04, 0.3, 9u);
        {
            ChannelComp comp;
            comp.prepare (sr);
            ChannelCompSettings s;
            s.threshDb = -18.0f;
            s.ratio = 4.0f;
            s.mode = ChannelCompMode::Fast;
            CHECK (maxOf (runComp (comp, hat, s)) == 0.0f);
        }
        // ...and the low end of the Thresh range reaches it.
        {
            ChannelComp comp;
            comp.prepare (sr);
            ChannelCompSettings s;
            s.threshDb = -38.0f;
            s.ratio = 4.0f;
            s.mode = ChannelCompMode::Fast;
            CHECK (maxOf (runComp (comp, hat, s)) > 4.0f);
        }
    }
}

TEST (channel_comp_punch_lets_the_transient_through)
{
    const double sr = 48000.0;
    const auto kick = makeKick (sr, dbfsToLin (-10.0f), 52.75, 110.0, 0.2, 0.3);
    ChannelCompSettings s;
    s.threshDb = -30.0f;
    s.ratio = 6.0f;

    ChannelComp punch, fast;
    punch.prepare (sr);
    fast.prepare (sr);
    const auto grPunch = runComp (punch, kick, s);
    s.mode = ChannelCompMode::Fast;
    const auto grFast = runComp (fast, kick, s);

    const auto at2ms = static_cast<std::size_t> (sr * 0.002);
    CHECK (grFast[at2ms] > 2.0f * grPunch[at2ms]);
    // Both reach the body.
    const auto at60ms = static_cast<std::size_t> (sr * 0.06);
    CHECK (grPunch[at60ms] > 6.0f);
    CHECK (grFast[at60ms] > 6.0f);
}

TEST (channel_comp_mode_and_controls_switch_without_clicks)
{
    const double sr = 48000.0;
    const auto kick = makeKick (sr, dbfsToLin (-9.0f), 47.7, 60.0, 0.45, 0.6);
    ChannelComp comp;
    comp.prepare (sr);
    ChannelCompSettings s;
    s.threshDb = -28.0f;
    s.ratio = 6.0f;
    float prevGr = 0.0f;
    float maxStep = 0.0f;
    float prevGain = 0.0f;
    float maxGainStep = 0.0f;
    for (std::size_t i = 0; i < kick.size(); ++i)
    {
        // Mode flips every 25 ms and Thresh/Ratio/Makeup jump at 200 ms: the GR and gain only glide.
        s.mode = ((i / static_cast<std::size_t> (sr * 0.025)) % 2 == 0) ? ChannelCompMode::Punch : ChannelCompMode::Fast;
        if (i == static_cast<std::size_t> (sr * 0.2))
        {
            s.threshDb = -12.0f;
            s.ratio = 12.0f;
            s.makeupDb = 9.0f;
        }
        const float y = comp.process (kick[i], s);
        const float gr = comp.gainReductionDb();
        if (i > static_cast<std::size_t> (sr * 0.02))
        {
            maxStep = std::max (maxStep, std::fabs (gr - prevGr));
            if (std::fabs (kick[i]) > 1.0e-3f)
            {
                const float gain = y / kick[i];
                if (prevGain > 0.0f)
                    maxGainStep = std::max (maxGainStep, std::fabs (dbOf (gain / prevGain)));
                prevGain = gain;
            }
        }
        prevGr = gr;
    }
    CHECK (maxStep < 0.1f);
    CHECK (maxGainStep < 0.1f);
}

TEST (channel_comp_no_nan_inf_or_dc)
{
    for (const double sr : kRates)
    {
        ChannelComp comp;
        comp.prepare (sr);
        ChannelCompSettings s;
        s.threshDb = -42.0f;
        s.ratio = 12.0f;
        s.makeupDb = 12.0f;
        s.mode = ChannelCompMode::Fast;
        auto sig = makeTestSignal (sr, 1.0, 31u);
        sig[1000] = std::numeric_limits<float>::quiet_NaN();
        sig[2000] = std::numeric_limits<float>::infinity();
        sig[3000] = -std::numeric_limits<float>::infinity();
        bool finite = true;
        double sum = 0.0;
        for (const float x : sig)
        {
            const float y = comp.process (x, s);
            finite = finite && std::isfinite (y) && std::isfinite (comp.gainReductionDb());
            sum += y;
        }
        CHECK (finite);
        CHECK (comp.gainReductionDb() >= 0.0f);
        CHECK (std::fabs (sum / static_cast<double> (sig.size())) < 1.0e-3);
    }
}

// ---- Wiring ----

TEST (channel_strip_with_neutral_dynamics_is_bit_exact)
{
    // With every EQ and Comp control neutral the strip is trim -> DC blocker -> Volume -> Pan, bit for bit.
    ChannelStrip strip;
    strip.prepare (48000.0);
    DcBlocker reference;
    reference.prepare (48000.0);
    const ChannelStripDynamics neutral;

    std::uint32_t seed = 12345u;
    int differing = 0;
    for (int i = 0; i < 96000; ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        const float noise = static_cast<float> (seed >> 8) / 8388608.0f - 1.0f;
        const float in = 0.4f * noise + 0.3f * static_cast<float> (std::sin (kTwoPiD * 90.0 * i / 48000.0)) + 0.05f;
        float l = 0.0f, r = 0.0f, sl = 0.0f, sr = 0.0f;
        const float post = strip.process (in, 0.8f, neutral, 0.0f, 0.0f, 0.0f, 0.0f, true, l, r, sl, sr);
        const float expected = sanitize (reference.process (sanitize (in * 0.8f)));
        if (post != expected)
            ++differing;
        CHECK (strip.gainReductionDb() == 0.0f);
    }
    CHECK (differing == 0);
}

TEST (channel_strip_runs_eq_then_comp_and_releases_back_to_bypass)
{
    ChannelStrip strip;
    strip.prepare (48000.0);
    ChannelStripDynamics dyn;
    dyn.eq.lowDb = 9.0f;
    dyn.comp.threshDb = -30.0f;
    dyn.comp.ratio = 8.0f;

    float maxGr = 0.0f;
    float l = 0.0f, r = 0.0f, sl = 0.0f, sr = 0.0f;
    for (int i = 0; i < 24000; ++i)
    {
        const float in = 0.5f * static_cast<float> (std::sin (kTwoPiD * 60.0 * i / 48000.0));
        const float post = strip.process (in, 1.0f, dyn, 0.0f, 0.0f, 0.0f, 0.0f, true, l, r, sl, sr);
        CHECK (std::isfinite (post));
        maxGr = std::max (maxGr, strip.gainReductionDb());
    }
    CHECK (maxGr > 6.0f);

    // Back to neutral: the reduction decays to exactly 0 and the strip is transparent again.
    dyn = ChannelStripDynamics();
    for (int i = 0; i < 96000; ++i)
        strip.process (0.1f * static_cast<float> (std::sin (kTwoPiD * 200.0 * i / 48000.0)), 1.0f, dyn, 0.0f, 0.0f, 0.0f, 0.0f, true, l, r, sl, sr);
    CHECK (strip.gainReductionDb() == 0.0f);
}

TEST (meter_bank_gain_reduction_holds_the_peak_until_consumed)
{
    MeterBank meters;
    meters.prepare (48000.0);
    meters.reset();
    meters.recordVoiceGainReduction (4, 3.0f);
    meters.recordVoiceGainReduction (4, 7.5f);
    meters.recordVoiceGainReduction (4, 2.0f);
    CHECK (meters.getVoiceGainReductionDb (4) == 7.5f);
    CHECK (meters.getVoiceGainReductionDb (5) == 0.0f);
    CHECK (meters.getVoiceGainReductionDb (-1) == 0.0f && meters.getVoiceGainReductionDb (16) == 0.0f);
    CHECK (meters.consumeVoiceGainReductionDb (4) == 7.5f);
    CHECK (meters.getVoiceGainReductionDb (4) == 0.0f);
}

TEST (engine_wires_the_nine_channel_strip_params_per_voice)
{
    const double sr = 48000.0;
    const auto setup = [] (ParamBank& p)
    {
        p.applySnapshot (KitSnapshot::makeDefault());
        p.setVoice (0, VoiceParam::Humanize, 0.0f);
        p.setMaster (MasterParam::Humanize, 0.0f);
    };
    // Renders a kick hit on voice 0 and returns the mono sum; `grOut` is the largest gain reduction seen on voice 0.
    const auto hit = [&] (const ParamBank& params, float& grOut)
    {
        const auto engineOwner = std::make_unique<DrumEngine>();
        DrumEngine& engine = *engineOwner;
        engine.prepare (sr);
        engine.triggerVoice (0, 1.0f, params);
        std::vector<float> out;
        float gr = 0.0f;
        for (int i = 0; i < 24000; ++i)
        {
            float l = 0.0f, r = 0.0f;
            engine.processSample (l, r, params);
            CHECK (std::isfinite (l) && std::isfinite (r));
            out.push_back (l + r);
            gr = std::max (gr, engine.getVoiceGainReductionDb (0));
        }
        for (int v = 1; v < kNumVoices; ++v)
            CHECK (engine.getVoiceGainReductionDb (v) == 0.0f);
        grOut = gr;
        return out;
    };

    ParamBank neutral;
    setup (neutral);
    float grNeutral = 0.0f;
    const auto a = hit (neutral, grNeutral);
    CHECK (grNeutral == 0.0f);

    // A second run with the default controls is identical: the strip adds nothing of its own.
    float grAgain = 0.0f;
    CHECK (hit (neutral, grAgain) == a);

    // Compressor on: the meter moves and the sound changes.
    ParamBank comp;
    setup (comp);
    comp.setVoice (0, VoiceParam::CompThresh, -24.0f);
    comp.setVoice (0, VoiceParam::CompRatio, 8.0f);
    comp.setVoice (0, VoiceParam::CompMode, 1.0f);
    float grComp = 0.0f;
    CHECK (hit (comp, grComp) != a);
    CHECK (grComp > 3.0f);

    // EQ on, compressor off: no reduction, but the sound changes.
    ParamBank eqOn;
    setup (eqOn);
    eqOn.setVoice (0, VoiceParam::EqHpf, 200.0f);
    eqOn.setVoice (0, VoiceParam::EqHigh, 8.0f);
    float grEq = 0.0f;
    CHECK (hit (eqOn, grEq) != a);
    CHECK (grEq == 0.0f);
}
