// The SYN circuit in isolation, before any wiring into Model, voices or parameters.
// Every check of the SYN circuit contract: all profiles at 44.1/48/96 kHz, identical hits from rest, Drop/Rise direction,
// Sine as audio-rate PM without drift, deterministic Random, live Tune, accent -> ghost retrigger (also gated),
// RMS-matched waves starting on a zero crossing, the gate plateau and close, depth and frequency limits, resonant
// noise decay and BP compensation, and step-free live controls. Zero allocations is in test_noalloc.cpp.

#include "check.h"
#include "audit/HitStat.h"
#include "audit/LibraryValidator.h"
#include "dsp/GearVisibility.h"
#include "dsp/OfflineHitRenderer.h"
#include "engines/ModelCircuits.h"
#include "engines/syn/SynCircuit.h"
#include "voice_test_tools.h"

#include <cmath>
#include <filesystem>
#include <string>
#include <type_traits>
#include <vector>

using namespace reza;
using namespace reza::dsp;
using namespace reza::test;

static_assert (std::is_trivially_copyable_v<SynCircuit>, "SynCircuit must hold only fixed-size state");

namespace
{

struct Slot
{
    const SynProfileData* profile;
    std::size_t base;
    const char* name;
};

// The 12 profiles plus the second bases (Kick B, Snare B) and the Tom registers: the 16 slot variants.
const Slot kSlots[] {
    { &kDefaultSynKickData, 0, "kick A" },     { &kDefaultSynKickData, 1, "kick B" },
    { &kDefaultSynSnareData, 0, "snare A" },   { &kDefaultSynSnareData, 1, "snare B" },
    { &kDefaultSynClapData, 0, "clap" },       { &kDefaultSynTomData, 0, "low tom" },
    { &kDefaultSynTomData, 1, "mid tom" },     { &kDefaultSynTomData, 2, "high tom" },
    { &kDefaultSynRimData, 0, "rim" },         { &kDefaultSynChData, 0, "closed hat" },
    { &kDefaultSynOhData, 0, "open hat" },     { &kDefaultSynCrashData, 0, "crash" },
    { &kDefaultSynRideData, 0, "ride" },       { &kDefaultSynCowbellData, 0, "cowbell" },
    { &kDefaultSynCongaData, 0, "conga" },     { &kDefaultSynShakerData, 0, "shaker" },
};

SynCircuit::TriggerInput hit (float vel = 1.0f, SynMod mod = SynMod::Drop, SynWave wave = SynWave::Sine, bool gate = false,
                              float punch01 = 0.5f, float pitchTime = 1.0f)
{
    SynCircuit::TriggerInput t {};
    t.velAmp = velocityGain (vel);
    t.vel01 = velocityBright (vel);
    t.bodyAttackMs = velocityAttackMs (t.vel01);
    t.punch01 = punch01;
    t.pitchDepth = 1.0f;
    t.pitchTime = pitchTime;
    t.wave = wave;
    t.mod = mod;
    t.filter = SynNoiseFilter::BP;
    t.gate = gate;
    return t;
}

SynCircuit::ProcessInput controls (float bodyNoise = 0.0f)
{
    return { 0.0f, 0.5f, 0.5f, 0.0f, bodyNoise, 0.0f };
}

SynCircuit makeCircuit (const SynProfileData& p, std::size_t base, double sr, std::uint32_t seed = 7u)
{
    SynCircuit c;
    c.setProfile (&p, base);
    c.prepare (sr, seed);
    return c;
}

/** Circuit -> the voice's DC blocker -> sanitize, as the voice will run it. */
std::vector<float> render (SynCircuit& c, const SynCircuit::ProcessInput& in, std::size_t n, DcBlocker* dc = nullptr)
{
    std::vector<float> out (n);
    for (auto& s : out)
    {
        const float y = c.process (in);
        s = dc != nullptr ? sanitize (dc->process (y)) : y;
    }
    return out;
}

std::size_t samples (double sr, double ms) { return static_cast<std::size_t> (sr * ms * 0.001); }

double maxAbsDiff (const std::vector<float>& a, const std::vector<float>& b, std::size_t from, std::size_t len)
{
    double m = 0.0;
    for (std::size_t i = from; i < std::min ({ a.size(), b.size(), from + len }); ++i)
        m = std::max (m, static_cast<double> (std::fabs (a[i] - b[i])));
    return m;
}

double maxStep (const std::vector<float>& x, std::size_t from, std::size_t len)
{
    double m = 0.0;
    for (std::size_t i = std::max<std::size_t> (1, from); i < std::min (x.size(), from + len); ++i)
        m = std::max (m, static_cast<double> (std::fabs (x[i] - x[i - 1])));
    return m;
}

/** Power-weighted mean frequency between lo and hi Hz (hitstat spectrum, from `start` for `len` samples). */
double meanFrequency (const std::vector<float>& x, double sr, std::size_t start, std::size_t len, double lo, double hi)
{
    const auto spec = audit::hitstat_detail::spectrum (x, start, len);
    double num = 0.0, den = 0.0;
    for (std::size_t k = 1; k < spec.size(); ++k)
    {
        const double f = static_cast<double> (k) * sr / static_cast<double> (audit::hitstat_detail::kN);
        if (f < lo || f > hi)
            continue;
        num += f * spec[k];
        den += spec[k];
    }
    return den > 0.0 ? num / den : 0.0;
}

} // namespace

