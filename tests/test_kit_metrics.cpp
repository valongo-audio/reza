#include "check.h"
#include "audit/KitAudit.h"
#include "dsp/DspPrimitives.h"

#include <cmath>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

using namespace reza;
using namespace reza::audit;

namespace
{

constexpr double kSr = 48000.0;

bool near (double a, double b, double tol) { return std::fabs (a - b) <= tol; }

std::vector<float> sine (double hz, double amp, int frames)
{
    std::vector<float> v (static_cast<std::size_t> (frames));
    for (int i = 0; i < frames; ++i)
        v[static_cast<std::size_t> (i)] = static_cast<float> (amp * std::sin (2.0 * 3.14159265358979323846 * hz * i / kSr));
    return v;
}

/** Synthetic kit whose 16 voices sit exactly on their family targets. */
KitAudit makeIdealKit()
{
    KitAudit k;
    k.source.name = "Ideal";
    k.source.valid = true;
    k.source.snap = KitSnapshot::makeDefault();
    for (int v = 0; v < kNumVoices; ++v)
    {
        const auto& t = kVoiceThresholds[static_cast<std::size_t> (v)];
        auto& a = k.voices[static_cast<std::size_t> (v)];
        HitMetrics m;
        m.crestDb = 0.5 * (t.crestMin + t.crestMax);
        m.r50Db = kRefKickR50Db + t.targetVsKickDb;
        m.peakDb = std::min (-2.0, m.r50Db + m.crestDb);
        m.bands = { 0.5 * (t.subMin + t.subMax), 0.5 * (t.midMin + t.midMax), 0.5 * (t.hiMin + t.hiMax) };
        a.main = { m, m, m };
        a.main[0].peakDb = m.peakDb - 16.0;
        a.main[1].peakDb = m.peakDb - 7.0;
        a.direct = m;
        a.direct.peakDb = m.peakDb - 3.0;
        a.rendered = true;
    }
    return k;
}

int countMetric (const KitAudit& k, int voice, const std::string& metric)
{
    int n = 0;
    for (const auto& i : k.issues)
        if (i.voice == voice && i.metric == metric)
            ++n;
    return n;
}

} // namespace

TEST (kit_metrics_sine_levels_and_band_assignment)
{
    // Whole periods in 50 ms for the low tones; 8011 Hz so that the true crest is sampled at 48 kHz.
    const double freqs[3] = { 60.0, 1000.0, 8011.0 };
    for (int f = 0; f < 3; ++f)
    {
        const auto s = sine (freqs[f], 1.0, 48000);
        const auto m = analyzeHit (s, s, kSr);
        CHECK (near (m.peakDb, 0.0, 0.02));
        CHECK (near (m.rmsDb, -3.01, 0.05));
        CHECK (near (m.r50Db, -3.01, 0.05));
        CHECK (near (m.crestDb, 3.01, 0.06));
        CHECK (near (m.lengthMs, 1000.0, 1.0));
        CHECK (m.dc < 1.0e-3);
        CHECK (m.nanInf == 0);
        const double share[3] = { m.bands.subPct, m.bands.midPct, m.bands.hiPct };
        CHECK (share[f] > 99.0);
        CHECK (near (share[0] + share[1] + share[2], 100.0, 1.0e-6));
    }

    // -6.02 dB scaling, and a hard-panned channel halves the power.
    const auto half = sine (1000.0, 0.5, 48000);
    const std::vector<float> none (half.size(), 0.0f);
    CHECK (near (analyzeHit (half, half, kSr).rmsDb, -9.03, 0.05));
    CHECK (near (analyzeHit (half, none, kSr).rmsDb, -12.04, 0.05));
    CHECK (near (analyzeHit (half, none, kSr).peakDb, -6.02, 0.02));
}

TEST (kit_metrics_impulse_and_white_noise_split_by_bandwidth)
{
    // Flat spectra put energy in proportion to bandwidth: 120 / 3880 / 20000 Hz of 24 kHz.
    std::vector<float> imp (32768, 0.0f);
    imp[100] = 1.0f;
    const auto mi = analyzeHit (imp, imp, kSr);
    CHECK (near (mi.bands.subPct, 0.5, 0.05));
    CHECK (near (mi.bands.midPct, 16.17, 0.1));
    CHECK (near (mi.bands.hiPct, 83.33, 0.1));
    CHECK (near (mi.peakDb, 0.0, 1.0e-6));
    CHECK (near (mi.r50Db, -33.8, 0.05)); // one full-scale sample in a 2400-sample window
    CHECK (near (mi.rmsDb, 0.0, 1.0e-6)); // active region is that single sample

    dsp::NoiseGen gl, gr;
    gl.seed (1234u);
    gr.seed (987u);
    std::vector<float> nl (96000), nr (96000);
    for (std::size_t i = 0; i < nl.size(); ++i)
    {
        nl[i] = 0.5f * gl.nextWhite();
        nr[i] = 0.5f * gr.nextWhite();
    }
    const auto mn = analyzeHit (nl, nr, kSr);
    CHECK (near (mn.bands.subPct, 0.5, 0.15));
    CHECK (near (mn.bands.midPct, 16.17, 0.8));
    CHECK (near (mn.bands.hiPct, 83.33, 0.8));
    CHECK (near (mn.rmsDb, -10.8, 0.15)); // uniform +/-0.5
    CHECK (mn.dc < 0.005);
}

