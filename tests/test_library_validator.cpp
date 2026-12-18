#include "check.h"
#include "audit/KitAudit.h"
#include "audit/LibraryValidator.h"

#include "RezaState.h"
#include "dsp/ClapVoice.h"
#include "dsp/KickVoice.h"
#include "dsp/PercVoice.h"
#include "dsp/SnareVoice.h"
#include "dsp/TomVoice.h"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>

using namespace reza;
using namespace reza::audit;

namespace
{

namespace fs = std::filesystem;

/** Temporary library folder removed on destruction. */
struct TempLibrary
{
    fs::path root;

    TempLibrary()
    {
        static std::atomic<int> counter { 0 };
        root = fs::temp_directory_path() / ("reza_lib_test_" + std::to_string (++counter) + "_" + std::to_string (reinterpret_cast<std::uintptr_t> (this)));
        std::error_code ec;
        fs::remove_all (root, ec);
        fs::create_directories (root, ec);
    }

    ~TempLibrary()
    {
        std::error_code ec;
        fs::remove_all (root, ec);
    }

    void write (const std::string& rel, const std::string& text) const
    {
        std::error_code ec;
        fs::create_directories ((root / rel).parent_path(), ec);
        std::ofstream (root / rel, std::ios::binary | std::ios::trunc) << text;
    }

    std::string read (const std::string& rel) const
    {
        std::ifstream f (root / rel, std::ios::binary);
        return { std::istreambuf_iterator<char> (f), std::istreambuf_iterator<char>() };
    }
};

std::string manifestText (const std::string& extra = "", const std::string& alphaEngine = "club", const std::string& alphaNotes = "")
{
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<REZA_LIBRARY version=\"1\">\n"
           "  <GENRE id=\"classics\" name=\"Classics\"/>\n"
           "  <KIT id=\"alpha-kit\" file=\"kits/classics/alpha-kit.rezakit\" genre=\"classics\" engine=\"" + alphaEngine
           + "\" bpm=\"120\" tags=\"A\" status=\"draft\" notes=\"" + alphaNotes + "\"/>\n"
           "  <KIT id=\"beta-kit\" file=\"kits/classics/beta-kit.rezakit\" genre=\"classics\" engine=\"club\" bpm=\"100\" tags=\"B\" status=\"draft\" notes=\"\"/>\n"
           "  <VOICE id=\"deep-kick\" file=\"voices/kick/deep-kick.rezavoice\" type=\"kick\" engine=\"club\" status=\"draft\" notes=\"\"/>\n"
           + extra + "</REZA_LIBRARY>\n";
}

KitSnapshot goodKit()
{
    return KitSnapshot::makeDefault();
}

void writeGood (const TempLibrary& lib)
{
    lib.write ("manifest.xml", manifestText());
    lib.write ("kits/classics/alpha-kit.rezakit", serializeStateXml (goodKit(), "Alpha Kit"));
    lib.write ("kits/classics/beta-kit.rezakit", serializeStateXml (KitSnapshot::makeDefault(), "Beta Kit"));
    lib.write ("voices/kick/deep-kick.rezavoice", serializeVoiceXml (VoiceSnapshot::makeDefault(), "Deep Kick"));
}

bool hasError (const ValidationReport& r, const std::string& part)
{
    return std::any_of (r.errors.begin(), r.errors.end(), [&] (const std::string& e) { return e.find (part) != std::string::npos; });
}

std::string replaced (std::string s, const std::string& from, const std::string& to)
{
    const auto at = s.find (from);
    CHECK (at != std::string::npos);
    return at == std::string::npos ? s : s.replace (at, from.size(), to);
}

/** Rewrites alpha-kit after letting `edit` change the snapshot. */
template <typename Edit>
ValidationReport validateWithAlpha (const TempLibrary& lib, Edit edit, const std::string& manifest = "")
{
    writeGood (lib);
    auto snap = goodKit();
    edit (snap);
    lib.write ("kits/classics/alpha-kit.rezakit", serializeStateXml (snap, "Alpha Kit"));
    if (! manifest.empty())
        lib.write ("manifest.xml", manifest);
    return validateLibrary (lib.root);
}

} // namespace

TEST (library_validator_accepts_a_correct_library)
{
    TempLibrary lib;
    writeGood (lib);
    const auto r = validateLibrary (lib.root);
    CHECK (r.errors.empty());
    CHECK (r.warnings.empty());
    for (const auto& e : r.errors)
        std::printf ("    %s\n", e.c_str());
}