TEST (engine_syn_xml_parses_strictly)
{
    namespace fs = std::filesystem;
    std::string xmlText;
    CHECK (audit::detail::readWholeFile (fs::path (REZA_SOURCE_DIR) / "library" / "engines" / "reza.xml", xmlText));
    audit::ParsedEngine parsed;
    std::string err;
    CHECK (audit::parseEngineXml (xmlText, audit::kEngineSynSpec, parsed, err));
    CHECK (parsed.sections.size() == 12 && audit::kEngineSynSpec.sectionCount == 12);
    CHECK (! audit::parseEngineXml (xmlText, audit::kEngine808Spec, parsed, err));

    // The Tom needs exactly its three registers.
    std::string badTom = xmlText;
    const std::string toms = "values=\"90,120,160\"";
    const auto pos = badTom.find (toms);
    CHECK (pos != std::string::npos);
    badTom.replace (pos, toms.size(), "values=\"90,120\"");
    CHECK (! audit::parseEngineXml (badTom, audit::kEngineSynSpec, parsed, err));
    CHECK (err.find ("exactly 3") != std::string::npos);

    // The generated header carries the starting values.
    CHECK (kDefaultSynKickData.baseHz[0] == 50.0f && kDefaultSynKickData.baseHz[1] == 45.0f);
    CHECK (kDefaultSynTomData.baseHz[2] == 160.0f);
    CHECK (kDefaultSynClapData.noiseClap == 1.0f && kDefaultSynShakerData.noiseAttackMs == 12.0f);
    CHECK (kDefaultSynCowbellData.rateMinHz == 20.0f && kDefaultSynCowbellData.rateMaxHz == 3000.0f);

    // setProfile picks the base of the slot.
    SynCircuit c = makeCircuit (kDefaultSynTomData, 2, 48000.0);
    CHECK (std::fabs (c.currentFreqHz() - 160.0f) < 1.0e-3f);
}

