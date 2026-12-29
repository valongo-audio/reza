#include "check.h"
#include "audit/HitStat.h"
#include "audit/KitMetrics.h"
#include "dsp/DrumEngine.h"
#include "dsp/VoiceChain.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

using namespace reza;
using namespace reza::dsp;

// SCULPT: the VoiceChain in isolation, hitstat, and the layer wired into the engine.

namespace
{
constexpr double kTwoPiD = 6.28318530717958647692;
constexpr double kRates[] = { 44100.0, 48000.0, 96000.0 };

bool sameBits (float a, float b)
{
    std::uint32_t ia = 0, ib = 0;
    std::memcpy (&ia, &a, sizeof (a));
    std::memcpy (&ib, &b, sizeof (b));
    return ia == ib;
}

/** Synthetic hits: a kick (falling pitch), a noise snare and a short noise hat, all with their own peak. */
std::vector<float> makeKick (double sr, float peak = 0.6f)
{
    std::vector<float> out (static_cast<std::size_t> (sr * 0.6), 0.0f);
    double phase = 0.0;
    for (std::size_t i = 0; i < out.size(); ++i)
    {
        const double t = static_cast<double> (i) / sr;
        phase += kTwoPiD * (50.0 + 150.0 * std::exp (-t / 0.012)) / sr;
        out[i] = peak * static_cast<float> (std::exp (-t / 0.18) * std::sin (phase));
    }
    return out;
}

std::vector<float> makeNoiseHit (double sr, float peak, double tau, std::uint32_t seed, double toneHz = 0.0)
{
    std::vector<float> out (static_cast<std::size_t> (sr * 0.5), 0.0f);
    std::uint32_t st = seed;
    for (std::size_t i = 0; i < out.size(); ++i)
    {
        st = st * 1664525u + 1013904223u;
        const double n = static_cast<double> (st >> 8) / 8388608.0 - 1.0;
        const double t = static_cast<double> (i) / sr;
        const double tone = toneHz > 0.0 ? std::sin (kTwoPiD * toneHz * t) : 0.0;
        out[i] = peak * static_cast<float> (std::exp (-t / tau) * (0.6 * n + 0.6 * tone));
    }
    return out;
}

std::vector<float> run (VoiceChain& c, const std::vector<float>& x)
{
    std::vector<float> y (x.size());
    for (std::size_t i = 0; i < x.size(); ++i)
        y[i] = c.process (x[i]);
    return y;
}

/** Every block on, with non-default secondary controls. */
SculptSettings allOn (SculptColorMode mode)
{
    SculptSettings s;
    s.colorMode = mode;
    s.colorAmount = 0.7f;
    s.filterMode = SculptFilterMode::LP;
    s.cutoffHz = 900.0f;
    s.envAmount = 0.6f;
    s.reso = 0.6f;
    s.snapAmount = 0.6f;
    s.snapHz = 500.0f;
    s.exciteAmount = 0.5f;
    s.focusHz = 2000.0f;
    return s;
}

float maxStep (const std::vector<float>& y, std::size_t from, std::size_t to)
{
    float m = 0.0f;
    for (std::size_t i = std::max<std::size_t> (from, 1); i < std::min (to, y.size()); ++i)
        m = std::max (m, std::fabs (y[i] - y[i - 1]));
    return m;
}
} // namespace

TEST (voice_chain_families_and_metal_frequencies)
{
    CHECK (sculptFamilyForSlot (0) == SculptFamily::Kick);
    CHECK (sculptFamilyForSlot (3) == SculptFamily::Hat);
    CHECK (sculptFamilyForSlot (12) == SculptFamily::Cowbell);
    CHECK (sculptFamilyForSlot (13) == SculptFamily::Cymbal);
    CHECK (sculptFamilyForSlot (15) == SculptFamily::Tom);
    for (int f = 0; f < 10; ++f)
    {
        const float hz = sculptMetalHz (static_cast<SculptFamily> (f));
        CHECK (hz >= 35.0f && hz <= 260.0f);
    }
}

