// Standalone CLI WAV audit tool for Reza (pure C++17, zero JUCE dependency).
// Renders single-hit velocity sweeps for all 16 voices x active models
// plus 4/4 full-kit grooves into build/audit/, and reports objective audio metrics.
// `--audit-kits` measures complete kits instead.

#include "../Source/RezaFactoryKits.h"
#include "../Source/RezaParams.h"
#include "../Source/dsp/DrumEngine.h"
#include "audit/EngineDataOverride.h"
#include "audit/HitStat.h"
#include "audit/KitAudit.h"
#include "audit/KitLoudness.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace
{

constexpr int kSampleRate = 48000;

// Engine -> kit used by the multi-voice audit renders: one row per engine. Every voice of the kit is set to
// the row's engine (a no-op on each Init kit, which already uses it in all 16 voices).
struct EngineKit
{
    reza::Model model;
    const char* kitId;
};

constexpr std::array<EngineKit, reza::kNumModels> kEngineKits {{
    { reza::Model::MClub, "init-club" },
    { reza::Model::MWarm, "init-warm" },
    { reza::Model::MSnap, "init-snap" },
    { reza::Model::MPcm, "init-pcm" },
    { reza::Model::MReza, "init-reza" },
}};

reza::KitSnapshot engineKit (reza::Model model)
{
    const char* kitId = "init-club";
    for (const auto& row : kEngineKits)
        if (row.model == model)
            kitId = row.kitId;
    auto snap = reza::factory_kits::byId (kitId)->build();
    for (int v = 0; v < reza::kNumVoices; ++v)
        snap.values[static_cast<std::size_t> (reza::voiceParamIndex (v, reza::VoiceParam::Model))] = static_cast<float> (static_cast<int> (model));
    return snap;
}

struct AuditMetrics
{
    std::string name;
    float peakLin = 0.0f;
    float peakDb = -120.0f;
    float rmsDb = -120.0f;
    float dcOffset = 0.0f;
    float maxDelta = 0.0f;
    int nanInfCount = 0;
    bool hardFail = false;
    bool warn = false;
};

void writeLe16 (std::ofstream& f, std::uint16_t v)
{
    const char buf[2] = {
        static_cast<char> (v & 0xFFu),
        static_cast<char> ((v >> 8) & 0xFFu)
    };
    f.write (buf, 2);
}

void writeLe32 (std::ofstream& f, std::uint32_t v)
{
    const char buf[4] = {
        static_cast<char> (v & 0xFFu),
        static_cast<char> ((v >> 8) & 0xFFu),
        static_cast<char> ((v >> 16) & 0xFFu),
        static_cast<char> ((v >> 24) & 0xFFu)
    };
    f.write (buf, 4);
}

bool writeWavStereo16 (const std::filesystem::path& path,
                       const std::vector<float>& left,
                       const std::vector<float>& right,
                       int sampleRate)
{
    std::ofstream f (path, std::ios::binary);
    if (! f.is_open())
        return false;

    const std::uint32_t numFrames = static_cast<std::uint32_t> (std::min (left.size(), right.size()));
    const std::uint16_t numChannels = 2;
    const std::uint16_t bitsPerSample = 16;
    const std::uint32_t byteRate = static_cast<std::uint32_t> (sampleRate) * numChannels * (bitsPerSample / 8);
    const std::uint16_t blockAlign = numChannels * (bitsPerSample / 8);
    const std::uint32_t dataSize = numFrames * blockAlign;
    const std::uint32_t riffSize = 36u + dataSize;

    f.write ("RIFF", 4);
    writeLe32 (f, riffSize);
    f.write ("WAVE", 4);

    f.write ("fmt ", 4);
    writeLe32 (f, 16u);
    writeLe16 (f, 1u); // PCM
    writeLe16 (f, numChannels);
    writeLe32 (f, static_cast<std::uint32_t> (sampleRate));
    writeLe32 (f, byteRate);
    writeLe16 (f, blockAlign);
    writeLe16 (f, bitsPerSample);

    f.write ("data", 4);
    writeLe32 (f, dataSize);

    for (std::uint32_t i = 0; i < numFrames; ++i)
    {
        const float l = std::clamp (std::isfinite (left[i]) ? left[i] : 0.0f, -1.0f, 1.0f);
        const float r = std::clamp (std::isfinite (right[i]) ? right[i] : 0.0f, -1.0f, 1.0f);
        const auto sL = static_cast<std::int16_t> (std::lround (l * 32767.0f));
        const auto sR = static_cast<std::int16_t> (std::lround (r * 32767.0f));
        writeLe16 (f, static_cast<std::uint16_t> (sL));
        writeLe16 (f, static_cast<std::uint16_t> (sR));
    }

    return f.good();
}

AuditMetrics analyzeBuffer (const std::string& name,
                            const std::vector<float>& left,
                            const std::vector<float>& right)
{
    AuditMetrics m;
    m.name = name;

    const std::size_t n = std::min (left.size(), right.size());
    if (n == 0)
        return m;

    double sumSq = 0.0;
    double sumL = 0.0;
    double sumR = 0.0;
    float prevL = 0.0f;
    float prevR = 0.0f;

    for (std::size_t i = 0; i < n; ++i)
    {
        const float l = left[i];
        const float r = right[i];

        if (! std::isfinite (l))
            ++m.nanInfCount;
        if (! std::isfinite (r))
            ++m.nanInfCount;

        const float sl = std::isfinite (l) ? l : 0.0f;
        const float sr = std::isfinite (r) ? r : 0.0f;

        const float absMax = std::max (std::fabs (sl), std::fabs (sr));
        if (absMax > m.peakLin)
            m.peakLin = absMax;

        sumSq += static_cast<double> (sl) * sl + static_cast<double> (sr) * sr;
        sumL += static_cast<double> (sl);
        sumR += static_cast<double> (sr);

        if (i > 0)
        {
            const float d = std::max (std::fabs (sl - prevL), std::fabs (sr - prevR));
            if (d > m.maxDelta)
                m.maxDelta = d;
        }
        prevL = sl;
        prevR = sr;
    }

    const double rms = std::sqrt (sumSq / (2.0 * static_cast<double> (n)));
    m.peakDb = (m.peakLin > 1.0e-7f) ? (20.0f * std::log10 (m.peakLin)) : -120.0f;
    m.rmsDb  = (rms > 1.0e-7) ? static_cast<float> (20.0 * std::log10 (rms)) : -120.0f;
    m.dcOffset = static_cast<float> (std::max (std::fabs (sumL / static_cast<double> (n)),
                                               std::fabs (sumR / static_cast<double> (n))));

    m.hardFail = (m.nanInfCount > 0) || (m.peakLin > 1.0f);
    m.warn = (! m.hardFail) && (m.dcOffset > 0.005f || m.peakDb < -36.0f);
    return m;
}

AuditMetrics renderVoiceSweep (reza::dsp::DrumEngine& engine,
                               int voiceIdx,
                               reza::Model model,
                               const std::filesystem::path& outDir)
{
    reza::ParamBank params;
    params.applySnapshot (reza::KitSnapshot::makeDefault());
    params.setVoice (voiceIdx, reza::VoiceParam::Model, static_cast<float> (static_cast<int> (model)));
    // Center pan for clean single-voice inspection
    params.setVoice (voiceIdx, reza::VoiceParam::Pan, 0.0f);

    engine.prepare (static_cast<double> (kSampleRate));

    const bool longTail = (voiceIdx == 0 || voiceIdx == 4 || voiceIdx == 7 || voiceIdx == 8 || voiceIdx == 13);
    const int spacingSamples = longTail ? static_cast<int> (kSampleRate * 1.4) : static_cast<int> (kSampleRate * 0.8);
    const int tailSamples    = longTail ? static_cast<int> (kSampleRate * 1.8) : static_cast<int> (kSampleRate * 1.0);

    constexpr std::array<int, 3> kVels {{ 50, 100, 127 }};
    const int totalSamples = spacingSamples * 2 + tailSamples;

    std::vector<float> left (static_cast<std::size_t> (totalSamples), 0.0f);
    std::vector<float> right (static_cast<std::size_t> (totalSamples), 0.0f);

    const int midiNote = params.getMidiNote (voiceIdx);
    for (int i = 0; i < totalSamples; ++i)
    {
        for (int h = 0; h < 3; ++h)
        {
            if (i == h * spacingSamples)
                engine.noteOn (midiNote, static_cast<float> (kVels[static_cast<std::size_t> (h)]) / 127.0f, 1, params);
        }
        engine.processSample (left[static_cast<std::size_t> (i)], right[static_cast<std::size_t> (i)], params);
    }

    const std::string stem = std::string (reza::kVoiceInfo[static_cast<std::size_t> (voiceIdx)].idPrefix)
                             + "_" + reza::modelName (model);
    const auto wavPath = outDir / (stem + ".wav");
    writeWavStereo16 (wavPath, left, right, kSampleRate);
    return analyzeBuffer (stem, left, right);
}

struct GrooveEvent
{
    int step16;   // 0..31 (2 bars of 4/4 in 16th notes)
    int voiceIdx; // 0..15
    int vel;      // 1..127
};

AuditMetrics renderGroove (reza::dsp::DrumEngine& engine,
                           reza::Model model,
                           const std::filesystem::path& outDir)
{
    reza::ParamBank params;
    params.applySnapshot (engineKit (model));

    engine.prepare (static_cast<double> (kSampleRate));

    // 2 bars at 124 BPM -> 32 sixteenth-note steps + 1.2 s tail
    constexpr double kBpm = 124.0;
    const double stepSeconds = 60.0 / (kBpm * 4.0);
    const int stepSamples = static_cast<int> (std::lround (stepSeconds * kSampleRate));
    const int totalSamples = stepSamples * 32 + static_cast<int> (kSampleRate * 1.2);

    // Full-kit 2-bar groove touching all 16 voices across Bank A and Bank B (including OH->CH choke)
    const std::vector<GrooveEvent> events = {
        // Bar 1
        {  0,  0, 122 }, {  0,  7, 102 }, {  0,  3,  88 },
        {  1, 14,  68 },
        {  2,  4,  92 }, {  2, 13,  84 },
        {  3,  6,  76 }, {  3, 14,  74 },
        {  4,  0, 118 }, {  4,  1, 116 }, {  4,  3,  94 },
        {  5, 14,  66 },
        {  6,  3,  72 }, {  6, 12,  82 },
        {  7,  9,  62 }, {  7, 14,  76 },
        {  8,  0, 120 }, {  8,  3,  86 },
        {  9, 11,  88 }, {  9, 14,  68 },
        { 10,  4,  96 }, { 10, 13,  88 },
        { 11,  6,  84 }, { 11, 11,  94 },
        { 12,  0, 118 }, { 12,  1, 120 }, { 12,  2, 108 }, { 12,  3,  92 },
        { 13, 14,  70 },
        { 14,  3,  74 }, { 14, 15,  90 },
        { 15,  8,  92 }, { 15,  9,  68 },

        // Bar 2
        { 16,  0, 124 }, { 16,  3,  90 }, { 16, 13,  92 },
        { 17, 14,  70 },
        { 18,  4,  94 }, { 18, 12,  86 },
        { 19,  6,  80 }, { 19, 11,  90 },
        { 20,  0, 118 }, { 20,  1, 118 }, { 20,  3,  94 },
        { 21, 14,  68 },
        { 22,  3,  70 }, { 22, 13,  86 },
        { 23,  9,  64 }, { 23, 14,  76 },
        { 24,  0, 120 }, { 24,  8, 102 }, { 24,  3,  88 },
        { 25, 11,  92 },
        { 26,  4,  98 }, { 26, 10,  96 },
        { 27, 10, 102 }, { 27,  5,  96 },
        { 28,  0, 118 }, { 28,  1, 122 }, { 28,  2, 112 }, { 28,  3,  92 },
        { 29, 10,  94 }, { 29,  5,  88 },
        { 30,  5, 104 }, { 30,  6,  86 }, { 30, 12,  88 },
        { 31,  1,  96 }, { 31,  9,  92 }, { 31, 15, 100 }
    };

    std::vector<float> left (static_cast<std::size_t> (totalSamples), 0.0f);
    std::vector<float> right (static_cast<std::size_t> (totalSamples), 0.0f);

    std::size_t evIdx = 0;
    for (int i = 0; i < totalSamples; ++i)
    {
        while (evIdx < events.size() && events[evIdx].step16 * stepSamples == i)
        {
            const auto& e = events[evIdx];
            const int note = params.getMidiNote (e.voiceIdx);
            engine.noteOn (note, static_cast<float> (e.vel) / 127.0f, 1, params);
            ++evIdx;
        }
        engine.processSample (left[static_cast<std::size_t> (i)], right[static_cast<std::size_t> (i)], params);
    }

    const std::string stem = std::string ("groove_") + reza::modelName (model);
    const auto wavPath = outDir / (stem + ".wav");
    writeWavStereo16 (wavPath, left, right, kSampleRate);
    return analyzeBuffer (stem, left, right);
}

struct DenseEvent
{
    int step32;   // 0..63 (2 bars of 4/4 in 32nd-note resolution)
    int voiceIdx; // 0..15
    int vel;      // 1..127
};

AuditMetrics renderDenseRoll (reza::dsp::DrumEngine& engine,
                              reza::Model model,
                              const std::filesystem::path& outDir)
{
    reza::ParamBank params;
    params.applySnapshot (engineKit (model));

    engine.prepare (static_cast<double> (kSampleRate));

    // 2 bars at 128 BPM -> 64 thirty-second-note steps + 1.0 s tail (dense MIDI stress audit)
    constexpr double kBpm = 128.0;
    const double step32Seconds = 60.0 / (kBpm * 8.0);
    const int step32Samples = static_cast<int> (std::lround (step32Seconds * kSampleRate));
    const int totalSamples = step32Samples * 64 + static_cast<int> (kSampleRate * 1.0);

    std::vector<DenseEvent> events;
    events.reserve (96);

    // Bar 1: continuous 16th-note closed hats (with open hat chokes) + four-on-the-floor kick + ghost snare 1/32 flams
    for (int s16 = 0; s16 < 16; ++s16)
    {
        const int s32 = s16 * 2;
        if (s16 % 4 == 0)
            events.push_back ({ s32, 0, 122 }); // Kick on beats
        if (s16 == 4 || s16 == 12)
            events.push_back ({ s32, 1, 118 }); // Backbeat snare
        if (s16 == 12)
            events.push_back ({ s32, 2, 108 }); // Layered clap

        // Continuous 16th hats with dynamic velocity accenting and OH -> CH choke
        if (s16 == 6 || s16 == 14)
            events.push_back ({ s32, 4, 96 });
        else
            events.push_back ({ s32, 3, (s16 % 2 == 0) ? 98 : 66 });

        // Rapid 1/32 ghost-note snare ruff into beat 4
        if (s16 == 10 || s16 == 11)
            events.push_back ({ s32 + 1, 1, 48 + (s16 - 10) * 18 });
    }

    // Bar 2: dense 16th hats + full 1/32 crescendo snare roll (steps 32..47) + dense multi-voice tom/kick/snare/perc fill (steps 48..63)
    for (int s32 = 32; s32 < 48; ++s32)
    {
        if (s32 % 8 == 0)
            events.push_back ({ s32, 0, 120 });
        if (s32 % 2 == 0)
            events.push_back ({ s32, 3, (s32 % 4 == 0) ? 96 : 64 });

        // 1/32 snare crescendo roll from vel 38 up to 124
        const int rollPos = s32 - 32;
        const int rollVel = 38 + (rollPos * 86) / 15;
        events.push_back ({ s32, 1, rollVel });
    }

    // Steps 48..63: dense 1/32 fill combining Kick, Snare, Clap, Tom, Perc, Hats, and Cymbal crash at the end
    const std::vector<DenseEvent> fillEvents = {
        { 48, 0, 124 }, { 48, 5, 110 }, { 48, 3, 92 },
        { 49, 1,  68 },
        { 50, 5, 104 }, { 50, 6,  86 },
        { 51, 5,  96 },
        { 52, 0, 118 }, { 52, 1, 116 }, { 52, 2, 106 },
        { 53, 1,  78 },
        { 54, 5, 112 }, { 54, 3,  88 },
        { 55, 5, 102 },
        { 56, 0, 122 }, { 56, 5, 118 }, { 56, 6,  94 },
        { 57, 1,  88 },
        { 58, 1,  98 }, { 58, 3,  90 },
        { 59, 1, 108 },
        { 60, 0, 124 }, { 60, 1, 122 }, { 60, 2, 114 }, { 60, 5, 116 },
        { 61, 1, 112 },
        { 62, 1, 120 }, { 62, 5, 122 },
        { 63, 0, 126 }, { 63, 1, 127 }, { 63, 7, 118 }
    };
    events.insert (events.end(), fillEvents.begin(), fillEvents.end());

    std::sort (events.begin(), events.end(), [] (const DenseEvent& a, const DenseEvent& b)
    {
        return a.step32 < b.step32;
    });

    std::vector<float> left (static_cast<std::size_t> (totalSamples), 0.0f);
    std::vector<float> right (static_cast<std::size_t> (totalSamples), 0.0f);

    std::size_t evIdx = 0;
    for (int i = 0; i < totalSamples; ++i)
    {
        while (evIdx < events.size() && events[evIdx].step32 * step32Samples == i)
        {
            const auto& e = events[evIdx];
            const int note = params.getMidiNote (e.voiceIdx);
            engine.noteOn (note, static_cast<float> (e.vel) / 127.0f, 1, params);
            ++evIdx;
        }
        engine.processSample (left[static_cast<std::size_t> (i)], right[static_cast<std::size_t> (i)], params);
    }

    const std::string stem = std::string ("dense_") + reza::modelName (model);
    const auto wavPath = outDir / (stem + ".wav");
    writeWavStereo16 (wavPath, left, right, kSampleRate);
    return analyzeBuffer (stem, left, right);
}

struct SnareRollAuditResult
{
    AuditMetrics metrics;
    float ghostPeakDb  = -120.0f;
    float mediumPeakDb = -120.0f;
    float accentPeakDb = -120.0f;
    float contrastDb   = 0.0f;
};

SnareRollAuditResult renderSnareRollAudit (reza::dsp::DrumEngine& engine,
                                           reza::Model model,
                                           const std::filesystem::path& outDir)
{
    reza::ParamBank params;
    params.applySnapshot (engineKit (model));

    engine.prepare (static_cast<double> (kSampleRate));

    // 128 BPM -> 32nd note = ~58.59 ms (2813 samples at 48 kHz)
    constexpr double kBpm = 128.0;
    const int step32Samples = static_cast<int> (std::lround ((60.0 / (kBpm * 8.0)) * kSampleRate));
    const int totalSteps32 = 80; // Bar 1 (48 steps): separated tier hits; Bar 2 (32 steps): rapid 1/32 ghost->med->accent roll
    const int totalSamples = step32Samples * totalSteps32 + static_cast<int> (kSampleRate * 0.8);

    struct RollHit { int step32; int vel; int tier; }; // tier: 0 = ghost, 1 = medium, 2 = accent, -1 = roll only
    const std::vector<RollHit> hits = {
        // Separated dynamic tiers (spaced 6 steps = ~350 ms apart so each tier's peak is unmasked)
        {  0,  18, 0 },
        {  6,  25, 0 },
        { 12,  32, 0 },
        { 18,  58, 1 },
        { 24,  66, 1 },
        { 30,  74, 1 },
        { 36, 122, 2 },
        { 42, 127, 2 },
        // Rapid 1/32 snare roll: ghost notes (15-35) -> medium (55-75) -> accents (120-127) -> ghost recovery
        { 48,  16, -1 }, { 49,  20, -1 }, { 50,  24, -1 }, { 51,  28, -1 },
        { 52,  32, -1 }, { 53,  35, -1 }, { 54,  56, -1 }, { 55,  62, -1 },
        { 56,  68, -1 }, { 57,  74, -1 }, { 58, 120, -1 }, { 59, 124, -1 },
        { 60, 126, -1 }, { 61, 127, -1 }, { 63,  20, -1 }, { 64,  24, -1 },
        { 65,  28, -1 }, { 66,  34, -1 }, { 67,  64, -1 }, { 68, 125, -1 },
        { 70,  18, -1 }, { 71,  22, -1 }, { 72,  26, -1 }, { 73,  30, -1 },
        { 74,  60, -1 }, { 75,  72, -1 }, { 76, 122, -1 }, { 77, 127, -1 }
    };

    std::vector<float> left (static_cast<std::size_t> (totalSamples), 0.0f);
    std::vector<float> right (static_cast<std::size_t> (totalSamples), 0.0f);

    const int snareNote = params.getMidiNote (1);
    std::size_t hitIdx = 0;
    for (int i = 0; i < totalSamples; ++i)
    {
        while (hitIdx < hits.size() && hits[hitIdx].step32 * step32Samples == i)
        {
            engine.noteOn (snareNote, static_cast<float> (hits[hitIdx].vel) / 127.0f, 1, params);
            ++hitIdx;
        }
        engine.processSample (left[static_cast<std::size_t> (i)], right[static_cast<std::size_t> (i)], params);
    }

    const int measureWin = std::min (step32Samples * 4, static_cast<int> (kSampleRate * 0.20));
    std::array<double, 3> tierPeakDbSum {{ 0.0, 0.0, 0.0 }};
    std::array<int, 3> tierCount {{ 0, 0, 0 }};
    for (const auto& h : hits)
    {
        if (h.tier < 0 || h.tier > 2)
            continue;
        const int start = h.step32 * step32Samples;
        const int end = std::min (totalSamples, start + measureWin);
        float pk = 0.0f;
        for (int i = start; i < end; ++i)
            pk = std::max (pk, std::max (std::fabs (left[static_cast<std::size_t> (i)]),
                                         std::fabs (right[static_cast<std::size_t> (i)])));
        const double pkDb = (pk > 1.0e-7f) ? (20.0 * std::log10 (static_cast<double> (pk))) : -120.0;
        tierPeakDbSum[static_cast<std::size_t> (h.tier)] += pkDb;
        ++tierCount[static_cast<std::size_t> (h.tier)];
    }

    const std::string stem = std::string ("snare_roll_") + reza::modelName (model);
    writeWavStereo16 (outDir / (stem + ".wav"), left, right, kSampleRate);

    SnareRollAuditResult res;
    res.metrics      = analyzeBuffer (stem, left, right);
    res.ghostPeakDb  = tierCount[0] > 0 ? static_cast<float> (tierPeakDbSum[0] / tierCount[0]) : -120.0f;
    res.mediumPeakDb = tierCount[1] > 0 ? static_cast<float> (tierPeakDbSum[1] / tierCount[1]) : -120.0f;
    res.accentPeakDb = tierCount[2] > 0 ? static_cast<float> (tierPeakDbSum[2] / tierCount[2]) : -120.0f;
    res.contrastDb   = res.accentPeakDb - res.ghostPeakDb;
    // 707: the 8-bit ROM noise alone gives 0.751 on a single hit; 808: 0.6865, accepted.
    // Both limits are 0.80.
    // SYN keeps 0.65: its snare roll measures 0.18, far from the limit.
    const float maxDeltaLimit = (model == reza::Model::MPcm || model == reza::Model::MWarm) ? 0.80f : 0.65f;
    if (res.contrastDb < 16.0f || res.metrics.maxDelta > maxDeltaLimit || res.metrics.dcOffset > 0.005f)
        res.metrics.hardFail = true;
    return res;
}

struct MasterAuditResult
{
    AuditMetrics metrics;
    float peakGrDb = 0.0f;
};

MasterAuditResult renderMasterComparison (reza::dsp::DrumEngine& engine,
                                          const std::string& stem,
                                          float gluePct,
                                          float drivePct,
                                          reza::MasterDriveMode driveMode,
                                          float transPct,
                                          float boomPct,
                                          float tiltPct,
                                          float mixPct,
                                          bool softClip,
                                          const std::filesystem::path& outDir)
{
    reza::ParamBank params;
    params.applySnapshot (reza::factory_kits::byId ("init-club")->build());
    params.setMaster (reza::MasterParam::Glue, gluePct);
    params.setMaster (reza::MasterParam::Drive, drivePct);
    params.setMaster (reza::MasterParam::DriveMode, static_cast<float> (static_cast<int> (driveMode)));
    params.setMaster (reza::MasterParam::Transients, transPct);
    params.setMaster (reza::MasterParam::Boom, boomPct);
    params.setMaster (reza::MasterParam::Tilt, tiltPct);
    params.setMaster (reza::MasterParam::Mix, mixPct);
    params.setMaster (reza::MasterParam::SoftClip, softClip ? 1.0f : 0.0f);
    engine.prepare (static_cast<double> (kSampleRate));

    constexpr double kBpm = 124.0;
    const double stepSeconds = 60.0 / (kBpm * 4.0);
    const int stepSamples = static_cast<int> (std::lround (stepSeconds * kSampleRate));
    const int totalSamples = stepSamples * 32 + static_cast<int> (kSampleRate * 1.2);

    const std::vector<GrooveEvent> events = {
        {  0, 0, 122 }, {  0, 3,  88 }, {  2, 4,  92 }, {  4, 0, 118 }, {  4, 1, 116 }, {  4, 3, 94 },
        {  6, 3,  72 }, {  8, 0, 120 }, {  8, 3,  86 }, { 10, 4,  96 }, { 12, 0, 118 }, { 12, 1, 120 }, { 12, 2, 108 },
        { 16, 0, 124 }, { 16, 3,  90 }, { 18, 4,  94 }, { 20, 0, 118 }, { 20, 1, 118 }, { 20, 3, 94 },
        { 24, 0, 120 }, { 24, 3,  88 }, { 26, 4,  98 }, { 28, 0, 118 }, { 28, 1, 122 }, { 28, 2, 112 },
        { 30, 5, 104 }, { 31, 1,  96 }
    };

    std::vector<float> left (static_cast<std::size_t> (totalSamples), 0.0f);
    std::vector<float> right (static_cast<std::size_t> (totalSamples), 0.0f);

    float maxGr = 0.0f;
    std::size_t evIdx = 0;
    for (int i = 0; i < totalSamples; ++i)
    {
        while (evIdx < events.size() && events[evIdx].step16 * stepSamples == i)
        {
            const auto& e = events[evIdx];
            engine.noteOn (params.getMidiNote (e.voiceIdx), static_cast<float> (e.vel) / 127.0f, 1, params);
            ++evIdx;
        }
        engine.processSample (left[static_cast<std::size_t> (i)], right[static_cast<std::size_t> (i)], params);
        if ((i & 1023) == 1023)
            maxGr = std::max (maxGr, engine.consumeMasterGainReductionDb());
    }
    maxGr = std::max (maxGr, engine.consumeMasterGainReductionDb());

    writeWavStereo16 (outDir / (stem + ".wav"), left, right, kSampleRate);
    return { analyzeBuffer (stem, left, right), maxGr };
}

struct BandBalance
{
    float subPct    = 0.0f; // < 120 Hz
    float lowMidPct = 0.0f; // 120 Hz - 1 kHz
    float hiMidPct  = 0.0f; // 1 - 5 kHz
    float airPct    = 0.0f; // > 5 kHz
};

BandBalance computeBandBalance (const std::vector<float>& mono, int sr)
{
    BandBalance b;
    if (mono.empty() || sr <= 0)
        return b;

    auto cascadeLp = [sr] (const std::vector<float>& in, float fc)
    {
        const float a = 1.0f - std::exp (-reza::dsp::kTwoPi * fc / static_cast<float> (sr));
        std::vector<float> out (in.size(), 0.0f);
        float y1 = 0.0f, y2 = 0.0f;
        for (std::size_t i = 0; i < in.size(); ++i)
        {
            y1 += a * (in[i] - y1);
            y2 += a * (y1 - y2);
            out[i] = y2;
        }
        return out;
    };

    const auto l120 = cascadeLp (mono, 120.0f);
    const auto l1k  = cascadeLp (mono, 1000.0f);
    const auto l5k  = cascadeLp (mono, 5000.0f);

    double eSub = 0.0, eLm = 0.0, eHm = 0.0, eAir = 0.0;
    for (std::size_t i = 0; i < mono.size(); ++i)
    {
        const double s = l120[i];
        const double lm = l1k[i] - l120[i];
        const double hm = l5k[i] - l1k[i];
        const double hi = mono[i] - l5k[i];
        eSub += s * s;
        eLm  += lm * lm;
        eHm  += hm * hm;
        eAir += hi * hi;
    }
    const double tot = eSub + eLm + eHm + eAir + 1.0e-12;
    b.subPct    = static_cast<float> (100.0 * eSub / tot);
    b.lowMidPct = static_cast<float> (100.0 * eLm / tot);
    b.hiMidPct  = static_cast<float> (100.0 * eHm / tot);
    b.airPct    = static_cast<float> (100.0 * eAir / tot);
    return b;
}

struct KickFlamAuditResult
{
    AuditMetrics metrics;
    float singlePeakDb   = -120.0f;
    float singleRmsDb    = -120.0f;
    float singleCrestDb  = 0.0f;
    float flam20BoostDb  = 0.0f;
    float subRetention   = 1.0f;
    BandBalance singleBands;
};

KickFlamAuditResult renderKickFlamAudit (reza::dsp::DrumEngine& engine,
                                         reza::Model model,
                                         const std::filesystem::path& outDir)
{
    reza::ParamBank params;
    params.applySnapshot (engineKit (model));

    params.setVoice (0, reza::VoiceParam::Humanize, 0.0f);
    params.setMaster (reza::MasterParam::Humanize, 0.0f);
    engine.prepare (static_cast<double> (kSampleRate));

    // Layout: [0] single ref hit | [1] 10 ms flam | [2] 18 ms flam | [3] 25 ms flam | [4] 35 ms flam | [5] 20 ms 60->100% flam
    const int slotSamples = static_cast<int> (kSampleRate * 0.60);
    const int totalSamples = slotSamples * 6 + static_cast<int> (kSampleRate * 0.40);
    std::vector<float> left (static_cast<std::size_t> (totalSamples), 0.0f);
    std::vector<float> right (static_cast<std::size_t> (totalSamples), 0.0f);

    struct KickEvt { int samplePos; float vel; };
    const auto msToS = [] (float ms) { return static_cast<int> (std::lround (ms * 0.001f * static_cast<float> (kSampleRate))); };
    const std::vector<KickEvt> evts = {
        { slotSamples * 0,               1.00f },
        { slotSamples * 1,               1.00f }, { slotSamples * 1 + msToS (10.0f), 1.00f },
        { slotSamples * 2,               1.00f }, { slotSamples * 2 + msToS (18.0f), 1.00f },
        { slotSamples * 3,               1.00f }, { slotSamples * 3 + msToS (25.0f), 1.00f },
        { slotSamples * 4,               1.00f }, { slotSamples * 4 + msToS (35.0f), 1.00f },
        { slotSamples * 5,               0.60f }, { slotSamples * 5 + msToS (20.0f), 1.00f }
    };

    const int kickNote = params.getMidiNote (0);
    std::size_t idx = 0;
    for (int i = 0; i < totalSamples; ++i)
    {
        while (idx < evts.size() && evts[idx].samplePos == i)
        {
            engine.noteOn (kickNote, evts[idx].vel, 1, params);
            ++idx;
        }
        engine.processSample (left[static_cast<std::size_t> (i)], right[static_cast<std::size_t> (i)], params);
    }

    const std::string stem = std::string ("kick_flam_") + reza::modelName (model);
    writeWavStereo16 (outDir / (stem + ".wav"), left, right, kSampleRate);

    // Measure single kick (300 ms active window) vs 18 ms flam
    const int measLen = static_cast<int> (kSampleRate * 0.30);
    auto extractMono = [&] (int start, int len)
    {
        std::vector<float> m (static_cast<std::size_t> (len), 0.0f);
        for (int i = 0; i < len && start + i < totalSamples; ++i)
            m[static_cast<std::size_t> (i)] = 0.5f * (left[static_cast<std::size_t> (start + i)]
                                                    + right[static_cast<std::size_t> (start + i)]);
        return m;
    };

    const auto singleMono = extractMono (slotSamples * 0, measLen);
    const auto flamMono   = extractMono (slotSamples * 2, measLen);

    auto peakAndRms = [] (const std::vector<float>& m)
    {
        float pk = 0.0f;
        double sq = 0.0;
        for (float x : m)
        {
            pk = std::max (pk, std::fabs (x));
            sq += static_cast<double> (x) * x;
        }
        const float rms = static_cast<float> (std::sqrt (sq / std::max<double> (1.0, static_cast<double> (m.size()))));
        return std::pair<float, float> { pk, rms };
    };

    auto subEnergy = [] (const std::vector<float>& m)
    {
        const float a = 1.0f - std::exp (-reza::dsp::kTwoPi * 120.0f / static_cast<float> (kSampleRate));
        float y1 = 0.0f, y2 = 0.0f;
        double e = 0.0;
        for (float x : m)
        {
            y1 += a * (x - y1);
            y2 += a * (y1 - y2);
            e += static_cast<double> (y2) * y2;
        }
        return e;
    };

    const auto [sPk, sRms] = peakAndRms (singleMono);
    const auto [fPk, fRms] = peakAndRms (flamMono);
    (void) fRms;
    const double sSub = subEnergy (singleMono);
    const double fSub = subEnergy (flamMono);

    KickFlamAuditResult res;
    res.metrics       = analyzeBuffer (stem, left, right);
    res.singlePeakDb  = (sPk > 1.0e-7f) ? (20.0f * std::log10 (sPk)) : -120.0f;
    res.singleRmsDb   = (sRms > 1.0e-7f) ? (20.0f * std::log10 (sRms)) : -120.0f;
    res.singleCrestDb = res.singlePeakDb - res.singleRmsDb;
    res.flam20BoostDb = 20.0f * std::log10 (std::max (fPk, 1.0e-7f) / std::max (sPk, 1.0e-7f));
    res.subRetention  = static_cast<float> (fSub / std::max (sSub, 1.0e-12));
    res.singleBands   = computeBandBalance (singleMono, kSampleRate);
    if (res.subRetention < 0.95f || res.metrics.maxDelta > 0.50f || res.metrics.dcOffset > 0.005f)
        res.metrics.hardFail = true;
    return res;
}

struct FlamsRatchetsAuditResult
{
    AuditMetrics metrics;
    float panicTailDb = -120.0f;
};

FlamsRatchetsAuditResult renderFlamsAndRatchetsAudit (reza::dsp::DrumEngine& engine,
                                                      reza::Model model,
                                                      const std::filesystem::path& outDir)
{
    reza::ParamBank params;
    params.applySnapshot (engineKit (model));

    // Active L/R Hand Groove humanize for natural ratchets, 16th hats, and flams
    params.setMaster (reza::MasterParam::Humanize, 40.0f);
    engine.prepare (static_cast<double> (kSampleRate));

    struct TimedEvent
    {
        int samplePos;
        int midiNote;  // -1 => MIDI CC Panic
        int ccNumber;
        float vel;
    };

    const auto msToS = [] (double ms) { return static_cast<int> (std::lround (ms * 0.001 * kSampleRate)); };
    constexpr double kBpm = 128.0;
    const double step16Ms = 60000.0 / (kBpm * 4.0); // ~117.19 ms

    std::vector<TimedEvent> evts;
    evts.reserve (128);

    // 2 bars (32 sixteenth steps): ghost notes, 60%->100% flams (8..48 ms), and 2x/4x Note Repeat ratchets
    for (int s16 = 0; s16 < 32; ++s16)
    {
        const double tMs = s16 * step16Ms;

        // Four-on-the-floor kick with 20 ms & 35 ms flams on beats 1.4 and 2.4
        if (s16 % 4 == 0)
        {
            if (s16 == 12)
                evts.push_back ({ msToS (tMs - 20.0), 36, 0, 0.60f });
            if (s16 == 28)
                evts.push_back ({ msToS (tMs - 35.0), 36, 0, 0.60f });
            evts.push_back ({ msToS (tMs), 36, 0, 0.96f });
        }

        // Backbeat snare with 60%->100% flams (10 ms, 24 ms, 42 ms) + ghost notes
        if (s16 == 4)
        {
            evts.push_back ({ msToS (tMs - 10.0), 38, 0, 0.60f });
            evts.push_back ({ msToS (tMs),        38, 0, 1.00f });
        }
        else if (s16 == 12)
        {
            evts.push_back ({ msToS (tMs - 24.0), 38, 0, 0.60f });
            evts.push_back ({ msToS (tMs),        38, 0, 1.00f });
        }
        else if (s16 == 20)
        {
            evts.push_back ({ msToS (tMs - 42.0), 38, 0, 0.60f });
            evts.push_back ({ msToS (tMs),        38, 0, 1.00f });
        }
        else if (s16 == 7 || s16 == 9 || s16 == 15 || s16 == 23)
        {
            evts.push_back ({ msToS (tMs), 38, 0, 0.22f }); // Ghost note
        }

        // 16th-note Closed Hats with L/R Hand Groove + 3x/4x Note Repeat ratchets on steps 14..15 & 26..27
        if (s16 == 14 || s16 == 26)
        {
            for (int r = 0; r < 4; ++r)
                evts.push_back ({ msToS (tMs + r * (step16Ms * 0.25)), 42, 0, 0.52f + 0.12f * static_cast<float> (r) });
        }
        else if (s16 == 15)
        {
            for (int r = 0; r < 3; ++r)
                evts.push_back ({ msToS (tMs + r * (step16Ms / 3.0)), 38, 0, 0.35f + 0.22f * static_cast<float> (r) });
        }
        else if (s16 == 30 || s16 == 31)
        {
            // Rapid 1/64 snare crescendo ratchet into bar end + Crash
            for (int r = 0; r < 4; ++r)
                evts.push_back ({ msToS (tMs + r * (step16Ms * 0.25)), 38, 0, 0.30f + 0.09f * static_cast<float> ((s16 - 30) * 4 + r) });
        }
        else if (s16 == 6 || s16 == 22)
        {
            evts.push_back ({ msToS (tMs), 46, 0, 0.78f }); // Open Hat (choked on next 16th)
        }
        else
        {
            evts.push_back ({ msToS (tMs), 42, 0, (s16 % 2 == 0) ? 0.78f : 0.62f });
        }
    }

    // Final crash + long open hat followed by MIDI CC 123 Panic 180 ms later to verify clean 3 ms fade-out
    const double endMs = 32.0 * step16Ms;
    evts.push_back ({ msToS (endMs), 49, 0, 0.95f });
    evts.push_back ({ msToS (endMs), 46, 0, 0.90f });
    const int panicSample = msToS (endMs + 180.0);
    evts.push_back ({ panicSample, -1, 123, 0.0f });

    std::sort (evts.begin(), evts.end(), [] (const TimedEvent& a, const TimedEvent& b)
    {
        return a.samplePos < b.samplePos;
    });

    const int totalSamples = panicSample + msToS (120.0);
    std::vector<float> left (static_cast<std::size_t> (totalSamples), 0.0f);
    std::vector<float> right (static_cast<std::size_t> (totalSamples), 0.0f);

    std::size_t idx = 0;
    for (int i = 0; i < totalSamples; ++i)
    {
        while (idx < evts.size() && evts[idx].samplePos <= i)
        {
            const auto& e = evts[idx];
            if (e.midiNote < 0)
                engine.handleMidiController (e.ccNumber, 0, 1, params);
            else
                engine.noteOn (e.midiNote, e.vel, 1, params);
            ++idx;
        }
        engine.processSample (left[static_cast<std::size_t> (i)], right[static_cast<std::size_t> (i)], params);
    }

    // Measure residual peak 15 ms after CC 123 Panic
    const int checkStart = std::min (totalSamples, panicSample + msToS (15.0));
    float panicTailPk = 0.0f;
    for (int i = checkStart; i < totalSamples; ++i)
        panicTailPk = std::max (panicTailPk, std::max (std::fabs (left[static_cast<std::size_t> (i)]),
                                                       std::fabs (right[static_cast<std::size_t> (i)])));

    const std::string stem = std::string ("flams_ratchets_") + reza::modelName (model);
    writeWavStereo16 (outDir / (stem + ".wav"), left, right, kSampleRate);

    FlamsRatchetsAuditResult res;
    res.metrics = analyzeBuffer (stem, left, right);
    res.panicTailDb = (panicTailPk > 1.0e-7f) ? (20.0f * std::log10 (panicTailPk)) : -120.0f;
    if (res.panicTailDb > -48.0f || res.metrics.dcOffset > 0.005f)
        res.metrics.hardFail = true;
    return res;
}

struct RoomAuditResult
{
    AuditMetrics metrics;
    float tailRmsDb = -120.0f;
    float stereoWidthPct = 0.0f;
};

RoomAuditResult renderRoomAndBuzzAudit (reza::dsp::DrumEngine& engine,
                                        const char* stem,
                                        float roomSizePct,
                                        float roomDampPct,
                                        float roomHpfHz,
                                        float roomReturnPct,
                                        float snareRoomSendPct,
                                        float clapRoomSendPct,
                                        float tomRoomSendPct,
                                        float snareBuzzPct,
                                        const std::filesystem::path& outDir)
{
    reza::ParamBank params;
    params.applySnapshot (reza::factory_kits::byId ("init-club")->build());
    for (int v = 0; v < reza::kNumVoices; ++v)
        params.setVoice (v, reza::VoiceParam::RoomSend, 0.0f);
    params.setVoice (1,  reza::VoiceParam::RoomSend, snareRoomSendPct);
    params.setVoice (2,  reza::VoiceParam::RoomSend, clapRoomSendPct);
    params.setVoice (5,  reza::VoiceParam::RoomSend, tomRoomSendPct);
    params.setVoice (10, reza::VoiceParam::RoomSend, tomRoomSendPct);
    params.setMaster (reza::MasterParam::Humanize,   0.0f);
    params.setMaster (reza::MasterParam::RoomSize,   roomSizePct);
    params.setMaster (reza::MasterParam::RoomDamp,   roomDampPct);
    params.setMaster (reza::MasterParam::RoomHpf,    roomHpfHz);
    params.setMaster (reza::MasterParam::RoomReturn, roomReturnPct);
    params.setMaster (reza::MasterParam::SnareBuzz,  snareBuzzPct);

    engine.prepare (kSampleRate);

    // 120 BPM groove (1 bar + 1.2 s tail decay window): Kick, Snare, Clap, Toms
    const int stepSamps = kSampleRate / 8; // 16th note at 120 BPM = 125 ms
    const int tailWindowStart = 16 * stepSamps + static_cast<int> (kSampleRate * 0.06);
    const int totalSamples = 16 * stepSamps + static_cast<int> (kSampleRate * 1.20);

    std::vector<float> left (static_cast<std::size_t> (totalSamples), 0.0f);
    std::vector<float> right (static_cast<std::size_t> (totalSamples), 0.0f);

    double tailSq = 0.0;
    int tailCount = 0;
    double midSq = 0.0;
    double sideSq = 0.0;

    for (int i = 0; i < totalSamples; ++i)
    {
        if (i < 16 * stepSamps && (i % stepSamps) == 0)
        {
            const int step = i / stepSamps;
            if (step == 0 || step == 8) engine.noteOn (36, 0.95f, 1, params); // Kick A
            if (step == 4 || step == 12 || step == 15) engine.noteOn (38, 0.92f, 1, params); // Snare A
            if (step == 12 || step == 15) engine.noteOn (39, 0.85f, 1, params); // Clap
            if (step == 10) engine.noteOn (48, 0.85f, 1, params); // High Tom
            if (step == 14) engine.noteOn (45, 0.88f, 1, params); // Low Tom
        }

        float l = 0.0f, r = 0.0f;
        engine.processSample (l, r, params);
        left[static_cast<std::size_t> (i)] = l;
        right[static_cast<std::size_t> (i)] = r;

        const double mid  = 0.5 * (static_cast<double> (l) + static_cast<double> (r));
        const double side = 0.5 * (static_cast<double> (l) - static_cast<double> (r));
        midSq  += mid * mid;
        sideSq += side * side;

        if (i >= tailWindowStart && i < tailWindowStart + static_cast<int> (kSampleRate * 0.45))
        {
            tailSq += static_cast<double> (l) * l + static_cast<double> (r) * r;
            tailCount += 2;
        }
    }

    writeWavStereo16 (outDir / (std::string (stem) + ".wav"), left, right, kSampleRate);

    RoomAuditResult res;
    res.metrics = analyzeBuffer (stem, left, right);
    const double tailRms = (tailCount > 0) ? std::sqrt (tailSq / static_cast<double> (tailCount)) : 0.0;
    res.tailRmsDb = (tailRms > 1.0e-7) ? static_cast<float> (20.0 * std::log10 (tailRms)) : -120.0f;
    res.stereoWidthPct = (midSq > 1.0e-9) ? static_cast<float> (100.0 * std::sqrt (sideSq / midSq)) : 0.0f;
    return res;
}

} // namespace