TEST (engine_syn_laws_follow_the_spec)
{
    const auto& sn = kDefaultSynSnareData;
    CHECK (std::fabs (SynCircuit::bodyT60Ms (sn, 0.0f) - 60.0f) < 1.0e-3f);
    CHECK (std::fabs (SynCircuit::bodyT60Ms (sn, 0.5f) - 180.0f) < 1.0e-2f);
    CHECK (std::fabs (SynCircuit::bodyT60Ms (sn, 1.0f) - 600.0f) < 1.0e-2f);
    CHECK (std::fabs (SynCircuit::bodyT60Ms (sn, 0.25f) - std::sqrt (60.0f * 180.0f)) < 0.05f);
    CHECK (SynCircuit::noiseMix (sn, -1.0f) == 0.0f);
    CHECK (std::fabs (SynCircuit::noiseMix (sn, 0.0f) - 0.6f) < 1.0e-6f);
    CHECK (std::fabs (SynCircuit::noiseMix (sn, 1.0f) - 1.0f) < 1.0e-6f);
    CHECK (std::fabs (SynCircuit::noiseQ (sn, 0.0f) - 0.8f) < 1.0e-5f);
    CHECK (std::fabs (SynCircuit::noiseQ (sn, 1.0f) - 8.0f) < 1.0e-4f);
    CHECK (SynCircuit::pmBlend (10.0f) == 0.0f && SynCircuit::pmBlend (15.0f) == 0.0f);
    CHECK (std::fabs (SynCircuit::pmBlend (30.0f) - 0.5f) < 1.0e-6f && SynCircuit::pmBlend (45.0f) == 1.0f);
    // PT 100 -> u = 1/3; PT 25 -> r_max; PT 250 -> r_min.
    const auto& cb = kDefaultSynCowbellData;
    CHECK (std::fabs (SynCircuit::modRateHz (cb, 1.0f) - 3000.0f * std::pow (20.0f / 3000.0f, 1.0f / 3.0f)) < 0.05f);
    CHECK (std::fabs (SynCircuit::modRateHz (cb, 0.25f) - 3000.0f) < 0.01f);
    CHECK (std::fabs (SynCircuit::modRateHz (cb, 2.5f) - 20.0f) < 0.01f);
    // D = Punch * D100 * Pitch Depth * (0.4 + 0.6 vel); no modulation at Punch 0.
    CHECK (std::fabs (SynCircuit::depthOct (kDefaultSynKickData, 0.5f, 1.0f, 1.0f) - 2.0f) < 1.0e-6f);
    CHECK (std::fabs (SynCircuit::depthOct (kDefaultSynKickData, 1.0f, 1.0f, 0.0f) - 1.6f) < 1.0e-6f);
    CHECK (SynCircuit::depthOct (kDefaultSynKickData, 0.0f, 2.0f, 1.0f) == 0.0f);
}

TEST (engine_syn_every_profile_sounds_clean_at_all_rates)
{
    for (const double sr : kRates)
        for (const auto& slot : kSlots)
        {
            SynCircuit c = makeCircuit (*slot.profile, slot.base, sr);
            DcBlocker dc;
            dc.prepare (sr);
            c.trigger (hit());
            const auto in = controls();
            std::vector<float> x;
            const std::size_t maxN = samples (sr, 6000.0);
            x.reserve (maxN);
            bool finite = true;
            while (x.size() < maxN && (x.empty() || c.isActive()))
            {
                const float y = c.process (in);
                finite = finite && std::isfinite (y);
                x.push_back (sanitize (dc.process (y)));
            }
            const bool silent = ! c.isActive();
            const double peak = peakIn (x, 0, x.size());
            double mean = 0.0;
            const std::size_t tail = x.size() / 2;
            for (std::size_t i = tail; i < x.size(); ++i)
                mean += static_cast<double> (x[i]);
            mean /= static_cast<double> (std::max<std::size_t> (1, x.size() - tail));
            const bool ok = finite && silent && peak > 0.05 && peak < 1.5 && std::fabs (mean) < 1.0e-3;
            if (! ok)
                std::printf ("    %s @ %.0f: finite %d silent %d peak %.3f tailDc %.2e\n", slot.name, sr, finite, silent, peak, mean);
            CHECK (ok);
        }
}

TEST (engine_syn_hits_from_rest_are_identical)
{
    for (const double sr : kRates)
    {
        SynCircuit c = makeCircuit (kDefaultSynSnareData, 0, sr);
        const auto in = controls();
        c.trigger (hit());
        const auto first = render (c, in, samples (sr, 400.0));
        while (c.isActive())
            c.process (in);
        c.trigger (hit());
        const auto second = render (c, in, first.size());
        CHECK (first == second);
    }
}

TEST (engine_syn_drop_falls_and_rise_climbs)
{
    for (const double sr : kRates)
    {
        auto freqAt = [&] (SynMod mod, double ms)
        {
            SynCircuit c = makeCircuit (kDefaultSynTomData, 0, sr);
            c.trigger (hit (1.0f, mod, SynWave::Sine, false, 1.0f));
            render (c, controls (-1.0f), samples (sr, ms));
            return c.currentFreqHz();
        };
        CHECK (freqAt (SynMod::Drop, 2.0) > 2.0f * freqAt (SynMod::Drop, 200.0));
        CHECK (freqAt (SynMod::Rise, 2.0) * 2.0f < freqAt (SynMod::Rise, 200.0));
        CHECK (std::fabs (freqAt (SynMod::Drop, 200.0) - 90.0f) < 0.5f);
        CHECK (std::fabs (freqAt (SynMod::Rise, 200.0) - 90.0f) < 0.5f);
    }

    // The same direction in the dominant frequency the hitstat tool reads (first ms vs 200 ms).
    for (const SynMod mod : { SynMod::Drop, SynMod::Rise })
    {
        SynCircuit c = makeCircuit (kDefaultSynTomData, 0, 48000.0);
        c.trigger (hit (1.0f, mod, SynWave::Sine, false, 1.0f));
        const auto s = audit::computeHitStats (render (c, controls (-1.0f), 48000), 48000.0);
        CHECK (s.valid);
        CHECK (mod == SynMod::Drop ? s.sweepOct > 0.5 : s.sweepOct < -0.5);
    }
}

