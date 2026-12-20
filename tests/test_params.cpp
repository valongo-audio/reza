#include "check.h"
#include "RezaFactoryKits.h"
#include "RezaParams.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <set>
#include <string>

using namespace reza;

TEST (params_layout_and_counts)
{
    CHECK (kVoicesPerBank == 8);
    CHECK (kNumBanks == 2);
    CHECK (kNumVoices == 16);
    CHECK (kParamsPerVoice == 50);
    CHECK (kMasterParams == 21);
    CHECK (kTotalParams == 821);
    CHECK (kTotalParams == kNumVoices * kParamsPerVoice + kMasterParams); // 16 x 50 + 21
    // Three engines: the per-voice `model` parameter is last in the voice; no 707 Clock / ACO controls.
    CHECK (kNumModels == 5);
    CHECK (kHasModelParam);
    CHECK (voiceParamIndex (0, VoiceParam::Model) == 49);
    CHECK (voiceParamIndex (0, VoiceParam::SynWave) == 44 && voiceParamIndex (0, VoiceParam::SynNoiseGate) == 48); // the five SYN knobs sit before `model`
    CHECK (std::string (paramDescAt (voiceParamIndex (3, VoiceParam::Model)).suffix) == "model");
    CHECK (paramDescAt (voiceParamIndex (0, VoiceParam::Model)).maxVal == 4.0f);
    CHECK (paramDescAt (voiceParamIndex (0, VoiceParam::Model)).defaultVal == 0.0f);
    CHECK (voiceParamIndex (1, VoiceParam::Tune) == kParamsPerVoice);
    CHECK (kVoiceSynthParams.size() == 12u && kVoiceGearParams.size() == 5u && kVoiceSculptParams.size() == 10u);
    for (int i = 0; i < kTotalParams; ++i)
    {
        const std::string suffix = paramDescAt (i).suffix;
        CHECK (suffix != "gear_lofi_rate" && suffix.rfind ("gear_aco_", 0) != 0);
        CHECK (suffix != "gear_lofi_crush"); // replaced by SCULPT COLOR Bits
    }
    CHECK (kNumMasterDriveModes == 3);
    CHECK (kNumGlobalTuneScopes == 2);
    CHECK (std::string (paramDescAt (voiceParamIndex (0, VoiceParam::RoomSend)).suffix) == "room_send");
    CHECK (std::string (paramDescAt (voiceParamIndex (0, VoiceParam::SampleFilter)).suffix) == "sample_filter");
    CHECK (std::string (paramDescAt (voiceParamIndex (0, VoiceParam::SampleReverse)).suffix) == "sample_reverse");
    CHECK (std::string (paramDescAt (voiceParamIndex (0, VoiceParam::SamplePhaseInvert)).suffix) == "sample_phase_invert");
    CHECK (std::string (paramDescAt (voiceParamIndex (0, VoiceParam::SampleChromatic)).suffix) == "sample_chromatic");
    CHECK (std::string (paramDescAt (voiceParamIndex (0, VoiceParam::SampleChromaticRange)).suffix) == "sample_chromatic_range");
    // Channel strip: nine params per voice between the Sample Layer block and `model`; the defaults are neutral.
    {
        struct Expect { VoiceParam p; const char* suffix; float lo, hi, def; ParamKind kind; };
        const Expect expect[] = {
            { VoiceParam::EqHpf,      "eq_hpf",      20.0f,   400.0f,   20.0f, ParamKind::Float  },
            { VoiceParam::EqLow,      "eq_low",     -12.0f,    12.0f,    0.0f, ParamKind::Float  },
            { VoiceParam::EqMid,      "eq_mid",     -12.0f,    12.0f,    0.0f, ParamKind::Float  },
            { VoiceParam::EqMidFreq,  "eq_mid_freq", 250.0f, 4500.0f, 1000.0f, ParamKind::Float  },
            { VoiceParam::EqHigh,     "eq_high",    -12.0f,    12.0f,    0.0f, ParamKind::Float  },
            { VoiceParam::CompThresh, "comp_thresh", -42.0f,    0.0f,    0.0f, ParamKind::Float  },
            { VoiceParam::CompRatio,  "comp_ratio",   1.5f,    12.0f,    4.0f, ParamKind::Float  },
            { VoiceParam::CompMakeup, "comp_makeup",  0.0f,    12.0f,    0.0f, ParamKind::Float  },
            { VoiceParam::CompMode,   "comp_mode",    0.0f,     1.0f,    0.0f, ParamKind::Choice },
        };
        int prev = static_cast<int> (VoiceParam::SampleChromaticRange);
        for (const auto& e : expect)
        {
            CHECK (static_cast<int> (e.p) == prev + 1); // contiguous, in the declared order
            prev = static_cast<int> (e.p);
            const auto& d = paramDescAt (voiceParamIndex (7, e.p));
            CHECK (std::string (d.suffix) == e.suffix);
            CHECK (d.minVal == e.lo && d.maxVal == e.hi && d.defaultVal == e.def && d.kind == e.kind);
        }
        CHECK (prev + 1 == static_cast<int> (VoiceParam::SculptColorMode));
    }
    // SCULPT: ten params per voice between the channel strip and `model`; every default is neutral.
    {
        struct Expect { VoiceParam p; const char* suffix; float lo, hi, def; ParamKind kind; };
        const Expect expect[] = {
            { VoiceParam::SculptColorMode,   "sculpt_color_mode",   0.0f,    3.0f,    0.0f, ParamKind::Choice },
            { VoiceParam::SculptColorAmount, "sculpt_color_amt",    0.0f,  100.0f,    0.0f, ParamKind::Float  },
            { VoiceParam::SculptFilterMode,  "sculpt_filt_mode",    0.0f,    2.0f,    0.0f, ParamKind::Choice },
            { VoiceParam::SculptCutoff,      "sculpt_filt_cutoff", 80.0f, 16000.0f, 1200.0f, ParamKind::Float  },
            { VoiceParam::SculptEnv,         "sculpt_filt_env",  -100.0f,  100.0f,    0.0f, ParamKind::Float  },
            { VoiceParam::SculptReso,        "sculpt_filt_reso",    0.0f,  100.0f,   20.0f, ParamKind::Float  },
            { VoiceParam::SculptSnap,        "sculpt_snap_amt",     0.0f,  100.0f,    0.0f, ParamKind::Float  },
            { VoiceParam::SculptSnapFreq,    "sculpt_snap_freq",  150.0f, 1000.0f,  400.0f, ParamKind::Float  },
            { VoiceParam::SculptExcite,      "sculpt_excite_amt",   0.0f,  100.0f,    0.0f, ParamKind::Float  },
            { VoiceParam::SculptFocus,       "sculpt_excite_focus", 500.0f, 6000.0f, 1400.0f, ParamKind::Float },
        };
        int prev = static_cast<int> (VoiceParam::CompMode);
        std::size_t k = 0;
        for (const auto& e : expect)
        {
            CHECK (static_cast<int> (e.p) == prev + 1);
            prev = static_cast<int> (e.p);
            CHECK (kVoiceSculptParams[k++] == e.p); // `<SCULPT>` order of the .rezavoice
            const auto& d = paramDescAt (voiceParamIndex (7, e.p));
            CHECK (std::string (d.suffix) == e.suffix);
            CHECK (d.minVal == e.lo && d.maxVal == e.hi && d.defaultVal == e.def && d.kind == e.kind);
        }
        CHECK (prev + 1 == static_cast<int> (VoiceParam::SynWave)); // the SYN knobs follow SCULPT
        {
            // SYN: five per-voice knobs between SCULPT and `model`; the defaults suit all 16 families.
            struct SynExpect { VoiceParam p; const char* suffix; float lo, hi, def; ParamKind kind; };
            const SynExpect synExpect[] = {
                { VoiceParam::SynWave,        "syn_wave",         0.0f,   2.0f, 0.0f, ParamKind::Choice },
                { VoiceParam::SynMod,         "syn_mod",          0.0f,   3.0f, 0.0f, ParamKind::Choice },
                { VoiceParam::SynNoiseFilter, "syn_noise_filter", 0.0f,   2.0f, 1.0f, ParamKind::Choice },
                { VoiceParam::SynNoiseReso,   "syn_noise_reso",   0.0f, 100.0f, 0.0f, ParamKind::Float  },
                { VoiceParam::SynNoiseGate,   "syn_noise_gate",   0.0f,   1.0f, 0.0f, ParamKind::Choice },
            };
            int sprev = static_cast<int> (VoiceParam::SculptFocus);
            std::size_t sk = 7; // `<SYNTH>` order: model, tune, decay, tone, punch, drive, filter, then the SYN knobs
            for (const auto& e : synExpect)
            {
                CHECK (static_cast<int> (e.p) == sprev + 1);
                sprev = static_cast<int> (e.p);
                CHECK (kVoiceSynthParams[sk++] == e.p);
                const auto& d = paramDescAt (voiceParamIndex (7, e.p));
                CHECK (std::string (d.suffix) == e.suffix);
                CHECK (d.minVal == e.lo && d.maxVal == e.hi && d.defaultVal == e.def && d.kind == e.kind);
            }
            CHECK (sprev + 1 == static_cast<int> (VoiceParam::Model));
        }
        CHECK (isLogHzVoiceParam (static_cast<int> (VoiceParam::SculptCutoff)));
        CHECK (isLogHzVoiceParam (static_cast<int> (VoiceParam::SculptSnapFreq)));
        CHECK (isLogHzVoiceParam (static_cast<int> (VoiceParam::SculptFocus)));
        CHECK (! isLogHzVoiceParam (static_cast<int> (VoiceParam::EqMidFreq)));
        CHECK (hostParamId (voiceParamIndex (0, VoiceParam::SculptColorMode)) == "kick_sculpt_color_mode");
        CHECK (hostParamId (masterParamIndex (MasterParam::Glue)) == "master_glue");
    }
    CHECK (std::string (paramDescAt (masterParamIndex (MasterParam::RoomSize)).suffix) == "master_room_size");
    CHECK (std::string (paramDescAt (masterParamIndex (MasterParam::RoomDamp)).suffix) == "master_room_damp");
    CHECK (std::string (paramDescAt (masterParamIndex (MasterParam::RoomHpf)).suffix) == "master_room_hpf");
    CHECK (std::string (paramDescAt (masterParamIndex (MasterParam::RoomReturn)).suffix) == "master_room_return");
    CHECK (std::string (paramDescAt (masterParamIndex (MasterParam::RoomDuck)).suffix) == "master_room_duck");
    CHECK (paramDescAt (masterParamIndex (MasterParam::RoomDuck)).defaultVal == 0.0f);
    CHECK (std::string (paramDescAt (masterParamIndex (MasterParam::SnareBuzz)).suffix) == "master_snare_buzz");
    CHECK (std::string (paramDescAt (masterParamIndex (MasterParam::MacroDecay)).suffix) == "master_macro_decay");
    CHECK (std::string (paramDescAt (masterParamIndex (MasterParam::MacroTone)).suffix) == "master_macro_tone");
    CHECK (std::string (paramDescAt (masterParamIndex (MasterParam::MacroPunch)).suffix) == "master_macro_punch");
    CHECK (std::string (paramDescAt (masterParamIndex (MasterParam::MacroTune)).suffix) == "master_macro_tune");
    CHECK (std::string (paramDescAt (masterParamIndex (MasterParam::MacroTuneScope)).suffix) == "master_macro_tune_scope");
    CHECK (std::string (globalTuneScopeName (GlobalTuneScope::All)) == "All");
    CHECK (std::string (globalTuneScopeName (GlobalTuneScope::Tonal)) == "Tonal");
    CHECK (isTonalVoice (0) && isTonalVoice (1) && isTonalVoice (5) && isTonalVoice (6)
           && isTonalVoice (8) && isTonalVoice (9) && isTonalVoice (10) && isTonalVoice (11)
           && isTonalVoice (12) && isTonalVoice (15));
    CHECK (! isTonalVoice (2) && ! isTonalVoice (3) && ! isTonalVoice (4)
           && ! isTonalVoice (7) && ! isTonalVoice (13) && ! isTonalVoice (14));
    CHECK (std::string (masterDriveModeName (MasterDriveMode::Soft)) == "Soft");
    CHECK (std::string (masterDriveModeName (MasterDriveMode::Crunch)) == "Crunch");
    CHECK (std::string (masterDriveModeName (MasterDriveMode::Hard)) == "Hard");

    // Default GM notes and choke groups (Bank A: 0..7, Bank B: 8..15)
    CHECK (kVoiceInfo[0].defaultNote == 36);
    CHECK (kVoiceInfo[1].defaultNote == 38);
    CHECK (kVoiceInfo[2].defaultNote == 39);
    CHECK (kVoiceInfo[3].defaultNote == 42);
    CHECK (kVoiceInfo[4].defaultNote == 46);
    CHECK (kVoiceInfo[5].defaultNote == 45);
    CHECK (kVoiceInfo[6].defaultNote == 37);
    CHECK (kVoiceInfo[7].defaultNote == 49);

    CHECK (kVoiceInfo[8].defaultNote  == 35);
    CHECK (kVoiceInfo[9].defaultNote  == 40);
    CHECK (kVoiceInfo[10].defaultNote == 48);
    CHECK (kVoiceInfo[11].defaultNote == 63);
    CHECK (kVoiceInfo[12].defaultNote == 56);
    CHECK (kVoiceInfo[13].defaultNote == 51);
    CHECK (kVoiceInfo[14].defaultNote == 70);
    CHECK (kVoiceInfo[15].defaultNote == 47);
    CHECK (std::string (kVoiceInfo[15].name) == "Mid Tom");
    CHECK (std::string (kVoiceInfo[15].shortName) == "MT");
    CHECK (std::string (kVoiceInfo[15].idPrefix) == "mtom");
    CHECK (kVoiceInfo[15].defaultChoke == 0);
    CHECK (kVoiceInfo[15].colour == 0xfff2833fu);
    CHECK (std::fabs (KitSnapshot::makeDefault().values[static_cast<std::size_t> (voiceParamIndex (15, VoiceParam::Pan))]) < 1e-6f);

    CHECK (kVoiceInfo[3].defaultChoke == 1);
    CHECK (kVoiceInfo[4].defaultChoke == 1);
    CHECK (kVoiceInfo[0].defaultChoke == 0);
    CHECK (kVoiceInfo[8].defaultChoke == 0);
}

