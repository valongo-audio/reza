#include "check.h"
#include "dsp/DrumEngine.h"
#include "dsp/MasterBus.h"

#include <cmath>
#include <memory>
#include <vector>

using namespace reza;
using namespace reza::dsp;

namespace
{
MasterControl makeCleanCtrl() noexcept
{
    MasterControl c;
    c.glue01 = 0.0f;
    c.drive01 = 0.0f;
    c.driveMode = MasterDriveMode::Soft;
    c.transients = 0.0f;
    c.boom01 = 0.0f;
    c.tilt = 0.0f;
    c.mix01 = 1.0f;
    c.softClip = false;
    c.outputDb = 0.0f;
    return c;
}

// Synthetic kick at the level a kit really puts on the bus: 155 -> 55 Hz sweep, a body that falls with
// bodyTau until bodyEnd (seconds) and then a tail with tailTau.
std::vector<float> makeKickHit (double sr, float amp, int numSamples, double bodyEnd, double bodyTau, double tailTau)
{
    std::vector<float> hit (static_cast<std::size_t> (numSamples), 0.0f);
    double phase = 0.0;
    for (int i = 0; i < numSamples; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        phase += 2.0 * 3.14159265358979323846 * (55.0 + 100.0 * std::exp (-t / 0.012)) / sr;
        const double env = std::exp (-std::min (t, bodyEnd) / bodyTau - std::max (0.0, t - bodyEnd) / tailTau);
        hit[static_cast<std::size_t> (i)] = amp * static_cast<float> (env * std::sin (phase));
    }
    return hit;
}
} // namespace

TEST (master_bus_clean_bypass_and_soft_clip_ceiling)
{
    MasterBus bus;
    bus.prepare (48000.0);

    const MasterControl bypassCtrl = makeCleanCtrl();

    // Warm up smoothers
    for (int i = 0; i < 2048; ++i)
    {
        float l = 0.0f, r = 0.0f;
        bus.processSample (l, r, bypassCtrl);
    }

    PolyBlepOsc osc;
    osc.prepare (48000.0);
    float maxErr = 0.0f;
    for (int i = 0; i < 2048; ++i)
    {
        const float s = 0.4f * osc.nextSine (1000.0f);
        float l = s, r = s;
        bus.processSample (l, r, bypassCtrl);
        CHECK (std::isfinite (l) && std::isfinite (r));
        if (i > 512) // after DC blocker settles
            maxErr = std::max (maxErr, std::fabs (l - s));
    }
    CHECK (maxErr < 0.02f);
    CHECK (bus.getGainReductionDb() < 0.05f);

    // Soft clip ceiling test with hot +12 dB input
    MasterControl clipCtrl = makeCleanCtrl();
    clipCtrl.softClip = true;

    float maxOut = 0.0f;
    for (int i = 0; i < 2048; ++i)
    {
        float l = 4.0f * osc.nextSine (440.0f);
        float r = l;
        bus.processSample (l, r, clipCtrl);
        CHECK (std::isfinite (l) && std::isfinite (r));
        maxOut = std::max (maxOut, std::max (std::fabs (l), std::fabs (r)));
    }
    CHECK (maxOut <= 0.945f);
}

TEST (master_bus_output_gain_runs_before_the_soft_clip_ceiling)
{
    // Output sits before the clipper, so +6 dB of Output cannot push the bus past -0.5 dBFS.
    auto run = [] (bool clip, float outputDb, float amp, float& peak, float& ratio)
    {
        MasterBus bus;
        bus.prepare (48000.0);
        MasterControl ctrl = makeCleanCtrl();
        ctrl.softClip = clip;
        ctrl.outputDb = outputDb;
        PolyBlepOsc osc;
        osc.prepare (48000.0);
        peak = 0.0f;
        double inSq = 0.0, outSq = 0.0;
        for (int i = 0; i < 9600; ++i)
        {
            const float s = amp * osc.nextSine (440.0f);
            float l = s, r = s;
            bus.processSample (l, r, ctrl);
            if (i < 2400)
                continue; // DC blocker and smoothers settle
            peak = std::max (peak, std::max (std::fabs (l), std::fabs (r)));
            inSq += static_cast<double> (s) * s;
            outSq += static_cast<double> (l) * l;
        }
        ratio = static_cast<float> (std::sqrt (outSq / inSq));
    };

    float peak = 0.0f, ratio = 0.0f;
    run (true, 6.0f, 0.8f, peak, ratio);
    CHECK (peak <= 0.945f);

    // Below the knee the clipper stays transparent, so Output keeps its full gain (+6 dB = x2).
    run (true, 6.0f, 0.15f, peak, ratio);
    CHECK (std::fabs (ratio - 1.995f) < 0.03f);

    // With the clipper off, Output is a plain gain and may go past 0 dBFS.
    run (false, 6.0f, 0.8f, peak, ratio);
    CHECK (peak > 1.5f);
    CHECK (std::fabs (ratio - 1.995f) < 0.03f);
}