namespace
{

int printUsage()
{
    std::cerr << "Usage: reza_render [--engine-data <library/engines/<engine>.xml>]... <one of the forms below>\n"
                 "       reza_render\n"
                 "       reza_render --audit-kits <factory|folder|file.rezakit> [--out <dir>] [--strict]\n"
                 "       reza_render --audit-voices <library-or-voices-dir> [--out <dir>] [--strict]\n"
                 "                   [--library <dir>]\n"
                 "       reza_render --kit-loudness <factory|folder|file.rezakit> [--target <LUFS>] [--out <dir>]\n"
                 "       reza_render --render-voices <library-or-voices-dir|file.rezavoice> [--out <dir>]\n"
                 "       reza_render --listen-strips <factory|folder> [--out <dir>]\n"
                 "       reza_render --room-duck-ab <kit.rezakit|folder> [--out <dir>]\n";
    return 2;
}

/** Reads <library>/manifest.xml if it exists; a manifest that is present but invalid is an error (returns false). */
bool loadWaivers (const std::filesystem::path& libraryDir, std::vector<reza::audit::Waiver>& out)
{
    const auto path = libraryDir / "manifest.xml";
    std::error_code ec;
    if (! std::filesystem::is_regular_file (path, ec))
        return true;

    std::ifstream f (path, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    reza::audit::LibraryManifest manifest;
    std::string error = "cannot read file";
    if (! f.good() && ! f.eof())
    {
        std::cerr << path.string() << ": " << error << '\n';
        return false;
    }
    if (! reza::audit::parseLibraryManifest (ss.str(), manifest, error))
    {
        std::cerr << path.string() << ": " << error << '\n';
        return false;
    }
    out = std::move (manifest.waivers);
    return true;
}

/** Kit slot that each library voice type is judged in: the family thresholds of that slot apply. */
int voiceTypeSlot (const std::string& type)
{
    static const std::pair<const char*, int> table[] = {
        { "kick", 0 }, { "snare", 1 }, { "clap", 2 }, { "closed-hat", 3 }, { "open-hat", 4 }, { "tom", 5 }, { "rim", 6 },
        { "crash", 7 }, { "conga", 11 }, { "cowbell", 12 }, { "ride", 13 }, { "shaker", 14 } };
    for (const auto& e : table)
        if (type == e.first)
            return e.second;
    return -1;
}

/** One-voice audit: each .rezavoice goes into its type's slot of Init Club and only that slot is judged. */
int runVoiceAudit (const std::vector<std::string>& args)
{
    using namespace reza::audit;

    std::filesystem::path dir;
    std::filesystem::path outDir = "build/audit";
    bool strict = false;
    for (std::size_t i = 0; i < args.size(); ++i)
    {
        if (args[i] == "--strict")                          strict = true;
        else if (args[i] == "--audit-voices" && i + 1 < args.size()) dir = args[++i];
        else if (args[i] == "--out" && i + 1 < args.size()) outDir = args[++i];
        else return printUsage();
    }
    if (std::filesystem::is_directory (dir / "voices"))
        dir /= "voices";

    const auto* base = reza::factory_kits::byId ("init-club");
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (std::filesystem::recursive_directory_iterator it (dir, ec), end; ! ec && it != end; it.increment (ec))
        if (it->is_regular_file() && it->path().extension() == ".rezavoice")
            files.push_back (it->path());
    std::sort (files.begin(), files.end());
    if (base == nullptr || files.empty())
    {
        std::cerr << "No voices found in '" << dir.string() << "'.\n";
        return 2;
    }

    std::vector<KitSource> sources;
    std::vector<int> slots;
    bool bad = false;
    for (const auto& f : files)
    {
        std::ifstream in (f, std::ios::binary);
        std::ostringstream ss;
        ss << in.rdbuf();
        reza::VoiceSnapshot voice;
        std::string name;
        const int slot = voiceTypeSlot (f.parent_path().filename().string());
        if (slot < 0 || ! reza::deserializeVoiceXml (ss.str(), voice, name))
        {
            std::cerr << f.string() << ": rejected (unknown type folder or invalid XML)\n";
            bad = true;
            continue;
        }
        KitSource s;
        s.id = f.stem().string();
        s.name = name;
        s.genre = f.parent_path().filename().string();
        s.snap = base->build();
        voice.applyToKitSnapshot (s.snap, slot);
        s.valid = true;
        sources.push_back (std::move (s));
        slots.push_back (slot);
    }
    if (bad)
        return 2;

    AuditOptions opt;
    auto audits = auditKits (std::move (sources), opt);
    int fails = 0, warns = 0;
    for (std::size_t k = 0; k < audits.size(); ++k)
    {
        auto& a = audits[k];
        for (int v = 0; v < reza::kNumVoices; ++v)
            if (v != slots[k])
                a.voices[static_cast<std::size_t> (v)].rendered = false;
        a.issues.erase (std::remove_if (a.issues.begin(), a.issues.end(), [&] (const Issue& i) { return i.voice != slots[k]; }), a.issues.end());
        fails += a.count (Severity::Fail);
        warns += a.count (Severity::Warn);
        std::cout << std::left << std::setw (24) << a.source.id << std::right << "  FAIL " << a.count (Severity::Fail)
                  << "  WARN " << a.count (Severity::Warn) << '\n';
        for (const auto& i : a.issues)
            std::cout << "    " << severityName (i.severity) << ' ' << i.metric << ": " << i.text << '\n';
    }
    std::filesystem::create_directories (outDir, ec);
    if (ec || ! writeTextFile (outDir / "voices_report.csv", makeCsvReport (audits))
           || ! writeTextFile (outDir / "voices_report.md", makeMarkdownReport (audits)))
    {
        std::cerr << "Cannot write reports to " << outDir << '\n';
        return 2;
    }
    std::cout << audits.size() << " voices, " << fails << " FAIL, " << warns << " WARN -> " << (outDir / "voices_report.md").string() << '\n';
    return (fails > 0 || (strict && warns > 0)) ? 1 : 0;
}

/** `--listen-strips <factory|folder> [--out <dir>]`: listening strips for the library, in kit program order.
    strips/<slot>.wav = that voice slot of every non-Init kit played in a row (velocity 110, 0.25 s apart);
    patterns/<n>_<kit>.wav = the common kit-loudness pattern (velocity 100); init/<kit>.wav = the same pattern for the
    Init kits (the engine with every control neutral, the bypass to compare against). LISTEN.md indexes everything. */
int runListenStrips (const std::vector<std::string>& args)
{
    using namespace reza;
    using namespace reza::audit;
    namespace fs = std::filesystem;

    std::string spec = "factory";
    fs::path outDir = "build/audit/listen";
    for (std::size_t i = 0; i < args.size(); ++i)
    {
        if (args[i] == "--listen-strips" && i + 1 < args.size())
            spec = args[++i];
        else if (args[i] == "--out" && i + 1 < args.size())
            outDir = args[++i];
        else
            return printUsage();
    }

    const auto kits = collectKits (spec);
    if (kits.empty())
    {
        std::cerr << "No kits found in '" << spec << "'.\n";
        return 2;
    }
    std::error_code ec;
    for (const char* sub : { "strips", "patterns", "init" })
        fs::create_directories (outDir / sub, ec);
    if (ec)
    {
        std::cerr << "Cannot create " << outDir << '\n';
        return 2;
    }

    const auto isInit = [] (const KitSource& k) { return k.id.rfind ("init-", 0) == 0; };
    std::vector<SampleSet> samples (kits.size());
    for (std::size_t k = 0; k < kits.size(); ++k)
    {
        std::vector<int> missing;
        samples[k] = loadKitSamples (kits[k].snap, missing);
    }

    std::ostringstream md;
    md << "# Library listening strips\n\nGenerated with `reza_render --listen-strips " << spec
       << "`. Kit order = program order (Init kits last). Levels are the kit's own (not normalised).\n\n"
       << "## Strips per voice (non-Init kits, in this order)\n\n";
    std::size_t musical = 0;
    for (const auto& k : kits)
        if (! isInit (k))
            md << ++musical << ". " << k.name << '\n';

    md << "\nFile | Voice | Hits\n--- | --- | ---\n";
    constexpr int kRate = 48000;
    constexpr std::size_t kMaxHit = 2 * kRate;
    constexpr std::size_t kFade = 2400;
    for (int v = 0; v < kNumVoices; ++v)
    {
        std::vector<float> l, r;
        for (std::size_t k = 0; k < kits.size(); ++k)
        {
            if (isInit (kits[k]) || ! kits[k].valid)
                continue;
            auto hit = renderHit (kits[k].snap, samples[k], v, 110, false);
            const std::size_t n = std::min ({ hit.left.size(), hit.right.size(), kMaxHit });
            for (std::size_t i = 0; i < n; ++i)
            {
                const float g = i + kFade > n ? static_cast<float> (n - i) / static_cast<float> (kFade) : 1.0f;
                l.push_back (hit.left[i] * g);
                r.push_back (hit.right[i] * g);
            }
            l.resize (l.size() + kRate / 4, 0.0f);
            r.resize (r.size() + kRate / 4, 0.0f);
        }
        std::ostringstream name;
        name << std::setfill ('0') << std::setw (2) << v << '_' << std::string (kVoiceInfo[static_cast<std::size_t> (v)].name);
        std::string stem = name.str();
        std::replace (stem.begin(), stem.end(), ' ', '-');
        const auto path = outDir / "strips" / (stem + ".wav");
        if (! writeWavStereo16 (path, l, r, kRate))
        {
            std::cerr << "Cannot write " << path << '\n';
            return 2;
        }
        md << "strips/" << stem << ".wav | " << kVoiceInfo[static_cast<std::size_t> (v)].name << " | " << musical << '\n';
    }

    md << "\n## `kit-loudness` pattern per kit (128 BPM, 4 bars, velocity 100)\n\n";
    int index = 0;
    for (std::size_t k = 0; k < kits.size(); ++k)
    {
        if (! kits[k].valid)
            continue;
        const auto buf = renderLoudnessPattern (kits[k].snap, samples[k], 100);
        std::string rel;
        if (isInit (kits[k]))
            rel = "init/" + kits[k].id + ".wav";
        else
        {
            std::ostringstream n;
            n << "patterns/" << std::setfill ('0') << std::setw (2) << ++index << '_' << kits[k].id << ".wav";
            rel = n.str();
        }
        if (! writeWavStereo16 (outDir / rel, buf.left, buf.right, kRate))
        {
            std::cerr << "Cannot write " << (outDir / rel) << '\n';
            return 2;
        }
        md << "- `" << rel << "` · " << kits[k].name << " · " << std::fixed << std::setprecision (1)
           << integratedLufs (buf.left, buf.right) << " LUFS" << (isInit (kits[k]) ? " · bypass (motor neutro)" : "") << '\n';
    }

    if (! writeTextFile (outDir / "LISTEN.md", md.str()))
    {
        std::cerr << "Cannot write " << (outDir / "LISTEN.md") << '\n';
        return 2;
    }
    std::cout << kits.size() << " kits -> " << outDir.string() << " (16 strips, patterns, init, LISTEN.md)\n";
    return 0;
}

/**
 * Room Duck A/B pattern: 140 BPM, 4 bars, played by MIDI note so that every slot sharing a note sounds (Kick B
 * on note 36 in Rumble Bunker): kick on the beats, snare and clap on 2 and 4, closed hat on the eighths, open hat on the
 * last eighth of each bar; velocity 110, then a 2 s tail. Main bus only (outputs folded to Main).
 */
reza::audit::StereoBuffer renderRoomDuckPattern (const reza::KitSnapshot& kit, const reza::audit::SampleSet& samples,
                                                  std::vector<float>& blockGainDb)
{
    using namespace reza;
    constexpr int kBlock = 32;
    constexpr double kRate = 48000.0;
    KitSnapshot snap = kit;
    snap.outputBuses.fill (0);
    auto engine = reza::audit::makeAuditEngine();
    auto params = std::make_unique<ParamBank>();
    params->applySnapshot (snap);
    engine->prepare (kRate);
    for (int v = 0; v < kNumVoices; ++v)
        if (samples[static_cast<std::size_t> (v)] != nullptr)
            engine->publishVoiceSample (v, samples[static_cast<std::size_t> (v)]);

    std::array<float, kBlock> blockL {}, blockR {};
    float* busL[1] = { blockL.data() };
    float* busR[1] = { blockR.data() };
    for (int b = 0; b < 75; ++b) // 50 ms so every smoother settles
        engine->processBlockMulti (busL, busR, 1, 0, kBlock, *params);

    const int channel = snap.midiChannel >= 1 ? snap.midiChannel : 1;
    const auto note = [&snap] (int slot) { return snap.midiNotes[static_cast<std::size_t> (slot)]; };
    const int stepFrames = static_cast<int> (std::lround (kRate * 60.0 / 140.0 / 4.0));
    const int steps = 16 * 4;
    const int total = stepFrames * steps + static_cast<int> (kRate * 2.0);
    const float vel = 110.0f / 127.0f;

    reza::audit::StereoBuffer out;
    int nextStep = 0;
    for (int pos = 0; pos < total; pos += kBlock)
    {
        while (nextStep < steps && nextStep * stepFrames < pos + kBlock)
        {
            const int st = nextStep % 16;
            if (st % 4 == 0)             engine->noteOn (note (0), vel, channel, *params); // Kick A (and any slot on its note)
            if (st == 4 || st == 12)     engine->noteOn (note (1), vel, channel, *params); // Snare A
            if (st == 12)                engine->noteOn (note (2), vel, channel, *params); // Clap
            if (st % 2 == 0 && st != 14) engine->noteOn (note (3), vel, channel, *params); // Closed Hat
            if (st == 14)                engine->noteOn (note (4), vel, channel, *params); // Open Hat
            ++nextStep;
        }
        const int n = std::min (kBlock, total - pos);
        engine->processBlockMulti (busL, busR, 1, 0, n, *params);
        blockGainDb.push_back (20.0f * std::log10 (std::max (1.0e-6f, engine->getRoomDuckGain())));
        out.left.insert (out.left.end(), blockL.begin(), blockL.begin() + n);
        out.right.insert (out.right.end(), blockR.begin(), blockR.begin() + n);
    }
    return out;
}

/**
 * `--room-duck-ab <kit.rezakit|folder> [--out <dir>]`: the pattern above rendered with Room Duck at
 * 0, 50 and 100 % and every other value as saved, for an A/B listen of the Kick -> Room sidechain.
 */
int runRoomDuckAb (const std::vector<std::string>& args)
{
    using namespace reza;
    using namespace reza::audit;
    namespace fs = std::filesystem;

    std::string spec;
    fs::path outDir = "build/audit/room_duck";
    for (std::size_t i = 0; i < args.size(); ++i)
    {
        if (args[i] == "--room-duck-ab" && i + 1 < args.size())
            spec = args[++i];
        else if (args[i] == "--out" && i + 1 < args.size())
            outDir = args[++i];
        else
            return printUsage();
    }

    const auto kits = collectKits (spec);
    if (kits.empty())
    {
        std::cerr << "No kits found in '" << spec << "'.\n";
        return 2;
    }
    std::error_code ec;
    fs::create_directories (outDir, ec);
    if (ec)
    {
        std::cerr << "Cannot create " << outDir << '\n';
        return 2;
    }

    for (const auto& kit : kits)
    {
        if (! kit.valid)
            continue;
        std::vector<int> missing;
        const auto samples = loadKitSamples (kit.snap, missing);
        for (const int duck : { 0, 50, 100 })
        {
            KitSnapshot snap = kit.snap;
            snap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::RoomDuck))] = static_cast<float> (duck);
            std::vector<float> gainDb;
            const auto buf = renderRoomDuckPattern (snap, samples, gainDb);
            std::ostringstream name;
            name << kit.id << "_duck" << std::setfill ('0') << std::setw (3) << duck << ".wav";
            if (! writeWavStereo16 (outDir / name.str(), buf.left, buf.right, kSampleRate))
            {
                std::cerr << "Cannot write " << (outDir / name.str()) << '\n';
                return 2;
            }
            std::cout << (outDir / name.str()).string() << "  " << std::fixed << std::setprecision (2)
                      << integratedLufs (buf.left, buf.right) << " LUFS";
            // Mean room gain (dB) over the beat, in eighths of a beat, across bars 2-4 (blocks of 32 frames).
            const double beatBlocks = 48000.0 * 60.0 / 140.0 / 32.0;
            std::array<double, 8> acc {};
            std::array<int, 8> cnt {};
            for (std::size_t b = 0; b < gainDb.size(); ++b)
            {
                const double beatPos = static_cast<double> (b) / beatBlocks;
                if (beatPos < 4.0 || beatPos >= 16.0)
                    continue;
                const auto slot = static_cast<std::size_t> ((beatPos - std::floor (beatPos)) * 8.0);
                acc[slot] += gainDb[b];
                ++cnt[slot];
            }
            std::cout << "  room gain per 1/8 beat:";
            for (std::size_t k = 0; k < 8; ++k)
                std::cout << ' ' << std::setprecision (1) << (cnt[k] > 0 ? acc[k] / cnt[k] : 0.0);
            std::cout << " dB\n";
        }
    }
    return 0;
}

