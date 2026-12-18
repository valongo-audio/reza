#pragma once

// Parameter schema, voice metadata, atomic parameter bank, and factory kits for Reza.
// Pure C++17 (no JUCE dependency) so DSP engine, unit tests, and CLI render tool can include it directly.

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>

namespace reza
{

inline constexpr int kVoicesPerBank = 8;
inline constexpr int kNumBanks      = 2;
inline constexpr int kNumVoices     = kVoicesPerBank * kNumBanks; // 16 voices (Bank A: 0..7, Bank B: 8..15)
inline constexpr int kMaxChokeGroup = 4;

enum class VoiceId : int
{
    // Bank A (0..7)
    Kick = 0,
    Snare = 1,
    Clap = 2,
    ClosedHat = 3,
    OpenHat = 4,
    Tom = 5,
    Perc = 6,
    Cymbal = 7,
    // Bank B (8..15)
    KickB = 8,
    SnareB = 9,
    HighTom = 10,
    Conga = 11,
    Cowbell = 12,
    Ride = 13,
    Shaker = 14,
    MidTom = 15,
    Count = 16
};

enum class Model : int
{
    // Public order and names: CLUB (0), WARM (1), PCM (2), SNAP (3) | REZA (4). The index is what is stored in presets.
    // The circuits live in engines/909, 808, 707, 606 and syn (folder names are internal).
    MClub = 0, // CLUB: hybrid punch; index 0, so a missing or default model stays CLUB
    MWarm = 1, // WARM: warm analog (engines/808/)
    MPcm = 2, // PCM: 8-bit PCM, one ROM per voice played by RomPlayer (engines/707/)
    MSnap = 3, // SNAP: tight analog; plays the WARM circuits with its own data (engines/ModelCircuits.h)
    MReza = 4, // REZA: free synth, own synthesis circuit (engines/syn/) voiced by one profile per family
    Count = 5
};

inline constexpr int kNumModels = static_cast<int> (Model::Count);

/** The per-voice `model` parameter and its XML attribute only exist with more than one engine.
 *  The code that handles them stays behind `if constexpr (kHasModelParam)` for the second engine. */
inline constexpr bool kHasModelParam = kNumModels > 1;

inline constexpr const char* modelName (Model m) noexcept
{
    switch (m)
    {
        case Model::MClub: return "CLUB";
        case Model::MWarm: return "WARM";
        case Model::MPcm: return "PCM";
        case Model::MSnap: return "SNAP";
        case Model::MReza: return "REZA";
        case Model::Count: break;
    }
    return "CLUB";
}

/** Engine tag of the library manifest and the browser chips (`engine` attribute): the model name in lower case. */
inline constexpr const char* modelManifestTag (Model m) noexcept
{
    switch (m)
    {
        case Model::MClub: return "club";
        case Model::MWarm: return "warm";
        case Model::MPcm: return "pcm";
        case Model::MSnap: return "snap";
        case Model::MReza: return "reza";
        case Model::Count: break;
    }
    return "club";
}

inline constexpr const char* modelDisplayLabel (Model m) noexcept
{
    switch (m)
    {
        case Model::MClub: return "Club \xc2\xb7 Hybrid Punch";
        case Model::MWarm: return "Warm \xc2\xb7 Warm Analog";
        case Model::MPcm: return "PCM \xc2\xb7 8-bit PCM";
        case Model::MSnap: return "Snap \xc2\xb7 Tight Analog";
        case Model::MReza: return "Reza \xc2\xb7 Free Synth";
        case Model::Count: break;
    }
    return "Club \xc2\xb7 Hybrid Punch";
}

inline constexpr Model clampModel (int v) noexcept
{
    constexpr int kMax = static_cast<int> (Model::Count) - 1;
    if (v <= 0) return Model::MClub;
    if (v >= kMax) return static_cast<Model> (kMax);
    return static_cast<Model> (v);
}

struct VoiceInfo
{
    VoiceId id;
    const char* name;
    const char* shortName;
    const char* idPrefix;
    int defaultNote;
    int defaultChoke;
    std::uint32_t colour; // 0xAARRGGBB
};

inline constexpr std::array<VoiceInfo, kNumVoices> kVoiceInfo {{
    // Bank A (slots 0..7)
    { VoiceId::Kick,      "Kick A",     "BD1", "kick",  36, 0, 0xffe85d50 },
    { VoiceId::Snare,     "Snare A",    "SD1", "snar",  38, 0, 0xfff0c14b },
    { VoiceId::Clap,      "Clap",       "CP",  "clap",  39, 0, 0xffdf9b3c },
    { VoiceId::ClosedHat, "Closed Hat", "CH",  "chat",  42, 1, 0xff3ec48f },
    { VoiceId::OpenHat,   "Open Hat",   "OH",  "ohat",  46, 1, 0xff2ec4c4 },
    { VoiceId::Tom,       "Low Tom",    "LT",  "tom",   45, 0, 0xffef7a3c },
    { VoiceId::Perc,      "Rimshot",    "RS",  "perc",  37, 0, 0xffead16a },
    { VoiceId::Cymbal,    "Crash",      "CR",  "cymb",  49, 0, 0xff7b8ef5 },
    // Bank B (slots 8..15)
    { VoiceId::KickB,     "Kick B",     "BD2", "kickb", 35, 0, 0xffd9483b },
    { VoiceId::SnareB,    "Snare B",    "SD2", "snarb", 40, 0, 0xffe5b13a },
    { VoiceId::HighTom,   "High Tom",   "HT",  "htom",  48, 0, 0xfff48c42 },
    { VoiceId::Conga,     "Conga",      "CG",  "conga", 63, 0, 0xffe09f3e },
    { VoiceId::Cowbell,   "Cowbell",    "CB",  "cowb",  56, 0, 0xfff2d872 },
    { VoiceId::Ride,      "Ride",       "RD",  "ride",  51, 0, 0xff6598f7 },
    { VoiceId::Shaker,    "Shaker",     "SH",  "shak",  70, 0, 0xff52c99d },
    { VoiceId::MidTom,    "Mid Tom",    "MT",  "mtom",  47, 0, 0xfff2833f },
}};

enum class VoiceParam : int
{
    Tune = 0,
    Decay,
    Tone,
    Punch,
    Drive,
    Filter,
    Volume,
    Pan,
    Mute,
    Solo,
    SampleMix,
    SamplePitch,
    SampleStart,
    SampleDecay,
    Humanize,
    GearPitchDepth,
    GearPitchTime,
    GearBodyNoise,
    GearVelCurve,
    RoomSend,
    SampleFilter,
    SampleReverse,
    SamplePhaseInvert,
    SampleChromatic,
    SampleChromaticRange,
    EqHpf,       // channel strip: ChannelEq, then ChannelComp, between the DC blocker and Volume
    EqLow,
    EqMid,
    EqMidFreq,
    EqHigh,
    CompThresh,
    CompRatio,
    CompMakeup,
    CompMode,
    SculptColorMode,   // SCULPT layer: COLOR -> FILTER ENV -> SNAP -> EXCITE, between the engine and the strip
    SculptColorAmount,
    SculptFilterMode,
    SculptCutoff,
    SculptEnv,
    SculptReso,
    SculptSnap,
    SculptSnapFreq,
    SculptExcite,
    SculptFocus,
    SynWave,           // SYN engine: only act, and are only shown, with Model = SYN
    SynMod,
    SynNoiseFilter,
    SynNoiseReso,
    SynNoiseGate,
    Model, // last: only counted in kParamsPerVoice while kHasModelParam
    Count
};

enum class GlobalTuneScope : int
{
    All   = 0,
    Tonal = 1,
    Count = 2
};

inline constexpr int kNumGlobalTuneScopes = static_cast<int> (GlobalTuneScope::Count);

inline constexpr const char* globalTuneScopeName (GlobalTuneScope s) noexcept
{
    switch (s)
    {
        case GlobalTuneScope::All:   return "All";
        case GlobalTuneScope::Tonal: return "Tonal";
        case GlobalTuneScope::Count: break;
    }
    return "Tonal";
}

inline constexpr GlobalTuneScope clampGlobalTuneScope (int v) noexcept
{
    return (v <= 0) ? GlobalTuneScope::All : GlobalTuneScope::Tonal;
}

/** True for tonal voices affected by Global Tune in TONAL scope (leaving Clap, Hats, Crash, Ride, Shaker untouched). */
inline constexpr bool isTonalVoice (int voiceIndex) noexcept
{
    switch (voiceIndex)
    {
        case 0:  // Kick A
        case 1:  // Snare A
        case 5:  // Low Tom
        case 6:  // Rimshot
        case 8:  // Kick B
        case 9:  // Snare B
        case 10: // High Tom
        case 11: // Conga
        case 12: // Cowbell
        case 15: // Mid Tom
            return true;
        default:
            return false;
    }
}

enum class MasterDriveMode : int
{
    Soft   = 0,
    Crunch = 1,
    Hard   = 2,
    Count  = 3
};

inline constexpr int kNumMasterDriveModes = static_cast<int> (MasterDriveMode::Count);

inline constexpr const char* masterDriveModeName (MasterDriveMode m) noexcept
{
    switch (m)
    {
        case MasterDriveMode::Soft:   return "Soft";
        case MasterDriveMode::Crunch: return "Crunch";
        case MasterDriveMode::Hard:   return "Hard";
        case MasterDriveMode::Count:  break;
    }
    return "Soft";
}

inline constexpr MasterDriveMode clampMasterDriveMode (int v) noexcept
{
    constexpr int kMax = static_cast<int> (MasterDriveMode::Count) - 1;
    if (v <= 0) return MasterDriveMode::Soft;
    if (v >= kMax) return static_cast<MasterDriveMode> (kMax);
    return static_cast<MasterDriveMode> (v);
}

enum class MasterParam : int
{
    Glue = 0,
    Drive,
    DriveMode,
    Transients,
    Boom,
    Tilt,
    Mix,
    SoftClip,
    Output,
    Humanize,
    RoomSize,
    RoomDamp,
    RoomHpf,
    RoomReturn,
    RoomDuck,
    SnareBuzz,
    MacroDecay,
    MacroTone,
    MacroPunch,
    MacroTune,
    MacroTuneScope,
    Count
};

inline constexpr int kParamsPerVoice = static_cast<int> (VoiceParam::Model) + (kHasModelParam ? 1 : 0); // 50
inline constexpr int kMasterParams   = static_cast<int> (MasterParam::Count); // 21
inline constexpr int kTotalParams    = kNumVoices * kParamsPerVoice + kMasterParams; // 821

/** Flat parameter index, or -1 for a parameter that does not exist (VoiceParam::Model with a single engine). */
inline constexpr int voiceParamIndex (int voice, VoiceParam p) noexcept
{
    const int pi = static_cast<int> (p);
    if (pi >= kParamsPerVoice)
        return -1;
    return voice * kParamsPerVoice + pi;
}

inline constexpr int masterParamIndex (MasterParam p) noexcept
{
    return kNumVoices * kParamsPerVoice + static_cast<int> (p);
}

enum class ParamKind : int
{
    Float = 0,
    Choice,
    Bool
};

struct ParamDesc
{
    const char* suffix;     // e.g. "tune" or "master_glue"
    const char* label;      // UI label
    const char* unit;       // display unit
    float minVal;
    float maxVal;
    float defaultVal;
    ParamKind kind;
    bool bipolar;           // true for Tune, Filter, Pan, Tilt
};

// Indexed by VoiceParam; the trailing `model` entry is outside kParamsPerVoice while there is a single engine.
inline constexpr std::array<ParamDesc, static_cast<std::size_t> (VoiceParam::Count)> kVoiceParamDescs {{
    { "tune",             "Tune",             "st", -12.0f, 12.0f,  0.0f, ParamKind::Float,  true  },
    { "decay",            "Decay",            "%",   0.0f, 100.0f, 50.0f, ParamKind::Float,  false },
    { "tone",             "Tone",             "%",   0.0f, 100.0f, 50.0f, ParamKind::Float,  false },
    { "punch",            "Punch",            "%",   0.0f, 100.0f, 50.0f, ParamKind::Float,  false },
    { "drive",            "Drive",            "%",   0.0f, 100.0f,  0.0f, ParamKind::Float,  false },
    { "filter",           "Filter",           "%", -100.0f, 100.0f, 0.0f, ParamKind::Float,  true  },
    { "vol",              "Volume",           "dB", -60.0f,  6.0f,  0.0f, ParamKind::Float,  false },
    { "pan",              "Pan",              "%", -100.0f, 100.0f, 0.0f, ParamKind::Float,  true  },
    { "mute",             "Mute",             "",    0.0f,   1.0f,  0.0f, ParamKind::Bool,   false },
    { "solo",             "Solo",             "",    0.0f,   1.0f,  0.0f, ParamKind::Bool,   false },
    { "sample_mix",       "Sample Mix",       "%",   0.0f, 100.0f,  0.0f, ParamKind::Float,  false },
    { "sample_pitch",     "Sample Pitch",     "st", -24.0f, 24.0f,  0.0f, ParamKind::Float,  true  },
    { "sample_start",     "Sample Start",     "%",   0.0f,  90.0f,  0.0f, ParamKind::Float,  false },
    { "sample_decay",     "Sample Decay",     "%",   0.0f, 100.0f, 80.0f, ParamKind::Float,  false },
    { "humanize",         "Humanize",         "%",   0.0f, 100.0f, 20.0f, ParamKind::Float,  false },
    { "gear_pitch_depth", "Gear Pitch Depth", "%",   0.0f, 200.0f, 100.0f, ParamKind::Float, false },
    { "gear_pitch_time",  "Gear Pitch Time",  "%",  25.0f, 250.0f, 100.0f, ParamKind::Float, false },
    { "gear_body_noise",  "Gear Body/Noise",  "%", -100.0f, 100.0f,  0.0f, ParamKind::Float, true  },
    { "gear_vel_curve",   "Gear Vel Curve",   "%", -100.0f, 100.0f,  0.0f, ParamKind::Float, true  },
    { "room_send",              "Room Send",        "%",     0.0f, 100.0f,  0.0f, ParamKind::Float, false },
    { "sample_filter",          "Sample Filter",    "%",  -100.0f, 100.0f,  0.0f, ParamKind::Float, true  },
    { "sample_reverse",         "Sample Reverse",   "",      0.0f,   1.0f,  0.0f, ParamKind::Bool,  false },
    { "sample_phase_invert",    "Sample Phase",     "",      0.0f,   1.0f,  0.0f, ParamKind::Bool,  false },
    { "sample_chromatic",       "Chromatic Mode",   "",      0.0f,   1.0f,  0.0f, ParamKind::Bool,  false },
    { "sample_chromatic_range", "Chromatic Range",  "st",    1.0f,  24.0f, 12.0f, ParamKind::Float, false },
    { "eq_hpf",                 "EQ HPF",           "Hz",   20.0f, 400.0f,  20.0f, ParamKind::Float,  false }, // <= 20.5 Hz = Off
    { "eq_low",                 "EQ Low",           "dB",  -12.0f,  12.0f,   0.0f, ParamKind::Float,  true  },
    { "eq_mid",                 "EQ Mid",           "dB",  -12.0f,  12.0f,   0.0f, ParamKind::Float,  true  },
    { "eq_mid_freq",            "EQ Mid Freq",      "Hz",  250.0f, 4500.0f, 1000.0f, ParamKind::Float, false },
    { "eq_high",                "EQ High",          "dB",  -12.0f,  12.0f,   0.0f, ParamKind::Float,  true  },
    { "comp_thresh",            "Comp Thresh",      "dB",  -42.0f,   0.0f,   0.0f, ParamKind::Float,  false }, // >= -0.05 dB = Off
    { "comp_ratio",             "Comp Ratio",       ":1",    1.5f,  12.0f,   4.0f, ParamKind::Float,  false },
    { "comp_makeup",            "Comp Makeup",      "dB",    0.0f,  12.0f,   0.0f, ParamKind::Float,  false },
    { "comp_mode",              "Comp Mode",        "",      0.0f,   1.0f,   0.0f, ParamKind::Choice, false }, // 0 Punch, 1 Fast
    { "sculpt_color_mode",      "Sculpt Color Mode",   "",   0.0f,   3.0f,    0.0f, ParamKind::Choice, false }, // Sub, Fold, Metal, Bits
    { "sculpt_color_amt",       "Sculpt Color Amount", "%",  0.0f, 100.0f,    0.0f, ParamKind::Float,  false }, // 0 = bypass
    { "sculpt_filt_mode",       "Sculpt Filter Mode",  "",   0.0f,   2.0f,    0.0f, ParamKind::Choice, false }, // Off, LP, BP
    { "sculpt_filt_cutoff",     "Sculpt Cutoff",       "Hz", 80.0f, 16000.0f, 1200.0f, ParamKind::Float, false }, // log taper in the host
    { "sculpt_filt_env",        "Sculpt Env",          "%", -100.0f, 100.0f,  0.0f, ParamKind::Float,  true  },
    { "sculpt_filt_reso",       "Sculpt Reso",         "%",  0.0f, 100.0f,   20.0f, ParamKind::Float,  false },
    { "sculpt_snap_amt",        "Sculpt Snap",         "%",  0.0f, 100.0f,    0.0f, ParamKind::Float,  false }, // 0 = bypass
    { "sculpt_snap_freq",       "Sculpt Snap Freq",    "Hz", 150.0f, 1000.0f, 400.0f, ParamKind::Float, false }, // log taper in the host
    { "sculpt_excite_amt",      "Sculpt Excite",       "%",  0.0f, 100.0f,    0.0f, ParamKind::Float,  false }, // 0 = bypass
    { "sculpt_excite_focus",    "Sculpt Focus",        "Hz", 500.0f, 6000.0f, 1400.0f, ParamKind::Float, false }, // log taper in the host
    { "syn_wave",               "Reza Wave",            "",   0.0f,   2.0f,    0.0f, ParamKind::Choice, false }, // Sine, Tri, Saw
    { "syn_mod",                "Reza Mod",             "",   0.0f,   3.0f,    0.0f, ParamKind::Choice, false }, // Drop, Rise, Sine, Random
    { "syn_noise_filter",       "Reza Noise Filter",    "",   0.0f,   2.0f,    1.0f, ParamKind::Choice, false }, // LP, BP, HP
    { "syn_noise_reso",         "Reza Noise Reso",      "%",  0.0f, 100.0f,    0.0f, ParamKind::Float,  false }, // 0 = the profile's Q
    { "syn_noise_gate",         "Reza Noise Gate",      "",   0.0f,   1.0f,    0.0f, ParamKind::Choice, false }, // Off, On
    { "model",                  "Model",            "",      0.0f, static_cast<float> (kNumModels - 1), 0.0f, ParamKind::Choice, false },
}};

inline constexpr std::array<ParamDesc, kMasterParams> kMasterParamDescs {{
    { "master_glue",             "Glue",        "%",    0.0f,  100.0f,  15.0f, ParamKind::Float,  false },
    { "master_drive",            "Drive",       "%",    0.0f,  100.0f,  12.0f, ParamKind::Float,  false },
    { "master_drive_mode",       "Drive Mode",  "",     0.0f, static_cast<float> (kNumMasterDriveModes - 1), 0.0f, ParamKind::Choice, false },
    { "master_transients",       "Transients",  "%", -100.0f,  100.0f,   0.0f, ParamKind::Float,  true  },
    { "master_boom",             "Boom",        "%",    0.0f,  100.0f,   0.0f, ParamKind::Float,  false },
    { "master_tilt",             "Tilt",        "%", -100.0f,  100.0f,   0.0f, ParamKind::Float,  true  },
    { "master_mix",              "Mix",         "%",    0.0f,  100.0f, 100.0f, ParamKind::Float,  false },
    { "master_clip",             "Clip",        "",     0.0f,    1.0f,   1.0f, ParamKind::Bool,   false },
    { "master_vol",              "Output",      "dB", -60.0f,    6.0f,   0.0f, ParamKind::Float,  false },
    { "master_humanize",         "Humanize",    "%",    0.0f,  100.0f,  20.0f, ParamKind::Float,  false },
    { "master_room_size",        "Room Size",   "%",    0.0f,  100.0f,  38.0f, ParamKind::Float,  false },
    { "master_room_damp",        "Room Damp",   "%",    0.0f,  100.0f,  45.0f, ParamKind::Float,  false },
    { "master_room_hpf",         "Room HPF",    "Hz",  60.0f, 1200.0f, 180.0f, ParamKind::Float,  false },
    { "master_room_return",      "Room Return", "%",    0.0f,  100.0f,  35.0f, ParamKind::Float,  false },
    { "master_room_duck",        "Room Duck",   "%",    0.0f,  100.0f,   0.0f, ParamKind::Float,  false }, // 0 = exact bypass
    { "master_snare_buzz",       "Snare Buzz",  "%",    0.0f,  100.0f,   0.0f, ParamKind::Float,  false },
    { "master_macro_decay",      "Macro Decay", "%", -100.0f,  100.0f,   0.0f, ParamKind::Float,  true  },
    { "master_macro_tone",       "Macro Tone",  "%", -100.0f,  100.0f,   0.0f, ParamKind::Float,  true  },
    { "master_macro_punch",      "Macro Punch", "%", -100.0f,  100.0f,   0.0f, ParamKind::Float,  true  },
    { "master_macro_tune",       "Global Tune", "st", -12.0f,   12.0f,   0.0f, ParamKind::Float,  true  },
    { "master_macro_tune_scope", "Tune Scope",  "",     0.0f, static_cast<float> (kNumGlobalTuneScopes - 1), 1.0f, ParamKind::Choice, false },
}};

inline constexpr const ParamDesc& paramDescAt (int index) noexcept
{
    if (index < kNumVoices * kParamsPerVoice)
        return kVoiceParamDescs[static_cast<std::size_t> (index % kParamsPerVoice)];
    return kMasterParamDescs[static_cast<std::size_t> (index - kNumVoices * kParamsPerVoice)];
}

/** Host parameter ID: `<voice prefix>_<suffix>` for voice parameters (`kick_sculpt_color_mode`), the suffix for the master. */
inline std::string hostParamId (int index)
{
    if (index < kNumVoices * kParamsPerVoice)
        return std::string (kVoiceInfo[static_cast<std::size_t> (index / kParamsPerVoice)].idPrefix) + "_" + paramDescAt (index).suffix;
    return paramDescAt (index).suffix;
}

inline constexpr auto kVoiceSynthParams = [] {
    // The five SYN knobs close the group: .rezavoice v5 has 12 attributes in <SYNTH>.
    if constexpr (kHasModelParam)
        return std::array<VoiceParam, 12> {{ VoiceParam::Model, VoiceParam::Tune, VoiceParam::Decay, VoiceParam::Tone,
                                             VoiceParam::Punch, VoiceParam::Drive, VoiceParam::Filter,
                                             VoiceParam::SynWave, VoiceParam::SynMod, VoiceParam::SynNoiseFilter,
                                             VoiceParam::SynNoiseReso, VoiceParam::SynNoiseGate }};
    else
        return std::array<VoiceParam, 11> {{ VoiceParam::Tune, VoiceParam::Decay, VoiceParam::Tone,
                                             VoiceParam::Punch, VoiceParam::Drive, VoiceParam::Filter,
                                             VoiceParam::SynWave, VoiceParam::SynMod, VoiceParam::SynNoiseFilter,
                                             VoiceParam::SynNoiseReso, VoiceParam::SynNoiseGate }};
}();

inline constexpr std::array<VoiceParam, 5> kVoiceGearParams {{
    VoiceParam::Humanize, VoiceParam::GearPitchDepth, VoiceParam::GearPitchTime,
    VoiceParam::GearBodyNoise, VoiceParam::GearVelCurve
}};

/** The 10 SCULPT knobs of a voice, in `<SCULPT>` order. They are part of the voice design (.rezavoice v4). */
inline constexpr std::array<VoiceParam, 10> kVoiceSculptParams {{
    VoiceParam::SculptColorMode, VoiceParam::SculptColorAmount, VoiceParam::SculptFilterMode,
    VoiceParam::SculptCutoff, VoiceParam::SculptEnv, VoiceParam::SculptReso,
    VoiceParam::SculptSnap, VoiceParam::SculptSnapFreq, VoiceParam::SculptExcite, VoiceParam::SculptFocus
}};

/** Hz knobs whose host taper is logarithmic (80 Hz-16 kHz, 150 Hz-1 kHz, 500 Hz-6 kHz); the DSP reads plain Hz. */
inline constexpr bool isLogHzVoiceParam (int voiceParamIdx) noexcept
{
    return voiceParamIdx == static_cast<int> (VoiceParam::SculptCutoff)
        || voiceParamIdx == static_cast<int> (VoiceParam::SculptSnapFreq)
        || voiceParamIdx == static_cast<int> (VoiceParam::SculptFocus);
}

static_assert (kHasModelParam || kTotalParams == 805, "single engine: 16 x 49 voice + 21 master parameters");
static_assert (! kHasModelParam || kTotalParams == 821, "several engines: 16 x 50 voice + 21 master parameters");

inline constexpr std::array<VoiceParam, 9> kVoiceSampleParams {{
    VoiceParam::SampleMix, VoiceParam::SamplePitch,
    VoiceParam::SampleStart, VoiceParam::SampleDecay,
    VoiceParam::SampleFilter, VoiceParam::SampleReverse,
    VoiceParam::SamplePhaseInvert, VoiceParam::SampleChromatic,
    VoiceParam::SampleChromaticRange
}};

/** Plain, non-atomic snapshot of all parameters and kit routing (used for presets and strict state validation). */
struct KitSnapshot
{
    std::array<float, kTotalParams> values {};
    std::array<int, kNumVoices> midiNotes {};
    std::array<int, kNumVoices> chokeGroups {};
    std::array<int, kNumVoices> outputBuses {}; // 0 = Main stereo bus (Iter 1), 1..16 = individual out (Iter 2)
    std::array<std::string, kNumVoices> samplePaths {}; // Optional external WAV/AIFF path per voice
    int midiChannel = 0; // 0 = Omni, 1..16