TEST (library_validator_rejects_a_broken_manifest_and_files)
{
    {
        TempLibrary lib;
        writeGood (lib);
        lib.write ("manifest.xml", replaced (manifestText(), "bpm=\"120\"", "bpm=\"120\" colour=\"red\""));
        CHECK (hasError (validateLibrary (lib.root), "manifest.xml"));
    }
    {
        TempLibrary lib;
        writeGood (lib);
        lib.write ("manifest.xml", replaced (manifestText(), "genre=\"classics\" engine", "genre=\"polka\" engine"));
        const auto r = validateLibrary (lib.root);
        CHECK (hasError (r, "unknown genre"));
    }
    {
        TempLibrary lib;
        writeGood (lib);
        fs::remove (lib.root / "kits/classics/beta-kit.rezakit");
        CHECK (hasError (validateLibrary (lib.root), "beta-kit.rezakit: file does not exist"));
    }
    {
        TempLibrary lib;
        writeGood (lib);
        auto xml = lib.read ("kits/classics/beta-kit.rezakit");
        lib.write ("kits/classics/beta-kit.rezakit", xml.substr (0, xml.size() / 2));
        CHECK (hasError (validateLibrary (lib.root), "rejected by strict"));
    }
    {
        TempLibrary lib;
        writeGood (lib);
        lib.write ("voices/kick/deep-kick.rezavoice", "<REZA_VOICE version=\"9\"/>");
        CHECK (hasError (validateLibrary (lib.root), "deep-kick.rezavoice: rejected by strict"));
    }
}

TEST (library_validator_rejects_duplicate_names_slugs_and_orphans)
{
    {
        TempLibrary lib;
        writeGood (lib);
        lib.write ("kits/classics/beta-kit.rezakit", serializeStateXml (KitSnapshot::makeDefault(), "Alpha Kit"));
        CHECK (hasError (validateLibrary (lib.root), "duplicate kitName 'Alpha Kit'"));
    }
    {
        TempLibrary lib;
        writeGood (lib);
        lib.write ("kits/classics/beta-kit.rezakit", serializeStateXml (KitSnapshot::makeDefault(), "Beta Kit Two"));
        CHECK (hasError (validateLibrary (lib.root), "slug 'beta-kit' must equal"));
    }
    {
        TempLibrary lib;
        writeGood (lib);
        lib.write ("manifest.xml", replaced (manifestText(), "file=\"kits/classics/beta-kit.rezakit\"", "file=\"kits/electro/beta-kit.rezakit\""));
        lib.write ("kits/electro/beta-kit.rezakit", lib.read ("kits/classics/beta-kit.rezakit"));
        CHECK (hasError (validateLibrary (lib.root), "expected path kits/classics/beta-kit.rezakit"));
    }
    {
        TempLibrary lib;
        writeGood (lib);
        lib.write ("kits/classics/gamma-kit.rezakit", serializeStateXml (KitSnapshot::makeDefault(), "Gamma Kit"));
        CHECK (hasError (validateLibrary (lib.root), "kits/classics/gamma-kit.rezakit: not listed"));
    }
    {
        TempLibrary lib;
        writeGood (lib);
        lib.write ("voices/snare/stray.rezavoice", serializeVoiceXml (VoiceSnapshot::makeDefault(), "Stray"));
        CHECK (hasError (validateLibrary (lib.root), "voices/snare/stray.rezavoice: not listed"));
    }
    {
        TempLibrary lib;
        writeGood (lib);
        lib.write ("manifest.xml", replaced (manifestText(), "id=\"beta-kit\" file=\"kits/classics/beta-kit.rezakit\"", "id=\"beta-kit\" file=\"kits/classics/alpha-kit.rezakit\""));
        CHECK (hasError (validateLibrary (lib.root), "listed twice"));
    }
}