TEST (voice_chain_neutral_is_bit_exact)
{
    for (double sr : kRates)
    {
        VoiceChain c;
        c.prepare (sr, SculptFamily::Snare, 0.7f);
        SculptSettings s; // neutral, with the secondary controls far from their defaults
        s.colorMode = SculptColorMode::Bits;
        s.cutoffHz = 120.0f;
        s.reso = 1.0f;
        s.envAmount = 0.0f;
        s.snapHz = 950.0f;
        s.focusHz = 5800.0f;
        s.colorAmount = 0.5e-4f;
        c.setSettings (s);
        CHECK (c.isBypassed());
        c.trigger (1.0f);
        auto x = makeNoiseHit (sr, 0.9f, 0.05, 7u, 180.0);
        x[100] = 1.0e-30f; // a subnormal passes untouched too
        const auto y = run (c, x);
        bool exact = true;
        for (std::size_t i = 0; i < x.size(); ++i)
            exact = exact && sameBits (x[i], y[i]);
        CHECK (exact);
    }
}

TEST (voice_chain_each_block_returns_to_bit_exact_bypass)
{
    const double sr = 48000.0;
    for (int block = 0; block < 4; ++block)
    {
        VoiceChain c;
        c.prepare (sr, SculptFamily::Kick, 0.78f);
        SculptSettings on;
        if (block == 0) { on.colorMode = SculptColorMode::Fold; on.colorAmount = 0.8f; }
        if (block == 1) { on.filterMode = SculptFilterMode::BP; on.envAmount = 0.5f; on.reso = 0.9f; }
        if (block == 2) on.snapAmount = 0.9f;
        if (block == 3) on.exciteAmount = 0.9f;
        c.setSettings (on);
        CHECK (! c.isBypassed());
        c.trigger (0.8f);
        const auto x = makeKick (sr);
        const std::size_t off = static_cast<std::size_t> (sr * 0.05);
        const std::size_t settled = off + static_cast<std::size_t> (sr * 0.04);
        bool exact = true;
        bool changed = false;
        for (std::size_t i = 0; i < x.size(); ++i)
        {
            if (i == off)
                c.setSettings (SculptSettings {});
            const float y = c.process (x[i]);
            if (i < off && ! sameBits (y, x[i]))
                changed = true;
            if (i >= settled)
                exact = exact && sameBits (y, x[i]);
        }
        CHECK (changed);
        CHECK (exact);
        CHECK (c.isBypassed());
    }
}

TEST (voice_chain_downstream_block_skips_without_trace)
{
    // COLOR stays on; FILTER, SNAP or EXCITE goes on and off: after its fade the output equals COLOR alone, bit for bit.
    const double sr = 48000.0;
    SculptSettings colorOnly;
    colorOnly.colorMode = SculptColorMode::Fold;
    colorOnly.colorAmount = 0.5f;
    const auto x = makeKick (sr);
    VoiceChain ref;
    ref.prepare (sr, SculptFamily::Kick, 0.78f);
    ref.setSettings (colorOnly, true);
    ref.trigger (1.0f);
    const auto yRef = run (ref, x);

    for (int block = 1; block < 4; ++block)
    {
        SculptSettings both = colorOnly;
        if (block == 1) { both.filterMode = SculptFilterMode::LP; both.envAmount = 0.7f; }
        if (block == 2) both.snapAmount = 0.7f;
        if (block == 3) both.exciteAmount = 0.7f;
        VoiceChain c;
        c.prepare (sr, SculptFamily::Kick, 0.78f);
        c.setSettings (both, true);
        c.trigger (1.0f);
        const std::size_t off = static_cast<std::size_t> (sr * 0.03);
        const std::size_t settled = off + static_cast<std::size_t> (sr * 0.04);
        bool exact = true;
        for (std::size_t i = 0; i < x.size(); ++i)
        {
            if (i == off)
                c.setSettings (colorOnly);
            const float y = c.process (x[i]);
            if (i >= settled)
                exact = exact && sameBits (y, yRef[i]);
        }
        CHECK (exact);
        CHECK (c.colorActive() && ! c.filterActive() && ! c.snapActive() && ! c.exciteActive());
    }
}

