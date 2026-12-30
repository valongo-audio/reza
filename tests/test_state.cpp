#include "check.h"
#include "RezaFactoryKits.h"
#include "RezaState.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

using namespace reza;

TEST (state_roundtrip_xml)
{
    auto orig = factory_kits::byId ("session-house")->build();
    orig.midiChannel = 10;
    orig.midiNotes[0] = 35;
    orig.midiNotes[15] = 55;
    orig.chokeGroups[5] = 2;
    orig.chokeGroups[14] = 3;
    orig.outputBuses[0] = 1;
    orig.outputBuses[1] = 2;
    orig.outputBuses[15] = 16;
    orig.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Tune))] = -3.25f;
    orig.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SampleMix))] = 65.0f;
    orig.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SamplePitch))] = -4.5f;
    orig.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SampleFilter))] = -38.0f;
    orig.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SampleReverse))] = 1.0f;
    orig.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SamplePhaseInvert))] = 1.0f;
    orig.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SampleChromatic))] = 1.0f;
    orig.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SampleChromaticRange))] = 18.0f;
    orig.values[static_cast<std::size_t> (voiceParamIndex (1, VoiceParam::RoomSend))] = 34.5f;
    orig.values[static_cast<std::size_t> (voiceParamIndex (15, VoiceParam::Drive))] = 42.0f;
    orig.values[static_cast<std::size_t> (voiceParamIndex (15, VoiceParam::RoomSend))] = 58.0f;
    orig.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Drive))] = 48.0f;
    orig.values[static_cast<std::size_t> (masterParamIndex (MasterParam::DriveMode))] = 2.0f; // Hard
    orig.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Transients))] = 35.0f;
    orig.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Boom))] = 28.0f;
    orig.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Tilt))] = 24.5f;
    orig.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Mix))] = 72.0f;
    orig.values[static_cast<std::size_t> (masterParamIndex (MasterParam::RoomSize))] = 62.0f;
    orig.values[static_cast<std::size_t> (masterParamIndex (MasterParam::RoomDamp))] = 31.0f;
    orig.values[static_cast<std::size_t> (masterParamIndex (MasterParam::RoomHpf))] = 320.0f;
    orig.values[static_cast<std::size_t> (masterParamIndex (MasterParam::RoomReturn))] = 44.0f;
    orig.values[static_cast<std::size_t> (masterParamIndex (MasterParam::SnareBuzz))] = 26.0f;
    orig.values[static_cast<std::size_t> (masterParamIndex (MasterParam::MacroDecay))] = -22.5f;
    orig.values[static_cast<std::size_t> (masterParamIndex (MasterParam::MacroTone))] = 18.0f;
    orig.values[static_cast<std::size_t> (masterParamIndex (MasterParam::MacroPunch))] = 34.0f;
    orig.values[static_cast<std::size_t> (masterParamIndex (MasterParam::MacroTune))] = 5.5f;
    orig.values[static_cast<std::size_t> (masterParamIndex (MasterParam::MacroTuneScope))] = 0.0f; // All
    orig.samplePaths[0] = "/home/studio/Samples/Kick & Sub \"909\".wav";
    orig.samplePaths[3] = "/nonexistent/missing/hat_sample.aiff";

    const std::string origName = "House & Techno <Live>";
    const std::string xml = serializeStateXml (orig, origName);
    CHECK (xml.find ("<REZA version=\"1\">") != std::string::npos);

    KitSnapshot loaded = KitSnapshot::makeDefault();
    std::string loadedName = "Untouched";
    CHECK (deserializeStateXml (xml, loaded, loadedName));
    CHECK (loadedName == origName);
    CHECK (loaded.midiChannel == 10);
    CHECK (loaded.midiNotes[0] == 35);
    CHECK (loaded.midiNotes[15] == 55);
    CHECK (loaded.chokeGroups[5] == 2);
    CHECK (loaded.chokeGroups[14] == 3);
    CHECK (loaded.outputBuses[0] == 1);
    CHECK (loaded.outputBuses[1] == 2);
    CHECK (loaded.outputBuses[2] == 0);
    CHECK (loaded.outputBuses[15] == 16);
    CHECK (loaded.samplePaths[0] == orig.samplePaths[0]);
    CHECK (loaded.samplePaths[3] == orig.samplePaths[3]);
    CHECK (loaded.samplePaths[1].empty());

    for (int i = 0; i < kTotalParams; ++i)
        CHECK (std::fabs (loaded.values[static_cast<std::size_t> (i)] - orig.values[static_cast<std::size_t> (i)]) < 1e-3f);
}