TEST (library_validator_checks_declared_engine_and_voice_type)
{
    {
        TempLibrary lib;
        writeGood (lib);
        lib.write ("manifest.xml", manifestText ("", "warm"));
        CHECK (hasError (validateLibrary (lib.root), "engine declared warm, calculated club"));
    }
    {
        // With a single engine every kit is a 909 kit.
        CHECK (computeKitEngine (KitSnapshot::makeDefault()) == "club");
    }
    {
        // A kit that mixes engines is "MIX", even with 15 voices on one engine.
        auto snap = KitSnapshot::makeDefault();
        snap.values[static_cast<std::size_t> (voiceParamIndex (5, VoiceParam::Model))] = static_cast<float> (Model::MWarm);
        CHECK (computeKitEngine (snap) == "MIX");
    }
    {
        TempLibrary lib;
        writeGood (lib);
        lib.write ("manifest.xml", replaced (manifestText(), "type=\"kick\" engine=\"club\"", "type=\"kick\" engine=\"warm\""));
        CHECK (hasError (validateLibrary (lib.root), "deep-kick.rezavoice: engine declared warm"));
    }
    {
        TempLibrary lib;
        writeGood (lib);
        lib.write ("manifest.xml", replaced (manifestText(), "type=\"kick\"", "type=\"snare\""));
        CHECK (hasError (validateLibrary (lib.root), "expected path voices/snare/deep-kick.rezavoice"));
    }
}

TEST (library_validator_rejects_any_sample_layer)
{
    {
        TempLibrary lib;
        const auto r = validateWithAlpha (lib, [] (KitSnapshot& s) { s.samplePaths[1] = "/home/someone/kick.wav"; });
        CHECK (hasError (r, "is not allowed in a library preset"));
    }
    {
        TempLibrary lib;
        writeGood (lib);
        VoiceSnapshot v = VoiceSnapshot::makeDefault();
        v.samplePath = "/home/someone/kick.wav";
        lib.write ("voices/kick/deep-kick.rezavoice", serializeVoiceXml (v, "Deep Kick"));
        CHECK (hasError (validateLibrary (lib.root), "deep-kick.rezavoice: sample"));
    }
}

TEST (library_validator_enforces_routing_macros_and_defaults)
{
    {
        TempLibrary lib;
        CHECK (hasError (validateWithAlpha (lib, [] (KitSnapshot& s) { s.outputBuses[2] = 3; }), "outputBus must be 0"));
    }
    {
        TempLibrary lib;
        CHECK (hasError (validateWithAlpha (lib, [] (KitSnapshot& s) { s.values[static_cast<std::size_t> (voiceParamIndex (4, VoiceParam::Mute))] = 1.0f; }),
                         "mute and solo must be 0"));
    }
    {
        TempLibrary lib;
        CHECK (hasError (validateWithAlpha (lib, [] (KitSnapshot& s) { s.values[static_cast<std::size_t> (voiceParamIndex (5, VoiceParam::Solo))] = 1.0f; }),
                         "mute and solo must be 0"));
    }
    for (const auto macro : { MasterParam::MacroDecay, MasterParam::MacroTone, MasterParam::MacroPunch, MasterParam::MacroTune })
    {
        TempLibrary lib;
        const auto r = validateWithAlpha (lib, [&] (KitSnapshot& s) { s.values[static_cast<std::size_t> (masterParamIndex (macro))] = 10.0f; });
        CHECK (hasError (r, "must be neutral"));
    }
    {
        TempLibrary lib;
        const auto r = validateWithAlpha (lib, [] (KitSnapshot& s) { s.midiNotes[0] = 60; });
        CHECK (hasError (r, "MIDI note differs from the default and notes does not explain why"));
    }
    {
        TempLibrary lib;
        const auto r = validateWithAlpha (lib, [] (KitSnapshot& s) { s.chokeGroups[3] = 2; });
        CHECK (hasError (r, "choke group differs from the default"));
    }
    {
        // With a reason in notes the deviation is only a warning.
        TempLibrary lib;
        const auto r = validateWithAlpha (lib, [] (KitSnapshot& s) { s.chokeGroups[3] = 2; }, manifestText ("", "club", "The hat has its own choke."));
        CHECK (r.errors.empty());
        CHECK (r.warnings.size() == 1);
    }
}

namespace
{

KitAudit auditWith (const std::string& id, std::vector<Issue> issues)
{
    KitAudit k;
    k.source.id = id;
    k.source.name = id;
    k.source.genre = "classics";
    k.source.valid = true;
    k.issues = std::move (issues);
    return k;
}

} // namespace