    static KitSnapshot makeDefault() noexcept
    {
        KitSnapshot s;
        for (int i = 0; i < kTotalParams; ++i)
            s.values[static_cast<std::size_t> (i)] = paramDescAt (i).defaultVal;

        for (int v = 0; v < kNumVoices; ++v)
        {
            s.midiNotes[static_cast<std::size_t> (v)]   = kVoiceInfo[static_cast<std::size_t> (v)].defaultNote;
            s.chokeGroups[static_cast<std::size_t> (v)] = kVoiceInfo[static_cast<std::size_t> (v)].defaultChoke;
            s.outputBuses[static_cast<std::size_t> (v)] = 0;
        }

        // Subtle musical default stereo placement across Bank A and Bank B.
        s.values[static_cast<std::size_t> (voiceParamIndex (3,  VoiceParam::Pan))] =  12.0f; // Closed Hat
        s.values[static_cast<std::size_t> (voiceParamIndex (4,  VoiceParam::Pan))] =  15.0f; // Open Hat
        s.values[static_cast<std::size_t> (voiceParamIndex (5,  VoiceParam::Pan))] = -14.0f; // Low Tom
        s.values[static_cast<std::size_t> (voiceParamIndex (6,  VoiceParam::Pan))] = -18.0f; // Rimshot
        s.values[static_cast<std::size_t> (voiceParamIndex (7,  VoiceParam::Pan))] =  22.0f; // Crash
        s.values[static_cast<std::size_t> (voiceParamIndex (10, VoiceParam::Pan))] =  14.0f; // High Tom
        s.values[static_cast<std::size_t> (voiceParamIndex (11, VoiceParam::Pan))] = -20.0f; // Conga
        s.values[static_cast<std::size_t> (voiceParamIndex (12, VoiceParam::Pan))] = -12.0f; // Cowbell
        s.values[static_cast<std::size_t> (voiceParamIndex (13, VoiceParam::Pan))] = -22.0f; // Ride
        s.values[static_cast<std::size_t> (voiceParamIndex (14, VoiceParam::Pan))] =  18.0f; // Shaker
        s.values[static_cast<std::size_t> (voiceParamIndex (15, VoiceParam::Pan))] =   0.0f; // Mid Tom
        return s;
    }