TEST (state_channel_strip_params_round_trip_and_are_strict)
{
    KitSnapshot orig = KitSnapshot::makeDefault();
    const auto set = [&orig] (int v, VoiceParam p, float x) { orig.values[static_cast<std::size_t> (voiceParamIndex (v, p))] = x; };
    set (0, VoiceParam::EqHpf, 80.0f);
    set (0, VoiceParam::EqLow, 4.5f);
    set (0, VoiceParam::EqMid, -3.0f);
    set (0, VoiceParam::EqMidFreq, 350.0f);
    set (0, VoiceParam::EqHigh, 2.0f);
    set (3, VoiceParam::CompThresh, -18.5f);
    set (3, VoiceParam::CompRatio, 6.0f);
    set (3, VoiceParam::CompMakeup, 3.5f);
    set (3, VoiceParam::CompMode, 1.0f);

    const std::string xml = serializeStateXml (orig, "Strip");
    KitSnapshot loaded = KitSnapshot::makeDefault();
    std::string name;
    CHECK (deserializeStateXml (xml, loaded, name));
    for (int i = 0; i < kTotalParams; ++i)
        CHECK (loaded.values[static_cast<std::size_t> (i)] == orig.values[static_cast<std::size_t> (i)]);

    const auto rejects = [&] (const std::string& bad)
    {
        KitSnapshot target = KitSnapshot::makeDefault();
        std::string n = "Sentinel";
        CHECK (! deserializeStateXml (bad, target, n));
        CHECK (n == "Sentinel");
    };

    // A missing attribute and an out-of-range value reject the whole state (no migration).
    for (const char* attr : { "eq_hpf", "eq_low", "eq_mid", "eq_mid_freq", "eq_high", "comp_thresh", "comp_ratio", "comp_makeup", "comp_mode" })
    {
        std::string missing = xml;
        const auto pos = missing.find (std::string (" ") + attr + "=\"");
        CHECK (pos != std::string::npos);
        const auto endq = missing.find ('"', pos + std::string (attr).size() + 3);
        missing.erase (pos, endq - pos + 1);
        rejects (missing);
    }
    const auto outOfRange = [&] (const std::string& attr, const std::string& value)
    {
        std::string bad = xml;
        const auto pos = bad.find (" " + attr + "=\"");
        CHECK (pos != std::string::npos);
        const auto start = pos + attr.size() + 3;
        bad.replace (start, bad.find ('"', start) - start, value);
        rejects (bad);
    };
    outOfRange ("eq_hpf", "10");
    outOfRange ("eq_low", "13");
    outOfRange ("eq_mid_freq", "5000");
    outOfRange ("comp_thresh", "-50");
    outOfRange ("comp_ratio", "1");
    outOfRange ("comp_makeup", "13");
    outOfRange ("comp_mode", "2");
}