TEST (kit_metrics_antiphase_energy_is_not_lost)
{
    auto l = sine (1000.0, 0.5, 24000);
    auto r = l;
    for (float& x : r)
        x = -x;
    const auto m = analyzeHit (l, r, kSr);
    CHECK (m.bands.midPct > 99.0);
    CHECK (near (m.rmsDb, -9.03, 0.05));
}

TEST (kit_metrics_flags_dc_nan_ceiling_cliff_and_silence)
{
    auto s = sine (500.0, 0.5, 48000);
    for (float& x : s)
        x += 0.02f;
    CHECK (near (analyzeHit (s, s, kSr).dc, 0.02, 0.0005));

    auto bad = sine (500.0, 0.5, 48000);
    bad[10] = std::numeric_limits<float>::quiet_NaN();
    bad[20] = std::numeric_limits<float>::infinity();
    const auto mb = analyzeHit (bad, sine (500.0, 0.5, 48000), kSr);
    CHECK (mb.nanInf == 2);
    CHECK (std::isfinite (mb.peakDb) && std::isfinite (mb.rmsDb) && std::isfinite (mb.bands.midPct));

    auto hot = sine (500.0, 1.0, 4800);
    CHECK (analyzeHit (hot, hot, kSr).ceilingSamples > 100);
    CHECK (analyzeHit (bad, bad, kSr).ceilingSamples == 0);

    // A tail gated from -18 dBFS to nothing is a cliff; the same tail decaying exponentially is not.
    std::vector<float> gated (24000, 0.0f), decayed (24000, 0.0f);
    const auto tone = sine (2000.0, 0.125, 24000);
    for (std::size_t i = 0; i < tone.size(); ++i)
    {
        gated[i] = i < 12000 ? tone[i] : 0.0f;
        decayed[i] = tone[i] * static_cast<float> (std::exp (-static_cast<double> (i) / 2000.0));
    }
    CHECK (analyzeHit (gated, gated, kSr).cliffDb > kCliffFailDb);
    CHECK (analyzeHit (decayed, decayed, kSr).cliffDb < 6.0);

    const std::vector<float> zero (4800, 0.0f);
    const auto mz = analyzeHit (zero, zero, kSr);
    CHECK (mz.peakDb == kMinDb && mz.rmsDb == kMinDb && mz.crestDb == 0.0 && mz.cliffDb == 0.0);
    CHECK (analyzeHit ({}, {}, kSr).peakDb == kMinDb);
}

TEST (kit_audit_relative_level_is_robust_to_one_wrong_voice)
{
    auto ideal = makeIdealKit();
    evaluateKit (ideal);
    CHECK (ideal.issues.empty());
    CHECK (near (ideal.kitOffsetDb, 0.0, 1.0e-9));

    // A weak Kick A must be the only voice reported (a kick-relative scheme would flag the other 15).
    auto weak = makeIdealKit();
    for (auto& h : weak.voices[0].main)
    {
        h.r50Db -= 8.0;
        h.peakDb -= 8.0;
    }
    evaluateKit (weak);
    CHECK (countMetric (weak, 0, "rel") == 1);
    CHECK (near (weak.voices[0].relDb, -8.0, 1.0e-9));
    for (int v = 1; v < kNumVoices; ++v)
        CHECK (countMetric (weak, v, "rel") == 0);

    // A uniformly quiet kit is one kit-level warning, not 16 voice warnings.
    auto quiet = makeIdealKit();
    for (auto& v : quiet.voices)
        for (auto& h : v.main)
        {
            h.r50Db -= 6.0;
            h.peakDb -= 6.0;
        }
    evaluateKit (quiet);
    CHECK (countMetric (quiet, -1, "kit") == 1);
    CHECK (quiet.issues.size() == 1);
}

