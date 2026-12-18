#pragma once

// Offline single-hit WAV (24-bit PCM) renderer for Reza.
// Pure C++17 (zero JUCE dependency). Uses an isolated local DrumEngine instance so
// the live audio thread is never touched or locked.

#include "../RezaParams.h"
#include "DrumEngine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

namespace reza::dsp
{

struct RenderedHit
{
    double sampleRate = 48000.0;
    std::vector<float> left;
    std::vector<float> right;

    bool isValid() const noexcept
    {
        return ! left.empty() && left.size() == right.size();
    }
};

inline RenderedHit renderVoiceHitOffline (const KitSnapshot& kitSnap,
                                          int voiceIndex,
                                          double sampleRate = 48000.0,
                                          float velocity01 = 0.92f,
                                          bool includeMasterBus = true,
                                          std::shared_ptr<const SampleBuffer> preloadedSample = nullptr,
                                          double maxDurationSeconds = 3.5)
{
    RenderedHit result;
    if (voiceIndex < 0 || voiceIndex >= kNumVoices)
        return result;

    const double sr = std::clamp (sampleRate, 44100.0, 96000.0);
    result.sampleRate = sr;

    // Allocate local engine and param bank on heap to avoid large stack frames.
    auto localEngine = std::make_unique<DrumEngine>();
    auto localBank = std::make_unique<ParamBank>();

    KitSnapshot isolatedSnap = kitSnap.isValid() ? kitSnap : KitSnapshot::makeDefault();
    for (int v = 0; v < kNumVoices; ++v)
    {
        isolatedSnap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::Mute))] = (v == voiceIndex) ? 0.0f : 1.0f;
        isolatedSnap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::Solo))] = 0.0f;
        isolatedSnap.outputBuses[static_cast<std::size_t> (v)] = (v == voiceIndex && ! includeMasterBus) ? 1 : 0;
    }

    localBank->applySnapshot (isolatedSnap);
    localEngine->prepare (sr);

    if (preloadedSample != nullptr && ! preloadedSample->isEmpty())
    {
        localEngine->publishVoiceSample (voiceIndex, std::move (preloadedSample));
    }
    else if (! isolatedSnap.samplePaths[static_cast<std::size_t> (voiceIndex)].empty())
    {
        (void) localEngine->loadVoiceSampleFromFile (voiceIndex, isolatedSnap.samplePaths[static_cast<std::size_t> (voiceIndex)]);
    }

    localEngine->triggerVoice (voiceIndex, std::clamp (velocity01, 0.05f, 1.0f), *localBank);

    constexpr int kBlockSize = 512;
    const int maxFrames = std::max (kBlockSize, static_cast<int> (std::lround (sr * std::clamp (maxDurationSeconds, 0.25, 8.0))));
    const int minFrames = static_cast<int> (std::lround (sr * 0.060));
    const int silenceHoldTarget = static_cast<int> (std::lround (sr * 0.040));
    constexpr float kSilenceThreshold = 1.25e-4f; // ~-78 dBFS

    result.left.reserve (static_cast<std::size_t> (maxFrames));
    result.right.reserve (static_cast<std::size_t> (maxFrames));

    std::array<float, kBlockSize> mainL {};
    std::array<float, kBlockSize> mainR {};
    std::array<float, kBlockSize> dirL {};
    std::array<float, kBlockSize> dirR {};
    float* busPtrL[2] = { mainL.data(), dirL.data() };
    float* busPtrR[2] = { mainR.data(), dirR.data() };

    int rendered = 0;
    int silentSamples = 0;
    while (rendered < maxFrames)
    {
        const int todo = std::min (kBlockSize, maxFrames - rendered);
        localEngine->processBlockMulti (busPtrL, busPtrR, includeMasterBus ? 1 : 2, 0, todo, *localBank);

        const float* srcL = includeMasterBus ? mainL.data() : dirL.data();
        const float* srcR = includeMasterBus ? mainR.data() : dirR.data();

        for (int i = 0; i < todo; ++i)
        {
            const float l = std::isfinite (srcL[i]) ? std::clamp (srcL[i], -1.0f, 1.0f) : 0.0f;
            const float r = std::isfinite (srcR[i]) ? std::clamp (srcR[i], -1.0f, 1.0f) : 0.0f;
            result.left.push_back (l);
            result.right.push_back (r);

            if (std::fabs (l) < kSilenceThreshold && std::fabs (r) < kSilenceThreshold)
                ++silentSamples;
            else
                silentSamples = 0;
        }

        rendered += todo;
        if (rendered >= minFrames && silentSamples >= silenceHoldTarget)
            break;
    }

    // Trim trailing silence while keeping a small tail + smooth fade-out.
    const int total = static_cast<int> (result.left.size());
    int lastAudible = 0;
    for (int i = total - 1; i >= 0; --i)
    {
        const auto iu = static_cast<std::size_t> (i);
        if (std::fabs (result.left[iu]) >= 1.0e-4f || std::fabs (result.right[iu]) >= 1.0e-4f)
        {
            lastAudible = i;
            break;
        }
    }

    const int minExportFrames = std::min (total, static_cast<int> (std::lround (sr * 0.025)));
    const int tailPad = static_cast<int> (std::lround (sr * 0.012));
    const int trimmedSize = std::clamp (lastAudible + 1 + tailPad, minExportFrames, total);
    result.left.resize (static_cast<std::size_t> (trimmedSize));
    result.right.resize (static_cast<std::size_t> (trimmedSize));

    const int fadeSamples = std::min (trimmedSize, static_cast<int> (std::lround (sr * 0.005)));
    for (int i = 0; i < fadeSamples; ++i)
    {
        const float g = static_cast<float> (fadeSamples - 1 - i) / static_cast<float> (std::max (1, fadeSamples));
        const std::size_t idx = static_cast<std::size_t> (trimmedSize - fadeSamples + i);
        result.left[idx] *= g;
        result.right[idx] *= g;
    }

    return result;
}

