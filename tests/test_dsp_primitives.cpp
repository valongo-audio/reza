#include "check.h"
#include "dsp/DspPrimitives.h"

#include <cmath>
#include <limits>

using namespace reza::dsp;

TEST (dsp_sanitize_and_helpers)
{
    CHECK (sanitize (std::numeric_limits<float>::quiet_NaN()) == 0.0f);
    CHECK (sanitize (std::numeric_limits<float>::infinity()) == 0.0f);
    CHECK (sanitize (-std::numeric_limits<float>::infinity()) == 0.0f);
    CHECK (sanitize (1e-30f) == 0.0f);
    CHECK (std::fabs (sanitize (0.5f) - 0.5f) < 1e-6f);

    CHECK (dbToGain (-60.0f) == 0.0f);
    CHECK (std::fabs (dbToGain (0.0f) - 1.0f) < 1e-5f);
    CHECK (std::fabs (semitonesToRatio (12.0f) - 2.0f) < 1e-5f);
    CHECK (std::fabs (semitonesToRatio (-12.0f) - 0.5f) < 1e-5f);
}

TEST (dsp_svf_and_osc_stability_across_sample_rates)
{
    const double rates[] = { 44100.0, 48000.0, 88200.0, 96000.0 };
    for (double sr : rates)
    {
        PolyBlepOsc osc;
        osc.prepare (sr);

        SvfFilter svf;
        svf.prepare (sr);
        svf.setParams (1200.0f, 1.5f);

        DcBlocker dc;
        dc.prepare (sr);

        TiltFilter tilt;
        tilt.prepare (sr);

        float maxAbs = 0.0f;
        for (int i = 0; i < 4096; ++i)
        {
            const float s = osc.nextSquare (220.0f) * 0.4f
                          + softClipAsym (osc.nextSine (110.0f), 0.55f) * 0.2f
                          + osc.nextTriangle (165.0f) * 0.15f;
            const auto out = svf.process (s);
            const float y = dc.process (tilt.process (out.lp, 0.4f));
            CHECK (std::isfinite (y));
            maxAbs = std::max (maxAbs, std::fabs (y));
        }
        CHECK (maxAbs > 0.05f && maxAbs < 4.0f);
    }
}

TEST (dsp_expenv_converges_to_zero)
{
    ExpEnv env;
    env.prepare (48000.0);
    env.trigger (0.4f, 60.0f);
    CHECK (env.isActive());

    float peak = 0.0f;
    for (int i = 0; i < 48000; ++i)
    {
        const float v = env.next();
        CHECK (std::isfinite (v));
        peak = std::max (peak, v);
    }

    CHECK (peak > 0.95f);
    CHECK (! env.isActive());
    CHECK (env.next() == 0.0f);
}

TEST (dsp_dc_blocker_removes_constant_offset)
{
    DcBlocker dc;
    dc.prepare (48000.0);
    float last = 1.0f;
    for (int i = 0; i < 24000; ++i)
        last = dc.process (0.5f);
    CHECK (std::fabs (last) < 0.01f);
}

TEST (dsp_tilt_bypass_is_exact)
{
    TiltFilter tilt;
    tilt.prepare (48000.0);
    PolyBlepOsc osc;
    osc.prepare (48000.0);
    for (int i = 0; i < 1024; ++i)
    {
        const float x = osc.nextSine (440.0f);
        const float y = tilt.process (x, 0.0f);
        CHECK (std::fabs (y - x) < 1e-5f);
    }
}

