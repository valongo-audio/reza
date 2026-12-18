#pragma once

// Offline kit audit: renders every voice of every kit at three velocities, measures it and
// compares it against per-family thresholds. Deterministic: one fresh engine per hit, rows in a fixed order.

#include "KitMetrics.h"
#include "KitThresholds.h"
#include "LibraryManifest.h"

#include "RezaFactoryKits.h"
#include "RezaParams.h"
#include "RezaState.h"
#include "dsp/DrumEngine.h"
#include "EngineDataOverride.h"

#include <array>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace reza::audit
{

inline constexpr std::array<int, 3> kAuditVelocities {{ 40, 80, 127 }};
inline constexpr double kAuditSampleRate = 48000.0;

struct AuditOptions
{
    unsigned threads = 0;                // 0 = hardware concurrency
    std::uint32_t voiceMask = 0xffffu;   // voices to render (tests use a subset)
};

enum class Severity { Warn, Fail, Waived };

struct Issue
{
    Severity severity = Severity::Warn;
    int voice = -1;       // -1 = whole kit
    std::string metric;   // rel, crest, sub, mid, hi, peak, vel, kit, dc, nan, cliff, silent, xml, sample
    std::string text;
};

struct KitSource
{
    std::string id;    // file stem or slug of the kit name
    std::string name;
    std::string genre; // parent folder, or "factory" for the embedded bank
    KitSnapshot snap;
    bool valid = false;
};

struct VoiceAudit
{
    std::array<HitMetrics, 3> main {}; // velocity 40 / 80 / 127 through the Main bus
    HitMetrics direct {};              // velocity 127, pre-MasterBus
    double relDb = 0.0;
    bool rendered = false;
};

struct KitAudit
{
    KitSource source;
    std::array<VoiceAudit, kNumVoices> voices {};
    double kitOffsetDb = 0.0;
    std::vector<Issue> issues;

    int count (Severity s) const
    {
        return static_cast<int> (std::count_if (issues.begin(), issues.end(), [s] (const Issue& i) { return i.severity == s; }));
    }
};

// ---------------------------------------------------------------------------------------------------------------
// Sources

inline KitSource loadKitFile (const std::filesystem::path& path)
{
    KitSource k;
    k.id = path.stem().string();
    k.genre = path.parent_path().filename().string();
    std::ifstream f (path, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    k.valid = f.good() && deserializeStateXml (ss.str(), k.snap, k.name);
    if (! k.valid)
        k.name = k.id;
    return k;
}

/** "factory" = embedded bank; otherwise a .rezakit file or a folder scanned recursively. Sorted by path. */
inline std::vector<KitSource> collectKits (const std::string& spec)
{
    namespace fs = std::filesystem;
    std::vector<KitSource> kits;

    if (spec == "factory")
    {
        for (const auto& fk : factory_kits::all())
        {
            KitSource k;
            k.name = fk.name;
            k.id = fk.id;
            k.genre = "factory";
            k.snap = fk.build();
            k.valid = k.snap.isValid();
            kits.push_back (std::move (k));
        }
        return kits;
    }

    std::error_code ec;
    const fs::path root (spec);
    std::vector<fs::path> files;
    if (fs::is_regular_file (root, ec))
        files.push_back (root);
    else if (fs::is_directory (root, ec))
        for (const auto& e : fs::recursive_directory_iterator (root, ec))
            if (e.is_regular_file() && e.path().extension() == ".rezakit")
                files.push_back (e.path());

    std::sort (files.begin(), files.end());
    for (const auto& p : files)
        kits.push_back (loadKitFile (p));
    return kits;
}

// ---------------------------------------------------------------------------------------------------------------
// Rendering

using SampleSet = std::array<std::shared_ptr<const dsp::SampleBuffer>, kNumVoices>;

/** Loads every layer of a kit once; voices whose layer cannot be resolved are reported in `missing`. */
inline SampleSet loadKitSamples (const KitSnapshot& snap, std::vector<int>& missing)
{
    SampleSet set {};
    for (int v = 0; v < kNumVoices; ++v)
    {
        const auto vu = static_cast<std::size_t> (v);
        const std::string& path = snap.samplePaths[vu];
        if (path.empty())
            continue;

        set[vu] = dsp::loadSampleFileFromDisk (path, kAuditSampleRate);

        if (set[vu] == nullptr)
            missing.push_back (v);
    }
    return set;
}

struct StereoBuffer
{
    std::vector<float> left;
    std::vector<float> right;
};

/** Renders one isolated hit until 40 ms of silence (below -78 dBFS) or 4 s. `direct` bypasses the MasterBus. */
inline StereoBuffer renderHit (const KitSnapshot& kit, const SampleSet& samples, int voice, int velocity, bool direct)
{
    constexpr int kBlock = 480; // 10 ms
    constexpr int kPrerollBlocks = 5;
    constexpr int kMaxBlocks = 400;
    constexpr int kMinBlocks = 10;
    constexpr int kSilentBlocks = 4;
    constexpr float kSilence = 1.2589e-4f;

    KitSnapshot snap = kit;
    if (direct)
        snap.outputBuses[static_cast<std::size_t> (voice)] = 1;
    else
        snap.outputBuses.fill (0);

    auto engine = makeAuditEngine();
    auto params = std::make_unique<ParamBank>();
    params->applySnapshot (snap);
    engine->prepare (kAuditSampleRate);
    for (int v = 0; v < kNumVoices; ++v)
        if (samples[static_cast<std::size_t> (v)] != nullptr)
            engine->publishVoiceSample (v, samples[static_cast<std::size_t> (v)]);

    std::array<float, kBlock> mainL {}, mainR {}, dirL {}, dirR {};
    float* busL[2] = { mainL.data(), dirL.data() };
    float* busR[2] = { mainR.data(), dirR.data() };
    const int buses = direct ? 2 : 1;

    // Preroll lets every parameter smoother settle before the hit.
    for (int b = 0; b < kPrerollBlocks; ++b)
        engine->processBlockMulti (busL, busR, buses, 0, kBlock, *params);
    engine->triggerVoice (voice, static_cast<float> (velocity) / 127.0f, *params);

    StereoBuffer out;
    int silent = 0;
    for (int b = 0; b < kMaxBlocks; ++b)
    {
        engine->processBlockMulti (busL, busR, buses, 0, kBlock, *params);
        const auto& l = direct ? dirL : mainL;
        const auto& r = direct ? dirR : mainR;
        out.left.insert (out.left.end(), l.begin(), l.end());
        out.right.insert (out.right.end(), r.begin(), r.end());

        bool loud = false;
        for (std::size_t i = 0; i < l.size(); ++i)
            loud = loud || ! (std::fabs (l[i]) < kSilence && std::fabs (r[i]) < kSilence); // NaN counts as loud
        silent = loud ? 0 : silent + 1;
        if (b + 1 >= kMinBlocks && silent >= kSilentBlocks)
            break;
    }
    return out;
}

// ---------------------------------------------------------------------------------------------------------------
// Evaluation (pure: works on already measured voices)

inline std::string formatText (const char* fmt, double a, double b = 0.0, double c = 0.0)
{
    char buf[160];
    std::snprintf (buf, sizeof (buf), fmt, a, b, c);
    return buf;
}

/** Fills relDb, kitOffsetDb and issues from the per-voice metrics. */
inline void evaluateKit (KitAudit& kit)
{
    auto add = [&kit] (Severity s, int voice, const char* metric, std::string text)
    {
        kit.issues.push_back ({ s, voice, metric, std::move (text) });
    };

    if (! kit.source.valid)
    {
        add (Severity::Fail, -1, "xml", "kit rejected by strict validation");
        return;
    }

    std::vector<double> offsets;
    for (int v = 0; v < kNumVoices; ++v)
    {
        const auto vu = static_cast<std::size_t> (v);
        if (kit.voices[vu].rendered)
            offsets.push_back (kit.voices[vu].main[2].r50Db - kRefKickR50Db - kVoiceThresholds[vu].targetVsKickDb);
    }
    kit.kitOffsetDb = median (offsets);
    if (std::fabs (kit.kitOffsetDb) > kKitOffsetWarnDb)
        add (Severity::Warn, -1, "kit", formatText ("kit level %+.1f dB vs library reference (max %.1f)", kit.kitOffsetDb, kKitOffsetWarnDb));

    const bool clipOn = kit.source.snap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::SoftClip))] > 0.5f;
    const double mainFailDb = clipOn ? kMainPeakFailClipDb : 0.0;

    for (int v = 0; v < kNumVoices; ++v)
    {
        auto& a = kit.voices[static_cast<std::size_t> (v)];
        if (! a.rendered)
            continue;
        const auto& t = kVoiceThresholds[static_cast<std::size_t> (v)];
        const auto& m = a.main[2];

        // Hard defects, over every render of the voice.
        int nanInf = a.direct.nanInf;
        double dc = a.direct.dc, cliff = a.direct.cliffDb, mainPeak = kMinDb;
        for (const auto& h : a.main)
        {
            nanInf += h.nanInf;
            dc = std::max (dc, h.dc);
            cliff = std::max (cliff, h.cliffDb);
            mainPeak = std::max (mainPeak, h.peakDb);
        }
        if (nanInf > 0)
            add (Severity::Fail, v, "nan", formatText ("%.0f NaN/Inf samples", nanInf));
        if (dc > kDcFail)
            add (Severity::Fail, v, "dc", formatText ("DC %.4f (max %.3f)", dc, kDcFail));
        else if (dc > kDcWarn)
            add (Severity::Warn, v, "dc", formatText ("DC %.4f (max %.3f)", dc, kDcWarn));
        if (cliff > kCliffFailDb)
            add (Severity::Fail, v, "cliff", formatText ("tail cut by %.1f dB in 4 ms (max %.0f)", cliff, kCliffFailDb));
        if (m.peakDb < kSilentFailDb)
        {
            add (Severity::Fail, v, "silent", formatText ("peak %.1f dBFS at velocity 127", m.peakDb));
            continue; // every other comparison would be noise
        }
        if (mainPeak > mainFailDb)
            add (Severity::Fail, v, "peak", formatText ("Main peak %.2f dBFS (max %.2f)", mainPeak, mainFailDb));
        else if (mainPeak > kMainPeakWarnDb)
            add (Severity::Warn, v, "peak", formatText ("Main peak %.2f dBFS (max %.1f)", mainPeak, kMainPeakWarnDb));
        if (a.direct.peakDb > kDirectPeakFailDb)
            add (Severity::Fail, v, "peak", formatText ("Direct peak %.2f dBFS (max %.1f)", a.direct.peakDb, kDirectPeakFailDb));
        else if (a.direct.peakDb > kDirectPeakWarnDb)
            add (Severity::Warn, v, "peak", formatText ("Direct peak %.2f dBFS (max %.1f)", a.direct.peakDb, kDirectPeakWarnDb));
        if (! (a.main[0].peakDb < a.main[1].peakDb && a.main[1].peakDb < a.main[2].peakDb))
            add (Severity::Fail, v, "vel", formatText ("peak not rising with velocity: %.1f / %.1f / %.1f dBFS",
                                                      a.main[0].peakDb, a.main[1].peakDb, a.main[2].peakDb));

        // Musical balance.
        const double range = m.peakDb - a.main[0].peakDb;
        if (range < kVelRangeMinDb || range > kVelRangeMaxDb)
            add (Severity::Warn, v, "vel", formatText ("velocity range 40-127 %.1f dB (%.0f..%.0f)", range, kVelRangeMinDb, kVelRangeMaxDb));

        a.relDb = m.r50Db - kRefKickR50Db - t.targetVsKickDb - kit.kitOffsetDb;
        if (std::fabs (a.relDb) > t.relTolDb)
            add (Severity::Warn, v, "rel", formatText ("level %+.1f dB vs family (tolerance %.1f)", a.relDb, t.relTolDb));
        if (m.crestDb < t.crestMin || m.crestDb > t.crestMax)
            add (Severity::Warn, v, "crest", formatText ("crest %.1f dB (%.1f..%.1f)", m.crestDb, t.crestMin, t.crestMax));

        const auto band = [&] (const char* key, double value, double lo, double hi)
        {
            if (value < lo || value > hi)
                add (Severity::Warn, v, key, formatText ("energy %.1f %% (%.0f..%.0f)", value, lo, hi));
        };
        band ("sub", m.bands.subPct, t.subMin, t.subMax);
        band ("mid", m.bands.midPct, t.midMin, t.midMax);
        band ("hi",  m.bands.hiPct,  t.hiMin,  t.hiMax);
    }
}