    /** Engine of a voice; CLUB by default. */
    Model voiceModel (int voice) const noexcept
    {
        if constexpr (kHasModelParam)
            return clampModel (static_cast<int> (std::lround (values[static_cast<std::size_t> (voiceParamIndex (voice, VoiceParam::Model))])));
        else
        {
            (void) voice;
            return Model::MClub;
        }
    }

    bool isValid() const noexcept
    {
        if (midiChannel < 0 || midiChannel > 16)
            return false;

        for (int i = 0; i < kTotalParams; ++i)
        {
            const float val = values[static_cast<std::size_t> (i)];
            const auto& d = paramDescAt (i);
            if (! std::isfinite (val) || val < d.minVal - 1e-4f || val > d.maxVal + 1e-4f)
                return false;
        }

        for (int v = 0; v < kNumVoices; ++v)
        {
            const int n = midiNotes[static_cast<std::size_t> (v)];
            const int c = chokeGroups[static_cast<std::size_t> (v)];
            const int b = outputBuses[static_cast<std::size_t> (v)];
            if (n < 0 || n > 127 || c < 0 || c > kMaxChokeGroup || b < 0 || b > kNumVoices)
                return false;
        }
        return true;
    }
};

/** Lock-free atomic store shared between UI, host parameters, and the audio thread. */
class ParamBank
{
public:
    ParamBank() noexcept { applySnapshot (KitSnapshot::makeDefault()); }