TEST (master_bus_glue_sweep_and_peak_hold_gr)
{
    const double sr = 48000.0;

    auto runBurst = [&] (float glue01, float& outPeakGr, float& outRms)
    {
        MasterBus bus;
        bus.prepare (sr);

        MasterControl ctrl = makeCleanCtrl();
        ctrl.glue01 = glue01;
        ctrl.softClip = true;

        PolyBlepOsc osc;
        osc.prepare (sr);

        for (int i = 0; i < 1024; ++i)
        {
            float l = 0.0f, r = 0.0f;
            bus.processSample (l, r, ctrl);
        }
        (void) bus.consumeGainReductionDb();

        // Realistic drum hit (-6 dBFS decaying over 120 ms) followed by 40 ms silence
        double sumSq = 0.0;
        const int hitSamples = 5760;
        const int silenceSamples = 1920;
        for (int i = 0; i < hitSamples + silenceSamples; ++i)
        {
            const float env = (i < hitSamples) ? std::exp (-3.5f * static_cast<float> (i) / static_cast<float> (hitSamples)) : 0.0f;
            const float s = 0.50f * env * osc.nextSine (90.0f);
            float l = s, r = s;
            bus.processSample (l, r, ctrl);
            CHECK (std::isfinite (l) && std::isfinite (r));
            sumSq += static_cast<double> (l) * l + static_cast<double> (r) * r;
        }

        outPeakGr = bus.consumeGainReductionDb();
        CHECK (bus.consumeGainReductionDb() == 0.0f);
        outRms = static_cast<float> (std::sqrt (sumSq / static_cast<double> (2 * (hitSamples + silenceSamples))));
    };

    float gr0 = 0.0f, gr50 = 0.0f, gr100 = 0.0f;
    float rms0 = 0.0f, rms50 = 0.0f, rms100 = 0.0f;
    runBurst (0.0f, gr0, rms0);
    runBurst (0.5f, gr50, rms50);
    runBurst (1.0f, gr100, rms100);

    CHECK (gr0 == 0.0f);
    CHECK (gr50 > 1.8f && gr50 < 12.0f);
    CHECK (gr100 > gr50 + 2.5f);
    // The makeup compensates the reduction instead of making the bus louder, so even this hot
    // (-6 dBFS) burst keeps its loudness within about +/-1.5 dB.
    CHECK (rms50 > rms0 * 0.84f && rms50 < rms0 * 1.19f);
    CHECK (rms100 > rms0 * 0.84f && rms100 < rms0 * 1.19f);
}