/** Exit code: 0 = no FAIL (no WARN either with --strict), 1 = audit failed, 2 = usage, no kits or I/O error. */
int runKitAudit (const std::vector<std::string>& args)
{
    using namespace reza::audit;

    std::string spec;
    std::filesystem::path outDir = "build/audit";
    std::filesystem::path libraryDir = "library"; // manifest.xml here supplies the <WAIVE> entries
    bool strict = false;
    AuditOptions opt;

    for (std::size_t i = 0; i < args.size(); ++i)
    {
        const std::string& a = args[i];
        const bool hasValue = i + 1 < args.size();
        if (a == "--strict")
            strict = true;
        else if (a == "--audit-kits" && hasValue)
            spec = args[++i];
        else if (a == "--out" && hasValue)
            outDir = args[++i];
        else if (a == "--library" && hasValue)
            libraryDir = args[++i];
        else
            return printUsage();
    }

    auto sources = collectKits (spec);
    if (sources.empty())
    {
        std::cerr << "No kits found in '" << spec << "'.\n";
        return 2;
    }

    std::vector<Waiver> waivers;
    if (! loadWaivers (libraryDir, waivers))
        return 2;

    auto audits = auditKits (std::move (sources), opt);
    const auto stale = applyWaivers (audits, waivers);

    std::error_code ec;
    std::filesystem::create_directories (outDir, ec);
    if (ec || ! writeTextFile (outDir / "kits_report.csv", makeCsvReport (audits))
           || ! writeTextFile (outDir / "kits_report.md", makeMarkdownReport (audits)))
    {
        std::cerr << "Cannot write reports to " << outDir << '\n';
        return 2;
    }

    int fails = 0, warns = 0, waived = 0;
    for (const auto& w : stale)
        std::cout << "    WARN waiver " << w.kit << ' ' << w.metric << (w.voice < 0 ? std::string() : " voice " + std::to_string (w.voice))
                  << " no longer applies: " << w.reason << '\n';
    for (const auto& k : audits)
    {
        fails += k.count (Severity::Fail);
        warns += k.count (Severity::Warn);
        waived += k.count (Severity::Waived);
        std::cout << std::left << std::setw (24) << k.source.name << std::right
                  << " level " << std::showpos << std::fixed << std::setprecision (1) << k.kitOffsetDb << std::noshowpos
                  << " dB  FAIL " << k.count (Severity::Fail) << "  WARN " << k.count (Severity::Warn)
                  << (k.count (Severity::Waived) > 0 ? "  WAIVED " + std::to_string (k.count (Severity::Waived)) : std::string()) << '\n';
        for (const auto& i : k.issues)
            if (i.severity == Severity::Fail)
                std::cout << "    FAIL " << i.metric << ' '
                          << (i.voice < 0 ? "kit" : reza::kVoiceInfo[static_cast<std::size_t> (i.voice)].name) << ": " << i.text << '\n';
    }
    std::cout << audits.size() << " kits, " << fails << " FAIL, " << warns << " WARN"
              << (waived > 0 ? ", " + std::to_string (waived) + " WAIVED" : std::string()) << " -> "
              << (outDir / "kits_report.md").string() << '\n';
    return (fails > 0 || (strict && warns > 0)) ? 1 : 0;
}

