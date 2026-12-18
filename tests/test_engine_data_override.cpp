// Reza_render --engine-data plays an engine XML read at run time. These tests guard the three promises
// that make an attempt without recompiling trustworthy: the loader reproduces the compiled tables, the unmodified XML
// renders bit for bit like the compiled build, and a changed XML moves its own machine and nothing else.

#include "check.h"
#include "audit/EngineDataOverride.h"
#include "audit/LibraryValidator.h"
#include "audit/VoiceTakes.h"

#include <filesystem>
#include <string>
#include <type_traits>
#include <vector>

using namespace reza;
using namespace reza::audit;

namespace
{

std::string engineXml (const char* machine)
{
    std::string text;
    CHECK (detail::readWholeFile (std::filesystem::path (REZA_SOURCE_DIR) / "library" / "engines" / (std::string (machine) + ".xml"), text));
    return text;
}

/** Every number of a table in field order: enough to compare two tables value by value. */
template <typename Data>
std::vector<float> flatten (Data data)
{
    std::vector<float> out;
    visitFields (data, [&out] (const char*, auto& field)
    {
        using Field = std::decay_t<decltype (field)>;
        if constexpr (std::is_same_v<Field, float>)
        {
            out.push_back (field);
        }
        else if constexpr (std::is_same_v<Field, dsp::EngineCurve>)
        {
            out.push_back (static_cast<float> (static_cast<int> (field.kind)));
            out.insert (out.end(), field.p.begin(), field.p.end());
        }
        else
        {
            out.insert (out.end(), field.begin(), field.end());
        }
    });
    return out;
}

/** Makes an override active for one scope; the tests run one after another, so nothing else sees it. */
struct ScopedOverride
{
    explicit ScopedOverride (const EngineDataOverride& data) { activeEngineDataOverride() = &data; }
    ~ScopedOverride() { activeEngineDataOverride() = nullptr; }
};

bool loaded (const std::string& xml, EngineDataOverride& into)
{
    std::string error;
    return loadEngineDataXml (xml, into, error);
}

/** Replaces the whole self-closing tag `<tag name="...` (first one after `section`) with `replacement`. */
std::string replaceTag (std::string xml, const std::string& section, const std::string& name, const std::string& replacement)
{
    const auto from = xml.find (section);
    const auto start = xml.find (" name=\"" + name + "\"", from);
    CHECK (from != std::string::npos && start != std::string::npos);
    const auto open = xml.rfind ('<', start);
    const auto close = xml.find ("/>", start) + 2;
    xml.replace (open, close - open, replacement);
    return xml;
}

std::vector<std::vector<float>> renderAll (Model model)
{
    std::vector<std::vector<float>> all;
    for (int v = 0; v < kNumVoices; ++v)
        all.push_back (renderVoiceTakes (v, model, {}, 1).front());
    return all;
}

} // namespace