TEST (state_cc_map_and_ccvoice_round_trip_and_are_strict)
{
    using dsp::CcEntry;
    using dsp::CcKind;
    const auto kit = factory_kits::byId ("detroit-techno")->build();

    // Neutral settings: ccvoice 0, no <CCMAP> at all
    {
        const std::string xml = serializeStateXml (kit, "Neutral");
        CHECK (xml.find ("ccvoice=\"0\"") != std::string::npos);
        CHECK (xml.find ("CCMAP") == std::string::npos);
        KitSnapshot snap; std::string name; CcSettings cc;
        cc.ccVoice = 9; cc.entries.push_back ({ 1, CcKind::Voice, 0 });
        CHECK (deserializeStateXml (xml, snap, name, &cc));
        CHECK (cc.ccVoice == 0 && cc.entries.empty());
    }

    // Round trip of a full map
    CcSettings in;
    in.ccVoice = 11;
    in.entries = { { 74, CcKind::Voice, static_cast<int> (VoiceParam::Filter) },
                   { 1, CcKind::Voice, static_cast<int> (VoiceParam::Decay) },
                   { 20, CcKind::Master, static_cast<int> (MasterParam::Drive) } };
    const std::string xml = serializeStateXml (kit, "With CC", in);
    CHECK (xml.find ("<REZA version=\"1\">") != std::string::npos);
    {
        KitSnapshot snap; std::string name; CcSettings out;
        CHECK (deserializeStateXml (xml, snap, name, &out));
        CHECK (out.ccVoice == 11);
        CHECK (out.entries.size() == 3);
        for (std::size_t i = 0; i < 3; ++i)
            CHECK (out.entries[i].cc == in.entries[i].cc && out.entries[i].kind == in.entries[i].kind
                   && out.entries[i].param == in.entries[i].param);
        CHECK (deserializeStateXml (xml, snap, name)); // callers that ignore the controller settings still validate them
    }

    const auto rejects = [&] (const std::string& bad)
    {
        KitSnapshot snap = kit; std::string name = "Sentinel"; CcSettings cc; cc.ccVoice = 5;
        CHECK (! deserializeStateXml (bad, snap, name, &cc));
        CHECK (name == "Sentinel" && cc.ccVoice == 5 && cc.entries.empty());
    };
    const auto replaceOnce = [&] (const std::string& from, const std::string& to)
    {
        std::string bad = xml;
        const auto pos = bad.find (from);
        CHECK (pos != std::string::npos);
        bad.replace (pos, from.size(), to);
        return bad;
    };
    const std::string firstCc = "<CC cc=\"74\" kind=\"v\" param=\"" + std::to_string (static_cast<int> (VoiceParam::Filter)) + "\"/>";
    CHECK (xml.find (firstCc) != std::string::npos);

    // ccvoice: required, 0..15
    rejects (replaceOnce (" ccvoice=\"11\"", ""));
    rejects (replaceOnce ("ccvoice=\"11\"", "ccvoice=\"16\""));
    rejects (replaceOnce ("ccvoice=\"11\"", "ccvoice=\"-1\""));
    rejects (replaceOnce ("ccvoice=\"11\"", "ccvoice=\"x\""));

    // Entries: reserved CCs, out-of-range cc, bad kind, bad or non-Float param, repeated CC or destination
    for (const int cc : { 120, 121, 123, 128, -1 })
        rejects (replaceOnce (firstCc, "<CC cc=\"" + std::to_string (cc) + "\" kind=\"v\" param=\"0\"/>"));
    rejects (replaceOnce ("kind=\"v\" param=\"" + std::to_string (static_cast<int> (VoiceParam::Filter)) + "\"",
                          "kind=\"x\" param=\"" + std::to_string (static_cast<int> (VoiceParam::Filter)) + "\""));
    rejects (replaceOnce (firstCc, "<CC cc=\"74\" kind=\"v\" param=\"" + std::to_string (kParamsPerVoice) + "\"/>"));
    rejects (replaceOnce (firstCc, "<CC cc=\"74\" kind=\"m\" param=\"" + std::to_string (kMasterParams) + "\"/>"));
    rejects (replaceOnce (firstCc, "<CC cc=\"74\" kind=\"v\" param=\"" + std::to_string (static_cast<int> (VoiceParam::Mute)) + "\"/>"));
    rejects (replaceOnce (firstCc, "<CC cc=\"74\" kind=\"v\"/>"));
    rejects (replaceOnce (firstCc, "<CC cc=\"1\" kind=\"v\" param=\"" + std::to_string (static_cast<int> (VoiceParam::Filter)) + "\"/>")); // CC 1 twice
    rejects (replaceOnce (firstCc, "<CC cc=\"74\" kind=\"v\" param=\"" + std::to_string (static_cast<int> (VoiceParam::Decay)) + "\"/>")); // Decay twice
    rejects (replaceOnce (firstCc, "<CC cc=\"74\" kind=\"v\" param=\"" + std::to_string (static_cast<int> (VoiceParam::Filter)) + "\">"
                                   "</CC>"));
    rejects (replaceOnce (firstCc, "<OTHER/>"));

    // Two <CCMAP> blocks, a CCMAP closing tag with another name, and a map cut short
    rejects (replaceOnce ("</CCMAP>", "</CCMAP>\n  <CCMAP/>"));
    rejects (replaceOnce ("</CCMAP>", "</CC_MAP>"));
    rejects (replaceOnce ("  </CCMAP>\n", ""));

    // More than 32 entries
    {
        CcSettings big;
        for (int i = 0; i < dsp::kMaxCcMappings; ++i)
            big.entries.push_back ({ i, CcKind::Voice, i % 8 });
        // 32 distinct CCs but repeated destinations: rejected by the one-destination rule
        rejects (serializeStateXml (kit, "Big", big));

        CcSettings ok;
        int n = 0;
        for (int cc = 0; cc < 128 && n < dsp::kMaxCcMappings; ++cc)
        {
            if (! dsp::CcMap::isAssignableCc (cc))
                continue;
            // find a free Float destination for this entry
            for (int p = 0; p < kParamsPerVoice; ++p)
            {
                const CcEntry e { cc, CcKind::Voice, p };
                bool used = false;
                for (const auto& o : ok.entries) used = used || o.param == p;
                if (dsp::CcMap::isValid (e) && ! used) { ok.entries.push_back (e); ++n; break; }
            }
        }
        CHECK (static_cast<int> (ok.entries.size()) == dsp::kMaxCcMappings);
        KitSnapshot snap; std::string name; CcSettings out;
        CHECK (deserializeStateXml (serializeStateXml (kit, "Full", ok), snap, name, &out));
        CHECK (static_cast<int> (out.entries.size()) == dsp::kMaxCcMappings);

        CcSettings over = ok;
        over.entries.push_back ({ 100, CcKind::Master, static_cast<int> (MasterParam::Drive) });
        rejects (serializeStateXml (kit, "Over", over));
    }
}

