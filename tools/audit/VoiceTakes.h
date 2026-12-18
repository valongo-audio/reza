#pragma once

// Neutral single-voice takes: renders separated hits of one voice of one engine, dry and with every control at its
// neutral position, as mono buffers for the benches and tests. Pure C++17, no JUCE. Nothing here changes the sound.

#include "EngineDataOverride.h"

#include "RezaParams.h"
#include "dsp/DrumEngine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

namespace reza::audit
{

inline constexpr double kVoiceTakeSampleRate = 48000.0;

/** Voices with a long tail (kicks, open hat, crash, ride) get a longer gap between separated hits. */
inline constexpr bool hasLongTail (int voice) noexcept
{
    return voice == 0 || voice == 4 || voice == 7 || voice == 8 || voice == 13;
}

/**
 * Renders `takes` separated hits of `voice` on a synthetic kit with `model` on all 16 voices,
 * voice controls at neutral 50 (Tune 0, Decay/Tone/Punch 50, Drive/Filter/Pan/Humanize/RoomSend 0),
 * optional per-voice parameter overrides applied on top of neutral 50,
 * neutral MasterBus, Direct output, 48 kHz, velocity 127, summed to mono.
 */
inline std::vector<std::vector<float>> renderVoiceTakes (int voice, Model model,
                                                         const std::vector<std::pair<VoiceParam, float>>& overrides,
                                                         int takes)
{
    auto engine = makeAuditEngine();
    auto params = std::make_unique<ParamBank>();

    KitSnapshot snap = KitSnapshot::makeDefault();
    snap.outputBuses.fill (0);
    snap.outputBuses[static_cast<std::size_t> (voice)] = 1;
    params->applySnapshot (snap);

    for (int v = 0; v < kNumVoices; ++v)
    {
        params->setVoice (v, VoiceParam::Model, static_cast<float> (static_cast<int> (model)));
        params->setVoice (v, VoiceParam::Tune, 0.0f);
        params->setVoice (v, VoiceParam::Decay, 50.0f);
        params->setVoice (v, VoiceParam::Tone, 50.0f);
        params->setVoice (v, VoiceParam::Punch, 50.0f);
        params->setVoice (v, VoiceParam::Drive, 0.0f);
        params->setVoice (v, VoiceParam::Filter, 0.0f);
        params->setVoice (v, VoiceParam::Volume, 0.0f);
        params->setVoice (v, VoiceParam::Pan, 0.0f);
        params->setVoice (v, VoiceParam::Humanize, 0.0f);
        params->setVoice (v, VoiceParam::RoomSend, 0.0f);
        params->setVoice (v, VoiceParam::SampleMix, 0.0f);
    }
    for (const auto& [param, value] : overrides)
        params->setVoice (voice, param, value);

    params->setMaster (MasterParam::Glue, 0.0f);
    params->setMaster (MasterParam::Drive, 0.0f);
    params->setMaster (MasterParam::Transients, 0.0f);
    params->setMaster (MasterParam::Boom, 0.0f);
    params->setMaster (MasterParam::Tilt, 0.0f);
    params->setMaster (MasterParam::Mix, 100.0f);
    params->setMaster (MasterParam::SoftClip, 0.0f);
    params->setMaster (MasterParam::Output, 0.0f);
    params->setMaster (MasterParam::Humanize, 0.0f);
    params->setMaster (MasterParam::RoomReturn, 0.0f);
    params->setMaster (MasterParam::SnareBuzz, 0.0f);

    engine->prepare (kVoiceTakeSampleRate);

    constexpr int kBlock = 256;
    auto renderMono = [&] (int frames, std::vector<float>& dst)
    {
        std::array<float, kBlock> mainL {}, mainR {}, dirL {}, dirR {};
        float* busL[2] = { mainL.data(), dirL.data() };
        float* busR[2] = { mainR.data(), dirR.data() };
        while (frames > 0)
        {
            const int n = std::min (frames, kBlock);
            engine->processBlockMulti (busL, busR, 2, 0, n, *params);
            for (int i = 0; i < n; ++i)
                dst.push_back (0.5f * (dirL[static_cast<std::size_t> (i)] + dirR[static_cast<std::size_t> (i)]));
            frames -= n;
        }
    };

    // Settle smoothers for 100 ms.
    std::vector<float> sink;
    renderMono (static_cast<int> (kVoiceTakeSampleRate * 0.1), sink);

    const double gapSec = hasLongTail (voice) ? 1.4 : 0.8;
    const int gapFrames = static_cast<int> (std::lround (kVoiceTakeSampleRate * gapSec));

    std::vector<std::vector<float>> out;
    out.reserve (static_cast<std::size_t> (takes));
    for (int t = 0; t < takes; ++t)
    {
        std::vector<float> buf;
        buf.reserve (static_cast<std::size_t> (gapFrames));
        engine->triggerVoice (voice, 1.0f, *params);
        renderMono (gapFrames, buf);
        out.push_back (std::move (buf));
    }
    return out;
}

} // namespace reza::audit