TEST (waivers_turn_warnings_into_waived_but_never_hide_a_fail)
{
    std::vector<KitAudit> audits;
    audits.push_back (auditWith ("alpha-kit", { { Severity::Warn, 3, "rel", "level" }, { Severity::Fail, 3, "peak", "clip" },
                                                { Severity::Warn, 3, "hi", "bright" }, { Severity::Warn, -1, "kit", "loud" } }));
    audits.push_back (auditWith ("beta-kit", { { Severity::Warn, 3, "rel", "level" } }));

    const auto csvBefore = makeCsvReport (audits);
    const auto mdBefore = makeMarkdownReport (audits);
    CHECK (applyWaivers (audits, {}).empty());
    CHECK (makeCsvReport (audits) == csvBefore && makeMarkdownReport (audits) == mdBefore); // no <WAIVE>: same output
    CHECK (mdBefore.find ("WAIVED") == std::string::npos);

    const std::vector<Waiver> waivers {
        { "alpha-kit", "rel", "On purpose", 3 },
        { "alpha-kit", "peak", "A FAIL stays a FAIL", 3 },
        { "alpha-kit", "kit", "Loud kit", -1 },
        { "alpha-kit", "crest", "Nothing to waive", 3 },
        { "gamma-kit", "rel", "Kit not in this run", 3 },
    };
    const auto stale = applyWaivers (audits, waivers);

    const auto& a = audits[0];
    CHECK (a.issues[0].severity == Severity::Waived);
    CHECK (a.issues[1].severity == Severity::Fail);
    CHECK (a.issues[2].severity == Severity::Warn);
    CHECK (a.issues[3].severity == Severity::Waived);
    CHECK (a.count (Severity::Fail) == 1 && a.count (Severity::Warn) == 1 && a.count (Severity::Waived) == 2);
    CHECK (audits[1].issues[0].severity == Severity::Warn); // another kit is untouched

    CHECK (stale.size() == 2); // the FAIL waiver matched no WARN, `crest` matched nothing; gamma-kit is not in the run
    CHECK (stale[0].metric == "peak" && stale[1].metric == "crest");

    CHECK (voiceStatus (a, 3) == "FAIL");
    CHECK (voiceStatus (a, -1) == "WAIVED");
    CHECK (voiceStatus (a, 5) == "PASS");

    const auto md = makeMarkdownReport (audits);
    CHECK (md.find ("**WAIVED** `rel`") != std::string::npos);
    CHECK (md.find ("· 2 WAIVED ·") != std::string::npos);
}

TEST (waived_voices_are_reported_in_the_csv)
{
    KitAudit k = auditWith ("alpha-kit", { { Severity::Warn, 3, "rel", "level" } });
    k.voices[3].rendered = true;
    CHECK (makeCsvReport ({ k }).find (",WARN,rel") != std::string::npos);

    std::vector<KitAudit> audits { k };
    applyWaivers (audits, { { "alpha-kit", "rel", "x", 3 } });
    CHECK (makeCsvReport (audits).find (",WAIVED,rel") != std::string::npos);
}