/** Loudness of the common pattern per kit. Exit code: 0 = measured, 2 = usage or I/O error. */
int runKitLoudness (const std::vector<std::string>& args)
{
    using namespace reza::audit;
    std::string spec;
    std::filesystem::path outDir = "build/audit";
    double target = -17.5;
    for (std::size_t i = 0; i < args.size(); ++i)
    {
        const bool hasValue = i + 1 < args.size();
        if (args[i] == "--kit-loudness" && hasValue)
            spec = args[++i];
        else if (args[i] == "--target" && hasValue)
            target = std::atof (args[++i].c_str());
        else if (args[i] == "--out" && hasValue)
            outDir = args[++i];
        else
            return printUsage();
    }

    const auto sources = collectKits (spec);
    if (sources.empty())
    {
        std::cerr << "No kits found in '" << spec << "'.\n";
        return 2;
    }

    std::vector<KitLoudness> rows (sources.size());
    std::vector<std::thread> workers;
    std::atomic<std::size_t> next { 0 };
    const unsigned threads = std::max (1u, std::min (std::thread::hardware_concurrency(), static_cast<unsigned> (sources.size())));
    for (unsigned t = 0; t < threads; ++t)
        workers.emplace_back ([&]
        {
            for (std::size_t i = next++; i < sources.size(); i = next++)
                rows[i] = measureKitLoudness (sources[i]);
        });
    for (auto& w : workers)
        w.join();

    std::ostringstream csv;
    csv << "kit,id,lufs_v100,peak_v100_db,lufs_v127,peak_v127_db,delta_v100_lu\n" << std::fixed << std::setprecision (2);
    std::cout << "Pattern: " << kLoudnessPatternBars << " bars at " << kLoudnessPatternBpm << " BPM, target "
              << std::fixed << std::setprecision (1) << target << " LUFS at velocity 100\n"
              << std::left << std::setw (26) << "Kit" << std::right << std::setw (10) << "LUFS 100" << std::setw (10) << "vs target"
              << std::setw (10) << "peak 100" << std::setw (10) << "LUFS 127" << std::setw (10) << "peak 127" << '\n';
    for (const auto& k : rows)
    {
        if (! k.valid)
        {
            std::cout << std::left << std::setw (26) << k.name << "  INVALID\n";
            continue;
        }
        const double delta = k.lufs[0] - target;
        csv << '"' << k.name << "\"," << k.id << ',' << k.lufs[0] << ',' << k.peakDb[0] << ',' << k.lufs[1] << ','
            << k.peakDb[1] << ',' << delta << '\n';
        std::cout << std::left << std::setw (26) << k.name << std::right << std::setprecision (1) << std::setw (10) << k.lufs[0]
                  << std::setw (10) << std::showpos << delta << std::noshowpos << std::setw (10) << k.peakDb[0]
                  << std::setw (10) << k.lufs[1] << std::setw (10) << k.peakDb[1] << '\n';
    }

    std::error_code ec;
    std::filesystem::create_directories (outDir, ec);
    if (ec || ! writeTextFile (outDir / "kit_loudness.csv", csv.str()))
    {
        std::cerr << "Cannot write " << (outDir / "kit_loudness.csv") << '\n';
        return 2;
    }
    std::cout << rows.size() << " kits -> " << (outDir / "kit_loudness.csv").string() << '\n';
    return 0;
}

