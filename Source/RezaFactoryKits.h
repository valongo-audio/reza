#pragma once

// Factory kit bank: thin API over the tables that reza_library_gen
// generates from library/ into build/generated/RezaFactoryLibrary.h.
// Order = order of <KIT> in library/manifest.xml (program order).
// Pure C++17, no JUCE. Not for the audio thread (build() allocates strings).

#include "RezaFactoryLibrary.h"
#include "RezaParams.h"

#include <array>
#include <cstddef>
#include <string_view>

namespace reza::factory_kits
{

static_assert (factory_library::kNumKits >= 1, "the first library kit is the startup kit");

struct FactoryKit
{
    const char* id;        // slug, e.g. "classic-club"
    const char* name;      // display name (kitName)
    const char* genreId;
    const char* genreName;
    const char* engine;    // modelName() of the engine shared by all 16 voices, or "MIX" when the kit mixes engines
    const char* tags;      // "A · B · C · D"
    const char* status;    // "draft" | "curated"
    int bpm;               // suggested tempo, informational
    const factory_library::KitData* data;

    /** Full kit state (values, notes, choke groups, buses, channel and sample paths). */
    KitSnapshot build() const
    {
        KitSnapshot s;
        for (int i = 0; i < kTotalParams; ++i)
            s.values[static_cast<std::size_t> (i)] = data->values[i];
        s.midiNotes = data->midiNotes;
        s.chokeGroups = data->chokeGroups;
        s.outputBuses = data->outputBuses;
        for (std::size_t v = 0; v < s.samplePaths.size(); ++v)
            s.samplePaths[v] = data->samplePaths[v];
        s.midiChannel = data->midiChannel;
        return s;
    }
};

namespace detail
{
inline constexpr std::array<FactoryKit, factory_library::kNumKits> makeAll()
{
    std::array<FactoryKit, factory_library::kNumKits> out {};
    for (std::size_t i = 0; i < out.size(); ++i)
    {
        const auto& d = factory_library::kKits[i];
        out[i] = { d.id, d.name, d.genreId, d.genreName, d.engine, d.tags, d.status, d.bpm, &d };
    }
    return out;
}

inline constexpr std::array<FactoryKit, factory_library::kNumKits> kAll = makeAll();
} // namespace detail

/** Every kit of library/manifest.xml, in program order. */
inline const std::array<FactoryKit, factory_library::kNumKits>& all() noexcept { return detail::kAll; }

/** Looks a kit up by its slug (`"classic-club"`); nullptr if it does not exist. */
inline const FactoryKit* byId (std::string_view id) noexcept
{
    for (const auto& k : detail::kAll)
        if (id == k.id)
            return &k;
    return nullptr;
}

/**
 * Program number of the factory kit that a kit name comes from, also after a randomize ("Titan (Rnd)").
 * Returns `fallback` for any other name (a user kit, "Custom").
 */
inline int programForKitName (std::string_view name, int fallback) noexcept
{
    constexpr std::string_view randomized { " (Rnd)" };
    if (name.size() > randomized.size() && name.substr (name.size() - randomized.size()) == randomized)
        name.remove_suffix (randomized.size());

    for (std::size_t i = 0; i < detail::kAll.size(); ++i)
        if (name == detail::kAll[i].name)
            return static_cast<int> (i);
    return fallback;
}

} // namespace reza::factory_kits

namespace reza::factory_voices
{

/** Factory voice family for a kit slot. Kick A/B, Snare A/B and all three toms share a family. */
inline const char* typeForSlot (int slot) noexcept
{
    static constexpr std::array<const char*, kNumVoices> types {{
        "kick", "snare", "clap", "closed-hat", "open-hat", "tom", "rim", "crash",
        "kick", "snare", "tom", "conga", "cowbell", "ride", "shaker", "tom" }};
    return slot >= 0 && slot < kNumVoices ? types[static_cast<std::size_t> (slot)] : "";
}

/** Representative slot for a factory voice family, used for audibly correct single-voice renders. */
inline int slotForType (std::string_view type) noexcept
{
    for (int slot = 0; slot < kNumVoices; ++slot)
        if (type == typeForSlot (slot))
            return slot;
    return -1;
}

/** One `.rezavoice` of library/voices/ embedded by reza_library_gen. */
struct FactoryVoice
{
    const char* id;      // slug, e.g. "hard-floor-club"
    const char* name;    // display name (the `name` of the XML)
    const char* type;    // "kick", "snare", "closed-hat", ... (folder of library/voices/)
    const char* engine;  // modelName() of the voice engine (see modelManifestTag)
    const char* status;  // "draft" | "curated"
    const factory_library::VoiceData* data;

    /** Full voice sound design (synthesis, Gear, SCULPT and Sample Layer). Allocates; message thread only. */
    VoiceSnapshot build() const
    {
        VoiceSnapshot v;
        v.synthValues = data->synth;
        v.gearValues = data->gear;
        v.sculptValues = data->sculpt;
        v.sampleValues = data->sample;
        v.samplePath = data->samplePath;
        return v;
    }
};

namespace detail
{
inline constexpr std::array<FactoryVoice, factory_library::kNumVoicePresets> makeAll()
{
    std::array<FactoryVoice, factory_library::kNumVoicePresets> out {};
    for (std::size_t i = 0; i < out.size(); ++i)
    {
        const auto& d = factory_library::kVoices[i];
        out[i] = { d.id, d.name, d.type, d.engine, d.status, &d };
    }
    return out;
}

inline constexpr std::array<FactoryVoice, factory_library::kNumVoicePresets> kAll = makeAll();
} // namespace detail

/** Every <VOICE> of library/manifest.xml, in manifest order (grouped by type). */
inline const std::array<FactoryVoice, factory_library::kNumVoicePresets>& all() noexcept { return detail::kAll; }

/** Looks a voice up by its slug; nullptr if it does not exist. */
inline const FactoryVoice* byId (std::string_view id) noexcept
{
    for (const auto& v : detail::kAll)
        if (id == v.id)
            return &v;
    return nullptr;
}

} // namespace reza::factory_voices