    float get (int index) const noexcept
    {
        if (index < 0 || index >= kTotalParams)
            return 0.0f;
        return values[static_cast<std::size_t> (index)].load (std::memory_order_relaxed);
    }

    void set (int index, float v) noexcept
    {
        if (index < 0 || index >= kTotalParams)
            return;
        const auto& d = paramDescAt (index);
        if (! std::isfinite (v))
            return;
        v = std::clamp (v, d.minVal, d.maxVal);
        values[static_cast<std::size_t> (index)].store (v, std::memory_order_relaxed);
    }

    float getVoice (int voice, VoiceParam p) const noexcept { return get (voiceParamIndex (voice, p)); }
    void setVoice (int voice, VoiceParam p, float v) noexcept { set (voiceParamIndex (voice, p), v); }

    float getMaster (MasterParam p) const noexcept { return get (masterParamIndex (p)); }
    void setMaster (MasterParam p, float v) noexcept { set (masterParamIndex (p), v); }

    Model getVoiceModel (int voice) const noexcept
    {
        if constexpr (kHasModelParam)
            return clampModel (static_cast<int> (std::lround (getVoice (voice, VoiceParam::Model))));
        else
        {
            (void) voice;
            return Model::MClub;
        }
    }

    MasterDriveMode getMasterDriveMode() const noexcept
    {
        return clampMasterDriveMode (static_cast<int> (std::lround (getMaster (MasterParam::DriveMode))));
    }

