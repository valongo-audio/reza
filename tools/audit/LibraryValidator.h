#pragma once

// Library validator: checks library/ against the library format rules. Pure C++17, no JUCE.
// Reuses the strict parsers: parseLibraryManifest, deserializeStateXml and deserializeVoiceXml.
// Errors make `reza_validate_library` fail; warnings are informative only.

#include "EngineXml.h"
#include "LibraryManifest.h"
#include "RezaState.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace reza::audit
{

struct ValidationReport
{
    std::vector<std::string> errors;   // "<file>: <reason>"
    std::vector<std::string> warnings;
};

/** Engine of a kit as the manifest must declare it: the model shared by all 16 voices, or "MIX" when the kit mixes engines. */
inline std::string computeKitEngine (const KitSnapshot& snap)
{
    const Model first = snap.voiceModel (0);
    for (int v = 1; v < kNumVoices; ++v)
    {
        if (snap.voiceModel (v) != first)
            return "MIX";
    }
    return modelManifestTag (first);
}

namespace detail
{

inline bool readWholeFile (const std::filesystem::path& path, std::string& out)
{
    std::ifstream f (path, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return f.good() || f.eof();
}

inline bool startsWith (std::string_view s, std::string_view prefix)
{
    return s.size() >= prefix.size() && s.substr (0, prefix.size()) == prefix;
}

/** Library presets never reference samples: any non-empty sample path is an error. */
inline void checkSamplePath (const std::string& where, const std::string& path, ValidationReport& r)
{
    if (path.empty())
        return;
    r.errors.push_back (where + ": sample '" + path + "' is not allowed in a library preset");
}

inline std::string stemOf (const std::string& file)
{
    return std::filesystem::path (file).stem().string();
}

inline std::string normalized (const std::filesystem::path& p)
{
    return p.lexically_normal().generic_string();
}

inline void checkOrphans (const std::filesystem::path& root, const char* folder, const char* extension,
                          const std::set<std::string>& listed, ValidationReport& r)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    std::vector<std::string> found;
    for (const auto& e : fs::recursive_directory_iterator (root / folder, ec))
        if (e.is_regular_file() && e.path().extension() == extension)
            found.push_back (normalized (fs::relative (e.path(), root, ec)));
    std::sort (found.begin(), found.end());
    for (const auto& f : found)
        if (listed.count (f) == 0)
            r.errors.push_back (f + ": not listed in manifest.xml");
}

inline void checkKit (const std::filesystem::path& root, const KitEntry& k, std::set<std::string>& names, ValidationReport& r)
{
    const std::string where = k.file;
    std::string text, name;
    KitSnapshot snap;
    if (! readWholeFile (root / k.file, text))
    {
        r.errors.push_back (where + ": file does not exist");
        return;
    }
    if (! deserializeStateXml (text, snap, name))
    {
        r.errors.push_back (where + ": rejected by strict <REZA version=\"" + std::to_string (kStateVersion) + "\"> validation");
        return;
    }

    if (! names.insert (name).second)
        r.errors.push_back (where + ": duplicate kitName '" + name + "'");
    if (stemOf (k.file) != k.id || slugify (name) != k.id)
        r.errors.push_back (where + ": slug '" + k.id + "' must equal the file name and slugify(kitName '" + name + "')");
    if (normalized (k.file) != "kits/" + k.genre + "/" + k.id + ".rezakit")
        r.errors.push_back (where + ": expected path kits/" + k.genre + "/" + k.id + ".rezakit");

    const auto engine = computeKitEngine (snap);
    if (engine != k.engine)
        r.errors.push_back (where + ": engine declared " + k.engine + ", calculated " + engine);

    for (int v = 0; v < kNumVoices; ++v)
    {
        const auto vu = static_cast<std::size_t> (v);
        const std::string voice = std::string ("voice ") + std::to_string (v) + " (" + kVoiceInfo[vu].name + ")";
        checkSamplePath (where + ": " + voice, snap.samplePaths[vu], r);

        if (snap.outputBuses[vu] != 0)
            r.errors.push_back (where + ": " + voice + ": outputBus must be 0");
        if (snap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::Mute))] != 0.0f
            || snap.values[static_cast<std::size_t> (voiceParamIndex (v, VoiceParam::Solo))] != 0.0f)
            r.errors.push_back (where + ": " + voice + ": mute and solo must be 0");

        const bool noteOk = snap.midiNotes[vu] == kVoiceInfo[vu].defaultNote;
        const bool chokeOk = snap.chokeGroups[vu] == kVoiceInfo[vu].defaultChoke;
        if (! noteOk || ! chokeOk)
        {
            const std::string what = std::string (noteOk ? "" : "MIDI note") + (! noteOk && ! chokeOk ? " and " : "") + (chokeOk ? "" : "choke group");
            if (k.notes.empty())
                r.errors.push_back (where + ": " + voice + ": " + what + " differs from the default and notes does not explain why");
            else
                r.warnings.push_back (where + ": " + voice + ": " + what + " differs from the default (see notes)");
        }
    }

    for (const auto macro : { MasterParam::MacroDecay, MasterParam::MacroTone, MasterParam::MacroPunch, MasterParam::MacroTune })
        if (snap.values[static_cast<std::size_t> (masterParamIndex (macro))] != 0.0f)
            r.errors.push_back (where + ": macro " + paramDescAt (masterParamIndex (macro)).label + " must be neutral (0)");
}