TEST (engine_data_override_loader_matches_the_compiled_tables)
{
    EngineDataOverride data;
    CHECK (loaded (engineXml ("club"), data));
    CHECK (loaded (engineXml ("warm"), data));
    CHECK (data.m909 != nullptr && data.m808 != nullptr);

    CHECK (flatten (data.m909->kick) == flatten (dsp::kDefaultKick909Data));
    CHECK (flatten (data.m909->snare) == flatten (dsp::kDefaultSnare909Data));
    CHECK (flatten (data.m909->clap) == flatten (dsp::kDefaultClap909Data));
    CHECK (flatten (data.m909->rim) == flatten (dsp::kDefaultRim909Data));
    CHECK (flatten (data.m909->tom) == flatten (dsp::kDefaultTom909Data));
    CHECK (flatten (data.m909->hat) == flatten (dsp::kDefaultHat909Data));
    CHECK (flatten (data.m909->crash) == flatten (dsp::kDefaultCrash909Data));
    CHECK (flatten (data.m909->ride) == flatten (dsp::kDefaultRide909Data));

    CHECK (flatten (data.m808->kick) == flatten (dsp::kDefaultKick808Data));
    CHECK (flatten (data.m808->snare) == flatten (dsp::kDefaultSnare808Data));
    CHECK (flatten (data.m808->clap) == flatten (dsp::kDefaultClap808Data));
    CHECK (flatten (data.m808->hat) == flatten (dsp::kDefaultHat808Data));
    CHECK (flatten (data.m808->tom) == flatten (dsp::kDefaultTom808Data));
    CHECK (flatten (data.m808->rim) == flatten (dsp::kDefaultRim808Data));
    CHECK (flatten (data.m808->cowbell) == flatten (dsp::kDefaultCowbell808Data));
    CHECK (flatten (data.m808->crash) == flatten (dsp::kDefaultCrash808Data));
    CHECK (flatten (data.m808->ride) == flatten (dsp::kDefaultRide808Data));
    CHECK (flatten (data.m808->conga) == flatten (dsp::kDefaultConga808Data));
    CHECK (flatten (data.m808->shaker) == flatten (dsp::kDefaultShaker808Data));

    CHECK (loaded (engineXml ("snap"), data));
    CHECK (data.m606 != nullptr);
    CHECK (flatten (data.m606->kick) == flatten (dsp::kDefaultKick606Data));
    CHECK (flatten (data.m606->snare) == flatten (dsp::kDefaultSnare606Data));
    CHECK (flatten (data.m606->clap) == flatten (dsp::kDefaultClap606Data));
    CHECK (flatten (data.m606->hat) == flatten (dsp::kDefaultHat606Data));
    CHECK (flatten (data.m606->tom) == flatten (dsp::kDefaultTom606Data));
    CHECK (flatten (data.m606->rim) == flatten (dsp::kDefaultRim606Data));
    CHECK (flatten (data.m606->cowbell) == flatten (dsp::kDefaultCowbell606Data));
    CHECK (flatten (data.m606->crash) == flatten (dsp::kDefaultCrash606Data));
    CHECK (flatten (data.m606->ride) == flatten (dsp::kDefaultRide606Data));
    CHECK (flatten (data.m606->conga) == flatten (dsp::kDefaultConga606Data));
    CHECK (flatten (data.m606->shaker) == flatten (dsp::kDefaultShaker606Data));

    CHECK (loaded (engineXml ("pcm"), data)); // PCM engine data
    CHECK (data.m707 != nullptr);
    CHECK (flatten (data.m707->kickA) == flatten (dsp::kDefault707KickAData));
    CHECK (flatten (data.m707->kickB) == flatten (dsp::kDefault707KickBData));
    CHECK (flatten (data.m707->snareA) == flatten (dsp::kDefault707SnareAData));
    CHECK (flatten (data.m707->snareB) == flatten (dsp::kDefault707SnareBData));
    CHECK (flatten (data.m707->clap) == flatten (dsp::kDefault707ClapData));
    CHECK (flatten (data.m707->rim) == flatten (dsp::kDefault707RimData));
    CHECK (flatten (data.m707->lowTom) == flatten (dsp::kDefault707LowTomData));
    CHECK (flatten (data.m707->midTom) == flatten (dsp::kDefault707MidTomData));
    CHECK (flatten (data.m707->highTom) == flatten (dsp::kDefault707HighTomData));
    CHECK (flatten (data.m707->ch) == flatten (dsp::kDefault707ChData));
    CHECK (flatten (data.m707->oh) == flatten (dsp::kDefault707OhData));
    CHECK (flatten (data.m707->crash) == flatten (dsp::kDefault707CrashData));
    CHECK (flatten (data.m707->ride) == flatten (dsp::kDefault707RideData));
    CHECK (flatten (data.m707->cowbell) == flatten (dsp::kDefault707CowbellData));
    CHECK (flatten (data.m707->shaker) == flatten (dsp::kDefault707ShakerData));
    CHECK (flatten (data.m707->conga) == flatten (dsp::kDefault707CongaData));
}

TEST (slow_engine_data_override_unmodified_xml_renders_like_the_compiled_build)
{
    EngineDataOverride data;
    CHECK (loaded (engineXml ("club"), data));
    CHECK (loaded (engineXml ("warm"), data));
    CHECK (loaded (engineXml ("snap"), data));
    CHECK (loaded (engineXml ("pcm"), data));

    for (const Model model : { Model::MClub, Model::MWarm, Model::MSnap, Model::MPcm })
    {
        const auto compiled = renderAll (model);
        const ScopedOverride active (data);
        const auto runtime = renderAll (model);
        for (int v = 0; v < kNumVoices; ++v)
            CHECK (compiled[static_cast<std::size_t> (v)] == runtime[static_cast<std::size_t> (v)]);
    }
}