TEST (engine_syn_sine_mod_is_audio_rate_pm_without_drift)
{
    // Cowbell, Sine at r ~ 120 Hz (PT ~ 170): inharmonic sidebands, carrier kept at the base frequency.
    const auto& cb = kDefaultSynCowbellData;
    const float pt = (25.0f + 225.0f * std::log (120.0f / 3000.0f) / std::log (20.0f / 3000.0f)) / 100.0f;
    CHECK (std::fabs (SynCircuit::modRateHz (cb, pt) - 120.0f) < 0.1f);
    for (const double sr : kRates)
    {
        SynCircuit c = makeCircuit (cb, 0, sr);
        c.trigger (hit (1.0f, SynMod::Sine, SynWave::Sine, false, 1.0f, pt));
        const auto x = render (c, controls (-1.0f), samples (sr, 1000.0));
        const auto s = audit::computeHitStats (x, sr);
        CHECK (s.npk >= 5);
        const double mean = meanFrequency (x, sr, samples (sr, 30.0), samples (sr, 160.0), 30.0, 2000.0);
        CHECK (std::fabs (mean / 560.0 - 1.0) < 0.03);

        // Without Punch the same hit is a plain sine at the base.
        SynCircuit plain = makeCircuit (cb, 0, sr);
        plain.trigger (hit (1.0f, SynMod::Sine, SynWave::Sine, false, 0.0f, pt));
        const auto y = render (plain, controls (-1.0f), samples (sr, 1000.0));
        CHECK (audit::computeHitStats (y, sr).npk <= 2);
    }
}

TEST (engine_syn_random_is_deterministic_and_varies)
{
    const double sr = 48000.0;
    auto twoHits = [&] (std::uint32_t seed)
    {
        SynCircuit c = makeCircuit (kDefaultSynTomData, 0, sr, seed);
        const auto in = controls (-1.0f);
        c.trigger (hit (1.0f, SynMod::Random, SynWave::Sine, false, 1.0f));
        auto a = render (c, in, samples (sr, 300.0));
        while (c.isActive())
            c.process (in);
        c.trigger (hit (1.0f, SynMod::Random, SynWave::Sine, false, 1.0f));
        auto b = render (c, in, a.size());
        return std::make_pair (a, b);
    };
    const auto one = twoHits (11u);
    const auto two = twoHits (11u);
    CHECK (one.first == two.first && one.second == two.second);
    CHECK (maxAbsDiff (one.first, one.second, 0, one.first.size()) > 0.05); // every hit differs
    CHECK (maxAbsDiff (one.first, twoHits (12u).first, 0, one.first.size()) > 0.05);
}

TEST (engine_syn_tune_and_decay_are_live_without_steps)
{
    for (const double sr : kRates)
    {
        const std::size_t k = samples (sr, 100.0);
        auto run = [&] (float tuneAfter, float decayAfter, SynCircuit* out)
        {
            SynCircuit c = makeCircuit (kDefaultSynTomData, 0, sr);
            c.trigger (hit (1.0f, SynMod::Drop, SynWave::Sine, false, 0.0f));
            auto in = controls (-1.0f);
            in.decay01 = 1.0f;
            auto x = render (c, in, k);
            in.tuneSt = tuneAfter;
            in.decay01 = decayAfter;
            const auto y = render (c, in, samples (sr, 60.0));
            x.insert (x.end(), y.begin(), y.end());
            if (out != nullptr)
                *out = c;
            return x;
        };
        SynCircuit held, bent, shortened;
        const auto a = run (0.0f, 1.0f, &held);
        const auto b = run (12.0f, 1.0f, &bent); // an octave up mid-hit (knob, chromatic or bend)
        run (0.0f, 0.0f, &shortened);
        const double peak = peakIn (a, k - samples (sr, 10.0), samples (sr, 10.0));
        // Smoothed: the first samples after the change barely move (an unsmoothed jump differs by ~10 % at once).
        CHECK (maxAbsDiff (a, b, k, 10) < 0.02 * peak);
        CHECK (maxStep (b, k - samples (sr, 5.0), samples (sr, 40.0)) < 2.2 * maxStep (a, k - samples (sr, 5.0), samples (sr, 5.0)));
        CHECK (std::fabs (bent.currentFreqHz() / held.currentFreqHz() - 2.0f) < 0.01f);
        // Decay read live: the shortened body has fallen far below the held one 60 ms later.
        CHECK (shortened.bodyEnvLevel() < 0.25f * held.bodyEnvLevel());
    }
}