inline bool writeWavStereo24 (const std::filesystem::path& path, const RenderedHit& hit)
{
    if (! hit.isValid())
        return false;

    std::ofstream f (path, std::ios::binary | std::ios::trunc);
    if (! f.is_open())
        return false;

    const auto writeLe16 = [&] (std::uint16_t v)
    {
        const char buf[2] = {
            static_cast<char> (v & 0xFFu),
            static_cast<char> ((v >> 8) & 0xFFu)
        };
        f.write (buf, 2);
    };

    const auto writeLe32 = [&] (std::uint32_t v)
    {
        const char buf[4] = {
            static_cast<char> (v & 0xFFu),
            static_cast<char> ((v >> 8) & 0xFFu),
            static_cast<char> ((v >> 16) & 0xFFu),
            static_cast<char> ((v >> 24) & 0xFFu)
        };
        f.write (buf, 4);
    };

    const auto writePcm24 = [&] (float sample)
    {
        const float clamped = std::isfinite (sample) ? std::clamp (sample, -1.0f, 1.0f) : 0.0f;
        const std::int32_t scaled = static_cast<std::int32_t> (std::lround (static_cast<double> (clamped) * 8388607.0));
        const std::uint32_t u = static_cast<std::uint32_t> (std::clamp<std::int32_t> (scaled, -8388608, 8388607));
        const char buf[3] = {
            static_cast<char> (u & 0xFFu),
            static_cast<char> ((u >> 8) & 0xFFu),
            static_cast<char> ((u >> 16) & 0xFFu)
        };
        f.write (buf, 3);
    };

    const std::uint32_t sampleRateInt = static_cast<std::uint32_t> (std::lround (hit.sampleRate));
    const std::uint32_t numFrames = static_cast<std::uint32_t> (hit.left.size());
    constexpr std::uint16_t numChannels = 2;
    constexpr std::uint16_t bitsPerSample = 24;
    const std::uint16_t blockAlign = numChannels * (bitsPerSample / 8);
    const std::uint32_t byteRate = sampleRateInt * blockAlign;
    const std::uint32_t dataSize = numFrames * blockAlign;
    const std::uint32_t riffSize = 36u + dataSize;

    f.write ("RIFF", 4);
    writeLe32 (riffSize);
    f.write ("WAVE", 4);

    f.write ("fmt ", 4);
    writeLe32 (16u);
    writeLe16 (1u); // PCM
    writeLe16 (numChannels);
    writeLe32 (sampleRateInt);
    writeLe32 (byteRate);
    writeLe16 (blockAlign);
    writeLe16 (bitsPerSample);

    f.write ("data", 4);
    writeLe32 (dataSize);

    for (std::uint32_t i = 0; i < numFrames; ++i)
    {
        writePcm24 (hit.left[i]);
        writePcm24 (hit.right[i]);
    }

    return f.good();
}

} // namespace reza::dsp