TEST (master_bus_drive_modes_soft_crunch_hard_and_sub_cleanliness)
{
    const double sr = 48000.0;
    auto measureThd = [&] (float drive01, MasterDriveMode mode, float freqHz, float& outRms) -> float
    {
        MasterBus bus;
        bus.prepare (sr);
        MasterControl ctrl = makeCleanCtrl();
        ctrl.drive01 = drive01;
        ctrl.driveMode = mode;

        PolyBlepOsc osc;
        osc.prepare (sr);
        for (int i = 0; i < 1024; ++i)
        {
            float l = 0.0f, r = 0.0f;
            bus.processSample (l, r, ctrl);
        }

        const int n = 4800; // exact integer cycles for 60 Hz, 100 Hz, 1000 Hz at 48 kHz
        double sumSq = 0.0;
        double c1 = 0.0, s1 = 0.0, c2 = 0.0, s2 = 0.0, c3 = 0.0, s3 = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const float s = 0.50f * osc.nextSine (freqHz);
            float l = s, r = s;
            bus.processSample (l, r, ctrl);
            CHECK (std::isfinite (l) && std::isfinite (r));
            sumSq += static_cast<double> (l) * l;

            const double ph1 = 2.0 * 3.14159265358979323846 * static_cast<double> (freqHz) * static_cast<double> (i) / sr;
            c1 += l * std::cos (ph1);
            s1 += l * std::sin (ph1);
            c2 += l * std::cos (2.0 * ph1);
            s2 += l * std::sin (2.0 * ph1);
            c3 += l * std::cos (3.0 * ph1);
            s3 += l * std::sin (3.0 * ph1);
        }
        outRms = static_cast<float> (std::sqrt (sumSq / static_cast<double> (n)));
        const double mag1 = std::hypot (c1, s1);
        const double mag2 = std::hypot (c2, s2);
        const double mag3 = std::hypot (c3, s3);
        return (mag1 > 1.0e-6) ? static_cast<float> (std::hypot (mag2, mag3) / mag1) : 0.0f;
    };

    float rmsDry = 0.0f, rmsSoft = 0.0f, rmsCrunch = 0.0f, rmsHard = 0.0f;
    const float thdDry1k    = measureThd (0.0f, MasterDriveMode::Soft,   1000.0f, rmsDry);
    const float thdSoft1k   = measureThd (1.0f, MasterDriveMode::Soft,   1000.0f, rmsSoft);
    const float thdCrunch1k = measureThd (1.0f, MasterDriveMode::Crunch, 1000.0f, rmsCrunch);
    const float thdHard1k   = measureThd (1.0f, MasterDriveMode::Hard,   1000.0f, rmsHard);

    CHECK (thdDry1k < 0.01f);
    CHECK (thdSoft1k > 0.07f);
    CHECK (thdCrunch1k > 0.12f);
    CHECK (thdHard1k > 0.15f);
    // This sine is hot (-6 dBFS, above the ~0.2 .. 0.45 kits put on the bus), so at 100% every mode
    // clips it down by up to ~9 dB; it must never get louder than +3 dB. Loudness at -12 dBFS is checked below.
    CHECK (rmsSoft   > rmsDry * 0.33f && rmsSoft   < rmsDry * 1.40f);
    CHECK (rmsCrunch > rmsDry * 0.33f && rmsCrunch < rmsDry * 1.40f);
    CHECK (rmsHard   > rmsDry * 0.33f && rmsHard   < rmsDry * 1.40f);

    // CRUNCH must keep 60 Hz sub-bass significantly cleaner than HARD
    float rmsSubC = 0.0f, rmsSubH = 0.0f;
    const float thdCrunchSub = measureThd (1.0f, MasterDriveMode::Crunch, 60.0f, rmsSubC);
    const float thdHardSub   = measureThd (1.0f, MasterDriveMode::Hard,   60.0f, rmsSubH);
    CHECK (thdCrunchSub < thdHardSub * 0.55f);
}