    GlobalTuneScope getGlobalTuneScope() const noexcept
    {
        return clampGlobalTuneScope (static_cast<int> (std::lround (getMaster (MasterParam::MacroTuneScope))));
    }

    int getMidiNote (int voice) const noexcept
    {
        if (voice < 0 || voice >= kNumVoices) return 36;
        return midiNotes[static_cast<std::size_t> (voice)].load (std::memory_order_relaxed);
    }

    void setMidiNote (int voice, int note) noexcept
    {
        if (voice >= 0 && voice < kNumVoices)
            midiNotes[static_cast<std::size_t> (voice)].store (std::clamp (note, 0, 127), std::memory_order_relaxed);
    }

    int getChokeGroup (int voice) const noexcept
    {
        if (voice < 0 || voice >= kNumVoices) return 0;
        return chokeGroups[static_cast<std::size_t> (voice)].load (std::memory_order_relaxed);
    }

    void setChokeGroup (int voice, int group) noexcept
    {
        if (voice >= 0 && voice < kNumVoices)
            chokeGroups[static_cast<std::size_t> (voice)].store (std::clamp (group, 0, kMaxChokeGroup), std::memory_order_relaxed);
    }

    int getOutputBus (int voice) const noexcept
    {
        if (voice < 0 || voice >= kNumVoices) return 0;
        return outputBuses[static_cast<std::size_t> (voice)].load (std::memory_order_relaxed);
    }