TEST (slow_engine_data_override_a_changed_xml_moves_its_own_machine_only)
{
    // Kick: the base pitch (read by the instance, not the compiled static). Snare: the body decay curve.
    std::string xml808 = engineXml ("warm");
    xml808 = replaceTag (xml808, "<KICK>", "baseFreqHzA", "<PARAM name=\"baseFreqHzA\" value=\"60\"/>");
    xml808 = replaceTag (xml808, "<SNARE>", "bodyDecayMs", "<CURVE name=\"bodyDecayMs\" type=\"lin\" a=\"30\" b=\"10\"/>");
    std::string xml909 = engineXml ("club");
    xml909 = replaceTag (xml909, "<SNARE>", "bodyDecayMs", "<CURVE name=\"bodyDecayMs\" type=\"lin\" a=\"30\" b=\"10\"/>");

    const auto base909 = renderAll (Model::MClub);
    const auto base808 = renderAll (Model::MWarm);

    EngineDataOverride only808;
    CHECK (loaded (xml808, only808));
    {
        const ScopedOverride active (only808);
        const auto r909 = renderAll (Model::MClub);
        const auto r808 = renderAll (Model::MWarm);
        for (std::size_t v = 0; v < base909.size(); ++v)
            CHECK (r909[v] == base909[v]); // a 808 file leaves the 909 alone
        CHECK (r808[0] != base808[0]);     // Kick A
        CHECK (r808[1] != base808[1]);     // Snare A
        CHECK (r808[2] == base808[2]);     // Clap: no field of it changed
    }

    EngineDataOverride only909;
    CHECK (loaded (xml909, only909));
    {
        const ScopedOverride active (only909);
        const auto r909 = renderAll (Model::MClub);
        const auto r808 = renderAll (Model::MWarm);
        CHECK (r909[1] != base909[1]); // Snare A: its decay comes from the instance table, not the compiled one
        CHECK (r909[0] == base909[0]);
        for (std::size_t v = 0; v < base808.size(); ++v)
            CHECK (r808[v] == base808[v]);
    }

    // The 606 plays the 808 circuits with its own tables: its file moves the 606 and leaves the 808 alone.
    std::string xml606 = engineXml ("snap");
    xml606 = replaceTag (xml606, "<KICK>", "baseFreqHzA", "<PARAM name=\"baseFreqHzA\" value=\"70\"/>");
    const auto base606 = renderAll (Model::MSnap);
    EngineDataOverride only606;
    CHECK (loaded (xml606, only606));
    CHECK (only606.m606 != nullptr && only606.m808 == nullptr);
    {
        const ScopedOverride active (only606);
        const auto r808 = renderAll (Model::MWarm);
        const auto r606 = renderAll (Model::MSnap);
        for (std::size_t v = 0; v < base808.size(); ++v)
            CHECK (r808[v] == base808[v]);
        CHECK (r606[0] != base606[0]); // Kick A
        CHECK (r606[1] == base606[1]); // Snare A: no field of it changed
    }

    // The 707 plays one ROM per slot: the Kick A section moves slot 0 of the 707 and nothing else.
    std::string xml707 = engineXml ("pcm");
    xml707 = replaceTag (xml707, "<KICKA>", "level", "<PARAM name=\"level\" value=\"0.4\"/>");
    const auto base707 = renderAll (Model::MPcm);
    EngineDataOverride only707;
    CHECK (loaded (xml707, only707));
    CHECK (only707.m707 != nullptr && only707.m808 == nullptr && only707.m606 == nullptr);
    {
        const ScopedOverride active (only707);
        const auto r606 = renderAll (Model::MSnap);
        const auto r707 = renderAll (Model::MPcm);
        for (std::size_t v = 0; v < base606.size(); ++v)
            CHECK (r606[v] == base606[v]);
        CHECK (r707[0] != base707[0]); // Kick A
        CHECK (r707[8] == base707[8]); // Kick B has its own section
        CHECK (r707[1] == base707[1]); // Snare A
    }

    // Without an override the compiled tables play again.
    CHECK (renderAll (Model::MWarm)[0] == base808[0]);
    CHECK (renderAll (Model::MSnap)[0] == base606[0]);
    CHECK (renderAll (Model::MPcm)[0] == base707[0]);
}

