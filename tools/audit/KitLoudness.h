#pragma once

// Kit loudness meter: integrated loudness (ITU-R BS.1770, gated) and sample peak of one
// fixed 4-bar pattern played through the Main bus of each kit, so that kits can be compared by how loud they
// sound and not only by their peaks.

#include "KitAudit.h"
#include "EngineDataOverride.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <vector>

namespace reza::audit
{

inline constexpr double kLoudnessPatternBpm = 128.0;
inline constexpr int kLoudnessPatternBars = 4;
inline constexpr double kLoudnessTailSeconds = 2.0;

/** Integrated loudness in LUFS of a 48 kHz stereo signal (K-weighting, 400 ms blocks, -70 LUFS / -10 LU gates). */
inline double integratedLufs (const std::vector<float>& left, const std::vector<float>& right)
{
    struct Biquad
    {
        double b0, b1, b2, a1, a2, z1 = 0.0, z2 = 0.0;
        double process (double x) noexcept
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };
    // BS.1770-4 K-weighting at 48 kHz: high shelf (+4 dB) followed by the RLB high-pass.
    const Biquad shelf { 1.53512485958697, -2.69169618940638, 1.19839281085285, -1.69065929318241, 0.73248077421585 };
    const Biquad rlb { 1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621 };

    const std::size_t n = std::min (left.size(), right.size());
    std::vector<double> energy (n);
    Biquad sl = shelf, hl = rlb, sr = shelf, hr = rlb;
    for (std::size_t i = 0; i < n; ++i)
    {
        const double l = hl.process (sl.process (left[i]));
        const double r = hr.process (sr.process (right[i]));
        energy[i] = l * l + r * r;
    }

    constexpr std::size_t kBlock = 19200; // 400 ms
    constexpr std::size_t kHop = 4800;    // 75 % overlap
    std::vector<double> blocks;
    for (std::size_t start = 0; start + kBlock <= n; start += kHop)
    {
        double sum = 0.0;
        for (std::size_t i = start; i < start + kBlock; ++i)
            sum += energy[i];
        blocks.push_back (sum / static_cast<double> (kBlock));
    }

    const auto lufs = [] (double meanSquare) { return -0.691 + 10.0 * std::log10 (std::max (meanSquare, 1.0e-20)); };
    const auto gatedMean = [&] (double gateLufs, double& out)
    {
        double sum = 0.0;
        int count = 0;
        for (double b : blocks)
            if (lufs (b) > gateLufs)
            {
                sum += b;
                ++count;
            }
        out = count > 0 ? sum / count : 0.0;
        return count > 0;
    };

    double absMean = 0.0;
    if (! gatedMean (-70.0, absMean))
        return -120.0;
    double relMean = 0.0;
    if (! gatedMean (std::max (-70.0, lufs (absMean) - 10.0), relMean))
        return -120.0;
    return lufs (relMean);
}

/** Renders the common pattern through the Main bus: Kick A on beats, Snare A on 2 and 4, Clap on 4,
    Closed Hat on eighths and Open Hat on the last eighth of each bar, all at one velocity. */
inline StereoBuffer renderLoudnessPattern (const KitSnapshot& kit, const SampleSet& samples, int velocity)
{
    constexpr int kBlock = 32;
    constexpr int kPrerollBlocks = 75; // 50 ms so every parameter smoother settles

    KitSnapshot snap = kit;
    snap.outputBuses.fill (0);

    auto engine = makeAuditEngine();
    auto params = std::make_unique<ParamBank>();
    params->applySnapshot (snap);
    engine->prepare (kAuditSampleRate);
    for (int v = 0; v < kNumVoices; ++v)
        if (samples[static_cast<std::size_t> (v)] != nullptr)
            engine->publishVoiceSample (v, samples[static_cast<std::size_t> (v)]);

    std::array<float, kBlock> blockL {}, blockR {};
    float* busL[1] = { blockL.data() };
    float* busR[1] = { blockR.data() };
    for (int b = 0; b < kPrerollBlocks; ++b)
        engine->processBlockMulti (busL, busR, 1, 0, kBlock, *params);

    const int stepFrames = static_cast<int> (std::lround (kAuditSampleRate * 60.0 / kLoudnessPatternBpm / 4.0));
    const int steps = 16 * kLoudnessPatternBars;
    const int total = stepFrames * steps + static_cast<int> (kAuditSampleRate * kLoudnessTailSeconds);
    const float vel = static_cast<float> (velocity) / 127.0f;

    StereoBuffer out;
    out.left.reserve (static_cast<std::size_t> (total));
    out.right.reserve (static_cast<std::size_t> (total));
    int nextStep = 0;
    for (int pos = 0; pos < total; pos += kBlock)
    {
        // Hits are quantised to the 32-frame block (0.67 ms), the same for every kit.
        while (nextStep < steps && nextStep * stepFrames < pos + kBlock)
        {
            const int s = nextStep % 16;
            if (s % 4 == 0)            engine->triggerVoice (0, vel, *params); // Kick A
            if (s == 4 || s == 12)     engine->triggerVoice (1, vel, *params); // Snare A
            if (s == 12)               engine->triggerVoice (2, vel, *params); // Clap
            if (s % 2 == 0 && s != 14) engine->triggerVoice (3, vel, *params); // Closed Hat
            if (s == 14)               engine->triggerVoice (4, vel, *params); // Open Hat
            ++nextStep;
        }
        engine->processBlockMulti (busL, busR, 1, 0, kBlock, *params);
        out.left.insert (out.left.end(), blockL.begin(), blockL.end());
        out.right.insert (out.right.end(), blockR.begin(), blockR.end());
    }
    return out;
}

struct KitLoudness
{
    std::string name;
    std::string id;
    bool valid = false;
    std::array<double, 2> lufs { -120.0, -120.0 };   // velocity 100 / 127
    std::array<double, 2> peakDb { -120.0, -120.0 }; // velocity 100 / 127
};

inline constexpr std::array<int, 2> kLoudnessVelocities { 100, 127 };

inline KitLoudness measureKitLoudness (const KitSource& src)
{
    KitLoudness k;
    k.name = src.name;
    k.id = src.id;
    k.valid = src.valid;
    if (! src.valid)
        return k;

    std::vector<int> missing;
    const SampleSet samples = loadKitSamples (src.snap, missing);
    for (std::size_t i = 0; i < kLoudnessVelocities.size(); ++i)
    {
        const auto buf = renderLoudnessPattern (src.snap, samples, kLoudnessVelocities[i]);
        float peak = 0.0f;
        for (std::size_t s = 0; s < buf.left.size(); ++s)
            peak = std::max ({ peak, std::fabs (buf.left[s]), std::fabs (buf.right[s]) });
        k.lufs[i] = integratedLufs (buf.left, buf.right);
        k.peakDb[i] = peak > 1.0e-6f ? 20.0 * std::log10 (static_cast<double> (peak)) : -120.0;
    }
    return k;
}

} // namespace reza::audit