    void setOutputBus (int voice, int bus) noexcept
    {
        if (voice >= 0 && voice < kNumVoices)
            outputBuses[static_cast<std::size_t> (voice)].store (std::clamp (bus, 0, kNumVoices), std::memory_order_relaxed);
    }

    int getMidiChannel() const noexcept { return midiChannel.load (std::memory_order_relaxed); }
    void setMidiChannel (int ch) noexcept { midiChannel.store (std::clamp (ch, 0, 16), std::memory_order_relaxed); }

    /** Non-realtime accessor for the optional Sample Layer file path on a voice. */
    std::string getSamplePath (int voice) const
    {
        if (voice < 0 || voice >= kNumVoices)
            return {};
        return samplePaths[static_cast<std::size_t> (voice)];
    }

    /** Non-realtime setter for the optional Sample Layer file path on a voice. */
    void setSamplePath (int voice, std::string path)
    {
        if (voice >= 0 && voice < kNumVoices)
            samplePaths[static_cast<std::size_t> (voice)] = std::move (path);
    }

    KitSnapshot captureSnapshot() const
    {
        KitSnapshot s;
        for (int i = 0; i < kTotalParams; ++i)
            s.values[static_cast<std::size_t> (i)] = get (i);
        for (int v = 0; v < kNumVoices; ++v)
        {
            s.midiNotes[static_cast<std::size_t> (v)]   = getMidiNote (v);
            s.chokeGroups[static_cast<std::size_t> (v)] = getChokeGroup (v);
            s.outputBuses[static_cast<std::size_t> (v)] = getOutputBus (v);
            s.samplePaths[static_cast<std::size_t> (v)] = samplePaths[static_cast<std::size_t> (v)];
        }
        s.midiChannel = getMidiChannel();
        return s;
    }