TEST (engine_syn_accent_to_ghost_retrigger_has_no_step)
{
    for (const bool gate : { false, true })
        for (const double sr : kRates)
        {
            const std::size_t k = samples (sr, 40.0);
            const auto in = controls();
            SynCircuit a = makeCircuit (kDefaultSynSnareData, 0, sr);
            SynCircuit b = makeCircuit (kDefaultSynSnareData, 0, sr);
            a.trigger (hit (1.0f, SynMod::Drop, SynWave::Sine, gate));
            b.trigger (hit (1.0f, SynMod::Drop, SynWave::Sine, gate));
            auto xa = render (a, in, k);
            auto xb = render (b, in, k);
            b.trigger (hit (0.15f, SynMod::Drop, SynWave::Sine, gate)); // continuous retrigger: ghost note
            double maxBodyEnvStep = 0.0, maxNoiseEnvStep = 0.0;
            float prevBody = b.bodyEnvLevel(), prevNoise = b.noiseEnvLevel();
            for (std::size_t i = 0; i < samples (sr, 20.0); ++i)
            {
                xa.push_back (a.process (in));
                xb.push_back (b.process (in));
                maxBodyEnvStep = std::max (maxBodyEnvStep, static_cast<double> (std::fabs (b.bodyEnvLevel() - prevBody)));
                maxNoiseEnvStep = std::max (maxNoiseEnvStep, static_cast<double> (std::fabs (b.noiseEnvLevel() - prevNoise)));
                prevBody = b.bodyEnvLevel();
                prevNoise = b.noiseEnvLevel();
            }
            // Envelopes: no jump; the gated noise glides to the ghost level over the 3 ms close at most.
            const double closeStep = 1.0 / (SynCircuit::kGateCloseMs * 0.001 * sr);
            CHECK (maxBodyEnvStep < 0.01);
            CHECK (maxNoiseEnvStep <= closeStep * 1.01 + 1.0e-4);
            // Output: the retriggered hit starts exactly where the accent was going, and no sample jumps.
            const double peak = peakIn (xa, k - samples (sr, 5.0), samples (sr, 5.0));
            CHECK (maxAbsDiff (xa, xb, k, 2) < 0.03 * peak);
            CHECK (maxStep (xb, k, samples (sr, 5.0)) <= 1.25 * maxStep (xa, k - samples (sr, 5.0), samples (sr, 10.0)));
        }
}

TEST (engine_syn_waves_match_rms_and_start_on_a_zero_crossing)
{
    for (const double sr : kRates)
    {
        double rmsOf[3] {};
        double hfShare[3] {};
        for (int w = 0; w < 3; ++w)
        {
            SynCircuit c = makeCircuit (kDefaultSynTomData, 0, sr);
            auto t = hit (0.8f, SynMod::Drop, static_cast<SynWave> (w), false, 0.0f);
            t.bodyAttackMs = 0.0f; // full level at once: any start step would show
            c.trigger (t);
            const auto x = render (c, controls (-1.0f), samples (sr, 700.0));
            CHECK (std::fabs (x[0]) < 1.0e-6f);
            CHECK (x[1] > 0.0f && x[2] > x[1]);
            CHECK (maxStep (x, 0, 4) < 0.02);
            rmsOf[w] = rms (x, 0, samples (sr, 100.0));
            const std::vector<float> tail (x.begin() + static_cast<std::ptrdiff_t> (samples (sr, 300.0)), x.end());
            hfShare[w] = toDb (std::sqrt (bandEnergy (tail, sr, 8000.0, 0.5 * sr) / std::max (1.0e-30, bandEnergy (tail, sr, 20.0, 0.5 * sr))));
        }
        CHECK (std::fabs (toDb (rmsOf[1] / rmsOf[0])) < 0.5);
        CHECK (std::fabs (toDb (rmsOf[2] / rmsOf[0])) < 0.5);
        // The saw keeps its brightness in the tail (>= +12 dB over the sine).
        CHECK (hfShare[2] > hfShare[0] + 12.0);
        CHECK (hfShare[2] > -40.0);
    }
}