TEST (master_bus_drive_is_audible_at_realistic_bus_level)
{
    // Kits reach the bus with peaks of ~0.2 .. 0.45, so Drive must work at -12 dBFS, not only hot.
    const double sr = 48000.0;
    auto measure = [&] (float drive01, MasterDriveMode mode, float& outGain) -> float
    {
        MasterBus bus;
        bus.prepare (sr);
        MasterControl ctrl = makeCleanCtrl();
        ctrl.drive01 = drive01;
        ctrl.driveMode = mode;

        PolyBlepOsc osc;
        osc.prepare (sr);
        for (int i = 0; i < 1024; ++i)
        {
            float l = 0.0f, r = 0.0f;
            bus.processSample (l, r, ctrl);
        }

        double inSq = 0.0, outSq = 0.0;
        double re[5] = {}, im[5] = {};
        for (int i = 0; i < 9600; ++i)
        {
            const float s = 0.25f * osc.nextSine (1000.0f); // -12 dBFS peak
            float l = s, r = s;
            bus.processSample (l, r, ctrl);
            CHECK (std::isfinite (l) && std::isfinite (r));
            if (i < 4800)
                continue;
            inSq += static_cast<double> (s) * s;
            outSq += static_cast<double> (l) * l;
            for (int h = 1; h <= 5; ++h)
            {
                const double ph = 2.0 * 3.14159265358979323846 * 1000.0 * h * (i - 4800) / sr;
                re[h - 1] += l * std::cos (ph);
                im[h - 1] += l * std::sin (ph);
            }
        }
        outGain = static_cast<float> (std::sqrt (outSq / inSq));
        double harm = 0.0;
        for (int h = 1; h < 5; ++h)
            harm += re[h] * re[h] + im[h] * im[h];
        return static_cast<float> (std::sqrt (harm) / std::max (1.0e-9, std::hypot (re[0], im[0])));
    };

    const MasterDriveMode modes[] = { MasterDriveMode::Soft, MasterDriveMode::Crunch, MasterDriveMode::Hard };
    // Hard's 4th-order knee stays tighter at 30% (it is meant to bite from 70%), so its
    // 30% floor is only slightly above Crunch.
    const float minThd30[] = { 0.025f, 0.04f, 0.05f };
    const float minThd50[] = { 0.06f, 0.10f, 0.16f };
    const float minThd100[] = { 0.15f, 0.22f, 0.30f };
    float prev30 = 0.0f, prev50 = 0.0f, prev100 = 0.0f;
    for (int m = 0; m < 3; ++m)
    {
        float g30 = 0.0f, g50 = 0.0f, g100 = 0.0f;
        const float t30 = measure (0.30f, modes[m], g30);
        const float t50 = measure (0.50f, modes[m], g50);
        const float t100 = measure (1.00f, modes[m], g100);
        CHECK (t30 > minThd30[m]);
        CHECK (t50 > minThd50[m]);
        CHECK (t100 > minThd100[m]);
        CHECK (t30 > prev30 && t50 > prev50 && t100 > prev100); // Soft < Crunch < Hard
        prev30 = t30;
        prev50 = t50;
        prev100 = t100;
        // Loudness stays under control: -1 .. +2.5 dB at 30%, -1.5 .. +2.5 dB at 50%, -5 .. +1 dB at 100%.
        CHECK (g30 > 0.89f && g30 < 1.34f);
        CHECK (g50 > 0.84f && g50 < 1.34f);
        CHECK (g100 > 0.56f && g100 < 1.12f);
    }
}

TEST (master_bus_transients_shaper_and_boom_55hz)
{
    const double sr = 48000.0;

    // 1. Transients bipolar test on a realistic percussive burst (fast attack + 140 ms tail)
    auto runTransientBurst = [&] (float transVal, float& attackRms, float& tailRms)
    {
        MasterBus bus;
        bus.prepare (sr);
        MasterControl ctrl = makeCleanCtrl();
        ctrl.transients = transVal;

        PolyBlepOsc osc;
        osc.prepare (sr);
        double attSq = 0.0, tailSq = 0.0;
        const int n = 8000;
        for (int i = 0; i < n; ++i)
        {
            const float env = std::exp (-3.0f * static_cast<float> (i) / static_cast<float> (n));
            float l = 0.45f * env * osc.nextSine (220.0f);
            float r = l;
            bus.processSample (l, r, ctrl);
            CHECK (std::isfinite (l) && std::isfinite (r));
            if (i < 600) // first 12.5 ms attack
                attSq += static_cast<double> (l) * l;
            else if (i >= 2400 && i < 7200) // 50..150 ms sustain/tail
                tailSq += static_cast<double> (l) * l;
        }
        attackRms = static_cast<float> (std::sqrt (attSq / 600.0));
        tailRms   = static_cast<float> (std::sqrt (tailSq / 4800.0));
    };

    float att0 = 0.0f, tail0 = 0.0f;
    float attPos = 0.0f, tailPos = 0.0f;
    float attNeg = 0.0f, tailNeg = 0.0f;
    runTransientBurst ( 0.0f, att0,   tail0);
    runTransientBurst ( 1.0f, attPos, tailPos);
    runTransientBurst (-1.0f, attNeg, tailNeg);

    // +100% Transients boosts attack punch noticeably; -100% Transients trims tail noticeably
    CHECK (attPos > att0 * 1.25f);
    CHECK (tailNeg < tail0 * 0.72f);

    // 2. Boom test: boosts 55 Hz resonant sub strongly while leaving 4 kHz tops essentially untouched
    auto measureFreqRms = [&] (float boom01, float freqHz) -> float
    {
        MasterBus bus;
        bus.prepare (sr);
        MasterControl ctrl = makeCleanCtrl();
        ctrl.boom01 = boom01;

        PolyBlepOsc osc;
        osc.prepare (sr);
        double sumSq = 0.0;
        const int n = 9600;
        for (int i = 0; i < n; ++i)
        {
            float l = 0.25f * osc.nextSine (freqHz);
            float r = l;
            bus.processSample (l, r, ctrl);
            CHECK (std::isfinite (l) && std::isfinite (r));
            if (i >= 2400)
                sumSq += static_cast<double> (l) * l;
        }
        return static_cast<float> (std::sqrt (sumSq / static_cast<double> (n - 2400)));
    };

    const float subDry  = measureFreqRms (0.0f, 55.0f);
    const float subBoom = measureFreqRms (1.0f, 55.0f);
    const float hiDry   = measureFreqRms (0.0f, 4000.0f);
    const float hiBoom  = measureFreqRms (1.0f, 4000.0f);

    const float subLiftDb = 20.0f * std::log10 (subBoom / subDry);
    const float hiDeltaDb = std::fabs (20.0f * std::log10 (hiBoom / hiDry));
    CHECK (subLiftDb > 4.0f);
    CHECK (hiDeltaDb < 0.35f);
}