TEST (params_snapshot_and_bank_clamping)
{
    const auto def = KitSnapshot::makeDefault();
    CHECK (def.isValid());

    ParamBank bank;
    // Clamp out-of-range and reject NaN/Inf
    const int tuneIdx = voiceParamIndex (0, VoiceParam::Tune);
    bank.set (tuneIdx, 999.0f);
    CHECK (std::fabs (bank.get (tuneIdx) - 12.0f) < 1e-5f);

    bank.set (tuneIdx, -999.0f);
    CHECK (std::fabs (bank.get (tuneIdx) - (-12.0f)) < 1e-5f);

    bank.set (tuneIdx, std::numeric_limits<float>::quiet_NaN());
    CHECK (std::fabs (bank.get (tuneIdx) - (-12.0f)) < 1e-5f);

    bank.set (tuneIdx, std::numeric_limits<float>::infinity());
    CHECK (std::fabs (bank.get (tuneIdx) - (-12.0f)) < 1e-5f);

    bank.setMidiChannel (99);
    CHECK (bank.getMidiChannel() == 16);
    bank.setMidiChannel (-5);
    CHECK (bank.getMidiChannel() == 0);

    bank.setAllVoicesModel (Model::MWarm);
    for (int v = 0; v < kNumVoices; ++v)
        CHECK (bank.getVoiceModel (v) == Model::MWarm);
    bank.setAllVoicesModel (Model::MClub);
    for (int v = 0; v < kNumVoices; ++v)
        CHECK (bank.getVoiceModel (v) == Model::MClub);

    CHECK (std::string (modelName (Model::MClub)) == "CLUB");
    CHECK (std::string (modelName (Model::MWarm)) == "WARM");
    CHECK (std::string (modelDisplayLabel (Model::MClub)) == "Club \xc2\xb7 Hybrid Punch");
    CHECK (std::string (modelDisplayLabel (Model::MWarm)) == "Warm \xc2\xb7 Warm Analog");
    CHECK (std::string (modelName (Model::MSnap)) == "SNAP");
    CHECK (std::string (modelDisplayLabel (Model::MSnap)) == "Snap \xc2\xb7 Tight Analog");
    CHECK (std::string (modelName (Model::MReza)) == "REZA" && std::string (modelManifestTag (Model::MReza)) == "reza");
    CHECK (std::string (modelDisplayLabel (Model::MReza)) == "Reza \xc2\xb7 Free Synth");
    CHECK (clampModel (9) == Model::MReza && clampModel (4) == Model::MReza && clampModel (3) == Model::MSnap && clampModel (-3) == Model::MClub && clampModel (1) == Model::MWarm && clampModel (2) == Model::MPcm);
}