TEST (state_strict_rejection_leaves_target_intact)
{
    const auto sentinel = factory_kits::byId ("detroit-techno")->build();
    const std::string sentinelName = "Sentinel Kit";

    const auto checkRejected = [&] (const std::string& badXml)
    {
        KitSnapshot target = sentinel;
        std::string targetName = sentinelName;
        CHECK (! deserializeStateXml (badXml, target, targetName));
        CHECK (targetName == sentinelName);
        CHECK (target.midiChannel == sentinel.midiChannel);
        for (int i = 0; i < kTotalParams; ++i)
            CHECK (target.values[static_cast<std::size_t> (i)] == sentinel.values[static_cast<std::size_t> (i)]);
    };

    const std::string validXml = serializeStateXml (KitSnapshot::makeDefault(), "Good");

    // Empty and garbage
    checkRejected ("");
    checkRejected ("not xml at all");
    checkRejected ("<OTHER version=\"1\"/>");

    // Wrong versions (anything but the current version="1" must be strictly rejected without migration)
    {
        const auto pos = validXml.find ("version=\"1\"");
        CHECK (pos != std::string::npos);

        for (const char* badVer : { "version=\"17\"", "version=\"16\"", "version=\"6\"", "version=\"5\"", "version=\"3\"", "version=\"2\"", "version=\"0\"" })
        {
            std::string bad = validXml;
            bad.replace (pos, 11, badVer);
            checkRejected (bad);
        }
    }

    // Out-of-range Global Tune macro must be strictly rejected
    {
        std::string badMacroTune = validXml;
        const auto pos = badMacroTune.find ("master_macro_tune=\"");
        CHECK (pos != std::string::npos);
        const auto endq = badMacroTune.find ('"', pos + 19);
        badMacroTune.replace (pos + 19, endq - (pos + 19), "18.0");
        checkRejected (badMacroTune);
    }

    // Out-of-range Sample Chromatic Range must be strictly rejected
    {
        std::string badChromRange = validXml;
        const auto pos = badChromRange.find ("sample_chromatic_range=\"");
        CHECK (pos != std::string::npos);
        const auto endq = badChromRange.find ('"', pos + 24);
        badChromRange.replace (pos + 24, endq - (pos + 24), "36");
        checkRejected (badChromRange);
    }

    // Out-of-range Room HPF must be strictly rejected
    {
        std::string badHpf = validXml;
        const auto pos = badHpf.find ("master_room_hpf=\"");
        CHECK (pos != std::string::npos);
        const auto endq = badHpf.find ('"', pos + 17);
        badHpf.replace (pos + 17, endq - (pos + 17), "20.0");
        checkRejected (badHpf);
    }

    // Missing room_send attribute must be strictly rejected
    {
        std::string noRoomSend = validXml;
        const auto pos = noRoomSend.find (" room_send=\"");
        CHECK (pos != std::string::npos);
        const auto endq = noRoomSend.find ('"', pos + 12);
        noRoomSend.erase (pos, endq - pos + 1);
        checkRejected (noRoomSend);
    }

    // Out-of-range tune value
    {
        std::string badTune = validXml;
        const auto pos = badTune.find ("tune=\"0\"");
        if (pos != std::string::npos)
        {
            badTune.replace (pos, 8, "tune=\"99.0\"");
            checkRejected (badTune);
        }
        else
        {
            const auto pos2 = badTune.find ("tune=\"");
            CHECK (pos2 != std::string::npos);
            const auto endq = badTune.find ('"', pos2 + 6);
            badTune.replace (pos2 + 6, endq - (pos2 + 6), "99.0");
            checkRejected (badTune);
        }
    }

    // NaN value
    {
        std::string nanXml = validXml;
        const auto pos = nanXml.find ("decay=\"");
        CHECK (pos != std::string::npos);
        const auto endq = nanXml.find ('"', pos + 7);
        nanXml.replace (pos + 7, endq - (pos + 7), "nan");
        checkRejected (nanXml);
    }

    // Missing voice
    {
        std::string missingVoice = validXml;
        const auto pos = missingVoice.find ("<VOICE index=\"7\"");
        CHECK (pos != std::string::npos);
        const auto end = missingVoice.find ("/>", pos);
        CHECK (end != std::string::npos);
        missingVoice.erase (pos, end - pos + 2);
        checkRejected (missingVoice);
    }

    // Out-of-range outputBus (> 16)
    {
        std::string badBus = validXml;
        const auto pos = badBus.find ("outputBus=\"0\"");
        CHECK (pos != std::string::npos);
        badBus.replace (pos, 13, "outputBus=\"17\"");
        checkRejected (badBus);
    }

    // Five engines: the state carries the `model` attribute, but not the removed 707 Clock / ACO controls
    CHECK (validXml.find (" model=\"0\"") != std::string::npos);
    {
        std::string badModel = validXml;
        const auto pos = badModel.find (" model=\"0\"");
        badModel.replace (pos, 10, " model=\"5\"");
        checkRejected (badModel);
    }
    CHECK (validXml.find ("gear_lofi_rate") == std::string::npos);
    CHECK (validXml.find ("gear_aco_") == std::string::npos);
    CHECK (validXml.find ("gear_lofi_crush") == std::string::npos); // replaced by SCULPT COLOR Bits
    CHECK (validXml.find (" sculpt_color_mode=\"0\"") != std::string::npos);

    // A state without a required voice parameter is rejected
    {
        std::string missing = validXml;
        const auto pos = missing.find (" sculpt_snap_amt=\"0\"");
        CHECK (pos != std::string::npos);
        missing.erase (pos, std::string (" sculpt_snap_amt=\"0\"").size());
        checkRejected (missing);
    }
}

TEST (state_all_factory_kits_and_user_preset_file_roundtrip)
{
    // Verify every embedded factory kit round-trips cleanly through XML
    CHECK (factory_kits::all().size() == 92);
    for (const auto& kit : factory_kits::all())
    {
        const auto orig = kit.build();
        const std::string xml = serializeStateXml (orig, kit.name);

        KitSnapshot loaded = KitSnapshot::makeDefault();
        std::string loadedName;
        CHECK (deserializeStateXml (xml, loaded, loadedName));
        CHECK (loadedName == kit.name);
        CHECK (loaded.isValid());

        for (int i = 0; i < kTotalParams; ++i)
            CHECK (std::fabs (loaded.values[static_cast<std::size_t> (i)]
                              - orig.values[static_cast<std::size_t> (i)]) < 1e-3f);
    }

    // Verify .rezakit user preset file write + read round-trip
    const std::string tmpPath = (std::filesystem::temp_directory_path() / "reza_test_preset.rezakit").u8string();
    auto customSnap = factory_kits::byId ("tape-dub")->build();
    customSnap.midiChannel = 7;
    customSnap.midiNotes[2] = 40;
    const std::string customName = "My Studio Sub Kit";

    {
        std::ofstream out (tmpPath, std::ios::binary | std::ios::trunc);
        CHECK (out.good());
        out << serializeStateXml (customSnap, customName);
    }

    std::string fileXml;
    {
        std::ifstream in (tmpPath, std::ios::binary);
        CHECK (in.good());
        std::ostringstream ss;
        ss << in.rdbuf();
        fileXml = ss.str();
    }
    std::remove (tmpPath.c_str());

    KitSnapshot reloaded = KitSnapshot::makeDefault();
    std::string reloadedName;
    CHECK (deserializeStateXml (fileXml, reloaded, reloadedName));
    CHECK (reloadedName == customName);
    CHECK (reloaded.midiChannel == 7);
    CHECK (reloaded.midiNotes[2] == 40);
    for (int i = 0; i < kTotalParams; ++i)
        CHECK (std::fabs (reloaded.values[static_cast<std::size_t> (i)]
                          - customSnap.values[static_cast<std::size_t> (i)]) < 1e-3f);
}

