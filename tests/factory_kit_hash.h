#pragma once

// FNV-1a 64-bit fingerprint of a kit (name, every parameter bit pattern, notes, choke groups, buses,
// sample paths, MIDI channel). Used to pin the original factory kits across the library migration.

#include "RezaParams.h"

#include <cstdint>
#include <cstring>
#include <string>

namespace reza::test
{

inline std::uint64_t kitFingerprint (const KitSnapshot& s, const std::string& name)
{
    std::uint64_t h = 1469598103934665603ull;
    const auto byte = [&h] (unsigned char b) { h = (h ^ b) * 1099511628211ull; };
    const auto word = [&byte] (std::uint32_t w) { for (int i = 0; i < 4; ++i) byte (static_cast<unsigned char> (w >> (8 * i))); };
    const auto text = [&byte] (const std::string& t) { for (const char c : t) byte (static_cast<unsigned char> (c)); byte (0); };

    text (name);
    // Master_room_duck is skipped while it is neutral (0), so kits pinned before it keep their fingerprint
    // and any other change still shows; a non-zero Room Duck is hashed like every other value.
    const auto duckIndex = static_cast<std::size_t> (masterParamIndex (MasterParam::RoomDuck));
    // The five per-voice SYN knobs are skipped while they sit at their defaults, for the same reason; a kit
    // that sets one (or any other value) still changes its fingerprint.
    const auto isDefaultSynKnob = [] (std::size_t i, float v)
    {
        if (i >= static_cast<std::size_t> (kNumVoices * kParamsPerVoice))
            return false;
        const auto p = i % static_cast<std::size_t> (kParamsPerVoice);
        return p >= static_cast<std::size_t> (VoiceParam::SynWave) && p <= static_cast<std::size_t> (VoiceParam::SynNoiseGate)
            && v == kVoiceParamDescs[p].defaultVal;
    };
    for (std::size_t i = 0; i < s.values.size(); ++i)
    {
        const float v = s.values[i];
        if ((i == duckIndex && v == 0.0f) || isDefaultSynKnob (i, v))
            continue;
        std::uint32_t bits = 0;
        std::memcpy (&bits, &v, sizeof (bits));
        word (bits);
    }
    for (const int n : s.midiNotes)   word (static_cast<std::uint32_t> (n));
    for (const int c : s.chokeGroups) word (static_cast<std::uint32_t> (c));
    for (const int b : s.outputBuses) word (static_cast<std::uint32_t> (b));
    for (const auto& p : s.samplePaths) text (p);
    word (static_cast<std::uint32_t> (s.midiChannel));
    return h;
}

} // namespace reza::test