/**
 * Takes every `--engine-data <file.xml>` out of `args` and loads it into `out`: the renders of this run play
 * that XML instead of the compiled tables of its machine. Notices go to stderr, so stdout matches a compiled run.
 */
bool takeEngineDataArgs (std::vector<std::string>& args, reza::audit::EngineDataOverride& out)
{
    for (std::size_t i = 0; i < args.size();)
    {
        if (args[i] != "--engine-data")
        {
            ++i;
            continue;
        }
        if (i + 1 >= args.size())
        {
            std::cerr << "--engine-data needs a file\n";
            return false;
        }

        const std::string& path = args[i + 1];
        std::ifstream file (path, std::ios::binary);
        std::ostringstream text;
        if (! file || ! (text << file.rdbuf()))
        {
            std::cerr << "--engine-data: cannot read " << path << '\n';
            return false;
        }
        std::string error;
        if (! reza::audit::loadEngineDataXml (text.str(), out, error))
        {
            std::cerr << "--engine-data " << path << ": " << error << '\n';
            return false;
        }
        std::cerr << "engine data from " << path << '\n';
        args.erase (args.begin() + static_cast<std::ptrdiff_t> (i), args.begin() + static_cast<std::ptrdiff_t> (i) + 2);
    }
    return true;
}

/**
 * `--render-voices <library-or-voices-dir|file.rezavoice> [--out <dir>]`: one velocity-127 hit of every voice patch
 * alone in its type slot of Init Club (as `--audit-voices` places it), written to <out>/<voice id>.wav.
 * Engine data overrides (`--engine-data`) apply. Default out dir: build/audit/voices.
 */