TEST (voice_chain_stable_with_full_reso_and_modulated_cutoff)
{
    for (double sr : kRates)
        for (int fm = 1; fm <= 2; ++fm)
            for (int mode = 0; mode < kSculptColorModes; ++mode)
            {
                VoiceChain c;
                c.prepare (sr, SculptFamily::Tom, 0.68f);
                SculptSettings s = allOn (static_cast<SculptColorMode> (mode));
                s.filterMode = static_cast<SculptFilterMode> (fm);
                s.reso = 1.0f;
                s.envAmount = (mode % 2 == 0) ? 1.0f : -1.0f;
                c.setSettings (s, true);

                std::uint32_t st = 99u + static_cast<std::uint32_t> (mode);
                const auto hit = makeNoiseHit (sr, 1.0f, 0.03, 3u, 140.0);
                const std::size_t active = static_cast<std::size_t> (sr * 1.0);
                const std::size_t tail = static_cast<std::size_t> (sr * 1.5);
                bool finite = true;
                float peak = 0.0f, late = 0.0f;
                for (std::size_t i = 0; i < active + tail; ++i)
                {
                    if (i % 64 == 0 && i < active)
                    {
                        st = st * 1664525u + 1013904223u;
                        s.cutoffHz = 80.0f * std::pow (200.0f, static_cast<float> (st >> 8) / 16777216.0f);
                        c.setSettings (s);
                    }
                    const std::size_t h = i % static_cast<std::size_t> (sr * 0.125);
                    if (i < active && h == 0)
                        c.trigger (static_cast<float> ((i / 7) % 128) / 127.0f);
                    const float x = (i < active && h < hit.size()) ? hit[h] : 0.0f;
                    const float y = c.process (x);
                    finite = finite && std::isfinite (y);
                    peak = std::max (peak, std::fabs (y));
                    if (i >= active + static_cast<std::size_t> (sr * 1.0))
                        late = std::max (late, std::fabs (y));
                }
                CHECK (finite);
                CHECK (peak < 6.0f);  // resonance rings but stays bounded
                CHECK (late < 1.0e-4f); // and dies: no endless self-oscillation
            }
}

TEST (voice_chain_no_nan_or_inf_out)
{
    VoiceChain c;
    c.prepare (48000.0, SculptFamily::Snare, 0.7f);
    c.setSettings (allOn (SculptColorMode::Fold), true);
    c.trigger (1.0f);
    const auto x = makeNoiseHit (48000.0, 0.8f, 0.1, 5u, 200.0);
    bool finite = true;
    float after = 0.0f;
    for (std::size_t i = 0; i < x.size(); ++i)
    {
        float in = x[i];
        if (i == 500)
            in = std::numeric_limits<float>::quiet_NaN();
        if (i == 501)
            in = std::numeric_limits<float>::infinity();
        if (i == 502)
            in = -std::numeric_limits<float>::infinity();
        const float y = c.process (in);
        finite = finite && std::isfinite (y);
        if (i > 2000 && i < 6000)
            after = std::max (after, std::fabs (y));
    }
    CHECK (finite);
    CHECK (after > 1.0e-3f); // keeps sounding after the bad samples
}