/** Renders and evaluates all kits; one job per kit voice, results stored by index so order never varies. */
inline std::vector<KitAudit> auditKits (std::vector<KitSource> sources, const AuditOptions& opt)
{
    std::vector<KitAudit> audits (sources.size());
    std::vector<SampleSet> samples (sources.size());
    for (std::size_t k = 0; k < sources.size(); ++k)
    {
        audits[k].source = std::move (sources[k]);
        std::vector<int> missing;
        if (audits[k].source.valid)
            samples[k] = loadKitSamples (audits[k].source.snap, missing);
        for (const int v : missing)
            audits[k].issues.push_back ({ Severity::Fail, v, "sample",
                                          "cannot load " + audits[k].source.snap.samplePaths[static_cast<std::size_t> (v)] });
    }

    const std::size_t jobs = audits.size() * static_cast<std::size_t> (kNumVoices);
    std::atomic<std::size_t> next { 0 };
    const auto worker = [&]
    {
        for (std::size_t j = next.fetch_add (1); j < jobs; j = next.fetch_add (1))
        {
            auto& kit = audits[j / static_cast<std::size_t> (kNumVoices)];
            const int v = static_cast<int> (j % static_cast<std::size_t> (kNumVoices));
            if (! kit.source.valid || ((opt.voiceMask >> v) & 1u) == 0u)
                continue;

            const auto& set = samples[j / static_cast<std::size_t> (kNumVoices)];
            auto& out = kit.voices[static_cast<std::size_t> (v)];
            for (std::size_t i = 0; i < kAuditVelocities.size(); ++i)
            {
                const auto buf = renderHit (kit.source.snap, set, v, kAuditVelocities[i], false);
                out.main[i] = analyzeHit (buf.left, buf.right, kAuditSampleRate);
            }
            const auto buf = renderHit (kit.source.snap, set, v, 127, true);
            out.direct = analyzeHit (buf.left, buf.right, kAuditSampleRate);
            out.rendered = true;
        }
    };

    unsigned count = opt.threads != 0 ? opt.threads : std::thread::hardware_concurrency();
    count = std::max (1u, std::min (count, 64u));
    std::vector<std::thread> pool;
    for (unsigned i = 1; i < count; ++i)
        pool.emplace_back (worker);
    worker();
    for (auto& t : pool)
        t.join();

    for (auto& k : audits)
        evaluateKit (k);
    return audits;
}