TEST (voice_preset_roundtrip_and_single_voice_isolation)
{
    auto kit = factory_kits::byId ("classic-club")->build();
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Tune))] = -3.5f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Decay))] = 78.0f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Drive))] = 42.5f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::GearPitchDepth))] = 145.0f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SculptColorMode))] = 3.0f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SculptColorAmount))] = 18.2f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SculptFilterMode))] = 2.0f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SculptCutoff))] = 2750.0f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SculptEnv))] = -42.0f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SculptReso))] = 64.0f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SculptSnap))] = 85.0f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SculptSnapFreq))] = 480.0f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SculptExcite))] = 30.0f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SculptFocus))] = 3000.0f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SampleMix))] = 35.0f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SamplePitch))] = 2.5f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SampleStart))] = 12.0f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SampleDecay))] = 92.0f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SampleFilter))] = 42.0f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SampleReverse))] = 1.0f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SamplePhaseInvert))] = 1.0f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SampleChromatic))] = 1.0f;
    kit.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SampleChromaticRange))] = 18.0f;
    kit.samplePaths[0] = "/home/studio/Samples/Tek & \"Kick\".wav";

    const VoiceSnapshot orig = VoiceSnapshot::fromKitSnapshot (kit, 0);
    const std::string presetName = "Tek Punch & Layer";
    const std::string xml = serializeVoiceXml (orig, presetName, 0);
    CHECK (xml.find ("<REZA_VOICE version=\"1\"") != std::string::npos);
    CHECK (xml.find ("<SCULPT sculpt_color_mode=\"3\" sculpt_color_amt=\"18.2\"") != std::string::npos);

    VoiceSnapshot loaded = VoiceSnapshot::makeDefault();
    std::string loadedName;
    CHECK (deserializeVoiceXml (xml, loaded, loadedName));
    CHECK (loadedName == presetName);
    CHECK (loaded.samplePath == orig.samplePath);
    for (std::size_t i = 0; i < orig.synthValues.size(); ++i)
        CHECK (std::fabs (loaded.synthValues[i] - orig.synthValues[i]) < 1e-3f);
    for (std::size_t i = 0; i < orig.gearValues.size(); ++i)
        CHECK (std::fabs (loaded.gearValues[i] - orig.gearValues[i]) < 1e-3f);
    for (std::size_t i = 0; i < orig.sculptValues.size(); ++i)
        CHECK (std::fabs (loaded.sculptValues[i] - orig.sculptValues[i]) < 1e-3f);
    for (std::size_t i = 0; i < orig.sampleValues.size(); ++i)
        CHECK (std::fabs (loaded.sampleValues[i] - orig.sampleValues[i]) < 1e-3f);

    // Apply loaded voice preset onto voice 8 (Kick B) and verify kit isolation
    auto targetKit = factory_kits::byId ("session-house")->build();
    targetKit.midiNotes[8] = 35;
    targetKit.chokeGroups[8] = 2;
    targetKit.outputBuses[8] = 4;
    targetKit.values[static_cast<std::size_t> (voiceParamIndex (8, VoiceParam::Volume))] = -3.2f;
    targetKit.values[static_cast<std::size_t> (voiceParamIndex (8, VoiceParam::Pan))] = -15.0f;
    const auto baselineKit = targetKit;

    loaded.applyToKitSnapshot (targetKit, 8);

    // Voice 8 synth, gear, and sample layer updated
    CHECK (std::fabs (targetKit.values[static_cast<std::size_t> (voiceParamIndex (8, VoiceParam::Tune))] - (-3.5f)) < 1e-3f);
    CHECK (std::fabs (targetKit.values[static_cast<std::size_t> (voiceParamIndex (8, VoiceParam::GearPitchDepth))] - 145.0f) < 1e-3f);
    CHECK (std::fabs (targetKit.values[static_cast<std::size_t> (voiceParamIndex (8, VoiceParam::SculptCutoff))] - 2750.0f) < 1e-3f);
    CHECK (std::fabs (targetKit.values[static_cast<std::size_t> (voiceParamIndex (8, VoiceParam::SculptSnap))] - 85.0f) < 1e-3f);
    CHECK (std::fabs (targetKit.values[static_cast<std::size_t> (voiceParamIndex (8, VoiceParam::SampleMix))] - 35.0f) < 1e-3f);
    CHECK (targetKit.samplePaths[8] == orig.samplePath);

    // Voice 8 routing and channel mix preserved
    CHECK (targetKit.midiNotes[8] == 35);
    CHECK (targetKit.chokeGroups[8] == 2);
    CHECK (targetKit.outputBuses[8] == 4);
    CHECK (std::fabs (targetKit.values[static_cast<std::size_t> (voiceParamIndex (8, VoiceParam::Volume))] - (-3.2f)) < 1e-4f);
    CHECK (std::fabs (targetKit.values[static_cast<std::size_t> (voiceParamIndex (8, VoiceParam::Pan))] - (-15.0f)) < 1e-4f);

    // All other voices and Master Bus remain untouched
    for (int v = 0; v < kNumVoices; ++v)
    {
        if (v == 8) continue;
        for (int p = 0; p < kParamsPerVoice; ++p)
        {
            const std::size_t idx = static_cast<std::size_t> (voiceParamIndex (v, static_cast<VoiceParam> (p)));
            CHECK (targetKit.values[idx] == baselineKit.values[idx]);
        }
    }
    for (int m = 0; m < kMasterParams; ++m)
    {
        const std::size_t idx = static_cast<std::size_t> (masterParamIndex (static_cast<MasterParam> (m)));
        CHECK (targetKit.values[idx] == baselineKit.values[idx]);
    }
}