TEST (voice_chain_controls_and_modes_move_without_steps)
{
    // A steady 220 Hz tone; each control (or mode) jumps at once. The largest sample step around the change must stay
    // within the steps of the steady states before and after it (the 5 ms smoothing and fades).
    const double sr = 48000.0;
    struct Move
    {
        const char* name;
        SculptSettings from, to;
    };
    std::vector<Move> moves;
    auto base = [] { SculptSettings s = allOn (SculptColorMode::Sub); return s; };
    for (int m = 0; m < kSculptColorModes; ++m)
    {
        SculptSettings a = base(), b = base();
        a.colorAmount = 0.0f;
        b.colorMode = a.colorMode = static_cast<SculptColorMode> (m);
        b.colorAmount = 1.0f;
        moves.push_back ({ "color amount", a, b });
        SculptSettings c = base();
        c.colorMode = static_cast<SculptColorMode> ((m + 1) % kSculptColorModes);
        SculptSettings d = base();
        d.colorMode = static_cast<SculptColorMode> (m);
        moves.push_back ({ "color mode", d, c });
    }
    {
        SculptSettings a = base(), b = base();
        a.filterMode = SculptFilterMode::Off;
        moves.push_back ({ "filter off->lp", a, b });
        b.filterMode = SculptFilterMode::BP;
        moves.push_back ({ "filter lp->bp", base(), b });
        a = base(); b = base(); a.cutoffHz = 80.0f; b.cutoffHz = 16000.0f;
        moves.push_back ({ "cutoff", a, b });
        a = base(); b = base(); a.envAmount = -1.0f; b.envAmount = 1.0f;
        moves.push_back ({ "env", a, b });
        a = base(); b = base(); a.reso = 0.0f; b.reso = 1.0f;
        moves.push_back ({ "reso", a, b });
        a = base(); b = base(); a.snapAmount = 0.0f; b.snapAmount = 1.0f;
        moves.push_back ({ "snap", a, b });
        a = base(); b = base(); a.snapHz = 150.0f; b.snapHz = 1000.0f;
        moves.push_back ({ "snap freq", a, b });
        a = base(); b = base(); a.exciteAmount = 0.0f; b.exciteAmount = 1.0f;
        moves.push_back ({ "excite", a, b });
        a = base(); b = base(); a.focusHz = 500.0f; b.focusHz = 6000.0f;
        moves.push_back ({ "focus", a, b });
    }

    for (const auto& mv : moves)
    {
        for (int dir = 0; dir < 2; ++dir)
        {
            const SculptSettings& s0 = dir == 0 ? mv.from : mv.to;
            const SculptSettings& s1 = dir == 0 ? mv.to : mv.from;
            VoiceChain c;
            c.prepare (sr, SculptFamily::Snare, 0.7f);
            c.setSettings (s0, true);
            c.trigger (1.0f);
            const std::size_t n = static_cast<std::size_t> (sr * 0.4);
            const std::size_t at = static_cast<std::size_t> (sr * 0.2);
            std::vector<float> y (n);
            for (std::size_t i = 0; i < n; ++i)
            {
                if (i == at)
                    c.setSettings (s1);
                y[i] = c.process (0.3f * static_cast<float> (std::sin (kTwoPiD * 220.0 * static_cast<double> (i) / sr)));
            }
            const auto ms = [&] (double v) { return static_cast<std::size_t> (sr * v * 0.001); };
            const float before = maxStep (y, at - ms (60), at - ms (2));
            const float after = maxStep (y, at + ms (180), at + ms (190));
            const float during = maxStep (y, at, at + ms (180));
            const bool ok = during <= 2.0f * std::max (before, after) + 2.0e-3f; // Snap Freq glides a delay of ~10 ms
            if (! ok)
                std::printf ("    step '%s' dir %d: during %.4f before %.4f after %.4f\n", mv.name, dir, during, before, after);
            CHECK (ok);
        }
    }
}