// ---------------------------------------------------------------------------------------------------------------
// Reports

inline const char* severityName (Severity s) { return s == Severity::Fail ? "FAIL" : s == Severity::Waived ? "WAIVED" : "WARN"; }

/**
 * Turns the WARN issues covered by a manifest <WAIVE> into WAIVED. A waiver never hides a FAIL.
 * Returns the waivers that targeted a kit of this run but matched no WARN (stale waivers).
 */
inline std::vector<Waiver> applyWaivers (std::vector<KitAudit>& audits, const std::vector<Waiver>& waivers)
{
    std::vector<Waiver> stale;
    for (const auto& w : waivers)
    {
        bool kitPresent = false, used = false;
        for (auto& k : audits)
        {
            if (k.source.id != w.kit)
                continue;
            kitPresent = true;
            for (auto& i : k.issues)
                if (i.severity == Severity::Warn && i.metric == w.metric && i.voice == w.voice)
                {
                    i.severity = Severity::Waived;
                    used = true;
                }
        }
        if (kitPresent && ! used)
            stale.push_back (w);
    }
    return stale;
}

inline std::string voiceStatus (const KitAudit& k, int voice)
{
    std::string status = "PASS";
    for (const auto& i : k.issues)
        if (i.voice == voice)
        {
            if (i.severity == Severity::Fail)
                return "FAIL";
            if (i.severity == Severity::Warn || status == "PASS")
                status = i.severity == Severity::Warn ? "WARN" : "WAIVED";
        }
    return status;
}