TEST (kit_audit_hard_defects_fail_and_balance_only_warns)
{
    auto k = makeIdealKit();
    k.voices[1].main[2].nanInf = 3;
    k.voices[2].main[0].dc = 0.01;
    k.voices[3].direct.cliffDb = 60.0;
    k.voices[4].main[2].peakDb = -60.0;
    k.voices[5].main[2].peakDb = -0.2;
    k.voices[6].direct.peakDb = 0.5;
    k.voices[7].main[1].peakDb = k.voices[7].main[2].peakDb + 1.0;
    k.voices[12].main[2].bands.hiPct = 45.0;
    k.voices[12].main[2].crestDb = 30.0;
    evaluateKit (k);

    const char* fails[7] = { "nan", "dc", "cliff", "silent", "peak", "peak", "vel" };
    for (int v = 1; v <= 7; ++v)
    {
        CHECK (countMetric (k, v, fails[v - 1]) >= 1);
        CHECK (voiceStatus (k, v) == "FAIL");
    }
    CHECK (voiceStatus (k, 12) == "WARN");
    CHECK (countMetric (k, 12, "hi") == 1 && countMetric (k, 12, "crest") == 1);
    CHECK (voiceStatus (k, 0) == "PASS");

    // With the soft clipper off the ceiling is 0 dBFS.
    auto open = makeIdealKit();
    open.source.snap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::SoftClip))] = 0.0f;
    open.voices[0].main[2].peakDb = -0.2;
    evaluateKit (open);
    CHECK (voiceStatus (open, 0) == "WARN");
}

TEST (kit_audit_rejects_invalid_kit_files_and_missing_layers)
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "reza_test_audit_kits";
    std::error_code ec;
    fs::remove_all (dir, ec);
    fs::create_directories (dir / "kits" / "idm", ec);
    CHECK (writeTextFile (dir / "kits" / "idm" / "broken.rezakit", "<REZA version=\"5\"></REZA>"));
    CHECK (writeTextFile (dir / "kits" / "idm" / "good-one.rezakit", serializeStateXml (KitSnapshot::makeDefault(), "Good One")));
    CHECK (writeTextFile (dir / "kits" / "idm" / "notes.txt", "ignored"));

    const auto kits = collectKits (dir.string());
    CHECK (kits.size() == 2);
    if (kits.size() == 2)
    {
        CHECK (! kits[0].valid && kits[0].id == "broken");
        CHECK (kits[1].valid && kits[1].name == "Good One" && kits[1].genre == "idm");
    }
    CHECK (collectKits ((dir / "nope").string()).empty());

    AuditOptions opt;
    opt.voiceMask = 1u << 3;
    auto layered = kits;
    layered[1].snap.samplePaths[3] = "/nonexistent/Nope.wav"; // file that cannot be loaded
    const auto audits = auditKits (layered, opt);
    CHECK (audits[0].count (Severity::Fail) == 1 && countMetric (audits[0], -1, "xml") == 1);
    CHECK (countMetric (audits[1], 3, "sample") == 1);
    fs::remove_all (dir, ec);
}

TEST (kit_audit_is_deterministic_across_thread_counts)
{
    std::vector<KitSource> kits;
    for (auto& k : collectKits ("factory"))
        if (k.name == "Session House" || k.name == "Classic Club")
            kits.push_back (k);
    CHECK (kits.size() == 2);

    AuditOptions opt;
    opt.voiceMask = (1u << 0) | (1u << 3) | (1u << 12);
    opt.threads = 1;
    const auto one = makeCsvReport (auditKits (kits, opt));
    opt.threads = 6;
    const auto many = makeCsvReport (auditKits (kits, opt));
    CHECK (one == many);
    CHECK (one.find ("\"Session House\",\"factory\",12,Cowbell,Cowbell,SNAP,") != std::string::npos);
    CHECK (one.find ("sample") == one.find ("samples")); // header only: no kit reports a missing layer
}

TEST (kit_audit_slugs)
{
    CHECK (slugify ("Sub & Snap") == "sub-and-snap");
    CHECK (slugify ("Classic Warm") == "classic-warm");
    CHECK (slugify ("Lo-Fi Crunch") == "lo-fi-crunch");
    CHECK (slugify ("Brush & Wire") == "brush-and-wire");
}

TEST (window_r50_finds_the_loudest_50_ms)
{
    // 0.1 amplitude square-ish block of 50 ms inside silence: its RMS is the answer, and it moves with the window.
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        std::vector<float> x (static_cast<std::size_t> (sr), 0.0f);
        const auto begin = static_cast<std::size_t> (sr * 0.3);
        const auto len = static_cast<std::size_t> (std::lround (sr * 0.050));
        for (std::size_t i = begin; i < begin + len; ++i)
            x[i] = 0.1f;
        CHECK (std::fabs (windowR50Db (x, x, 0, x.size(), sr) - toDb (0.1)) < 0.01);
        CHECK (windowR50Db (x, x, 0, begin - 10, sr) <= kMinDb);               // block outside the window
        CHECK (std::fabs (windowR50Db (x, x, begin - 100, 4000, sr) - toDb (0.1)) < 1.5); // inside it
    }
}