TEST (master_bus_glue_is_audible_at_realistic_bus_level)
{
    // Kick hits peaking at 0.25 (-12 dBFS), four to a bar at 128 BPM, shaped like the real 909 kick
    // (almost flat for ~90 ms, then a fast fall).
    const double sr = 48000.0;
    const int beat = 22500;
    const std::vector<float> hit = makeKickHit (sr, 0.25f, beat, 0.090, 0.200, 0.035);

    auto measure = [&] (float glue01, float& outPeakGr) -> float
    {
        MasterBus bus;
        bus.prepare (sr);
        MasterControl ctrl = makeCleanCtrl();
        ctrl.glue01 = glue01;

        double sumSq = 0.0;
        for (int b = 0; b < 4; ++b)
        {
            for (int i = 0; i < beat; ++i)
            {
                float l = hit[static_cast<std::size_t> (i)], r = l;
                bus.processSample (l, r, ctrl);
                CHECK (std::isfinite (l) && std::isfinite (r));
                sumSq += static_cast<double> (l) * l;
            }
        }
        outPeakGr = bus.consumeGainReductionDb();
        return static_cast<float> (10.0 * std::log10 (sumSq / (4.0 * beat)));
    };

    float gr0 = 0.0f, gr15 = 0.0f, gr25 = 0.0f, gr50 = 0.0f, gr100 = 0.0f;
    const float db0   = measure (0.00f, gr0);
    const float db15  = measure (0.15f, gr15);
    const float db25  = measure (0.25f, gr25);
    const float db50  = measure (0.50f, gr50);
    const float db100 = measure (1.00f, gr100);

    CHECK (gr0 == 0.0f);
    CHECK (gr15 > 0.8f && gr15 < 2.5f);
    CHECK (gr25 > gr15 + 0.7f);
    CHECK (gr50 > 4.0f && gr50 < 7.5f);
    CHECK (gr100 > 9.0f && gr100 < 14.0f);
    // Loudness stays compensated: the makeup follows the reduction.
    CHECK (std::fabs (db15 - db0) < 1.5f);
    CHECK (std::fabs (db25 - db0) < 2.0f);
    CHECK (std::fabs (db50 - db0) < 2.5f);
    CHECK (std::fabs (db100 - db0) < 3.5f);

    // Leaving the bypass has no step, and a signal under the threshold only gets a bounded makeup lift.
    float grTiny = 0.0f, grQuiet = 0.0f;
    const float dbTiny = measure (0.002f, grTiny);
    CHECK (grTiny < 0.15f);
    CHECK (std::fabs (dbTiny - db0) < 0.15f);

    MasterBus quietBus;
    quietBus.prepare (sr);
    MasterControl quietCtrl = makeCleanCtrl();
    quietCtrl.glue01 = 1.0f;
    PolyBlepOsc osc;
    osc.prepare (sr);
    double inSq = 0.0, outSq = 0.0;
    for (int i = 0; i < 9600; ++i)
    {
        const float s = 0.01f * osc.nextSine (1000.0f); // -40 dBFS
        float l = s, r = s;
        quietBus.processSample (l, r, quietCtrl);
        if (i >= 4800)
        {
            inSq += static_cast<double> (s) * s;
            outSq += static_cast<double> (l) * l;
        }
    }
    grQuiet = quietBus.consumeGainReductionDb();
    const float quietLiftDb = static_cast<float> (10.0 * std::log10 (outSq / inSq));
    CHECK (grQuiet < 0.05f);
    CHECK (quietLiftDb < 8.5f);
}