int runRenderVoices (const std::vector<std::string>& args)
{
    std::filesystem::path input;
    std::filesystem::path outDir = "build/audit/voices";
    for (std::size_t i = 0; i < args.size(); ++i)
    {
        if (args[i] == "--render-voices" && i + 1 < args.size()) input = args[++i];
        else if (args[i] == "--out" && i + 1 < args.size())      outDir = args[++i];
        else return printUsage();
    }
    if (std::filesystem::is_directory (input / "voices"))
        input /= "voices";

    std::vector<std::filesystem::path> files;
    if (std::filesystem::is_regular_file (input))
        files.push_back (input);
    else
    {
        std::error_code ec;
        for (std::filesystem::recursive_directory_iterator it (input, ec), end; ! ec && it != end; it.increment (ec))
            if (it->is_regular_file() && it->path().extension() == ".rezavoice")
                files.push_back (it->path());
        std::sort (files.begin(), files.end());
    }
    const auto* base = reza::factory_kits::byId ("init-club");
    std::error_code ec;
    std::filesystem::create_directories (outDir, ec);
    if (base == nullptr || files.empty() || ec)
    {
        std::cerr << "No voices found in '" << input.string() << "' or cannot create the output directory.\n";
        return 2;
    }

    reza::dsp::DrumEngine engine;
    reza::audit::applyActiveEngineData (engine);
    for (const auto& f : files)
    {
        std::ifstream in (f, std::ios::binary);
        std::ostringstream ss;
        ss << in.rdbuf();
        reza::VoiceSnapshot voice;
        std::string name;
        const int slot = voiceTypeSlot (f.parent_path().filename().string());
        if (slot < 0 || ! reza::deserializeVoiceXml (ss.str(), voice, name))
        {
            std::cerr << f.string() << ": rejected (unknown type folder or invalid XML)\n";
            return 2;
        }
        auto snap = base->build();
        voice.applyToKitSnapshot (snap, slot);
        reza::ParamBank params;
        params.applySnapshot (snap);
        params.setVoice (slot, reza::VoiceParam::Pan, 0.0f);
        engine.prepare (static_cast<double> (kSampleRate));

        const bool longTail = (slot == 0 || slot == 4 || slot == 7 || slot == 8 || slot == 13);
        const auto total = static_cast<std::size_t> (kSampleRate * (longTail ? 2.0 : 1.2));
        std::vector<float> left (total, 0.0f), right (total, 0.0f);
        engine.noteOn (params.getMidiNote (slot), 1.0f, 1, params);
        for (std::size_t i = 0; i < total; ++i)
            engine.processSample (left[i], right[i], params);
        writeWavStereo16 (outDir / (f.stem().string() + ".wav"), left, right, kSampleRate);
    }
    std::cout << files.size() << " voices -> " << outDir.string() << '\n';
    return 0;
}

} // namespace