TEST (dsp_hold_decay_env_protects_attack_and_hold_with_two_slopes)
{
    const double sr = 48000.0;

    // 1. Attack and hold plateau remain sample-for-sample identical regardless of decayScale / live setDecayScale.
    HoldDecayEnv eShort, eLong;
    eShort.prepare (sr);
    eLong.prepare (sr);
    eShort.trigger (4.0f, 50.0f, 60.0f, 180.0f, 0.25f, 0.5f, 1.0f);
    eLong.trigger  (4.0f, 50.0f, 60.0f, 180.0f, 0.25f, 2.5f, 1.0f);

    const int attackSamples = static_cast<int> (sr * 0.004);
    const int holdSamples   = static_cast<int> (sr * 0.050);
    for (int i = 0; i < attackSamples + holdSamples; ++i)
    {
        const float a = eShort.next();
        const float b = eLong.next();
        CHECK (std::isfinite (a) && std::isfinite (b));
        CHECK (std::fabs (a - b) < 1.0e-6f);
        if (i >= attackSamples && i < attackSamples + holdSamples - 1)
            CHECK (std::fabs (a - 1.0f) < 1.0e-5f);
    }

    // 2. Post-hold decay stretches cleanly with decayScale and shows two distinct slopes around kneeRatio.
    float sumShort = 0.0f, sumLong = 0.0f;
    for (int i = 0; i < static_cast<int> (sr * 0.30); ++i)
    {
        sumShort += eShort.next();
        sumLong  += eLong.next();
    }
    CHECK (sumLong > sumShort * 1.8f);

    // 3. Two-slope verification: fast slope above knee (0.25) -> slower slope below knee.
    HoldDecayEnv twoSlope;
    twoSlope.prepare (sr);
    twoSlope.trigger (0.0f, 0.0f, 40.0f, 240.0f, 0.25f, 1.0f, 1.0f);
    float prev = twoSlope.next();
    double earlyDropSum = 0.0, lateDropSum = 0.0;
    int earlyCount = 0, lateCount = 0;
    for (int i = 1; i < static_cast<int> (sr * 0.50) && twoSlope.isActive(); ++i)
    {
        const float cur = twoSlope.next();
        if (cur > 0.35f && prev > 0.35f)
        {
            earlyDropSum += std::log (static_cast<double> (prev) / static_cast<double> (cur));
            ++earlyCount;
        }
        else if (cur > 0.02f && prev < 0.20f)
        {
            lateDropSum += std::log (static_cast<double> (prev) / static_cast<double> (cur));
            ++lateCount;
        }
        prev = cur;
    }
    CHECK (earlyCount > 50 && lateCount > 200);
    const double earlyRate = earlyDropSum / static_cast<double> (earlyCount);
    const double lateRate  = lateDropSum  / static_cast<double> (lateCount);
    CHECK (earlyRate > lateRate * 4.5); // 240 ms vs 40 ms = ~6x ratio

    // 4. Live setDecayScale during Attack/Hold does not step or disturb attack/hold; converges to zero cleanly.
    HoldDecayEnv live;
    live.prepare (sr);
    live.trigger (5.0f, 40.0f, 50.0f, 140.0f, 0.2f, 1.0f, 1.0f);
    float last = 0.0f;
    float maxJump = 0.0f;
    for (int i = 0; i < static_cast<int> (sr * 1.2); ++i)
    {
        if (i == 100) live.setDecayScale (2.2f);  // mid-attack
        if (i == 800) live.setDecayScale (0.45f); // mid-hold
        if (i == 3000) live.setDecayScale (1.6f); // mid-decay
        const float v = live.next();
        CHECK (std::isfinite (v));
        maxJump = std::max (maxJump, std::fabs (v - last));
        last = v;
    }
    CHECK (maxJump < 0.02f);
    CHECK (! live.isActive());
    CHECK (live.next() == 0.0f);

    // 5. Continuous recharge preserves continuity from active state without dropping to zero.
    HoldDecayEnv rc;
    rc.prepare (sr);
    rc.recharge (0.5f, 20.0f, 80.0f, 160.0f, 0.2f, 1.0f, 0.7f, 0.12f, 1.2f);
    for (int i = 0; i < 1200; ++i)
        (void) rc.next();
    const float before = rc.current();
    CHECK (before > 0.2f);
    rc.recharge (1.0f, 20.0f, 80.0f, 160.0f, 0.2f, 1.0f, 0.9f, 0.12f, 1.2f);
    const float after = rc.next();
    CHECK (after >= before - 1.0e-5f);
}