inline void checkVoice (const std::filesystem::path& root, const VoicePresetEntry& e, std::set<std::string>& names, ValidationReport& r)
{
    const std::string where = e.file;
    std::string text, name;
    VoiceSnapshot voice;
    if (! readWholeFile (root / e.file, text))
    {
        r.errors.push_back (where + ": file does not exist");
        return;
    }
    if (! deserializeVoiceXml (text, voice, name))
    {
        r.errors.push_back (where + ": rejected by strict <REZA_VOICE version=\"" + std::to_string (kVoiceStateVersion) + "\"> validation");
        return;
    }

    if (! names.insert (name).second)
        r.errors.push_back (where + ": duplicate voice name '" + name + "'");
    if (stemOf (e.file) != e.id || slugify (name) != e.id)
        r.errors.push_back (where + ": slug '" + e.id + "' must equal the file name and slugify(name '" + name + "')");
    if (normalized (e.file) != "voices/" + e.type + "/" + e.id + ".rezavoice")
        r.errors.push_back (where + ": expected path voices/" + e.type + "/" + e.id + ".rezavoice");

    if (const std::string engine = modelManifestTag (voice.model()); engine != e.engine)
        r.errors.push_back (where + ": engine declared " + e.engine + ", calculated " + engine);
    checkSamplePath (where, voice.samplePath, r);
}

inline void checkEngines (const std::filesystem::path& root, ValidationReport& r)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = root / "engines";
    if (! fs::is_directory (dir, ec))
        return;

    // One data file per engine; each must exist and parse strictly.
    const EngineSpec* specs[] { &kEngine909Spec, &kEngine808Spec, &kEngine606Spec, &kEngine707Spec, &kEngineSynSpec };
    bool seen[std::size (specs)] {};
    for (const auto& e : fs::recursive_directory_iterator (dir, ec))
    {
        if (! e.is_regular_file (ec))
            continue;
        if (e.path().filename() == ".DS_Store")
            continue;
        const std::string rel = fs::relative (e.path(), root, ec).generic_string();
        bool known = false;
        for (std::size_t i = 0; i < std::size (specs); ++i)
        {
            if (rel != std::string ("engines/") + specs[i]->id + ".xml")
                continue;
            known = true;
            seen[i] = true;
            std::string text;
            ParsedEngine parsed;
            std::string error = "cannot read file";
            if (! readWholeFile (e.path(), text) || ! parseEngineXml (text, *specs[i], parsed, error))
                r.errors.push_back (rel + ": " + error);
        }
        if (! known)
            r.errors.push_back (rel + ": unknown engine data file");
    }
    for (std::size_t i = 0; i < std::size (specs); ++i)
        if (! seen[i])
            r.errors.push_back (std::string ("engines/") + specs[i]->id + ".xml: missing engine data file");
}

} // namespace detail

/** Validates `root` (a library/ folder). Never throws; every problem is reported with its file. */
inline ValidationReport validateLibrary (const std::filesystem::path& root)
{
    using namespace detail;
    ValidationReport r;

    std::string text, error = "cannot read file";
    LibraryManifest manifest;
    if (! readWholeFile (root / "manifest.xml", text) || ! parseLibraryManifest (text, manifest, error))
    {
        r.errors.push_back ("manifest.xml: " + error);
        return r;
    }

    std::set<std::string> kitFiles, voiceFiles, kitNames, voiceNames;
    for (const auto& k : manifest.kits)
    {
        if (! kitFiles.insert (normalized (k.file)).second)
            r.errors.push_back ("manifest.xml: file " + k.file + " is listed twice");
        checkKit (root, k, kitNames, r);
    }
    for (const auto& v : manifest.voices)
    {
        if (! voiceFiles.insert (normalized (v.file)).second)
            r.errors.push_back ("manifest.xml: file " + v.file + " is listed twice");
        checkVoice (root, v, voiceNames, r);
    }

    checkOrphans (root, "kits", ".rezakit", kitFiles, r);
    checkOrphans (root, "voices", ".rezavoice", voiceFiles, r);
    checkEngines (root, r);
    return r;
}

} // namespace reza::audit