int main (int argc, char** argv)
{
    std::vector<std::string> args (argv + 1, argv + argc);
    static reza::audit::EngineDataOverride engineData; // voices point into it for the whole run
    if (! takeEngineDataArgs (args, engineData))
        return 2;
    if (engineData.m909 != nullptr || engineData.m808 != nullptr || engineData.m606 != nullptr || engineData.m707 != nullptr || engineData.mSyn != nullptr)
        reza::audit::activeEngineDataOverride() = &engineData;

    if (! args.empty())
    {
        if (args[0] == "--render-voices")
            return runRenderVoices (args);
        if (std::find (args.begin(), args.end(), "--kit-loudness") != args.end())
            return runKitLoudness (args);
        if (args[0] == "--listen-strips")
            return runListenStrips (args);
        if (args[0] == "--room-duck-ab")
            return runRoomDuckAb (args);
        if (std::find (args.begin(), args.end(), "--audit-voices") != args.end())
            return runVoiceAudit (args);
        return std::find (args.begin(), args.end(), "--audit-kits") != args.end() ? runKitAudit (args) : printUsage();
    }

    const std::filesystem::path outDir = "build/audit";
    std::error_code ec;
    std::filesystem::create_directories (outDir, ec);
    if (ec)
    {
        std::cerr << "Failed to create output directory " << outDir << ": " << ec.message() << '\n';
        return 1;
    }

    reza::dsp::DrumEngine engine;
    reza::audit::applyActiveEngineData (engine);
    std::vector<AuditMetrics> results;
    results.reserve (reza::kNumVoices * reza::kNumModels + reza::kNumModels * 2 + 3);

    for (int v = 0; v < reza::kNumVoices; ++v)
    {
        for (int m = 0; m < reza::kNumModels; ++m)
            results.push_back (renderVoiceSweep (engine, v, static_cast<reza::Model> (m), outDir));
    }

    for (int m = 0; m < reza::kNumModels; ++m)
        results.push_back (renderGroove (engine, static_cast<reza::Model> (m), outDir));

    for (int m = 0; m < reza::kNumModels; ++m)
        results.push_back (renderDenseRoll (engine, static_cast<reza::Model> (m), outDir));

    std::vector<SnareRollAuditResult> snareRollResults;
    for (int m = 0; m < reza::kNumModels; ++m)
    {
        auto srRes = renderSnareRollAudit (engine, static_cast<reza::Model> (m), outDir);
        results.push_back (srRes.metrics);
        snareRollResults.push_back (srRes);
    }

    std::vector<KickFlamAuditResult> kickFlamResults;
    for (int m = 0; m < reza::kNumModels; ++m)
    {
        auto kfRes = renderKickFlamAudit (engine, static_cast<reza::Model> (m), outDir);
        results.push_back (kfRes.metrics);
        kickFlamResults.push_back (kfRes);
    }

    std::vector<FlamsRatchetsAuditResult> flamRatchetResults;
    for (int m = 0; m < reza::kNumModels; ++m)
    {
        auto frRes = renderFlamsAndRatchetsAudit (engine, static_cast<reza::Model> (m), outDir);
        results.push_back (frRes.metrics);
        flamRatchetResults.push_back (frRes);
    }

    struct MasterCase
    {
        const char* stem;
        float glue;
        float drive;
        reza::MasterDriveMode mode;
        float trans;
        float boom;
        float tilt;
        float mix;
        bool clip;
    };
    const std::array<MasterCase, 13> masterCases {{
        { "glue_00",      0.0f,   0.0f, reza::MasterDriveMode::Soft,     0.0f,  0.0f,    0.0f, 100.0f, true  },
        { "glue_50",     50.0f,   0.0f, reza::MasterDriveMode::Soft,     0.0f,  0.0f,    0.0f, 100.0f, true  },
        { "glue_100",   100.0f,   0.0f, reza::MasterDriveMode::Soft,     0.0f,  0.0f,    0.0f, 100.0f, true  },
        { "drive_soft",  15.0f,  85.0f, reza::MasterDriveMode::Soft,     0.0f,  0.0f,    0.0f, 100.0f, true  },
        { "drive_crch",  15.0f,  85.0f, reza::MasterDriveMode::Crunch,   0.0f,  0.0f,    0.0f, 100.0f, true  },
        { "drive_hard",  15.0f,  85.0f, reza::MasterDriveMode::Hard,     0.0f,  0.0f,    0.0f, 100.0f, true  },
        { "trans_tight", 15.0f,  12.0f, reza::MasterDriveMode::Soft,   -80.0f,  0.0f,    0.0f, 100.0f, true  },
        { "trans_punch", 15.0f,  12.0f, reza::MasterDriveMode::Soft,    80.0f,  0.0f,    0.0f, 100.0f, true  },
        { "boom_80",     15.0f,  12.0f, reza::MasterDriveMode::Soft,     0.0f, 80.0f,    0.0f, 100.0f, true  },
        { "tilt_dark",   15.0f,  12.0f, reza::MasterDriveMode::Soft,     0.0f,  0.0f, -100.0f, 100.0f, true  },
        { "tilt_bright", 15.0f,  12.0f, reza::MasterDriveMode::Soft,     0.0f,  0.0f,  100.0f, 100.0f, true  },
        { "mix_50",      80.0f,  80.0f, reza::MasterDriveMode::Hard,    50.0f, 50.0f,    0.0f,  50.0f, true  },
        { "clip_off",    15.0f,  12.0f, reza::MasterDriveMode::Soft,     0.0f,  0.0f,    0.0f, 100.0f, false }
    }};
    std::vector<MasterAuditResult> masterResults;
    for (const auto& mc : masterCases)
    {
        auto r = renderMasterComparison (engine, mc.stem, mc.glue, mc.drive, mc.mode,
                                         mc.trans, mc.boom, mc.tilt, mc.mix, mc.clip, outDir);
        // With Soft Clip off the bus has no ceiling by design (master_clip): going over
        // 0 dBFS is the expected result of this case, so only NaN/Inf fail it.
        if (! mc.clip)
            r.metrics.hardFail = r.metrics.nanInfCount > 0;
        results.push_back (r.metrics);
        masterResults.push_back (r);
    }

    struct RoomCase
    {
        const char* stem;
        float size, damp, hpf, ret, snSend, cpSend, tomSend, buzz;
    };
    const std::array<RoomCase, 4> roomCases {{
        { "room_dry_club",   40.0f, 42.0f, 220.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f },
        { "room_tight_club", 28.0f, 55.0f, 220.0f, 35.0f, 26.0f, 34.0f, 20.0f,  0.0f },
        { "room_plate_club", 78.0f, 25.0f, 260.0f, 55.0f, 42.0f, 50.0f, 32.0f,  0.0f },
        { "snare_buzz_club", 40.0f, 42.0f, 220.0f, 30.0f, 22.0f, 30.0f, 18.0f, 65.0f }
    }};
    std::vector<RoomAuditResult> roomResults;
    for (const auto& rc : roomCases)
    {
        auto rr = renderRoomAndBuzzAudit (engine, rc.stem, rc.size, rc.damp, rc.hpf, rc.ret,
                                          rc.snSend, rc.cpSend, rc.tomSend, rc.buzz, outDir);
        results.push_back (rr.metrics);
        roomResults.push_back (rr);
    }

    // Print clean formatted audit table
    std::cout << "\nReza Audio Audit (" << kSampleRate << " Hz, 16-bit stereo -> " << outDir.string() << "/)\n";
    std::cout << std::string (82, '-') << '\n';
    std::cout << std::left  << std::setw (16) << "Name"
              << std::right << std::setw (11) << "Peak(dBFS)"
              << std::setw (11) << "RMS(dBFS)"
              << std::setw (12) << "DC Offset"
              << std::setw (12) << "MaxDelta"
              << std::setw (9)  << "NaN/Inf"
              << std::setw (11) << "Status" << '\n';
    std::cout << std::string (82, '-') << '\n';

    bool anyFailure = false;
    for (const auto& r : results)
    {
        const char* status = r.hardFail ? "FAIL" : (r.warn ? "WARN" : "PASS");
        if (r.hardFail)
            anyFailure = true;

        std::cout << std::left  << std::setw (16) << r.name
                  << std::right << std::fixed << std::setprecision (2)
                  << std::setw (11) << r.peakDb
                  << std::setw (11) << r.rmsDb
                  << std::setprecision (5)
                  << std::setw (12) << r.dcOffset
                  << std::setprecision (4)
                  << std::setw (12) << r.maxDelta
                  << std::setw (9)  << r.nanInfCount
                  << std::setw (11) << status << '\n';
    }
    std::cout << std::string (82, '-') << '\n';

    if (anyFailure)
    {
        std::cerr << "AUDIT FAILED: NaN/Inf, peak > 0.0 dBFS, or snare roll dynamic/click check failed.\n";
        return 1;
    }

    std::cout << "\nSnare Roll Ghost/Medium/Accent Dynamic Audit:\n";
    for (const auto& sr : snareRollResults)
    {
        std::cout << "  " << std::left << std::setw (15) << sr.metrics.name
                  << "Ghost " << std::fixed << std::setprecision (2) << std::setw (6) << sr.ghostPeakDb << " dBFS"
                  << " | Med " << std::setw (6) << sr.mediumPeakDb << " dBFS"
                  << " | Acc " << std::setw (6) << sr.accentPeakDb << " dBFS"
                  << " | Contrast " << std::setw (5) << sr.contrastDb << " dB"
                  << " | MaxDelta " << std::setprecision (4) << sr.metrics.maxDelta << '\n';
    }

    std::cout << "\nKick Flam 10-35 ms Continuous Re-charge Audit:\n";
    for (const auto& kf : kickFlamResults)
    {
        std::cout << "  " << std::left << std::setw (15) << kf.metrics.name
                  << "1-Hit Peak " << std::fixed << std::setprecision (2) << std::setw (6) << kf.singlePeakDb << " dBFS"
                  << " | Crest " << std::setw (5) << kf.singleCrestDb << " dB"
                  << " | Flam18ms " << std::showpos << std::setw (5) << kf.flam20BoostDb << std::noshowpos << " dB"
                  << " | SubRet " << std::setw (4) << kf.subRetention << "x"
                  << " | Sub/LM/HM/Air " << std::setprecision (1)
                  << kf.singleBands.subPct << "/" << kf.singleBands.lowMidPct << "/"
                  << kf.singleBands.hiMidPct << "/" << kf.singleBands.airPct << "%\n";
    }

    std::cout << "\nFlams (5-50 ms), Ghost Notes, Ratchets & CC123 Panic Audit:\n";
    for (const auto& fr : flamRatchetResults)
    {
        std::cout << "  " << std::left << std::setw (19) << fr.metrics.name
                  << "Peak " << std::fixed << std::setprecision (2) << std::setw (6) << fr.metrics.peakDb << " dBFS"
                  << " | RMS " << std::setw (6) << fr.metrics.rmsDb << " dBFS"
                  << " | MaxDelta " << std::setprecision (4) << fr.metrics.maxDelta
                  << " | Post-CC123 " << std::setprecision (2) << fr.panicTailDb << " dBFS\n";
    }

    std::cout << "\nMasterBus A/B Audit (CLUB groove, peak-hold GR):\n";
    for (const auto& mr : masterResults)
    {
        std::cout << "  " << std::left << std::setw (13) << mr.metrics.name
                  << "Peak " << std::fixed << std::setprecision (2) << std::setw (6) << mr.metrics.peakDb << " dBFS"
                  << " | RMS " << std::setw (6) << mr.metrics.rmsDb << " dBFS"
                  << " | Peak GR -" << mr.peakGrDb << " dB\n";
    }

    std::cout << "\nSpace / Room & Snare Buzz A/B Audit:\n";
    for (const auto& rr : roomResults)
    {
        std::cout << "  " << std::left << std::setw (16) << rr.metrics.name
                  << "Peak " << std::fixed << std::setprecision (2) << std::setw (6) << rr.metrics.peakDb << " dBFS"
                  << " | RMS " << std::setw (6) << rr.metrics.rmsDb << " dBFS"
                  << " | TailRMS " << std::setw (7) << rr.tailRmsDb << " dBFS"
                  << " | Side/Mid " << std::setprecision (1) << std::setw (5) << rr.stereoWidthPct << "%\n";
    }

    std::cout << "AUDIT PASSED (" << results.size() << " WAV files rendered).\n";
    return 0;
}