TEST (engine_data_override_loader_rejects_what_it_cannot_use)
{
    EngineDataOverride data;
    std::string error;

    CHECK (! loadEngineDataXml ("not xml at all", data, error));
    CHECK (! loadEngineDataXml ("<ENGINE id=\"727\" version=\"1\"></ENGINE>", data, error));
    CHECK (! loadEngineDataXml ("<ENGINE id=\"warm\" version=\"1\"></ENGINE>", data, error)); // sections missing
    CHECK (! loadEngineDataXml ("<ENGINE id=\"pcm\" version=\"1\"></ENGINE>", data, error)); // sections missing
    CHECK (data.m909 == nullptr && data.m808 == nullptr && data.m707 == nullptr);

    CHECK (loaded (engineXml ("warm"), data));
    CHECK (! loadEngineDataXml (engineXml ("warm"), data, error)); // one file per machine
    CHECK (error.find ("twice") != std::string::npos);
    CHECK (data.m808 != nullptr && data.m909 == nullptr && data.m606 == nullptr);
    CHECK (loaded (engineXml ("snap"), data)); // the 606 has its own slot
    CHECK (! loadEngineDataXml (engineXml ("snap"), data, error));
    CHECK (loaded (engineXml ("pcm"), data));
    CHECK (! loadEngineDataXml (engineXml ("pcm"), data, error));
}

TEST (engine_data_override_loads_syn_profiles_matching_the_compiled_tables)
{
    EngineDataOverride data;
    CHECK (loaded (engineXml ("reza"), data));
    CHECK (data.mSyn != nullptr && data.m909 == nullptr && data.m808 == nullptr);
    const auto& d = *data.mSyn;
    CHECK (flatten (d.kick) == flatten (dsp::kDefaultSynKickData));
    CHECK (flatten (d.snare) == flatten (dsp::kDefaultSynSnareData));
    CHECK (flatten (d.clap) == flatten (dsp::kDefaultSynClapData));
    CHECK (flatten (d.tom) == flatten (dsp::kDefaultSynTomData));
    CHECK (flatten (d.rim) == flatten (dsp::kDefaultSynRimData));
    CHECK (flatten (d.ch) == flatten (dsp::kDefaultSynChData));
    CHECK (flatten (d.oh) == flatten (dsp::kDefaultSynOhData));
    CHECK (flatten (d.crash) == flatten (dsp::kDefaultSynCrashData));
    CHECK (flatten (d.ride) == flatten (dsp::kDefaultSynRideData));
    CHECK (flatten (d.cowbell) == flatten (dsp::kDefaultSynCowbellData));
    CHECK (flatten (d.conga) == flatten (dsp::kDefaultSynCongaData));
    CHECK (flatten (d.shaker) == flatten (dsp::kDefaultSynShakerData));

    std::string error;
    CHECK (! loadEngineDataXml (engineXml ("reza"), data, error)); // one file per machine
    CHECK (error.find ("twice") != std::string::npos);
}

TEST (slow_engine_data_override_syn_xml_moves_syn_only)
{
    const auto baseSyn = renderAll (Model::MReza);
    const auto base909 = renderAll (Model::MClub);

    // Unmodified: the runtime tables render exactly like the compiled ones.
    EngineDataOverride same;
    CHECK (loaded (engineXml ("reza"), same));
    {
        const ScopedOverride active (same);
        const auto runtime = renderAll (Model::MReza);
        for (int v = 0; v < kNumVoices; ++v)
            CHECK (runtime[static_cast<std::size_t> (v)] == baseSyn[static_cast<std::size_t> (v)]);
    }

    // Kick: the first base frequency (Kick A) moves slot 0 only; the other engines do not notice the file.
    const std::string xml = replaceTag (engineXml ("reza"), "<KICK>", "baseHz", "<ARRAY name=\"baseHz\" values=\"60,45\"/>");
    EngineDataOverride moved;
    CHECK (loaded (xml, moved));
    {
        const ScopedOverride active (moved);
        const auto syn = renderAll (Model::MReza);
        const auto r909 = renderAll (Model::MClub);
        CHECK (syn[0] != baseSyn[0]); // Kick A
        CHECK (syn[8] == baseSyn[8]); // Kick B keeps the second base
        CHECK (syn[1] == baseSyn[1]); // Snare A
        for (std::size_t v = 0; v < base909.size(); ++v)
            CHECK (r909[v] == base909[v]);
    }
    CHECK (renderAll (Model::MReza)[0] == baseSyn[0]); // without an override the compiled profiles play again
}
