#pragma once

// Pure helpers behind the engine identity of Neo-Analog v2. No JUCE:
// unit-tested in reza_tests. Which engines a kit uses, the label of the global engine pill, the engine
// tag of a kit and the engine chips of the Preset Browser.

#include "RezaParams.h"

#include <array>
#include <cmath>
#include <cstring>

namespace reza::engineui
{

/** Which of the engines the 16 voices use. */
struct KitEngines
{
    std::array<bool, kNumModels> used {};
    int count = 0;           // number of distinct engines in use
    Model first = Model::MClub; // engine of voice 0

    bool isMixed() const noexcept { return count > 1; }
};

inline void addEngine (KitEngines& k, Model m) noexcept
{
    auto& slot = k.used[static_cast<std::size_t> (m)];
    if (! slot)
    {
        slot = true;
        ++k.count;
    }
}

inline KitEngines kitEngines (const ParamBank& bank) noexcept
{
    KitEngines k;
    k.first = bank.getVoiceModel (0);
    for (int v = 0; v < kNumVoices; ++v)
        addEngine (k, bank.getVoiceModel (v));
    return k;
}

inline KitEngines kitEngines (const KitSnapshot& snap) noexcept
{
    KitEngines k;
    for (int v = 0; v < kNumVoices; ++v)
    {
        Model m = Model::MClub;
        if constexpr (kHasModelParam)
            m = clampModel (static_cast<int> (std::lround (
                snap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::Model))])));
        if (v == 0)
            k.first = m;
        addEngine (k, m);
    }
    return k;
}

/** Text of the global engine pill: the engine when all 16 voices share it, `MIXED` otherwise. */
inline const char* pillLabel (const KitEngines& k) noexcept
{
    return k.isMixed() ? "MIXED" : modelName (k.first);
}

/** Engine tag of a kit (Preset Browser badge, library manifest `engine` attribute): the engine, or `MIX`. */
inline const char* kitEngineTag (const KitEngines& k) noexcept
{
    return k.isMixed() ? "MIX" : modelManifestTag (k.first);
}

/** Badge of the kit selector: `5 ENGINES`, `4 ENGINES`, `1 ENGINE`. */
inline const char* engineCountLabel (const KitEngines& k) noexcept
{
    switch (k.count)
    {
        case 1:  return "1 ENGINE";
        case 2:  return "2 ENGINES";
        case 3:  return "3 ENGINES";
        case 4:  return "4 ENGINES";
        default: return "5 ENGINES";
    }
}

/** Engine chips of the Preset Browser: 0 = ALL, 1..kNumModels = one engine, kNumModels + 1 = MIX. */
inline constexpr int kEngineChipAll = 0;
inline constexpr int kEngineChipMix = kNumModels + 1;
inline constexpr int kNumEngineChips = kNumModels + 2;

inline const char* engineChipLabel (int chip) noexcept
{
    if (chip <= kEngineChipAll)
        return "ALL";
    if (chip >= kEngineChipMix)
        return "MIX";
    return modelName (static_cast<Model> (chip - 1));
}

/** Engine tag a chip filters by (the manifest `engine` attribute): `"club"`, ..., `"reza"`, `"MIX"`. */
inline const char* engineChipTag (int chip) noexcept
{
    if (chip <= kEngineChipAll)
        return "ALL";
    if (chip >= kEngineChipMix)
        return "MIX";
    return modelManifestTag (static_cast<Model> (chip - 1));
}

/** True when a kit with this engine tag (`"club"`, ..., `"reza"`, `"MIX"`) passes the chip. */
inline bool engineChipMatches (int chip, const char* tag) noexcept
{
    if (chip <= kEngineChipAll)
        return true;
    return tag != nullptr && std::strcmp (tag, engineChipTag (chip)) == 0;
}

} // namespace reza::engineui