inline std::string csvQuote (const std::string& s)
{
    std::string out = "\"";
    for (const char c : s)
        out += (c == '"') ? std::string ("\"\"") : std::string (1, c);
    return out + "\"";
}

inline std::string makeCsvReport (const std::vector<KitAudit>& audits)
{
    std::string csv = "kit,genre,voice_index,voice,family,engine,peak40_db,peak80_db,peak127_db,direct_peak_db,rms_db,r50_db,"
                      "crest_db,sub_pct,mid_pct,hi_pct,rel_db,vel_range_db,dc,cliff_db,length_ms,nan_inf,ceiling_samples,"
                      "kit_offset_db,status,issues\n";
    for (const auto& k : audits)
    {
        if (! k.source.valid)
        {
            csv += csvQuote (k.source.name) + "," + csvQuote (k.source.genre) + std::string (23, ',') + "FAIL,xml\n";
            continue;
        }
        for (int v = 0; v < kNumVoices; ++v)
        {
            const auto vu = static_cast<std::size_t> (v);
            const auto& a = k.voices[vu];
            if (! a.rendered)
                continue;
            const auto& m = a.main[2];
            int nanInf = a.direct.nanInf;
            double dc = a.direct.dc, cliff = a.direct.cliffDb;
            for (const auto& h : a.main)
            {
                nanInf += h.nanInf;
                dc = std::max (dc, h.dc);
                cliff = std::max (cliff, h.cliffDb);
            }
            std::string keys;
            for (const auto& i : k.issues)
                if (i.voice == v)
                    keys += (keys.empty() ? "" : ";") + i.metric;

            const auto model = k.source.snap.voiceModel (v);
            char row[512];
            std::snprintf (row, sizeof (row),
                           ",%d,%s,%s,%s,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.6f,%.2f,%.1f,%d,%d,%.2f,",
                           v, kVoiceInfo[vu].name, kVoiceThresholds[vu].family, modelName (model),
                           a.main[0].peakDb, a.main[1].peakDb, m.peakDb, a.direct.peakDb, m.rmsDb, m.r50Db, m.crestDb,
                           m.bands.subPct, m.bands.midPct, m.bands.hiPct, a.relDb, m.peakDb - a.main[0].peakDb, dc, cliff,
                           m.lengthMs, nanInf, m.ceilingSamples, k.kitOffsetDb);
            csv += csvQuote (k.source.name) + "," + csvQuote (k.source.genre) + row + voiceStatus (k, v) + "," + keys + "\n";
        }
    }
    return csv;
}