TEST (engine_curve_and_909_xml_validation)
{
    using dsp::EngineCurve;

    const auto linC = EngineCurve::lin (2.0f, 3.1f);
    CHECK (linC.eval (0.0f) == 2.0f);
    CHECK (linC.eval (0.5f) == 2.0f + 3.1f * 0.5f);
    CHECK (linC.eval (1.0f) == 2.0f + 3.1f * 1.0f);

    const auto expC = EngineCurve::exp (95.0f, 720.0f);
    CHECK (expC.eval (0.5f) == dsp::expRange (0.5f, 95.0f, 720.0f));
    CHECK (expC.eval (0.25f) == dsp::expRange (0.25f, 95.0f, 720.0f));

    const auto k5 = EngineCurve::knots5 (10.0f, 20.0f, 50.0f, 90.0f, 170.0f);
    CHECK (std::fabs (k5.eval (-0.2f) - 10.0f) < 1.0e-5f);
    CHECK (std::fabs (k5.eval (0.0f)  - 10.0f) < 1.0e-5f);
    CHECK (std::fabs (k5.eval (0.25f) - 20.0f) < 1.0e-5f);
    CHECK (std::fabs (k5.eval (0.50f) - 50.0f) < 1.0e-5f);
    CHECK (std::fabs (k5.eval (0.75f) - 90.0f) < 1.0e-5f);
    CHECK (std::fabs (k5.eval (1.00f) - 170.0f) < 1.0e-5f);
    CHECK (std::fabs (k5.eval (1.30f) - 170.0f) < 1.0e-5f);
    CHECK (std::fabs (k5.eval (0.375f) - 35.0f) < 1.0e-5f); // midpoint between 20 and 50

    // Real library/engines/club.xml parses cleanly.
    std::string xmlText;
    CHECK (detail::readWholeFile (fs::path (REZA_SOURCE_DIR) / "library" / "engines" / "club.xml", xmlText));
    ParsedEngine909 parsed;
    std::string err;
    CHECK (parseEngine909Xml (xmlText, parsed, err));

    // Replacing an exp curve with knots5 is accepted.
    std::string withKnots = xmlText;
    const auto pos = withKnots.find ("<CURVE name=\"bodyLpHz\"");
    CHECK (pos != std::string::npos);
    const auto endPos = withKnots.find ("/>", pos);
    CHECK (endPos != std::string::npos);
    withKnots.replace (pos, (endPos - pos) + 2,
        "<CURVE name=\"bodyLpHz\" type=\"knots5\" k0=\"480\" k1=\"540\" k2=\"612\" k3=\"690\" k4=\"780\"/>");
    CHECK (parseEngine909Xml (withKnots, parsed, err));
    CHECK (parsed.sections.at ("KICK").curves.at ("bodyLpHz").kind == EngineCurve::Kind::Knots5);

    // Invalid exp bound lo <= 0 is rejected.
    std::string badExp = xmlText;
    const auto expPos = badExp.find ("<CURVE name=\"bodyLpHz\"");
    CHECK (expPos != std::string::npos);
    const auto loPos = badExp.find ("lo=\"", expPos);
    const auto loEnd = badExp.find ('"', loPos + 4);
    badExp.replace (loPos, (loEnd - loPos) + 1, "lo=\"0\"");
    CHECK (! parseEngine909Xml (badExp, parsed, err));

    // Missing required parameter is rejected.
    std::string missingParam = xmlText;
    const auto mpos = missingParam.find ("<PARAM name=\"holdMsA\"");
    CHECK (mpos != std::string::npos);
    const auto mend = missingParam.find ("/>", mpos);
    CHECK (mend != std::string::npos);
    missingParam.erase (mpos, (mend - mpos) + 2);
    CHECK (! parseEngine909Xml (missingParam, parsed, err));

    // Clap array longer than 8 is rejected.
    std::string tooManyBursts = xmlText;
    const auto bpos = tooManyBursts.find ("values=\"0.9,11.7,22.2,32.7,40.5\"");
    CHECK (bpos != std::string::npos);
    tooManyBursts.replace (bpos, 32, "values=\"0,1,2,3,4,5,6,7,8\"");
    CHECK (! parseEngine909Xml (tooManyBursts, parsed, err));

    // Clap numBursts exceeding array length is rejected.
    std::string shortBurstArray = xmlText;
    const auto npos = shortBurstArray.find ("<PARAM name=\"numBursts\" value=\"5\"/>");
    CHECK (npos != std::string::npos);
    shortBurstArray.replace (npos, 35, "<PARAM name=\"numBursts\" value=\"6\"/>");
    CHECK (! parseEngine909Xml (shortBurstArray, parsed, err));

    // Rim and Tom 3-element arrays reject wrong lengths.
    std::string badRimArray = xmlText;
    const std::string rimTag = "<ARRAY name=\"modeHz\" values=\"";
    const auto rpos = badRimArray.find (rimTag);
    CHECK (rpos != std::string::npos);
    const auto rend = badRimArray.find ('"', rpos + rimTag.size());
    CHECK (rend != std::string::npos);
    badRimArray.replace (rpos + rimTag.size(), rend - (rpos + rimTag.size()), "215.2,470.8");
    CHECK (! parseEngine909Xml (badRimArray, parsed, err));

    std::string badTomArray = xmlText;
    const std::string tomTag = "<ARRAY name=\"baseFreqHz\" values=\"";
    const auto tpos = badTomArray.find (tomTag);
    CHECK (tpos != std::string::npos);
    const auto tend = badTomArray.find ('"', tpos + tomTag.size());
    CHECK (tend != std::string::npos);
    badTomArray.replace (tpos + tomTag.size(), tend - (tpos + tomTag.size()), "90.5,118.5,151.5,200");
    CHECK (! parseEngine909Xml (badTomArray, parsed, err));
}

TEST (kick909_custom_data_pointer_override)
{
    dsp::KickVoice defKick (false);
    dsp::KickVoice modKick (false);
    defKick.prepare (48000.0, 1u);
    modKick.prepare (48000.0, 1u);

    dsp::Kick909Data custom = dsp::kDefaultKick909Data;
    custom.bodyOutGain *= 0.5f;
    modKick.setKick909Data (&custom);

    dsp::VoiceControl ctrl {};
    ctrl.model = Model::MClub;
    defKick.trigger (0.9f, ctrl);
    modKick.trigger (0.9f, ctrl);

    double eDef = 0.0, eMod = 0.0;
    for (int i = 0; i < 4800; ++i)
    {
        const float a = defKick.process (ctrl);
        const float b = modKick.process (ctrl);
        eDef += static_cast<double> (a) * a;
        eMod += static_cast<double> (b) * b;
    }
    CHECK (eDef > 0.0 && eMod > 0.0 && eMod < eDef * 0.5);
}