    void applySnapshot (const KitSnapshot& s)
    {
        if (! s.isValid())
            return;
        for (int i = 0; i < kTotalParams; ++i)
            set (i, s.values[static_cast<std::size_t> (i)]);
        for (int v = 0; v < kNumVoices; ++v)
        {
            setMidiNote (v, s.midiNotes[static_cast<std::size_t> (v)]);
            setChokeGroup (v, s.chokeGroups[static_cast<std::size_t> (v)]);
            setOutputBus (v, s.outputBuses[static_cast<std::size_t> (v)]);
            samplePaths[static_cast<std::size_t> (v)] = s.samplePaths[static_cast<std::size_t> (v)];
        }
        setMidiChannel (s.midiChannel);
    }

    void setAllVoicesModel (Model m) noexcept
    {
        if constexpr (kHasModelParam)
        {
            const float val = static_cast<float> (static_cast<int> (m));
            for (int v = 0; v < kNumVoices; ++v)
                setVoice (v, VoiceParam::Model, val);
        }
        else
        {
            (void) m;
        }
    }

private:
    std::array<std::atomic<float>, kTotalParams> values {};
    std::array<std::atomic<int>, kNumVoices> midiNotes {};
    std::array<std::atomic<int>, kNumVoices> chokeGroups {};
    std::array<std::atomic<int>, kNumVoices> outputBuses {};
    std::array<std::string, kNumVoices> samplePaths {};
    std::atomic<int> midiChannel { 0 };
};

static_assert (std::atomic<float>::is_always_lock_free, "atomic<float> must be lock-free");
static_assert (std::atomic<int>::is_always_lock_free, "atomic<int> must be lock-free");

/** Plain snapshot of a single voice's sound design (Synthesis + Gear/Humanize + SCULPT + optional Sample Layer),
 *  intentionally excluding kit-level mix/routing (Volume, Pan, Mute, Solo, MIDI note, Choke, Direct Out). */
struct VoiceSnapshot
{
    std::array<float, kVoiceSynthParams.size()> synthValues {};
    std::array<float, kVoiceGearParams.size()> gearValues {};
    std::array<float, kVoiceSculptParams.size()> sculptValues {};
    std::array<float, kVoiceSampleParams.size()> sampleValues {};
    std::string samplePath;