TEST (dsp_polyblep_duty_cycle_bit_exact_default_and_even_harmonics)
{
    const double sr = 48000.0;
    const float freq = 400.0f;
    const int n = 4800; // exact 40 cycles

    // 1. Default argument matches explicit duty = 0.5f bit-for-bit.
    PolyBlepOsc oscDef, oscHalf;
    oscDef.prepare (sr);
    oscHalf.prepare (sr);
    for (int i = 0; i < n; ++i)
    {
        const float a = oscDef.nextSquare (freq);
        const float b = oscHalf.nextSquare (freq, 0.5f);
        CHECK (a == b);
    }

    // 2. Asymmetric duty (0.38 and 0.46) introduces strong 2nd harmonic while staying near zero DC mean.
    auto measureHarmonic = [&] (float duty, int harmonic)
    {
        PolyBlepOsc osc;
        osc.prepare (sr);
        double cosSum = 0.0, sinSum = 0.0, dcSum = 0.0;
        const double w = 2.0 * 3.14159265358979323846 * static_cast<double> (freq * harmonic) / sr;
        for (int i = 0; i < n; ++i)
        {
            const double s = static_cast<double> (osc.nextSquare (freq, duty));
            dcSum  += s;
            cosSum += s * std::cos (w * static_cast<double> (i));
            sinSum += s * std::sin (w * static_cast<double> (i));
        }
        const double dc = std::fabs (dcSum / static_cast<double> (n));
        CHECK (dc < 0.01);
        return 2.0 * std::sqrt (cosSum * cosSum + sinSum * sinSum) / static_cast<double> (n);
    };

    const double h2_50 = measureHarmonic (0.50f, 2);
    const double h2_46 = measureHarmonic (0.46f, 2);
    const double h2_38 = measureHarmonic (0.38f, 2);
    CHECK (h2_50 < 0.005);
    CHECK (h2_46 > 0.12);
    CHECK (h2_38 > 0.35);
    CHECK (h2_38 > h2_46);
}

TEST (dsp_granular_exciter_deterministic_finite_and_rate_invariant)
{
    // 1. Determinism: identical seeds yield bit-for-bit identical grain streams, and reset() replays exactly.
    GranularExciter a, b;
    a.prepare (48000.0, 0x13572468u);
    b.prepare (48000.0, 0x13572468u);

    GranularExciter::Params p;
    p.densityHz = 2600.0f;
    p.centerHz = 5600.0f;
    p.q = 3.2f;
    p.freqScatterOct = 0.35f;
    p.ampVariance = 0.45f;

    std::array<float, 256> firstRun {};
    for (std::size_t i = 0; i < firstRun.size(); ++i)
    {
        const float sa = a.next (p);
        const float sb = b.next (p);
        CHECK (std::isfinite (sa));
        CHECK (sa == sb);
        firstRun[i] = sa;
    }

    a.reset();
    for (std::size_t i = 0; i < firstRun.size(); ++i)
        CHECK (a.next (p) == firstRun[i]);

    // 2. Sample-rate invariance across 44.1 / 48 / 96 kHz and live parameter sweeps.
    double minRmsDb = 1.0e9, maxRmsDb = -1.0e9;
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        GranularExciter g;
        g.prepare (sr, 0x9e3779b9u);

        const int frames = static_cast<int> (sr * 0.50);
        double sq = 0.0;
        float peak = 0.0f;
        for (int i = 0; i < frames; ++i)
        {
            const float y = g.next (p);
            CHECK (std::isfinite (y));
            sq += static_cast<double> (y) * static_cast<double> (y);
            peak = std::max (peak, std::fabs (y));
        }
        const double rms = std::sqrt (sq / static_cast<double> (frames));
        CHECK (rms > 0.10 && rms < 1.50);
        CHECK (peak < 8.0f);
        const double rmsDb = 20.0 * std::log10 (rms);
        minRmsDb = std::min (minRmsDb, rmsDb);
        maxRmsDb = std::max (maxRmsDb, rmsDb);

        // Live sweep across density, centerHz, Q, scatter, and variance stays finite and bounded.
        for (int i = 0; i < 2048; ++i)
        {
            const float t = static_cast<float> (i) / 2047.0f;
            GranularExciter::Params sp;
            sp.densityHz = 400.0f + 7600.0f * t;
            sp.centerHz = 1800.0f + 9000.0f * t;
            sp.q = 1.2f + 7.0f * (1.0f - t);
            sp.freqScatterOct = 0.65f * t;
            sp.ampVariance = t;
            const float y = g.next (sp);
            CHECK (std::isfinite (y));
            CHECK (std::fabs (y) < 12.0f);
        }
    }
    CHECK ((maxRmsDb - minRmsDb) < 1.0);
}