TEST (snare909_custom_data_pointer_override)
{
    dsp::SnareVoice defSnare (false);
    dsp::SnareVoice modSnare (false);
    defSnare.prepare (48000.0, 1u);
    modSnare.prepare (48000.0, 1u);

    dsp::Snare909Data custom = dsp::kDefaultSnare909Data;
    custom.outGain *= 0.5f;
    modSnare.setSnare909Data (&custom);

    dsp::VoiceControl ctrl {};
    ctrl.model = Model::MClub;
    defSnare.trigger (0.9f, ctrl);
    modSnare.trigger (0.9f, ctrl);

    double eDef = 0.0, eMod = 0.0;
    for (int i = 0; i < 4800; ++i)
    {
        const float a = defSnare.process (ctrl);
        const float b = modSnare.process (ctrl);
        eDef += static_cast<double> (a) * a;
        eMod += static_cast<double> (b) * b;
    }
    CHECK (eDef > 0.0 && eMod > 0.0 && eMod < eDef * 0.5);
}

TEST (clap909_custom_data_pointer_override)
{
    dsp::ClapVoice defClap;
    dsp::ClapVoice modClap;
    defClap.prepare (48000.0, 1u);
    modClap.prepare (48000.0, 1u);

    dsp::Clap909Data custom = dsp::kDefaultClap909Data;
    custom.outGain *= 0.5f;
    modClap.setClap909Data (&custom);

    dsp::VoiceControl ctrl {};
    ctrl.model = Model::MClub;
    defClap.trigger (0.9f, ctrl);
    modClap.trigger (0.9f, ctrl);

    double eDef = 0.0, eMod = 0.0;
    for (int i = 0; i < 4800; ++i)
    {
        const float a = defClap.process (ctrl);
        const float b = modClap.process (ctrl);
        eDef += static_cast<double> (a) * a;
        eMod += static_cast<double> (b) * b;
    }
    CHECK (eDef > 0.0 && eMod > 0.0 && eMod < eDef * 0.5);
}

TEST (rim909_custom_data_pointer_override)
{
    dsp::PercVoice defRim (false);
    dsp::PercVoice modRim (false);
    defRim.prepare (48000.0, 1u);
    modRim.prepare (48000.0, 1u);

    dsp::Rim909Data custom = dsp::kDefaultRim909Data;
    custom.outGain *= 0.5f;
    modRim.setRim909Data (&custom);

    dsp::VoiceControl ctrl {};
    ctrl.model = Model::MClub;
    defRim.trigger (0.9f, ctrl);
    modRim.trigger (0.9f, ctrl);

    double eDef = 0.0, eMod = 0.0;
    for (int i = 0; i < 4800; ++i)
    {
        const float a = defRim.process (ctrl);
        const float b = modRim.process (ctrl);
        eDef += static_cast<double> (a) * a;
        eMod += static_cast<double> (b) * b;
    }
    CHECK (eDef > 0.0 && eMod > 0.0 && eMod < eDef * 0.5);
}

TEST (tom909_custom_data_pointer_override)
{
    dsp::TomVoice defTom (dsp::TomRegister::Mid);
    dsp::TomVoice modTom (dsp::TomRegister::Mid);
    defTom.prepare (48000.0, 1u);
    modTom.prepare (48000.0, 1u);

    dsp::Tom909Data custom = dsp::kDefaultTom909Data;
    custom.regGain[1] *= 0.5f;
    modTom.setTom909Data (&custom);

    dsp::VoiceControl ctrl {};
    ctrl.model = Model::MClub;
    defTom.trigger (0.9f, ctrl);
    modTom.trigger (0.9f, ctrl);

    double eDef = 0.0, eMod = 0.0;
    for (int i = 0; i < 4800; ++i)
    {
        const float a = defTom.process (ctrl);
        const float b = modTom.process (ctrl);
        eDef += static_cast<double> (a) * a;
        eMod += static_cast<double> (b) * b;
    }
    CHECK (eDef > 0.0 && eMod > 0.0 && eMod < eDef * 0.5);
}