TEST (master_bus_boom_adds_sub_weight_to_a_short_kick_and_decays)
{
    const double sr = 48000.0;
    const int hitLen = 24000;
    // A short kick (-11 dBFS, 60 ms decay from the start): the hardest case for a resonator to build up on.
    const std::vector<float> hit = makeKickHit (sr, 0.28f, hitLen, 0.0, 1.0, 0.060);

    auto measure = [&] (float boom01, float& outPeak, float& outTailPeak) -> double
    {
        MasterBus bus;
        bus.prepare (sr);
        MasterControl ctrl = makeCleanCtrl();
        ctrl.boom01 = boom01;

        // 35 .. 75 Hz analysis band (4th-order each side).
        SvfFilter hp[2], lp[2];
        for (int s = 0; s < 2; ++s)
        {
            hp[s].prepare (sr);
            lp[s].prepare (sr);
            hp[s].setParams (35.0f, 0.707f);
            lp[s].setParams (75.0f, 0.707f);
        }

        double bandSq = 0.0;
        outPeak = 0.0f;
        outTailPeak = 0.0f;
        for (int i = 0; i < 2 * hitLen; ++i)
        {
            float l = (i < hitLen) ? hit[static_cast<std::size_t> (i)] : 0.0f;
            float r = l;
            bus.processSample (l, r, ctrl);
            CHECK (std::isfinite (l) && std::isfinite (r));
            const float band = lp[1].processLP (lp[0].processLP (hp[1].processHP (hp[0].processHP (l))));
            bandSq += static_cast<double> (band) * band;
            outPeak = std::max (outPeak, std::fabs (l));
            if (i >= 43200) // from 900 ms after the hit started
                outTailPeak = std::max (outTailPeak, std::fabs (l));
        }
        return bandSq;
    };

    float pk0 = 0.0f, pk50 = 0.0f, pk100 = 0.0f;
    float tail0 = 0.0f, tail50 = 0.0f, tail100 = 0.0f;
    const double sub0   = measure (0.0f, pk0, tail0);
    const double sub50  = measure (0.5f, pk50, tail50);
    const double sub100 = measure (1.0f, pk100, tail100);
    const float lift50  = static_cast<float> (10.0 * std::log10 (sub50 / sub0));
    const float lift100 = static_cast<float> (10.0 * std::log10 (sub100 / sub0));

    CHECK (lift50 > 5.0f && lift50 < 8.5f);
    CHECK (lift100 > 9.0f && lift100 < 13.5f);
    CHECK (pk100 < pk0 + 0.32f); // never more than the soft ceiling on top of the dry hit
    CHECK (tail50 < 1.0e-4f);    // no self-oscillation: 900 ms in, the ring is under -80 dBFS
    CHECK (tail100 < 1.0e-4f);
}

