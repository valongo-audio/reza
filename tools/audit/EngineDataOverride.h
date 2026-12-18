#pragma once

// Engine data read at run time from a library/engines/<engine>.xml (reza_render --engine-data), so a
// tuning attempt needs no rebuild. Tools only: the plugin always plays the compiled tables, and so does every
// audit render unless an override is active. Same parser as the validator and reza_library_gen (EngineXml.h).

#include "EngineXml.h"
#include "dsp/DrumEngine.h"

#include <memory>
#include <string>
#include <type_traits>

namespace reza::audit
{

struct EngineData909
{
    dsp::Kick909Data kick = dsp::kDefaultKick909Data;
    dsp::Snare909Data snare = dsp::kDefaultSnare909Data;
    dsp::Clap909Data clap = dsp::kDefaultClap909Data;
    dsp::Rim909Data rim = dsp::kDefaultRim909Data;
    dsp::Tom909Data tom = dsp::kDefaultTom909Data;
    dsp::Hat909Data hat = dsp::kDefaultHat909Data;
    dsp::Cymbal909Data crash = dsp::kDefaultCrash909Data;
    dsp::Cymbal909Data ride = dsp::kDefaultRide909Data;
};

/** Data of the 808 circuits: the 808 itself and the 606, which plays them with its own values. */
struct EngineData808
{
    dsp::Kick808Data kick = dsp::kDefaultKick808Data;
    dsp::Snare808Data snare = dsp::kDefaultSnare808Data;
    dsp::Clap808Data clap = dsp::kDefaultClap808Data;
    dsp::Hat808Data hat = dsp::kDefaultHat808Data;
    dsp::Tom808Data tom = dsp::kDefaultTom808Data;
    dsp::Rim808Data rim = dsp::kDefaultRim808Data;
    dsp::Cowbell808Data cowbell = dsp::kDefaultCowbell808Data;
    dsp::Cymbal808Data crash = dsp::kDefaultCrash808Data;
    dsp::Cymbal808Data ride = dsp::kDefaultRide808Data;
    dsp::Conga808Data conga = dsp::kDefaultConga808Data;
    dsp::Shaker808Data shaker = dsp::kDefaultShaker808Data;
};

/** Data of the 707 (PCM): one Rom707Data per ROM, named as the sections of 707.xml. */
struct EngineData707
{
    dsp::Rom707Data kickA = dsp::kDefault707KickAData;
    dsp::Rom707Data kickB = dsp::kDefault707KickBData;
    dsp::Rom707Data snareA = dsp::kDefault707SnareAData;
    dsp::Rom707Data snareB = dsp::kDefault707SnareBData;
    dsp::Rom707Data clap = dsp::kDefault707ClapData;
    dsp::Rom707Data rim = dsp::kDefault707RimData;
    dsp::Rom707Data lowTom = dsp::kDefault707LowTomData;
    dsp::Rom707Data midTom = dsp::kDefault707MidTomData;
    dsp::Rom707Data highTom = dsp::kDefault707HighTomData;
    dsp::Rom707Data ch = dsp::kDefault707ChData;
    dsp::Rom707Data oh = dsp::kDefault707OhData;
    dsp::Rom707Data crash = dsp::kDefault707CrashData;
    dsp::Rom707Data ride = dsp::kDefault707RideData;
    dsp::Rom707Data cowbell = dsp::kDefault707CowbellData;
    dsp::Rom707Data shaker = dsp::kDefault707ShakerData;
    dsp::Conga707Data conga = dsp::kDefault707CongaData;
};

/** Data of the SYN engine: the 12 profiles of syn.xml, named as its sections. */
struct EngineDataSyn
{
    dsp::SynProfileData kick = dsp::kDefaultSynKickData;
    dsp::SynProfileData snare = dsp::kDefaultSynSnareData;
    dsp::SynProfileData clap = dsp::kDefaultSynClapData;
    dsp::SynProfileData tom = dsp::kDefaultSynTomData;
    dsp::SynProfileData rim = dsp::kDefaultSynRimData;
    dsp::SynProfileData ch = dsp::kDefaultSynChData;
    dsp::SynProfileData oh = dsp::kDefaultSynOhData;
    dsp::SynProfileData crash = dsp::kDefaultSynCrashData;
    dsp::SynProfileData ride = dsp::kDefaultSynRideData;
    dsp::SynProfileData cowbell = dsp::kDefaultSynCowbellData;
    dsp::SynProfileData conga = dsp::kDefaultSynCongaData;
    dsp::SynProfileData shaker = dsp::kDefaultSynShakerData;
};

/** The machines loaded from XML; a null one keeps its compiled tables. Voices point into it: keep it alive. */
struct EngineDataOverride
{
    std::unique_ptr<EngineData909> m909;
    std::unique_ptr<EngineData808> m808;
    std::unique_ptr<EngineData808> m606;
    std::unique_ptr<EngineData707> m707;
    std::unique_ptr<EngineDataSyn> mSyn;
};

namespace engine_data_detail
{

/** Copies one parsed section into its struct; parseEngineXml has already required every field with its kind. */
template <typename Data>
void fillStruct (const ParsedEngine& engine, const char* xmlTag, Data& out)
{
    const auto& section = engine.sections.at (xmlTag);
    visitFields (out, [&section] (const char* name, auto& field) // generated next to each struct
    {
        using Field = std::decay_t<decltype (field)>;
        if constexpr (std::is_same_v<Field, float>)
            field = section.params.at (name);
        else if constexpr (std::is_same_v<Field, dsp::EngineCurve>)
            field = section.curves.at (name);
        else
            field = section.arrays.at (name);
    });
}

// One overload per voice and machine: a new voice or engine does not compile until it is wired here.
inline void apply (dsp::KickVoice& v, const EngineData909& d) noexcept   { v.setKick909Data (&d.kick); }
inline void apply (dsp::SnareVoice& v, const EngineData909& d) noexcept  { v.setSnare909Data (&d.snare); }
inline void apply (dsp::ClapVoice& v, const EngineData909& d) noexcept   { v.setClap909Data (&d.clap); }
inline void apply (dsp::HatVoice& v, const EngineData909& d) noexcept    { v.setHat909Data (&d.hat); }
inline void apply (dsp::TomVoice& v, const EngineData909& d) noexcept    { v.setTom909Data (&d.tom); }
inline void apply (dsp::PercVoice& v, const EngineData909& d) noexcept   { v.setRim909Data (&d.rim); }
inline void apply (dsp::CymbalVoice& v, const EngineData909& d) noexcept { v.setCymbal909Data (&d.crash, &d.ride); }
inline void apply (dsp::CongaVoice&, const EngineData909&) noexcept      {} // 909 conga, cowbell and shaker
inline void apply (dsp::ShakerVoice&, const EngineData909&) noexcept     {} // keep their constants in code

// The 808 circuits take the engine that plays them (808 or 606).
inline void apply (dsp::KickVoice& v, const EngineData808& d, Model m) noexcept   { v.setKick808Data (&d.kick, m); }
inline void apply (dsp::SnareVoice& v, const EngineData808& d, Model m) noexcept  { v.setSnare808Data (&d.snare, m); }
inline void apply (dsp::ClapVoice& v, const EngineData808& d, Model m) noexcept   { v.setClap808Data (&d.clap, m); }
inline void apply (dsp::HatVoice& v, const EngineData808& d, Model m) noexcept    { v.setHat808Data (&d.hat, m); }
inline void apply (dsp::TomVoice& v, const EngineData808& d, Model m) noexcept    { v.setTom808Data (&d.tom, m); }
inline void apply (dsp::CymbalVoice& v, const EngineData808& d, Model m) noexcept { v.setCymbal808Data (&d.crash, &d.ride, m); }
inline void apply (dsp::CongaVoice& v, const EngineData808& d, Model m) noexcept  { v.setConga808Data (&d.conga, m); }
inline void apply (dsp::ShakerVoice& v, const EngineData808& d, Model m) noexcept { v.setShaker808Data (&d.shaker, m); }
inline void apply (dsp::PercVoice& v, const EngineData808& d, Model m) noexcept
{
    v.setRim808Data (&d.rim, m);
    v.setCowbell808Data (&d.cowbell, m);
}

// The 707 plays one ROM per slot (the variant of a voice is fixed by its slot, as in DrumEngine's slot table).
inline void apply (dsp::KickVoice& v, const EngineData707& d, int slot) noexcept   { v.setKick707Data (slot == 8 ? &d.kickB : &d.kickA); }
inline void apply (dsp::SnareVoice& v, const EngineData707& d, int slot) noexcept  { v.setSnare707Data (slot == 9 ? &d.snareB : &d.snareA); }
inline void apply (dsp::ClapVoice& v, const EngineData707& d, int) noexcept        { v.setClap707Data (&d.clap); }
inline void apply (dsp::HatVoice& v, const EngineData707& d, int slot) noexcept    { v.setHat707Data (slot == 4 ? &d.oh : &d.ch); }
inline void apply (dsp::CymbalVoice& v, const EngineData707& d, int slot) noexcept { v.setCymbal707Data (slot == 13 ? &d.ride : &d.crash); }
inline void apply (dsp::CongaVoice& v, const EngineData707& d, int) noexcept       { v.setConga707Data (&d.conga); }
inline void apply (dsp::ShakerVoice& v, const EngineData707& d, int) noexcept      { v.setShaker707Data (&d.shaker); }
inline void apply (dsp::TomVoice& v, const EngineData707& d, int slot) noexcept
{
    v.setTom707Data (slot == 15 ? &d.midTom : (slot == 10 ? &d.highTom : &d.lowTom));
}
inline void apply (dsp::PercVoice& v, const EngineData707& d, int) noexcept
{
    v.setRim707Data (&d.rim);
    v.setCowbell707Data (&d.cowbell);
}

// SYN: one profile per slot; the variant of a voice is fixed by its slot, as in the 707.
inline void apply (dsp::KickVoice& v, const EngineDataSyn& d, Model) noexcept   { v.setSynData (&d.kick); }
inline void apply (dsp::SnareVoice& v, const EngineDataSyn& d, Model) noexcept  { v.setSynData (&d.snare); }
inline void apply (dsp::ClapVoice& v, const EngineDataSyn& d, Model) noexcept   { v.setSynData (&d.clap); }
inline void apply (dsp::TomVoice& v, const EngineDataSyn& d, Model) noexcept    { v.setSynData (&d.tom); }
inline void apply (dsp::CongaVoice& v, const EngineDataSyn& d, Model) noexcept  { v.setSynData (&d.conga); }
inline void apply (dsp::ShakerVoice& v, const EngineDataSyn& d, Model) noexcept { v.setSynData (&d.shaker); }
inline void apply (dsp::HatVoice& v, const EngineDataSyn& d, int slot) noexcept    { v.setSynData (slot == 4 ? &d.oh : &d.ch); }
inline void apply (dsp::PercVoice& v, const EngineDataSyn& d, int slot) noexcept   { v.setSynData (slot == 12 ? &d.cowbell : &d.rim); }
inline void apply (dsp::CymbalVoice& v, const EngineDataSyn& d, int slot) noexcept { v.setSynData (slot == 13 ? &d.ride : &d.crash); }

} // namespace engine_data_detail

/**
 * Parses an engine XML and loads it into `out`, in the slot of the machine named by <ENGINE id>.
 * Fails (leaving `out` untouched) on an unknown id, a second file for the same machine or any parser error.
 * The 909 ROM tables are not rebuilt: with REZA_ROMS_DIR=OFF their synthesis keeps the compiled XML.
 */
inline bool loadEngineDataXml (const std::string& xmlText, EngineDataOverride& out, std::string& error)
{
    using engine_data_detail::fillStruct;

    xml::MiniXmlParser sniffer (xmlText);
    xml::XmlTag root;
    std::string id;
    if (sniffer.parseNextTag (root) && root.name == "ENGINE")
    {
        const auto it = root.attrs.find ("id");
        if (it != root.attrs.end())
            id = it->second;
    }

    const bool is909 = id == kEngine909Spec.id;
    const bool is606 = id == kEngine606Spec.id;
    const bool is707 = id == kEngine707Spec.id;
    const bool isSyn = id == kEngineSynSpec.id;
    if (! is909 && ! is606 && ! is707 && ! isSyn && id != kEngine808Spec.id)
    {
        error = "expected <ENGINE id=\"club\">, <ENGINE id=\"warm\">, <ENGINE id=\"snap\">, <ENGINE id=\"pcm\"> or <ENGINE id=\"reza\"> as the root element";
        return false;
    }
    if (isSyn)
    {
        if (out.mSyn != nullptr)
        {
            error = "engine reza given twice";
            return false;
        }
        ParsedEngine parsedSyn;
        if (! parseEngineXml (xmlText, kEngineSynSpec, parsedSyn, error))
            return false;
        auto data = std::make_unique<EngineDataSyn>();
        fillStruct (parsedSyn, "KICK", data->kick);
        fillStruct (parsedSyn, "SNARE", data->snare);
        fillStruct (parsedSyn, "CLAP", data->clap);
        fillStruct (parsedSyn, "TOM", data->tom);
        fillStruct (parsedSyn, "RIM", data->rim);
        fillStruct (parsedSyn, "CH", data->ch);
        fillStruct (parsedSyn, "OH", data->oh);
        fillStruct (parsedSyn, "CRASH", data->crash);
        fillStruct (parsedSyn, "RIDE", data->ride);
        fillStruct (parsedSyn, "COWBELL", data->cowbell);
        fillStruct (parsedSyn, "CONGA", data->conga);
        fillStruct (parsedSyn, "SHAKER", data->shaker);
        out.mSyn = std::move (data);
        return true;
    }
    if (is707)
    {
        if (out.m707 != nullptr)
        {
            error = "engine pcm given twice";
            return false;
        }
        ParsedEngine parsed707;
        if (! parseEngineXml (xmlText, kEngine707Spec, parsed707, error))
            return false;
        auto data = std::make_unique<EngineData707>();
        fillStruct (parsed707, "KICKA", data->kickA);
        fillStruct (parsed707, "KICKB", data->kickB);
        fillStruct (parsed707, "SNAREA", data->snareA);
        fillStruct (parsed707, "SNAREB", data->snareB);
        fillStruct (parsed707, "CLAP", data->clap);
        fillStruct (parsed707, "RIM", data->rim);
        fillStruct (parsed707, "LOWTOM", data->lowTom);
        fillStruct (parsed707, "MIDTOM", data->midTom);
        fillStruct (parsed707, "HIGHTOM", data->highTom);
        fillStruct (parsed707, "CH", data->ch);
        fillStruct (parsed707, "OH", data->oh);
        fillStruct (parsed707, "CRASH", data->crash);
        fillStruct (parsed707, "RIDE", data->ride);
        fillStruct (parsed707, "COWBELL", data->cowbell);
        fillStruct (parsed707, "SHAKER", data->shaker);
        fillStruct (parsed707, "CONGA", data->conga);
        out.m707 = std::move (data);
        return true;
    }
    auto& slot808 = is606 ? out.m606 : out.m808; // the 808 circuits: 808 or 606 data
    if (is909 ? out.m909 != nullptr : slot808 != nullptr)
    {
        error = "engine " + id + " given twice";
        return false;
    }

    ParsedEngine parsed;
    if (! parseEngineXml (xmlText, is909 ? kEngine909Spec : (is606 ? kEngine606Spec : kEngine808Spec), parsed, error))
        return false;

    if (is909)
    {
        auto data = std::make_unique<EngineData909>();
        fillStruct (parsed, "KICK", data->kick);
        fillStruct (parsed, "SNARE", data->snare);
        fillStruct (parsed, "CLAP", data->clap);
        fillStruct (parsed, "RIM", data->rim);
        fillStruct (parsed, "TOM", data->tom);
        fillStruct (parsed, "HAT", data->hat);
        fillStruct (parsed, "CRASH", data->crash);
        fillStruct (parsed, "RIDE", data->ride);
        out.m909 = std::move (data);
    }
    else
    {
        auto data = std::make_unique<EngineData808>();
        fillStruct (parsed, "KICK", data->kick);
        fillStruct (parsed, "SNARE", data->snare);
        fillStruct (parsed, "CLAP", data->clap);
        fillStruct (parsed, "HAT", data->hat);
        fillStruct (parsed, "TOM", data->tom);
        fillStruct (parsed, "RIM", data->rim);
        fillStruct (parsed, "COWBELL", data->cowbell);
        fillStruct (parsed, "CRASH", data->crash);
        fillStruct (parsed, "RIDE", data->ride);
        fillStruct (parsed, "CONGA", data->conga);
        fillStruct (parsed, "SHAKER", data->shaker);
        slot808 = std::move (data);
    }
    return true;
}

/** The override every audit render applies; null (the default) plays the compiled tables. Set it before rendering. */
inline const EngineDataOverride*& activeEngineDataOverride() noexcept
{
    static const EngineDataOverride* active = nullptr;
    return active;
}

/** Points every sub-voice of `engine` at the active override, if any. Call it right after creating the engine. */
inline void applyActiveEngineData (dsp::DrumEngine& engine) noexcept
{
    const auto* data = activeEngineDataOverride();
    if (data == nullptr)
        return;

    engine.configureVoices ([data] (int slot, auto& voice) noexcept
    {
        if (data->m909 != nullptr)
            engine_data_detail::apply (voice, *data->m909);
        if (data->m808 != nullptr)
            engine_data_detail::apply (voice, *data->m808, Model::MWarm);
        if (data->m606 != nullptr)
            engine_data_detail::apply (voice, *data->m606, Model::MSnap);
        if (data->m707 != nullptr)
            engine_data_detail::apply (voice, *data->m707, slot);
        if (data->mSyn != nullptr)
        {
            if constexpr (std::is_same_v<std::decay_t<decltype (voice)>, dsp::HatVoice>
                          || std::is_same_v<std::decay_t<decltype (voice)>, dsp::PercVoice>
                          || std::is_same_v<std::decay_t<decltype (voice)>, dsp::CymbalVoice>)
                engine_data_detail::apply (voice, *data->mSyn, slot);
            else
                engine_data_detail::apply (voice, *data->mSyn, Model::MReza);
        }
    });
}

/** Every audit render builds its engine here, so --engine-data reaches all of them. */
inline std::unique_ptr<dsp::DrumEngine> makeAuditEngine()
{
    auto engine = std::make_unique<dsp::DrumEngine>();
    applyActiveEngineData (*engine);
    return engine;
}

} // namespace reza::audit
