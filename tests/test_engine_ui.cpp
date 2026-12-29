#include "check.h"
#include "RezaEngineUi.h"
#include "RezaFactoryKits.h"

#include <cstring>

using namespace reza;

// Engine identity of Neo-Analog v2: the global engine pill, the engine tag of a
// kit and the engine chips of the Preset Browser.

TEST (engineui_uniform_kit_shows_its_engine)
{
    ParamBank bank;
    for (int m = 0; m < kNumModels; ++m)
    {
        for (int v = 0; v < kNumVoices; ++v)
            bank.setVoice (v, VoiceParam::Model, static_cast<float> (m));
        const auto k = engineui::kitEngines (bank);
        CHECK (! k.isMixed());
        CHECK (k.count == 1);
        CHECK (std::strcmp (engineui::pillLabel (k), modelName (static_cast<Model> (m))) == 0);
        CHECK (std::strcmp (engineui::kitEngineTag (k), modelManifestTag (static_cast<Model> (m))) == 0);
        CHECK (std::strcmp (engineui::engineCountLabel (k), "1 ENGINE") == 0);
    }
}

TEST (engineui_mixed_kit_counts_distinct_engines)
{
    ParamBank bank;
    for (int v = 0; v < kNumVoices; ++v)
        bank.setVoice (v, VoiceParam::Model, static_cast<float> (v % kNumModels));
    auto k = engineui::kitEngines (bank);
    CHECK (k.isMixed());
    CHECK (k.count == kNumModels);
    CHECK (std::strcmp (engineui::pillLabel (k), "MIXED") == 0);
    CHECK (std::strcmp (engineui::kitEngineTag (k), "MIX") == 0);
    CHECK (std::strcmp (engineui::engineCountLabel (k), "5 ENGINES") == 0);

    // Four distinct engines
    for (int v = 0; v < kNumVoices; ++v)
        bank.setVoice (v, VoiceParam::Model, static_cast<float> (v % 4));
    k = engineui::kitEngines (bank);
    CHECK (k.count == 4);
    CHECK (std::strcmp (engineui::engineCountLabel (k), "4 ENGINES") == 0);

    // One voice on another engine is already "mixed", with two engines
    for (int v = 0; v < kNumVoices; ++v)
        bank.setVoice (v, VoiceParam::Model, 0.0f);
    bank.setVoice (7, VoiceParam::Model, 2.0f);
    k = engineui::kitEngines (bank);
    CHECK (k.isMixed());
    CHECK (k.count == 2);
    CHECK (k.used[0] && k.used[2] && ! k.used[1] && ! k.used[3]);
    CHECK (std::strcmp (engineui::engineCountLabel (k), "2 ENGINES") == 0);
}

TEST (engineui_snapshot_and_bank_agree)
{
    auto snap = KitSnapshot::makeDefault();
    for (int v = 0; v < kNumVoices; ++v)
        snap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::Model))] = static_cast<float> (v % 3);
    const auto k = engineui::kitEngines (snap);
    CHECK (k.count == 3);
    CHECK (k.first == Model::MClub);
    CHECK (std::strcmp (engineui::kitEngineTag (k), "MIX") == 0);
}

TEST (engineui_chips_filter_by_engine_tag)
{
    CHECK (engineui::kNumEngineChips == 7); // ALL | CLUB | WARM | PCM | SNAP | REZA | MIX
    CHECK (std::strcmp (engineui::engineChipLabel (engineui::kEngineChipAll), "ALL") == 0);
    CHECK (std::strcmp (engineui::engineChipLabel (1), "CLUB") == 0);
    CHECK (std::strcmp (engineui::engineChipLabel (2), "WARM") == 0);
    CHECK (std::strcmp (engineui::engineChipLabel (3), "PCM") == 0);
    CHECK (std::strcmp (engineui::engineChipLabel (4), "SNAP") == 0);
    CHECK (std::strcmp (engineui::engineChipLabel (5), "REZA") == 0 && std::strcmp (engineui::engineChipTag (5), "reza") == 0);
    CHECK (engineui::engineChipMatches (5, "reza") && ! engineui::engineChipMatches (5, "pcm") && ! engineui::engineChipMatches (4, "reza"));
    CHECK (std::strcmp (engineui::engineChipLabel (engineui::kEngineChipMix), "MIX") == 0);

    CHECK (engineui::engineChipMatches (engineui::kEngineChipAll, "warm"));
    CHECK (engineui::engineChipMatches (engineui::kEngineChipAll, "MIX"));
    CHECK (engineui::engineChipMatches (2, "warm"));
    CHECK (! engineui::engineChipMatches (2, "club"));
    CHECK (! engineui::engineChipMatches (2, "MIX"));
    CHECK (engineui::engineChipMatches (engineui::kEngineChipMix, "MIX"));
    CHECK (! engineui::engineChipMatches (engineui::kEngineChipMix, "pcm"));
    CHECK (! engineui::engineChipMatches (1, nullptr));
}

TEST (engineui_every_factory_kit_has_a_known_tag)
{
    // The manifest `engine` attribute must be one of the chips, and agree with the kit's own voices.
    for (const auto& fk : factory_kits::all())
    {
        const auto k = engineui::kitEngines (fk.build());
        CHECK (std::strcmp (engineui::kitEngineTag (k), fk.engine) == 0);
        bool known = false;
        for (int c = 1; c < engineui::kNumEngineChips; ++c)
            known = known || engineui::engineChipMatches (c, fk.engine);
        CHECK (known);
    }
}