TEST (voice_chain_velocity_law_of_the_envelope)
{
    for (double sr : kRates)
        for (float depth : { 1.0f, -1.0f, 0.5f })
            for (float vel : { 0.0f, 0.5f, 1.0f })
            {
                VoiceChain c;
                c.prepare (sr, SculptFamily::Kick, 1.0f);
                SculptSettings s;
                s.filterMode = SculptFilterMode::LP;
                s.cutoffHz = 400.0f;
                s.envAmount = depth;
                c.setSettings (s, true);
                c.trigger (vel);
                float peakCut = 0.0f;
                for (int i = 0; i < static_cast<int> (sr * 0.01); ++i)
                {
                    c.process (0.5f * static_cast<float> (std::sin (kTwoPiD * 300.0 * i / sr)));
                    if (c.envelope() >= 1.0f && peakCut == 0.0f)
                        peakCut = c.currentCutoffHz();
                }
                const float expected = 400.0f * std::pow (2.0f, 4.0f * depth * (0.4f + 0.6f * vel));
                CHECK (std::fabs (peakCut / expected - 1.0f) < 0.01f);
            }

    // The decay follows the dynamics of the voice: once the input stops the envelope falls.
    VoiceChain c;
    c.prepare (48000.0, SculptFamily::Kick, 1.0f);
    SculptSettings s;
    s.filterMode = SculptFilterMode::BP;
    s.envAmount = 1.0f;
    c.setSettings (s, true);
    c.trigger (1.0f);
    const auto hit = makeKick (48000.0);
    for (std::size_t i = 0; i < 4800; ++i)
        c.process (hit[i]);
    const float mid = c.envelope();
    for (int i = 0; i < 9600; ++i)
        c.process (0.0f);
    CHECK (mid > 0.2f);
    CHECK (c.envelope() < 0.05f);
}

TEST (voice_chain_bp_holds_unity_gain_across_reso_and_sample_rates)
{
    // BP is normalised to 0 dB at its center frequency across Reso 0..100 % and 44.1/48/96 kHz.
    for (double sr : kRates)
        for (float fc : { 157.0f, 1800.0f })
            for (float reso : { 0.0f, 0.3f, 0.55f, 0.8f, 1.0f })
            {
                VoiceChain c;
                c.prepare (sr, SculptFamily::Tom, 1.0f);
                SculptSettings s;
                s.filterMode = SculptFilterMode::BP;
                s.cutoffHz = fc;
                s.envAmount = 0.0f;
                s.reso = reso;
                c.setSettings (s, true);
                c.trigger (1.0f);

                const int total = static_cast<int> (sr * 0.4);
                const int start = static_cast<int> (sr * 0.2);
                double sumY = 0.0, sumU = 0.0;
                for (int i = 0; i < total; ++i)
                {
                    const float u = 0.5f * static_cast<float> (std::sin (kTwoPiD * static_cast<double> (fc) * i / sr));
                    const float y = c.process (u);
                    if (i >= start)
                    {
                        sumY += static_cast<double> (y) * y;
                        sumU += static_cast<double> (u) * u;
                    }
                }
                const double gainDb = 10.0 * std::log10 (std::max (sumY, 1.0e-20) / sumU);
                if (std::fabs (gainDb) > 0.5)
                    std::printf ("    BP %.0f Hz @ %.0f Hz reso %.2f: %+.2f dB\n", fc, sr, reso, gainDb);
                CHECK (std::fabs (gainDb) <= 0.5);
            }
}

TEST (voice_chain_fold_and_excite_hold_r50)
{
    // Gain match of Fold and Excite: r50 within +-1.5 dB of the dry hit at any amount, on hits of different levels.
    const double sr = 48000.0;
    struct Hit
    {
        std::vector<float> x;
        SculptFamily family;
        float trim;
    };
    const std::vector<Hit> hits {
        { makeKick (sr, 0.6f), SculptFamily::Kick, 0.78f },
        { makeNoiseHit (sr, 0.4f, 0.06, 11u, 190.0), SculptFamily::Snare, 0.70f },
        { makeNoiseHit (sr, 0.06f, 0.012, 23u), SculptFamily::Hat, 0.50f },
    };
    for (const auto& h : hits)
    {
        const double dry = audit::monoR50Db (h.x, sr);
        for (float amt : { 0.25f, 0.5f, 0.75f, 1.0f })
            for (int which = 0; which < 2; ++which)
            {
                SculptSettings s;
                if (which == 0) { s.colorMode = SculptColorMode::Fold; s.colorAmount = amt; }
                else            { s.exciteAmount = amt; }
                VoiceChain c;
                c.prepare (sr, h.family, h.trim);
                c.setSettings (s, true);
                c.trigger (1.0f);
                const double d = audit::monoR50Db (run (c, h.x), sr) - dry;
                if (std::fabs (d) > 1.5)
                    std::printf ("    %s %.2f on family %d: dR50 %+.2f dB\n", which == 0 ? "fold" : "excite", amt,
                                 static_cast<int> (h.family), d);
                CHECK (std::fabs (d) <= 1.5);
            }
    }
}