TEST (voice_preset_optional_sample_and_strict_rejection)
{
    // Optional <SAMPLE> omitted must parse cleanly with disabled sample defaults
    const std::string minimalXml =
        "<REZA_VOICE version=\"1\" name=\"Dry 808 Kick\">\n"
        "  <SYNTH model=\"1\" tune=\"0\" decay=\"62\" tone=\"45\" punch=\"58\" drive=\"10\" filter=\"0\" syn_wave=\"0\" syn_mod=\"0\" syn_noise_filter=\"1\" syn_noise_reso=\"0\" syn_noise_gate=\"0\"/>\n"
        "  <GEAR humanize=\"15\" gear_pitch_depth=\"110\" gear_pitch_time=\"95\" gear_body_noise=\"0\" gear_vel_curve=\"0\"/>\n"
        "  <SCULPT sculpt_color_mode=\"0\" sculpt_color_amt=\"0\" sculpt_filt_mode=\"0\" sculpt_filt_cutoff=\"1200\" sculpt_filt_env=\"0\" sculpt_filt_reso=\"20\" sculpt_snap_amt=\"0\" sculpt_snap_freq=\"400\" sculpt_excite_amt=\"0\" sculpt_excite_focus=\"1400\"/>\n"
        "</REZA_VOICE>\n";

    VoiceSnapshot minimalOut = VoiceSnapshot::makeDefault();
    std::string minimalName;
    CHECK (deserializeVoiceXml (minimalXml, minimalOut, minimalName));
    CHECK (minimalName == "Dry 808 Kick");
    CHECK (minimalOut.samplePath.empty());
    CHECK (std::fabs (minimalOut.sampleValues[0] - 0.0f) < 1e-4f);
    CHECK (std::fabs (minimalOut.synthValues[2] - 62.0f) < 1e-4f); // decay (after model and tune)
    CHECK (minimalOut.model() == Model::MWarm);

    // Strict rejection leaves sentinel completely untouched
    VoiceSnapshot sentinel = VoiceSnapshot::makeDefault();
    sentinel.synthValues[1] = 4.5f;
    sentinel.samplePath = "/sentinel/sample.wav";
    const std::string sentinelName = "Sentinel Voice";

    const auto checkRejected = [&] (const std::string& badXml)
    {
        VoiceSnapshot target = sentinel;
        std::string targetName = sentinelName;
        CHECK (! deserializeVoiceXml (badXml, target, targetName));
        CHECK (targetName == sentinelName);
        CHECK (target.samplePath == sentinel.samplePath);
        CHECK (target.synthValues[1] == sentinel.synthValues[1]);
    };

    checkRejected ("");
    checkRejected ("<REZA version=\"3\"></REZA>");

    // Wrong version
    {
        std::string badVer = minimalXml;
        const auto pos = badVer.find ("version=\"1\"");
        CHECK (pos != std::string::npos);
        badVer.replace (pos, 11, "version=\"6\""); // the previous .rezavoice (version 6) is rejected without migration
        checkRejected (badVer);
    }

    // NaN in GEAR
    {
        std::string nanGear = minimalXml;
        const auto pos = nanGear.find ("humanize=\"15\"");
        CHECK (pos != std::string::npos);
        nanGear.replace (pos, 13, "humanize=\"nan\"");
        checkRejected (nanGear);
    }

    // Out-of-range tune
    {
        std::string badTune = minimalXml;
        const auto pos = badTune.find ("tune=\"0\"");
        CHECK (pos != std::string::npos);
        badTune.replace (pos, 8, "tune=\"24.0\"");
        checkRejected (badTune);
    }

    // Missing <SCULPT> (a version="4" voice always carries it)
    {
        const std::string noSculpt =
            "<REZA_VOICE version=\"1\" name=\"Bad\">\n"
            "  <SYNTH model=\"0\" tune=\"0\" decay=\"50\" tone=\"50\" punch=\"50\" drive=\"0\" filter=\"0\" syn_wave=\"0\" syn_mod=\"0\" syn_noise_filter=\"1\" syn_noise_reso=\"0\" syn_noise_gate=\"0\"/>\n"
            "  <GEAR humanize=\"20\" gear_pitch_depth=\"100\" gear_pitch_time=\"100\" gear_body_noise=\"0\" gear_vel_curve=\"0\"/>\n"
            "</REZA_VOICE>\n";
        checkRejected (noSculpt);
    }

    // Missing <GEAR>
    {
        const std::string noGear =
            "<REZA_VOICE version=\"1\" name=\"Bad\">\n"
            "  <SYNTH model=\"0\" tune=\"0\" decay=\"50\" tone=\"50\" punch=\"50\" drive=\"0\" filter=\"0\" syn_wave=\"0\" syn_mod=\"0\" syn_noise_filter=\"1\" syn_noise_reso=\"0\" syn_noise_gate=\"0\"/>\n"
            "</REZA_VOICE>\n";
        checkRejected (noGear);
    }

    // A .rezavoice with only the 4 original <SAMPLE> attributes must load cleanly with defaults for the Sample Layer params
    {
        const std::string legacySampleVoiceXml =
            "<REZA_VOICE version=\"1\" name=\"Legacy v1 Sample Voice\">\n"
            "  <SYNTH model=\"0\" tune=\"0\" decay=\"55\" tone=\"50\" punch=\"60\" drive=\"5\" filter=\"0\" syn_wave=\"0\" syn_mod=\"0\" syn_noise_filter=\"1\" syn_noise_reso=\"0\" syn_noise_gate=\"0\"/>\n"
            "  <GEAR humanize=\"20\" gear_pitch_depth=\"100\" gear_pitch_time=\"100\" gear_body_noise=\"0\" gear_vel_curve=\"0\"/>\n"
            "  <SCULPT sculpt_color_mode=\"0\" sculpt_color_amt=\"0\" sculpt_filt_mode=\"0\" sculpt_filt_cutoff=\"1200\" sculpt_filt_env=\"0\" sculpt_filt_reso=\"20\" sculpt_snap_amt=\"0\" sculpt_snap_freq=\"400\" sculpt_excite_amt=\"0\" sculpt_excite_focus=\"1400\"/>\n"
            "  <SAMPLE samplePath=\"/tmp/legacy.wav\" sample_mix=\"45\" sample_pitch=\"-2\" sample_start=\"5\" sample_decay=\"75\"/>\n"
            "</REZA_VOICE>\n";
        VoiceSnapshot legOut = VoiceSnapshot::makeDefault();
        std::string legName;
        CHECK (deserializeVoiceXml (legacySampleVoiceXml, legOut, legName));
        CHECK (legName == "Legacy v1 Sample Voice");
        CHECK (legOut.samplePath == "/tmp/legacy.wav");
        CHECK (std::fabs (legOut.sampleValues[0] - 45.0f) < 1e-4f); // mix
        CHECK (std::fabs (legOut.sampleValues[4] - 0.0f)  < 1e-4f); // filter default
        CHECK (std::fabs (legOut.sampleValues[5] - 0.0f)  < 1e-4f); // reverse default
        CHECK (std::fabs (legOut.sampleValues[6] - 0.0f)  < 1e-4f); // phase default
        CHECK (std::fabs (legOut.sampleValues[7] - 0.0f)  < 1e-4f); // chromatic default
        CHECK (std::fabs (legOut.sampleValues[8] - 12.0f) < 1e-4f); // range default
    }

    // Duplicate <SAMPLE>
    {
        const std::string dupSample =
            "<REZA_VOICE version=\"1\" name=\"Dup\">\n"
            "  <SYNTH model=\"0\" tune=\"0\" decay=\"50\" tone=\"50\" punch=\"50\" drive=\"0\" filter=\"0\" syn_wave=\"0\" syn_mod=\"0\" syn_noise_filter=\"1\" syn_noise_reso=\"0\" syn_noise_gate=\"0\"/>\n"
            "  <GEAR humanize=\"20\" gear_pitch_depth=\"100\" gear_pitch_time=\"100\" gear_body_noise=\"0\" gear_vel_curve=\"0\"/>\n"
            "  <SCULPT sculpt_color_mode=\"0\" sculpt_color_amt=\"0\" sculpt_filt_mode=\"0\" sculpt_filt_cutoff=\"1200\" sculpt_filt_env=\"0\" sculpt_filt_reso=\"20\" sculpt_snap_amt=\"0\" sculpt_snap_freq=\"400\" sculpt_excite_amt=\"0\" sculpt_excite_focus=\"1400\"/>\n"
            "  <SAMPLE samplePath=\"\" sample_mix=\"0\" sample_pitch=\"0\" sample_start=\"0\" sample_decay=\"80\"/>\n"
            "  <SAMPLE samplePath=\"\" sample_mix=\"0\" sample_pitch=\"0\" sample_start=\"0\" sample_decay=\"80\"/>\n"
            "</REZA_VOICE>\n";
        checkRejected (dupSample);
    }
}