inline std::string makeMarkdownReport (const std::vector<KitAudit>& audits)
{
    int fails = 0, warns = 0, waived = 0;
    for (const auto& k : audits)
    {
        fails += k.count (Severity::Fail);
        warns += k.count (Severity::Warn);
        waived += k.count (Severity::Waived);
    }

    std::string md = "# Kit audit\n\n" + std::to_string (audits.size()) + " kits · " + std::to_string (fails) + " FAIL · "
                   + std::to_string (warns) + " WARN · " + (waived > 0 ? std::to_string (waived) + " WAIVED · " : std::string())
                   + "48 kHz. Per-family thresholds: see KitThresholds.h.\n\n"
                     "| Kit | Genre | Level (dB) | Kick A r50 | FAIL | WARN |\n| :--- | :--- | ---: | ---: | ---: | ---: |\n";
    for (const auto& k : audits)
    {
        char row[96];
        std::snprintf (row, sizeof (row), " | %+.1f | %.1f | %d | %d |\n", k.kitOffsetDb, k.voices[0].main[2].r50Db,
                       k.count (Severity::Fail), k.count (Severity::Warn));
        md += "| " + k.source.name + " | " + k.source.genre + row;
    }
    for (const auto& k : audits)
    {
        if (k.issues.empty())
            continue;
        md += "\n## " + k.source.name + "\n\n";
        for (const auto severity : { Severity::Fail, Severity::Warn, Severity::Waived })
            for (const auto& i : k.issues)
                if (i.severity == severity)
                    md += std::string ("- **") + severityName (i.severity) + "** `" + i.metric + "` "
                        + (i.voice < 0 ? std::string ("kit") : std::string (kVoiceInfo[static_cast<std::size_t> (i.voice)].name)) + ": " + i.text + "\n";
    }
    return md;
}

inline bool writeTextFile (const std::filesystem::path& path, const std::string& text)
{
    std::ofstream f (path, std::ios::binary | std::ios::trunc);
    f << text;
    return f.good();
}

} // namespace reza::audit