TEST (engine_syn_gate_plateau_and_close)
{
    for (const double sr : kRates)
    {
        for (const auto* p : { &kDefaultSynSnareData, &kDefaultSynClapData })
        {
            SynCircuit c = makeCircuit (*p, 0, sr);
            const auto t = hit (1.0f, SynMod::Drop, SynWave::Sine, true);
            c.trigger (t);
            const auto in = controls (1.0f);
            const double noiseT60 = SynCircuit::bodyT60Ms (*p, 0.5f) * p->noiseDecayRatio;
            std::size_t holdStart = 0, holdLen = 0, closeLen = 0, n = 0;
            double maxCloseStep = 0.0;
            float prev = 0.0f;
            bool closing = false;
            while (c.isActive() && n < samples (sr, 2000.0))
            {
                c.process (in);
                const auto stage = c.noiseEnvStage();
                if (stage == SynEnv::Stage::Hold)
                {
                    if (holdLen == 0)
                        holdStart = n;
                    ++holdLen;
                    CHECK (c.noiseEnvLevel() == t.velAmp);
                }
                if (stage == SynEnv::Stage::Release || (closing && stage == SynEnv::Stage::Idle))
                {
                    closing = true;
                    maxCloseStep = std::max (maxCloseStep, static_cast<double> (prev - c.noiseEnvLevel()));
                    if (c.noiseEnvLevel() > 0.01f * t.velAmp)
                        ++closeLen;
                }
                prev = c.noiseEnvLevel();
                ++n;
            }
            // Plateau of 0.4 x the noise T60 (Clap: after the four bursts), then a 3 ms ramp: -40 dB in <= 5 ms.
            const double expectedHold = SynCircuit::kGateHoldRatio * noiseT60 * 0.001 * sr;
            CHECK (std::fabs (static_cast<double> (holdLen) - expectedHold) <= 2.0);
            if (p == &kDefaultSynClapData)
                CHECK (holdStart >= samples (sr, 30.0));
            CHECK (closing);
            CHECK (static_cast<double> (closeLen) <= 0.005 * sr);
            CHECK (maxCloseStep <= t.velAmp / (SynCircuit::kGateCloseMs * 0.001 * sr) * 1.01);
        }
    }
}

TEST (engine_syn_clap_fires_four_bursts)
{
    const double sr = 48000.0;
    SynCircuit c = makeCircuit (kDefaultSynClapData, 0, sr);
    c.trigger (hit());
    int rises = 0;
    float prev = 0.0f;
    bool rising = false;
    for (std::size_t i = 0; i < samples (sr, 60.0); ++i)
    {
        c.process (controls (1.0f));
        const float v = c.noiseEnvLevel();
        if (v > prev && ! rising)
            ++rises;
        rising = v > prev;
        prev = v;
    }
    CHECK (rises == 4);
}