TEST (state_syn_knobs_roundtrip_and_reject_out_of_range)
{
    // <REZA version="1"> carries the five SYN attributes of every voice; <REZA_VOICE version="1"> too.
    KitSnapshot kit = KitSnapshot::makeDefault();
    const auto at = [&kit] (int v, VoiceParam p) -> float& { return kit.values[static_cast<std::size_t> (voiceParamIndex (v, p))]; };
    at (3, VoiceParam::Model) = static_cast<float> (static_cast<int> (Model::MReza));
    at (3, VoiceParam::SynWave) = 2.0f;
    at (3, VoiceParam::SynMod) = 3.0f;
    at (3, VoiceParam::SynNoiseFilter) = 2.0f;
    at (3, VoiceParam::SynNoiseReso) = 62.5f;
    at (3, VoiceParam::SynNoiseGate) = 1.0f;

    const std::string xml = serializeStateXml (kit, "Syn Roundtrip");
    CHECK (xml.find (" syn_wave=\"2\" syn_mod=\"3\" syn_noise_filter=\"2\" syn_noise_reso=\"62.5\" syn_noise_gate=\"1\" model=\"4\"") != std::string::npos);
    KitSnapshot loaded = KitSnapshot::makeDefault();
    std::string name;
    CHECK (deserializeStateXml (xml, loaded, name));
    for (int i = 0; i < kTotalParams; ++i)
        CHECK (loaded.values[static_cast<std::size_t> (i)] == kit.values[static_cast<std::size_t> (i)]);

    for (const char* bad : { " syn_wave=\"3\"", " syn_mod=\"4\"", " syn_noise_filter=\"-1\"", " syn_noise_reso=\"101\"", " syn_noise_gate=\"2\"" })
    {
        std::string broken = xml;
        const std::string attr (bad);
        const auto pos = broken.find (attr.substr (0, attr.find ('=')) + "=\"");
        CHECK (pos != std::string::npos);
        const auto end = broken.find ('"', broken.find ('"', pos) + 1);
        broken.replace (pos, end + 1 - pos, attr);
        KitSnapshot untouched = KitSnapshot::makeDefault();
        std::string untouchedName = "kept";
        CHECK (! deserializeStateXml (broken, untouched, untouchedName));
        CHECK (untouchedName == "kept");
    }

    const VoiceSnapshot voice = VoiceSnapshot::fromKitSnapshot (kit, 3);
    const std::string voiceXml = serializeVoiceXml (voice, "Syn Voice", 3);
    CHECK (voiceXml.find ("<REZA_VOICE version=\"1\"") != std::string::npos);
    CHECK (voiceXml.find (" syn_wave=\"2\" syn_mod=\"3\" syn_noise_filter=\"2\" syn_noise_reso=\"62.5\" syn_noise_gate=\"1\"/>") != std::string::npos);
    VoiceSnapshot voiceLoaded = VoiceSnapshot::makeDefault();
    std::string voiceName;
    CHECK (deserializeVoiceXml (voiceXml, voiceLoaded, voiceName));
    CHECK (voiceLoaded.model() == Model::MReza);
    CHECK (voiceLoaded.synthValues == voice.synthValues);

    std::string noSyn = voiceXml; // a v5 preset that lacks one of the five attributes is rejected as a whole
    const auto gatePos = noSyn.find (" syn_noise_gate=\"1\"");
    CHECK (gatePos != std::string::npos);
    noSyn.erase (gatePos, std::string (" syn_noise_gate=\"1\"").size());
    VoiceSnapshot untouchedVoice = VoiceSnapshot::makeDefault();
    std::string untouchedVoiceName;
    CHECK (! deserializeVoiceXml (noSyn, untouchedVoice, untouchedVoiceName));
}