TEST (master_bus_tilt_soft_clip_and_parallel_mix)
{
    const double sr = 48000.0;

    auto measureToneRms = [&] (float tiltVal, float freqHz) -> float
    {
        MasterBus bus;
        bus.prepare (sr);
        MasterControl ctrl = makeCleanCtrl();
        ctrl.tilt = tiltVal;

        PolyBlepOsc osc;
        osc.prepare (sr);
        double sumSq = 0.0;
        const int n = 4800;
        for (int i = 0; i < n; ++i)
        {
            float l = 0.25f * osc.nextSine (freqHz);
            float r = l;
            bus.processSample (l, r, ctrl);
            if (i >= 1200)
                sumSq += static_cast<double> (l) * l;
        }
        return static_cast<float> (std::sqrt (sumSq / static_cast<double> (n - 1200)));
    };

    const float hiBoostDb = 20.0f * std::log10 (measureToneRms ( 1.0f, 6000.0f) / measureToneRms (0.0f, 6000.0f));
    const float loBoostDb = 20.0f * std::log10 (measureToneRms (-1.0f,  120.0f) / measureToneRms (0.0f,  120.0f));
    CHECK (hiBoostDb > 5.0f && hiBoostDb < 7.5f);
    CHECK (loBoostDb > 5.0f && loBoostDb < 7.5f);

    // Parallel Mix = 0% must match dry signal even when Glue, Drive, Transients, Boom, and Tilt are maxed
    MasterBus busDry, busZeroMix;
    busDry.prepare (sr);
    busZeroMix.prepare (sr);

    const MasterControl dryCtrl = makeCleanCtrl();
    MasterControl wetMaxZeroMix = makeCleanCtrl();
    wetMaxZeroMix.glue01 = 1.0f;
    wetMaxZeroMix.drive01 = 1.0f;
    wetMaxZeroMix.driveMode = MasterDriveMode::Hard;
    wetMaxZeroMix.transients = 1.0f;
    wetMaxZeroMix.boom01 = 1.0f;
    wetMaxZeroMix.tilt = 1.0f;
    wetMaxZeroMix.mix01 = 0.0f;

    PolyBlepOsc osc;
    osc.prepare (sr);
    float maxDiff = 0.0f;
    for (int i = 0; i < 2048; ++i)
    {
        const float s = 0.45f * osc.nextSine (160.0f);
        float l1 = s, r1 = s;
        float l2 = s, r2 = s;
        busDry.processSample (l1, r1, dryCtrl);
        busZeroMix.processSample (l2, r2, wetMaxZeroMix);
        maxDiff = std::max (maxDiff, std::fabs (l1 - l2));
    }
    CHECK (maxDiff < 1.0e-4f);
}

TEST (master_humanize_scales_audibly_from_locked_zero_to_expressive_100)
{
    const double sr = 48000.0;
    auto measureRepeatVariance = [&] (float masterHumPct) -> double
    {
        ParamBank params;
        params.applySnapshot (KitSnapshot::makeDefault());
        params.setVoice (0, VoiceParam::Decay, 25.0f);
        params.setVoice (0, VoiceParam::Humanize, 20.0f);
        params.setMaster (MasterParam::Humanize, masterHumPct);
        params.setMaster (MasterParam::Glue, 0.0f);
        params.setMaster (MasterParam::Drive, 0.0f);
        params.setMaster (MasterParam::SoftClip, 0.0f);

        const auto engineOwner = std::make_unique<DrumEngine>();
        DrumEngine& engine = *engineOwner;
        engine.prepare (sr);

        const int hitLen = 24000;
        std::vector<std::vector<float>> hits (4, std::vector<float> (static_cast<std::size_t> (hitLen), 0.0f));
        for (int h = 0; h < 4; ++h)
        {
            engine.triggerVoice (0, 0.85f, params);
            for (int i = 0; i < hitLen; ++i)
            {
                float l = 0.0f, r = 0.0f;
                engine.processSample (l, r, params);
                CHECK (std::isfinite (l) && std::isfinite (r));
                hits[static_cast<std::size_t> (h)][static_cast<std::size_t> (i)] = 0.5f * (l + r);
            }
        }

        double diffSum = 0.0;
        for (int h = 1; h < 4; ++h)
        {
            for (int i = 480; i < 4800; ++i)
            {
                const float d = hits[static_cast<std::size_t> (h)][static_cast<std::size_t> (i)]
                              - hits[static_cast<std::size_t> (h - 1)][static_cast<std::size_t> (i)];
                diffSum += static_cast<double> (d) * d;
            }
        }
        return diffSum;
    };

    const double var0   = measureRepeatVariance (0.0f);
    const double var20  = measureRepeatVariance (20.0f);
    const double var100 = measureRepeatVariance (100.0f);

    CHECK (var0 < 1.0e-5);
    CHECK (var20 > 1.0e-2);
    CHECK (var100 > var20 * 2.0);
}