TEST (engine_syn_depth_and_frequency_limits)
{
    SynProfileData wide = kDefaultSynChData;
    wide.depthOct = 8.0f;
    wide.pmIndex = 20.0f;
    CHECK (SynCircuit::depthOct (wide, 1.0f, 2.0f, 1.0f) == SynCircuit::kMaxDepthOct);
    CHECK (SynCircuit::pmIndex (wide, 1.0f, 2.0f, 1.0f) == SynCircuit::kMaxPmIndex);

    SynProfileData low = kDefaultSynKickData;
    low.depthOct = 8.0f;
    for (const double sr : kRates)
    {
        auto range = [&] (const SynProfileData& p, SynMod mod, float tuneSt)
        {
            SynCircuit c = makeCircuit (p, 0, sr);
            c.trigger (hit (1.0f, mod, SynWave::Saw, false, 1.0f));
            auto in = controls (-1.0f);
            in.tuneSt = tuneSt;
            float lo = 1.0e9f, hi = 0.0f;
            bool finite = true;
            for (std::size_t i = 0; i < samples (sr, 200.0); ++i)
            {
                finite = finite && std::isfinite (c.process (in));
                lo = std::min (lo, c.currentFreqHz());
                hi = std::max (hi, c.currentFreqHz());
            }
            CHECK (finite);
            return std::make_pair (lo, hi);
        };
        const float ceiling = SynCircuit::kMaxFreqRatio * static_cast<float> (sr);
        CHECK (range (wide, SynMod::Drop, 24.0f).second == ceiling);  // 3.2 kHz x 2^8 hits the ceiling
        CHECK (range (low, SynMod::Rise, -24.0f).first == SynCircuit::kMinFreqHz); // 12.5 Hz / 2^8 hits the floor
    }
}

TEST (engine_syn_resonant_noise_dies_and_bp_is_compensated)
{
    for (const double sr : kRates)
    {
        // Reso 100 %: Q 8, no self-oscillation; one second later the noise path is silent.
        SynCircuit c = makeCircuit (kDefaultSynSnareData, 0, sr);
        c.trigger (hit());
        auto in = controls (1.0f);
        in.reso01 = 1.0f;
        in.decay01 = 0.0f;
        const auto x = render (c, in, samples (sr, 1200.0));
        CHECK (peakIn (x, samples (sr, 1000.0), samples (sr, 200.0)) < 1.0e-4);
        CHECK (! c.isActive());

        // BP loudness stays put from the profile Q to Q 8 (1/sqrt(max(1, Q))).
        double level[2] {};
        for (int r = 0; r < 2; ++r)
        {
            SynCircuit s = makeCircuit (kDefaultSynSnareData, 0, sr);
            s.trigger (hit());
            auto si = controls (1.0f);
            si.reso01 = static_cast<float> (r);
            level[r] = rms (render (s, si, samples (sr, 60.0)), 0, samples (sr, 60.0));
        }
        CHECK (std::fabs (toDb (level[1] / level[0])) < 3.0);
    }
}

TEST (engine_syn_live_controls_have_no_steps)
{
    for (const double sr : kRates)
    {
        const std::size_t k = samples (sr, 30.0);
        auto run = [&] (int which, bool change)
        {
            SynCircuit c = makeCircuit (kDefaultSynSnareData, 0, sr);
            c.trigger (hit());
            auto in = controls();
            in.decay01 = 1.0f;
            auto x = render (c, in, k);
            if (change)
            {
                if (which == 0) in.tone01 = 1.0f;
                if (which == 1) in.reso01 = 1.0f;
                if (which == 2) in.bodyNoise = 1.0f;
                if (which == 3) in.bodyNoise = -1.0f;
            }
            const auto y = render (c, in, samples (sr, 60.0));
            x.insert (x.end(), y.begin(), y.end());
            return x;
        };
        for (int which = 0; which < 4; ++which)
        {
            const auto a = run (which, false);
            const auto b = run (which, true);
            const double peak = peakIn (a, k - samples (sr, 10.0), samples (sr, 10.0));
            const double early = maxAbsDiff (a, b, k, 4);
            const double later = maxAbsDiff (a, b, k + samples (sr, 15.0), samples (sr, 30.0));
            if (! (early < 0.02 * peak && later > 0.05 * peak))
                std::printf ("    control %d @ %.0f: early %.4f later %.4f peak %.4f\n", which, sr, early, later, peak);
            CHECK (early < 0.02 * peak); // smoothed: no step at the change
            CHECK (later > 0.05 * peak); // and the control does act
        }
    }
}

// ---- The engine wired into Model, the 16 voices and the five per-voice parameters ----

namespace
{

KitSnapshot synKit (Model model)
{
    KitSnapshot snap = KitSnapshot::makeDefault();
    for (int v = 0; v < kNumVoices; ++v)
        snap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::Model))] = static_cast<float> (static_cast<int> (model));
    return snap;
}

RenderedHit synHit (KitSnapshot snap, int voice, VoiceParam knob, float value)
{
    snap.values[static_cast<std::size_t> (voiceParamIndex (voice, knob))] = value;
    return renderVoiceHitOffline (snap, voice, 48000.0, 0.9f, false, nullptr, 1.0);
}