TEST (state_keeps_the_unfiled_mark_of_a_project)
{
    const auto snap = KitSnapshot::makeDefault();
    KitSnapshot out;
    std::string name;
    bool unfiled = true;

    // Kit files and Link patches carry no mark
    const auto plain = serializeStateXml (snap, "Dark Techno");
    CHECK (plain.find ("unfiled") == std::string::npos);
    CHECK (deserializeStateXml (plain, out, name, nullptr, &unfiled));
    CHECK (! unfiled);

    auto marked = serializeStateXml (snap, "Dark Techno", {}, true);
    CHECK (deserializeStateXml (marked, out, name, nullptr, &unfiled));
    CHECK (unfiled);
    CHECK (name == "Dark Techno");

    const std::string attr = "unfiled=\"1\"";
    const auto at = marked.find (attr);
    CHECK (at != std::string::npos);
    marked.replace (at, attr.size(), "unfiled=\"2\"");
    unfiled = false;
    CHECK (! deserializeStateXml (marked, out, name, nullptr, &unfiled));
    CHECK (! unfiled);
}

TEST (state_keeps_the_kit_file_of_a_project)
{
    const auto snap = KitSnapshot::makeDefault();
    KitSnapshot out;
    std::string name;
    std::string file = "previous";

    const std::string plain = serializeStateXml (snap, "Mine");
    CHECK (plain.find ("kitFile") == std::string::npos);
    CHECK (deserializeStateXml (plain, out, name, nullptr, nullptr, &file));
    CHECK (file.empty());

    const std::string path = "/Somewhere & \"else\"/Mine.rezakit";
    CHECK (deserializeStateXml (serializeStateXml (snap, "Mine", {}, false, path), out, name, nullptr, nullptr, &file));
    CHECK (file == path);
}