TEST (hitstat_reads_synthetic_hits)
{
    const double sr = 48000.0;
    // a 1 kHz tone with a 100 ms decay: steady pitch, one peak, no sample-and-hold
    std::vector<float> tone (static_cast<std::size_t> (sr * 0.5));
    for (std::size_t i = 0; i < tone.size(); ++i)
        tone[i] = 0.5f * static_cast<float> (std::exp (-static_cast<double> (i) / sr / 0.1) * std::sin (kTwoPiD * 1000.0 * i / sr));
    const auto st = audit::computeHitStats (tone, sr);
    CHECK (st.valid);
    CHECK (std::fabs (st.f10 - 1000.0) < 10.0);
    CHECK (std::fabs (st.f200 - 1000.0) < 10.0);
    CHECK (std::fabs (st.sweepOct) < 0.05);
    CHECK (st.npk == 1);
    CHECK (st.hold < 0.01);
    CHECK (std::fabs (st.peakDb - 20.0 * std::log10 (0.5)) < 0.1);
    CHECK (st.hf < -40.0);

    // the same tone through COLOR Bits at 100 %: an 8 kHz clock repeats each sample about 6 times
    VoiceChain c;
    c.prepare (sr, SculptFamily::Snare, 1.0f);
    SculptSettings s;
    s.colorMode = SculptColorMode::Bits;
    s.colorAmount = 1.0f;
    c.setSettings (s, true);
    c.trigger (1.0f);
    const auto bits = audit::computeHitStats (run (c, tone), sr);
    CHECK (bits.hold > 0.7);
    CHECK (bits.lvl < st.lvl);

    CHECK (! audit::computeHitStats (std::vector<float> (500, 0.1f), sr).valid);
}

// The Bits quantiser floor follows the envelope of the hit, so a short hit (closed hat) keeps its tail
// instead of dropping under the last step and being cut dead (kit audit cliff).
TEST (voice_chain_bits_keeps_the_tail_of_short_hits)
{
    const double sr = 48000.0;
    std::vector<float> hit (static_cast<std::size_t> (sr * 0.4));
    std::uint32_t seed = 12345u;
    for (std::size_t i = 0; i < hit.size(); ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        const float noise = static_cast<float> (seed >> 8) / 8388608.0f - 1.0f;
        hit[i] = 0.5f * noise * static_cast<float> (std::exp (-static_cast<double> (i) / sr / 0.012));
    }
    for (const float amount : { 0.4f, 0.55f, 0.7f, 0.85f, 1.0f })
    {
        VoiceChain c;
        c.prepare (sr, SculptFamily::Hat, 1.0f);
        SculptSettings s;
        s.colorMode = SculptColorMode::Bits;
        s.colorAmount = amount;
        c.setSettings (s, true);
        c.trigger (1.0f);
        const auto y = run (c, hit);
        const auto m = audit::analyzeHit (y, y, sr);
        CHECK (m.cliffDb < 12.0);
        CHECK (m.nanInf == 0);
    }
}