TEST (master_bus_small_signal_unity_and_ghost_transient_threshold)
{
    const double sr = 48000.0;

    // 1. Drive modes (Soft, Crunch, Hard) keep the small-signal gain bounded. They replaced the old
    //    unity-only bound (-0.5 .. +1 dB): with a knee low enough to be heard at real bus levels, strict
    //    unity makes Drive turn the kit down, so each mode now adds a loudness makeup that grows with
    //    Drive and never exceeds ~+7.2 dB at 100% (Hard, the largest).
    auto measureSmallSignalGain = [&] (MasterDriveMode mode, float drive01) -> float
    {
        MasterBus bus;
        bus.prepare (sr);
        MasterControl ctrl = makeCleanCtrl();
        ctrl.drive01 = drive01;
        ctrl.driveMode = mode;

        PolyBlepOsc osc;
        osc.prepare (sr);
        for (int i = 0; i < 1024; ++i)
        {
            float l = 0.0f, r = 0.0f;
            bus.processSample (l, r, ctrl);
        }

        double inSq = 0.0, outSq = 0.0;
        const int n = 4800;
        for (int i = 0; i < n; ++i)
        {
            const float s = 0.03f * osc.nextSine (1000.0f); // ~ -30 dBFS ghost level
            float l = s, r = s;
            bus.processSample (l, r, ctrl);
            CHECK (std::isfinite (l) && std::isfinite (r));
            if (i >= 960)
            {
                inSq += static_cast<double> (s) * s;
                outSq += static_cast<double> (l) * l;
            }
        }
        return static_cast<float> (std::sqrt (outSq / inSq));
    };

    const MasterDriveMode modes[] = { MasterDriveMode::Soft, MasterDriveMode::Crunch, MasterDriveMode::Hard };
    const float drives[] = { 0.25f, 0.60f, 1.00f };
    for (auto m : modes)
    {
        for (float d : drives)
        {
            const float g = measureSmallSignalGain (m, d);
            CHECK (g >= 0.94f && g <= 1.06f + 1.35f * d); // never ducks ghosts, bounded lift
        }
    }

    // 2. Transients > 0 must not turn quiet ghost hits into spiky clicks while still punching accents
    auto measureAttackRatio = [&] (float amp) -> float
    {
        auto runAmp = [&] (float transVal) -> float
        {
            MasterBus bus;
            bus.prepare (sr);
            MasterControl ctrl = makeCleanCtrl();
            ctrl.transients = transVal;

            PolyBlepOsc osc;
            osc.prepare (sr);
            double attSq = 0.0;
            const int n = 2400;
            for (int i = 0; i < n; ++i)
            {
                const float env = std::exp (-3.0f * static_cast<float> (i) / static_cast<float> (n));
                float l = amp * env * osc.nextSine (220.0f);
                float r = l;
                bus.processSample (l, r, ctrl);
                CHECK (std::isfinite (l) && std::isfinite (r));
                if (i < 600)
                    attSq += static_cast<double> (l) * l;
            }
            return static_cast<float> (std::sqrt (attSq / 600.0));
        };
        return runAmp (1.0f) / std::max (1.0e-7f, runAmp (0.0f));
    };

    const float ghostAttackGain  = measureAttackRatio (0.035f); // quiet ghost hit
    const float snareAttackGain  = measureAttackRatio (0.14f);  // snare / clap level
    const float accentAttackGain = measureAttackRatio (0.45f);  // full accent hit
    CHECK (ghostAttackGain < 1.12f);   // < +1.0 dB on ghost notes (no spiky click)
    CHECK (snareAttackGain > 1.25f);   // > +2.0 dB punch at the level of real snares, claps and hats
    CHECK (accentAttackGain > 1.25f);  // > +2.0 dB punch on accents

    // 3. SoftClip engaged must be transparent (unity gain) below the knee on quiet & moderate signals
    MasterBus clipBus;
    clipBus.prepare (sr);
    MasterControl clipCtrl = makeCleanCtrl();
    clipCtrl.softClip = true;
    PolyBlepOsc osc;
    osc.prepare (sr);
    float maxErrLow = 0.0f;
    for (int i = 0; i < 2048; ++i)
    {
        const float s = 0.05f * osc.nextSine (1000.0f);
        float l = s, r = s;
        clipBus.processSample (l, r, clipCtrl);
        if (i > 512)
            maxErrLow = std::max (maxErrLow, std::fabs (l - s));
    }
    CHECK (maxErrLow < 0.005f);
}