    static VoiceSnapshot makeDefault() noexcept
    {
        VoiceSnapshot vs;
        for (std::size_t i = 0; i < kVoiceSynthParams.size(); ++i)
            vs.synthValues[i] = kVoiceParamDescs[static_cast<std::size_t> (kVoiceSynthParams[i])].defaultVal;
        for (std::size_t i = 0; i < kVoiceGearParams.size(); ++i)
            vs.gearValues[i] = kVoiceParamDescs[static_cast<std::size_t> (kVoiceGearParams[i])].defaultVal;
        for (std::size_t i = 0; i < kVoiceSculptParams.size(); ++i)
            vs.sculptValues[i] = kVoiceParamDescs[static_cast<std::size_t> (kVoiceSculptParams[i])].defaultVal;
        for (std::size_t i = 0; i < kVoiceSampleParams.size(); ++i)
            vs.sampleValues[i] = kVoiceParamDescs[static_cast<std::size_t> (kVoiceSampleParams[i])].defaultVal;
        return vs;
    }

    /** Engine of the voice preset; CLUB by default. */
    Model model() const noexcept
    {
        for (std::size_t i = 0; i < kVoiceSynthParams.size(); ++i)
            if (kVoiceSynthParams[i] == VoiceParam::Model)
                return clampModel (static_cast<int> (std::lround (synthValues[i])));
        return Model::MClub;
    }

    bool isValid() const noexcept
    {
        const auto checkGroup = [] (const auto& params, const auto& vals) noexcept -> bool
        {
            for (std::size_t i = 0; i < params.size(); ++i)
            {
                const auto& d = kVoiceParamDescs[static_cast<std::size_t> (params[i])];
                const float v = vals[i];
                if (! std::isfinite (v) || v < d.minVal - 1e-4f || v > d.maxVal + 1e-4f)
                    return false;
            }
            return true;
        };
        return checkGroup (kVoiceSynthParams, synthValues)
            && checkGroup (kVoiceGearParams, gearValues)
            && checkGroup (kVoiceSculptParams, sculptValues)
            && checkGroup (kVoiceSampleParams, sampleValues);
    }

    static VoiceSnapshot fromKitSnapshot (const KitSnapshot& kit, int voiceIndex)
    {
        VoiceSnapshot vs = makeDefault();
        if (voiceIndex < 0 || voiceIndex >= kNumVoices)
            return vs;

        for (std::size_t i = 0; i < kVoiceSynthParams.size(); ++i)
            vs.synthValues[i] = kit.values[static_cast<std::size_t> (voiceParamIndex (voiceIndex, kVoiceSynthParams[i]))];
        for (std::size_t i = 0; i < kVoiceGearParams.size(); ++i)
            vs.gearValues[i] = kit.values[static_cast<std::size_t> (voiceParamIndex (voiceIndex, kVoiceGearParams[i]))];
        for (std::size_t i = 0; i < kVoiceSculptParams.size(); ++i)
            vs.sculptValues[i] = kit.values[static_cast<std::size_t> (voiceParamIndex (voiceIndex, kVoiceSculptParams[i]))];
        for (std::size_t i = 0; i < kVoiceSampleParams.size(); ++i)
            vs.sampleValues[i] = kit.values[static_cast<std::size_t> (voiceParamIndex (voiceIndex, kVoiceSampleParams[i]))];
        vs.samplePath = kit.samplePaths[static_cast<std::size_t> (voiceIndex)];
        return vs;
    }

    static VoiceSnapshot fromParamBank (const ParamBank& bank, int voiceIndex)
    {
        VoiceSnapshot vs = makeDefault();
        if (voiceIndex < 0 || voiceIndex >= kNumVoices)
            return vs;

        for (std::size_t i = 0; i < kVoiceSynthParams.size(); ++i)
            vs.synthValues[i] = bank.getVoice (voiceIndex, kVoiceSynthParams[i]);
        for (std::size_t i = 0; i < kVoiceGearParams.size(); ++i)
            vs.gearValues[i] = bank.getVoice (voiceIndex, kVoiceGearParams[i]);
        for (std::size_t i = 0; i < kVoiceSculptParams.size(); ++i)
            vs.sculptValues[i] = bank.getVoice (voiceIndex, kVoiceSculptParams[i]);
        for (std::size_t i = 0; i < kVoiceSampleParams.size(); ++i)
            vs.sampleValues[i] = bank.getVoice (voiceIndex, kVoiceSampleParams[i]);
        vs.samplePath = bank.getSamplePath (voiceIndex);
        return vs;
    }

    void applyToKitSnapshot (KitSnapshot& kit, int voiceIndex) const
    {
        if (voiceIndex < 0 || voiceIndex >= kNumVoices || ! isValid())
            return;

        const auto writeGroup = [&] (const auto& params, const auto& vals)
        {
            for (std::size_t i = 0; i < params.size(); ++i)
            {
                const int idx = voiceParamIndex (voiceIndex, params[i]);
                const auto& d = paramDescAt (idx);
                kit.values[static_cast<std::size_t> (idx)] = std::clamp (vals[i], d.minVal, d.maxVal);
            }
        };
        writeGroup (kVoiceSynthParams, synthValues);
        writeGroup (kVoiceGearParams, gearValues);
        writeGroup (kVoiceSculptParams, sculptValues);
        writeGroup (kVoiceSampleParams, sampleValues);
        kit.samplePaths[static_cast<std::size_t> (voiceIndex)] = samplePath;
    }
};

} // namespace reza