namespace
{
/** One hit of `note` through a whole DrumEngine (master bus included) with the given parameters, left channel. */
std::vector<float> renderEngineHit (const ParamBank& params, int note, float velocity = 1.0f, int frames = 48000)
{
    auto engine = std::make_unique<DrumEngine>();
    engine->prepare (48000.0);
    engine->noteOn (note, velocity, 1, params);
    std::vector<float> l (static_cast<std::size_t> (frames), 0.0f), r (l.size(), 0.0f);
    constexpr int kBlock = 256;
    for (int pos = 0; pos < frames; pos += kBlock)
        engine->processBlock (l.data() + pos, r.data() + pos, std::min (kBlock, frames - pos), params);
    return l;
}

bool sameSignal (const std::vector<float>& a, const std::vector<float>& b)
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (! sameBits (a[i], b[i]))
            return false;
    return true;
}

} // namespace

TEST (sculpt_wiring_neutral_is_bit_exact_and_each_slot_has_its_own_chain)
{
    // The 10 sculpt_* knobs of a slot reach its VoiceChain; the neutral values leave the engine output untouched.
    ParamBank base;
    const auto kickA = renderEngineHit (base, 36);
    const auto snareA = renderEngineHit (base, 38);
    CHECK (! sameSignal (kickA, std::vector<float> (kickA.size(), 0.0f)));

    // Writing the neutral values explicitly changes nothing, bit for bit.
    {
        ParamBank bank;
        for (auto p : kVoiceSculptParams)
            bank.setVoice (0, p, kVoiceParamDescs[static_cast<std::size_t> (p)].defaultVal);
        CHECK (sameSignal (renderEngineHit (bank, 36), kickA));
    }

    // A layer set before the first sample and put back to neutral also leaves nothing behind.
    {
        ParamBank bank;
        bank.setVoice (0, VoiceParam::SculptSnap, 70.0f);
        bank.setVoice (0, VoiceParam::SculptSnap, 0.0f);
        CHECK (sameSignal (renderEngineHit (bank, 36), kickA));
    }

    // Slot 0 sculpted: its hit changes and stays finite; slot 1 (Snare A) is bit identical to the neutral hit.
    ParamBank bank;
    bank.setVoice (0, VoiceParam::SculptColorMode, 1.0f);   // Fold
    bank.setVoice (0, VoiceParam::SculptColorAmount, 60.0f);
    bank.setVoice (0, VoiceParam::SculptSnap, 60.0f);
    bank.setVoice (0, VoiceParam::SculptExcite, 40.0f);
    bank.setVoice (0, VoiceParam::SculptFilterMode, 1.0f);  // LP
    bank.setVoice (0, VoiceParam::SculptCutoff, 900.0f);
    bank.setVoice (0, VoiceParam::SculptEnv, 50.0f);
    const auto kickS = renderEngineHit (bank, 36);
    CHECK (! sameSignal (kickS, kickA));
    for (const float v : kickS)
        CHECK (std::isfinite (v));
    CHECK (sameSignal (renderEngineHit (bank, 38), snareA));
}

TEST (sculpt_wiring_note_on_restarts_the_filter_envelope)
{
    // With LP at 200 Hz the hit is dark; Env +100 % opens it from the note on, so the first 30 ms carry far more
    // highs. If `trigger` were not wired the envelope would never start and the two renders would match.
    const auto highs = [] (const std::vector<float>& x)
    {
        double e = 0.0;
        for (std::size_t i = 1; i < 1440; ++i)
        {
            const double d = static_cast<double> (x[i]) - static_cast<double> (x[i - 1]);
            e += d * d;
        }
        return e;
    };
    ParamBank closed, opened;
    for (ParamBank* b : { &closed, &opened })
    {
        b->setVoice (1, VoiceParam::SculptFilterMode, 1.0f);
        b->setVoice (1, VoiceParam::SculptCutoff, 200.0f);
    }
    opened.setVoice (1, VoiceParam::SculptEnv, 100.0f);
    const double eClosed = highs (renderEngineHit (closed, 38));
    const double eOpened = highs (renderEngineHit (opened, 38));
    CHECK (eClosed > 0.0);
    CHECK (eOpened > 3.0 * eClosed);
}