TEST (params_factory_kits_valid)
{
    CHECK (factory_kits::all().size() == 80);
    std::set<std::string> seenNames;
    for (const auto& kit : factory_kits::all())
    {
        CHECK (kit.name != nullptr);
        const std::string name (kit.name);
        CHECK (! name.empty());
        CHECK (seenNames.insert (name).second); // unique names
        const auto snap = kit.build();
        CHECK (snap.isValid());
    }
    CHECK (seenNames.count ("Reza Signature") == 1);
    CHECK (seenNames.count ("Classic Club") == 1);
}

TEST (params_821_host_ids_are_unique_and_have_no_hashcode_collisions)
{
    // The VST3 wrapper turns each host ID into a 32-bit parameter ID with juce::String::hashCode() (31 * h + c, in
    // uint32, over the characters of the ID). Two IDs that collide would make the host merge two parameters.
    CHECK (kTotalParams == 821);
    std::set<std::string> ids;
    std::set<std::uint32_t> hashes;
    for (int i = 0; i < kTotalParams; ++i)
    {
        const std::string id = hostParamId (i);
        CHECK (! id.empty());
        std::uint32_t h = 0;
        for (const char c : id)
            h = 31u * h + static_cast<std::uint32_t> (static_cast<unsigned char> (c));
        CHECK (ids.insert (id).second);
        CHECK (hashes.insert (h).second);
    }
    CHECK (ids.size() == static_cast<std::size_t> (kTotalParams));
    CHECK (hashes.size() == static_cast<std::size_t> (kTotalParams));
}