bool sameHit (const RenderedHit& a, const RenderedHit& b)
{
    return a.left == b.left && a.right == b.right;
}

} // namespace

TEST (engine_syn_is_routed_to_its_own_circuit_with_no_bank)
{
    static_assert (static_cast<int> (Model::MReza) == 4 && kNumModels == 5);
    static_assert (routeOf (Model::MReza).circuit == Circuit::CSyn && routeOf (Model::MReza).bank == 0);
    static_assert (bank808 (Model::MReza) == -1);
    static_assert (isAnalogRetriggerModel (Model::MReza));
    CHECK (std::string (modelName (Model::MReza)) == "REZA" && std::string (modelManifestTag (Model::MReza)) == "reza");
}

TEST (engine_syn_all_16_slots_sound_and_stay_finite_through_the_engine)
{
    const KitSnapshot snap = synKit (Model::MReza);
    for (int v = 0; v < kNumVoices; ++v)
    {
        const auto hit = renderVoiceHitOffline (snap, v, 48000.0, 0.9f, false, nullptr, 1.0);
        CHECK (hit.isValid());
        float peak = 0.0f;
        bool finite = true;
        for (std::size_t i = 0; i < hit.left.size(); ++i)
        {
            finite = finite && std::isfinite (hit.left[i]) && std::isfinite (hit.right[i]);
            peak = std::max (peak, std::fabs (hit.left[i]));
        }
        if (! finite || peak < 0.02f)
            std::printf ("syn voice %d: finite %d, peak %.4f\n", v, finite ? 1 : 0, static_cast<double> (peak));
        CHECK (finite);
        CHECK (peak > 0.02f && peak < 1.5f);
    }
}

TEST (engine_syn_knobs_change_the_sound_of_syn_and_nothing_else)
{
    const KitSnapshot syn = synKit (Model::MReza);
    const KitSnapshot classic = synKit (Model::MClub);
    constexpr int kKick = 0, kSnare = 1, kClosedHat = 3;
    const struct { VoiceParam p; float lo, hi; } knobs[] = {
        { VoiceParam::SynWave, 0.0f, 2.0f }, { VoiceParam::SynMod, 0.0f, 3.0f }, { VoiceParam::SynNoiseFilter, 0.0f, 2.0f },
        { VoiceParam::SynNoiseReso, 0.0f, 100.0f }, { VoiceParam::SynNoiseGate, 0.0f, 1.0f } };
    for (const auto& k : knobs)
    {
        for (const int v : { kKick, kSnare, kClosedHat })
        {
            // The four classic engines never read them: bit-identical across the whole range of the knob.
            CHECK (sameHit (synHit (classic, v, k.p, k.lo), synHit (classic, v, k.p, k.hi)));
        }
    }
    // On SYN the wave and the modulation act on the body, the filter, Reso and the gate on the noise.
    CHECK (! sameHit (synHit (syn, kKick, VoiceParam::SynWave, 0.0f), synHit (syn, kKick, VoiceParam::SynWave, 2.0f)));
    CHECK (! sameHit (synHit (syn, kKick, VoiceParam::SynMod, 0.0f), synHit (syn, kKick, VoiceParam::SynMod, 1.0f)));
    CHECK (! sameHit (synHit (syn, kSnare, VoiceParam::SynNoiseFilter, 0.0f), synHit (syn, kSnare, VoiceParam::SynNoiseFilter, 2.0f)));
    CHECK (! sameHit (synHit (syn, kSnare, VoiceParam::SynNoiseReso, 0.0f), synHit (syn, kSnare, VoiceParam::SynNoiseReso, 100.0f)));
    CHECK (! sameHit (synHit (syn, kSnare, VoiceParam::SynNoiseGate, 0.0f), synHit (syn, kSnare, VoiceParam::SynNoiseGate, 1.0f)));
}

TEST (engine_syn_gear_column_matches_the_spec)
{
    // Humanize, Vel Curve, Pitch Depth, Pitch Time and Body/Noise act on the 16 slots of SYN; the measurement itself is
    // slow_gear_visibility_matches_the_render.
    for (int v = 0; v < kNumVoices; ++v)
        for (const VoiceParam knob : kGearKnobs)
            CHECK (gearKnobActs (Model::MReza, v, knob));
}
