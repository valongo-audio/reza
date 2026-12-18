#pragma once

// Strict parser & validator for library/engines/<engine>.xml (808 included).
// Pure C++17, no JUCE. Used by both LibraryValidator and reza_library_gen.

#include "RezaXml.h"
#include "engines/EngineCurve.h"

#include <array>
#include <cmath>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace reza::audit
{

struct EngineFieldSpec
{
    const char* name;
    bool isCurve;
    bool isArray = false;
    std::size_t exactLen = 0; // arrays only: required number of values (0 = any, 1..8)
};

struct EngineSectionSpec
{
    const char* xmlTag;
    const char* structName;
    const char* instanceName;
    const EngineFieldSpec* fields;
    std::size_t fieldCount;
};

inline constexpr EngineFieldSpec kKick909Fields[] {
    { "baseFreqHzA",          false },
    { "baseFreqHzB",          false },
    { "coherentInitPhase",    false },
    { "minBodyAttMs",         false },

    { "bodyDecayMs",          true  },
    { "refDecayMs",           false },
    { "holdMsA",              false },
    { "holdMsB",              false },
    { "decay1Ms",             false },
    { "decay2Ms",             false },
    { "decayKnee",            false },
    { "flamHeadroom",         false },
    { "maxPeak",              false },
    { "flamClickVelScale",    false },

    { "fastPitchAttMs",       false },
    { "fastPitchDecayMs",     true  },
    { "fastPitchPunchScale",  true  },
    { "slowPitchAttMs",       false },
    { "slowPitchDecayMs",     true  },
    { "sweepDepth",           true  },
    { "sweepToneScale",       true  },
    { "slowDepth",            true  },
    { "pitchCurveLin",        false },
    { "pitchCurveQuad",       false },

    { "impAttMs",             false },
    { "impDecayMs",           true  },
    { "impFlamTarget",        false },
    { "velHarmBase",          false },
    { "velHarmVel",           false },
    { "h2Amt",                true  },
    { "h2PitchBase",          false },
    { "h2EnvWeight",          false },
    { "h2PitchAmt",           false },
    { "h3Amt",                true  },
    { "h3SteadyWeight",       false },
    { "h3EnvWeight",          false },
    { "h3PitchWeight",        false },
    { "impAmt",               true  },
    { "impVelBase",           false },
    { "impVelAmt",            false },

    { "toneSmoothMs",         false },
    { "clickNoiseLpHz",       false },
    { "brightScaleBase",      false },
    { "brightScaleVel",       false },
    { "bodyLpHz",             true  },
    { "bodyLpQ",              false },
    { "clickBpHz",            true  },
    { "clickBpQ",             false },

    { "clickEnvDecayMs",      true  },
    { "noiseEnvDecayMs",      true  },
    { "clickToneHz",          true  },
    { "clickAmt",             true  },
    { "clickVelBase",         false },
    { "clickVelAmt",          false },
    { "clickToneGain",        false },
    { "beaterNoiseGain",      false },
    { "bodyOutGain",          false },
    { "satBaseWarmth",        false }
};

inline constexpr EngineFieldSpec kSnare909Fields[] {
    { "baseFreqHzA",          false },
    { "baseFreqHzB",          false },
    { "body2InitPhase",       false },

    { "bodyDecayMs",          true  },
    { "noiseDecayMs",         true  },
    { "body2DecayRatio",      false },
    { "bodyMinAttMs",         false },
    { "noiseMinAttMs",        false },
    { "bodyHeadroom",         false },
    { "bodyMaxPeak",          false },
    { "pitchAttMs",           false },
    { "pitchDecayMs",         true  },
    { "snapDecayMs",          true  },

    { "holdBaseA",            true  },
    { "holdBaseB",            true  },
    { "holdMinMs",            false },
    { "holdMaxMs",            false },
    { "noiseDecayScale",      true  },
    { "toneNoiseDecayScale",  true  },
    { "noiseDecay1Ms",        false },
    { "noiseDecay2Ms",        false },
    { "noiseKnee",            false },

    { "bodyMix",              true  },
    { "pitchCurveLin",        false },
    { "pitchCurveQuad",       false },
    { "body1Ratio",           false },
    { "body1TuneRatio",       true  },
    { "body1PitchDepth",      true  },
    { "body2Ratio",           false },
    { "body2TuneRatio",       true  },
    { "body2PitchDepth",      true  },
    { "q40Threshold",         false },
    { "q40CouplingDepth",     false },
    { "q40MinFreqHz",         false },
    { "q40ProductGain",       false },
    { "body1Gain",            false },
    { "body2Gain",            false },
    { "bodyHarm2",            false },
    { "bodyHarm3",            false },
    { "bodyHarmTrans",        false },

    { "toneSmoothMs",         false },
    { "airLpHz",              false },
    { "airLpQ",               false },
    { "velCutBase",           false },
    { "velCutVel",            false },
    { "wireHpHz",             true  },
    { "wireHpQ",              false },
    { "wireBpHz",             true  },
    { "wireBpQ",              false },
    { "peakBpHz",             true  },
    { "peakBpMinHz",          false },
    { "peakBpMaxHz",          false },
    { "peakBpQ",              false },
    { "wireLpHz",             true  },
    { "wireLpMinBaseHz",      false },
    { "wireLpMinDynHz",       false },
    { "wireLpQ",              false },
    { "dampBase",             false },
    { "dampEnv",              false },

    { "velSnappyBase",        false },
    { "velSnappyVel",         false },
    { "snappyMix",            true  },
    { "snapAmt",              true  },
    { "snapVelBase",          false },
    { "snapVelVel",           false },
    { "wireHpMix",            false },
    { "wireBpMix",            false },
    { "wirePeakMix",          false },
    { "snappyOutGain",        false },
    { "snapHpMix",            false },
    { "snapBpMix",            false },
    { "snapPeakMix",          false },
    { "snapOutGain",          false },
    { "outGain",              false },
    { "satBaseWarmth",        false }
};

inline constexpr EngineFieldSpec kClap909Fields[] {
    { "baseFreqHz",       false },
    { "glideMs",          false },

    { "numBursts",        false },
    { "burstTimesMs",     false, true },
    { "burstWeights",     false, true },
    { "burstDecayMs",     true  },

    { "tailDecayMs",      true  },
    { "tailAttBaseMs",    false },
    { "tailAttVelMs",     false },
    { "fastDecayScale",   false },
    { "slowDecayScale",   false },
    { "slowLevel",        false },

    { "postHpHz",         false },
    { "postHpQ",          false },
    { "velScaleBase",     false },
    { "velScaleVel",      false },
    { "slapCenterHz",     false },
    { "slapToneRatio",    true  },
    { "slapBpQ",          false },
    { "airFreqRatio",     false },
    { "airBpQ",           false },
    { "tailCenterHz",     false },
    { "tailToneRatio",    true  },
    { "tailBpQ",          false },
    { "baseTailLpHz",     true  },
    { "baseTailLpMinHz",  false },
    { "baseTailLpMaxHz",  false },
    { "darkFloorRatio",   false },
    { "darkFloorMinHz",   false },
    { "darkFloorMaxHz",   false },
    { "darkCurveBase",    false },
    { "darkCurveEnv",     false },
    { "tailLpMinHz",      false },
    { "tailLpMaxHz",      false },
    { "tailLpQ",          false },
    { "openTailLpMaxHz",  false },

    { "airEnvBase",       false },
    { "airEnvAmt",        false },
    { "burstLevelPunch",  true  },
    { "burstVelBase",     false },
    { "burstVelAmt",      false },
    { "tailPunchBase",    false },
    { "tailPunchInv",     false },
    { "slapMainGain",     false },
    { "slapAirTone",      true  },
    { "slapAirVelBase",   false },
    { "slapAirVelAmt",    false },
    { "reverbTailGain",   false },
    { "reverbMainGain",   false },
    { "slapMixGain",      false },
    { "reverbMixGain",    false },
    { "outGain",          false },
    { "satBaseWarmth",    false }
};

inline constexpr EngineFieldSpec kRim909Fields[] {
    { "baseFreqHz",       false },
    { "glideMs",          false },
    { "airLpHz",          false },
    { "airLpQ",           false },

    { "decayMs",          true  },
    { "mainAttAccentMs",  false },
    { "mainAttGhostMs",   false },
    { "snapAttAccentMs",  false },
    { "snapAttGhostMs",   false },
    { "snapDecayMs",      true  },
    { "pulseAttAccentMs", false },
    { "pulseAttGhostMs",  false },
    { "pulseDecBaseMs",   false },
    { "pulseDecVelMs",    false },
    { "pulseDecPunchMs",  false },

    { "modeHz",           false, true },
    { "modeDecayScale",   false, true },
    { "decSecMin",        false },
    { "decSecMax",        false },
    { "modeMinHz",        false },
    { "modeMaxSrRatio",   false },
    { "qTimeFactor",      false },
    { "qMin",             false },
    { "qMax",             false },
    { "brightToneWeight", false },
    { "brightVelWeight",  false },
    { "crackBpHz",        true  },
    { "crackBpMinHz",     false },
    { "crackBpMaxHz",     false },
    { "crackBpQ",         false },
    { "hpBaseHz",         false },
    { "hpMinHz",          false },
    { "hpMaxHz",          false },
    { "hpQ",              false },

    { "pulsePunch",       true  },
    { "pulseVelBase",     false },
    { "pulseVelAmt",      false },
    { "mode0Gain",        true  },
    { "mode1Gain",        true  },
    { "mode2Gain",        true  },
    { "velSnapBase",      false },
    { "velSnapVel",       false },
    { "crackPunch",       true  },
    { "bodyMixGain",      false },
    { "crackMixGain",     false },
    { "clipDrive",        false },
    { "clipPosLimit",     false },
    { "clipNegLimit",     false },
    { "clipPosKnee",      false },
    { "clipNegKnee",      false },
    { "outGain",          false },
    { "satBaseWarmth",    false }
};

inline constexpr EngineFieldSpec kTom909Fields[] {
    { "baseFreqHz",          false, true },
    { "decayScale",          false, true },
    { "lowRatio",            false, true },
    { "highRatio",           false, true },
    { "lowAmp",              false, true },
    { "highAmp",             false, true },
    { "oscAsym",             false, true },
    { "regGain",             false, true },
    { "tuneLinSpan",         false },
    { "oscDrive",            false },
    { "vcaClipDrive",        false },
    { "glideMs",             false },
    { "phaseMainInit",       false },
    { "phaseLowInit",        false },
    { "phaseHighInit",       false },

    { "decayMs",             true  },
    { "ghostDecayThreshold", false },
    { "ghostDecayKeep",      false },
    { "ghostDecayNew",       false },
    { "ampAttAccentMs",      false },
    { "ampAttGhostMs",       false },
    { "atkAttAccentMs",      false },
    { "atkAttGhostMs",       false },
    { "velPitchBase",        false },
    { "velPitchVel",         false },
    { "flamHeadroom",        false },
    { "maxPeak",             false },
    { "pitchAttMs",          false },
    { "pitchDecayMs",        true  },
    { "atkDecayMs",          true  },

    { "tailDampBase",        false },
    { "tailDampEnv",         false },
    { "brightToneWeight",    false },
    { "brightVelWeight",     false },
    { "pitchSweepDepth",     true  },
    { "lowAmpTone",          true  },
    { "highAmpTone",         true  },
    { "highAmpPitchBase",    false },
    { "highAmpPitchAmt",     false },
    { "stickBpHz",           true  },
    { "stickBpQ",            false },
    { "velStickBase",        false },
    { "velStickVel",         false },
    { "stickPunch",          true  },
    { "bodyLpHz",            true  },
    { "bodyLpMinHz",         false },
    { "bodyLpMaxHz",         false },
    { "bodyLpQ",             false },
    { "stickMixGain",        false },
    { "satBaseWarmth",       false }
};

inline constexpr EngineFieldSpec kHat909Fields[] {
    { "baseFreqHz",          false },
    { "glideMs",             false },
    { "chOutGain",           false },
    { "ohOutGain",           false },

    { "chDecayMs",           true  },
    { "chAttackMs",          false },
    { "chGhostAttackMs",     false },
    { "chSoftPunchAttackMs", false },
    { "chPunchBoost",        true  },
    { "chPunchBoostMs",      false },

    { "ohDecayMs",           true  },
    { "ohAttackMs",          false },
    { "ohGhostAttackMs",     false },

    { "chToneTilt",          true  },
    { "ohToneTilt",          true  },
    { "toneLpHz",            true  },
    { "chHpHz",              false },
    { "ohHpHz",              false },
    { "satBaseWarmth",       false },

    // DSP fallback ROM synthesis parameters (used by reza_library_gen when REZA_ROMS_DIR=OFF; total 37 <= 48)
    { "romDurationMs",       false },
    { "romSampleRate",       false },
    { "romEnvTauMs",         false },
    { "romMetalFreqs",       false, true },
    { "romMetalGain",        false },
    { "romNoiseGain",        false },
    { "romBpHz",             false },
    { "romBpQ",              false },
    { "romHpHz",             false },
    { "romLpHz",             false },
    { "romAttackPeakMs",     false },
    { "romSeed",             false },
    { "chRomDurationMs",     false },
    { "chRomEnvTauMs",       false },
    { "chRomBpHz",           false },
    { "chRomHpHz",           false },
    { "chRomAttackPeakMs",   false },
    { "chRomSeed",           false }
};

inline constexpr EngineFieldSpec kCymbal909Fields[] {
    { "baseFreqHz",        false },
    { "glideMs",           false },
    { "outGain",           false },

    { "decayMs",           true  },
    { "attackMs",          false },
    { "ghostAttackMs",     false },
    { "softPunchAttackMs", false },
    { "punchBoost",        true  },
    { "punchBoostMs",      false },

    { "tunePitchRatio",    true  },
    { "toneTilt",          true  },
    { "toneLpHz",          true  },
    { "hpHz",              false },
    { "satBaseWarmth",     false },

    // DSP fallback ROM synthesis parameters (used by reza_library_gen when REZA_ROMS_DIR=OFF; total 26 <= 48)
    { "romDurationMs",     false },
    { "romSampleRate",     false },
    { "romEnvTauMs",       false },
    { "romMetalFreqs",     false, true },
    { "romMetalGain",      false },
    { "romNoiseGain",      false },
    { "romBpHz",           false },
    { "romBpQ",            false },
    { "romHpHz",           false },
    { "romLpHz",           false },
    { "romAttackPeakMs",   false },
    { "romSeed",           false }
};

inline constexpr EngineSectionSpec kEngine909Sections[] {
    { "KICK",  "Kick909Data",   "kDefaultKick909Data",   kKick909Fields,   std::size (kKick909Fields) },
    { "SNARE", "Snare909Data",  "kDefaultSnare909Data",  kSnare909Fields,  std::size (kSnare909Fields) },
    { "CLAP",  "Clap909Data",   "kDefaultClap909Data",   kClap909Fields,   std::size (kClap909Fields) },
    { "RIM",   "Rim909Data",    "kDefaultRim909Data",    kRim909Fields,    std::size (kRim909Fields) },
    { "TOM",   "Tom909Data",    "kDefaultTom909Data",    kTom909Fields,    std::size (kTom909Fields) },
    { "HAT",   "Hat909Data",    "kDefaultHat909Data",    kHat909Fields,    std::size (kHat909Fields) },
    { "CRASH", "Cymbal909Data", "kDefaultCrash909Data",  kCymbal909Fields, std::size (kCymbal909Fields) },
    { "RIDE",  "Cymbal909Data", "kDefaultRide909Data",   kCymbal909Fields, std::size (kCymbal909Fields) }
};

inline constexpr EngineFieldSpec kKick808Fields[] {
    { "baseFreqHzA",       false },
    { "baseFreqHzB",       false },
    { "coherentInitPhase", false },
    { "minBodyAttMs",      false },
    { "bodyDecayMs",       true },
    { "flamHeadroom",      false },
    { "maxPeak",           false },
    { "fastPitchDecayMs",  true },
    { "slowPitchDecayMs",  true },
    { "fastDepth",         true },
    { "slowDepth",         true },
    { "impDecayMs",        true },
    { "h2Amt",             true },
    { "h3Amt",             true },
    { "h3PitchWeight",     false },
    { "impAmt",            true },
    { "toneSmoothMs",      false },
    { "bodyLpHz",          true },
    { "bodyLpQ",           false },
    { "clickBpHz",         true },
    { "clickBpQ",          false },
    { "clickNoiseLpHz",    false },
    { "clickDecayMs",      true },
    { "clickNoiseDecayMs", false },
    { "clickRatio",        false },
    { "clickToneHz",       false },
    { "clickAmt",          true },
    { "bodyLevel",         false },
    { "satWarmth",         false },
};

inline constexpr EngineFieldSpec kSnare808Fields[] {
    { "baseFreqHzA",     false },
    { "baseFreqHzB",     false },
    { "bodyDecayMs",     true },
    { "body2Ratio",      false },
    { "body2DecayRatio", false },
    { "pitchDecayMs",    false },
    { "pitchDepth",      true },
    { "osc1Level",       false },
    { "osc2Level",       false },
    { "osc2Tone",        true },
    { "modePhaseStep",   false },
    { "modeRatios",      false, true, 3 },
    { "modeDecay",       false, true, 3 },
    { "modeWeight",      false, true, 3 },
    { "modePresence",    true },
    { "modeDecayScaleB", false },
    { "modePresenceB",   false },
    { "toneSmoothMs",    false },
    { "noiseDecayMs",    true },
    { "noiseHoldMs",     true },
    { "snapDecayMs",     true },
    { "snappyMix",       true },
    { "snapAmt",         true },
    { "preHpHz",         true },
    { "preLpHz",         true },
    { "preLpMaxHz",      false },
    { "rectHpHz",        true },
    { "rectGain",        false },
    { "wireClip",        false },
    { "airLpHz",         true },
    { "airLpMaxHz",      false },
    { "airLpDampFloor",  false },
    { "airLpDampDepth",  false },
    { "filterShiftB",    false },
    { "outLevel",        false },
    { "satWarmth",       false },
};

inline constexpr EngineFieldSpec kClap808Fields[] {
    { "baseFreqHz",      false },
    { "burstTimesMs",    false, true, 4 },
    { "burstWeights",    false, true, 4 },
    { "burstDecayMs",    true },
    { "tailDecayMs",     true },
    { "fastDecayScale",  false },
    { "slowDecayScale",  false },
    { "slowLevel",       false },
    { "centerToneScale", true },
    { "mainBpQ",         false },
    { "airRatio",        false },
    { "airBpQ",          false },
    { "tailLpHz",        true },
    { "tailLpMaxHz",     false },
    { "darkFloorRatio",  false },
    { "postHpHz",        false },
    { "level",           false },
    { "limKnee",         false },
    { "limSpan",         false },
    { "satWarmth",       false },
};

inline constexpr EngineFieldSpec kHat808Fields[] {
    { "baseFreqHz",    false },
    { "closedDecayMs", true },
    { "openDecayMs",   true },
    { "openHoldMs",    false },
    { "openHoldVelMs", false },
    { "openDecay1Ms",  false },
    { "openDecay2Ms",  false },
    { "openKnee",      false },
    { "openModHz",     false },
    { "duty",          false },
    { "toneSmoothMs",  false },
    { "bpHz",          true },
    { "bpQ",           false },
    { "hpHz",          true },
    { "clickHz",       false },
    { "tailLpHz",      true },
    { "airLpHz",       false },
    { "closedLevel",   false },
    { "openLevel",     false },
    { "closedLpScale", false },
    { "closedNoiseScale", false },
    { "openFilterScale", false },
    { "hpLeak",          false },
    { "tuneFilterTrack", false },
};

inline constexpr EngineFieldSpec kTom808Fields[] {
    { "baseFreqHz",   false, true, 3 },
    { "decayScale",   false, true, 3 },
    { "decayMs",      true },
    { "pitchDecayMs", true },
    { "pitchDepth",   true },
    { "triAmt",       true },
    { "knockDecayMs", true },
    { "knockRatio",   false },
    { "knockAmt",     true },
    { "bodyLpHz",     true },
    { "level",        false },
    { "satWarmth",    false },
    { "holdMs",       false, true, 3 },
    { "h2Amt",        false, true, 3 },
    { "h3Amt",        false },
    { "noiseFloor",   false },
    { "noiseDecayMs", false },
    { "noiseEndMs",   false },
    { "noiseLpHz",    false },
    { "pitchDepthScale", false, true, 3 },
    { "pitchDecayScale", false, true, 3 },
};

inline constexpr EngineFieldSpec kRim808Fields[] {
    { "baseFreqHz", false },
    { "decayMs",    true },
    { "lowHz",      false },
    { "midHz",      false },
    { "highHz",     false },
    { "lowQ",       false },
    { "highQ",      false },
    { "pingHz",     true },
    { "lowGain",    false },
    { "highGain",   false },
    { "noiseGain",  false },
    { "hpHz",       false },
    { "level",      false },
    { "satWarmth",  false },
    { "holdMs", false },
    { "lowAttackMs", false },
    { "pingHoldMs", false },
    { "pingDecayMs", false },
    { "lowClip", false },
    { "restPhaseReset", false },
    { "restPhase", false, true, 3 },
};

inline constexpr EngineFieldSpec kCowbell808Fields[] {
    { "lowHz",         false },
    { "highHz",        false },
    { "duty",          false },
    { "decayMs",       true },
    { "strikeDecayMs", true },
    { "toneSmoothMs",  false },
    { "hpHz",          true },
    { "strikeLpHz",    true },
    { "ringLpHz",      true },
    { "ringGain",      false },
    { "level",         false },
    { "satWarmth",     false },
};

inline constexpr EngineFieldSpec kCymbal808Fields[] {
    { "baseFreqHz",    false },
    { "decayMs",       true },
    { "midDecayRatio", false },
    { "metalPitch",    false },
    { "bpLowHz",       true },
    { "bpLowQ",        false },
    { "bpHighHz",      true },
    { "bpHighQ",       false },
    { "hpOutHz",       true },
    { "hpOutQ",        false },
    { "airFilterHz",   true },
    { "airFilterQ",    false },
    { "tailLpHz",      true },
    { "airLpHz",       false },
    { "lowBandLevel",  false },
    { "highBandLevel", false },
    { "bellHz1",       false },
    { "bellHz2",       false },
    { "level",         false },
    { "lowAttackMs",   false },
    { "tailDampFloor", false },
    { "tailDampDepth", false },
    { "tuneFilterTrack", false },
};

inline constexpr EngineFieldSpec kConga808Fields[] {
    { "baseFreqHz",      false },
    { "decayMs",         true },
    { "regDecayTighten", false },
    { "pitchDecayMs",    true },
    { "bendDepth",       true },
    { "skinRatio",       false },
    { "toneSmoothMs",    false },
    { "bodyLpHz",        true },
    { "clickAmt",        true },
    { "level",           false },
    { "satWarmth",       false },
    { "holdMs",          false },
    { "h3Amt",           false },
    { "harm2Scale",      false },
};

inline constexpr EngineFieldSpec kShaker808Fields[] {
    { "baseFreqHz",   false },
    { "riseMs",       true },
    { "holdMs",       false },
    { "cutMs",        true },
    { "toneSmoothMs", false },
    { "hpHz",         true },
    { "hpQ",          false },
    { "lpHz",         true },
    { "lpQ",          false },
    { "shapeDrive",   false },
    { "level",        false },
};

inline constexpr EngineSectionSpec kEngine808Sections[] {
    { "KICK", "Kick808Data", "kDefaultKick808Data", kKick808Fields, std::size (kKick808Fields) },
    { "SNARE", "Snare808Data", "kDefaultSnare808Data", kSnare808Fields, std::size (kSnare808Fields) },
    { "CLAP", "Clap808Data", "kDefaultClap808Data", kClap808Fields, std::size (kClap808Fields) },
    { "HAT", "Hat808Data", "kDefaultHat808Data", kHat808Fields, std::size (kHat808Fields) },
    { "TOM", "Tom808Data", "kDefaultTom808Data", kTom808Fields, std::size (kTom808Fields) },
    { "RIM", "Rim808Data", "kDefaultRim808Data", kRim808Fields, std::size (kRim808Fields) },
    { "COWBELL", "Cowbell808Data", "kDefaultCowbell808Data", kCowbell808Fields, std::size (kCowbell808Fields) },
    { "CRASH", "Cymbal808Data", "kDefaultCrash808Data", kCymbal808Fields, std::size (kCymbal808Fields) },
    { "RIDE", "Cymbal808Data", "kDefaultRide808Data", kCymbal808Fields, std::size (kCymbal808Fields) },
    { "CONGA", "Conga808Data", "kDefaultConga808Data", kConga808Fields, std::size (kConga808Fields) },
    { "SHAKER", "Shaker808Data", "kDefaultShaker808Data", kShaker808Fields, std::size (kShaker808Fields) }
};

// The 606 plays the 808 circuits: same tags, fields and structs, its own instances.
inline constexpr EngineSectionSpec kEngine606Sections[] {
    { "KICK", "Kick808Data", "kDefaultKick606Data", kKick808Fields, std::size (kKick808Fields) },
    { "SNARE", "Snare808Data", "kDefaultSnare606Data", kSnare808Fields, std::size (kSnare808Fields) },
    { "CLAP", "Clap808Data", "kDefaultClap606Data", kClap808Fields, std::size (kClap808Fields) },
    { "HAT", "Hat808Data", "kDefaultHat606Data", kHat808Fields, std::size (kHat808Fields) },
    { "TOM", "Tom808Data", "kDefaultTom606Data", kTom808Fields, std::size (kTom808Fields) },
    { "RIM", "Rim808Data", "kDefaultRim606Data", kRim808Fields, std::size (kRim808Fields) },
    { "COWBELL", "Cowbell808Data", "kDefaultCowbell606Data", kCowbell808Fields, std::size (kCowbell808Fields) },
    { "CRASH", "Cymbal808Data", "kDefaultCrash606Data", kCymbal808Fields, std::size (kCymbal808Fields) },
    { "RIDE", "Cymbal808Data", "kDefaultRide606Data", kCymbal808Fields, std::size (kCymbal808Fields) },
    { "CONGA", "Conga808Data", "kDefaultConga606Data", kConga808Fields, std::size (kConga808Fields) },
    { "SHAKER", "Shaker808Data", "kDefaultShaker606Data", kShaker808Fields, std::size (kShaker808Fields) }
};


// PCM: one ROM per voice played by RomPlayer. The playback fields are shared by every
// section; the ROM sections add the DSP recipe of their table for REZA_ROMS_DIR=OFF (tools/audit/RomGen.h).
#define REZA_ROM707_PLAYBACK_FIELDS \
    { "baseFreqHz",   false }, \
    { "pitchRatio",   false }, \
    { "holdMs",       false }, \
    { "decayMs",      true }, \
    { "toneLpHz",     true }, \
    { "toneTilt",     true }, \
    { "hpHz",         false }, \
    { "punchDepth",   false }, \
    { "punchMs",      false }, \
    { "snappyHz",     false }, \
    { "snappyCutDb",  false }, \
    { "snappyBoostDb", false }, \
    { "toneSmoothMs", false }, \
    { "satWarmth",    false }, \
    { "level",        false }

inline constexpr EngineFieldSpec kRom707Fields[] {
    REZA_ROM707_PLAYBACK_FIELDS,
    { "synthLengthMs",   false },
    { "synthToneHz",     false },
    { "synthToneEndHz",  false },
    { "synthPitchMs",    false },
    { "synthToneMs",     false },
    { "synthToneShape",  false },
    { "synthTone2Ratio", false },
    { "synthNoiseMix",   false },
    { "synthNoiseMs",    false },
    { "synthNoiseBpHz",  false },
    { "synthNoiseBursts", false },
    { "synthMetalMix",   false },
    { "synthSeed",       false },
};

// The Conga has no PCM ROM of its own: it plays the High Tom ROM at its own clock, so it has no table recipe.
inline constexpr EngineFieldSpec kConga707Fields[] {
    REZA_ROM707_PLAYBACK_FIELDS
};

#undef REZA_ROM707_PLAYBACK_FIELDS

/** The 15 ROM sections, in the order of the tables in RezaEngineRoms.h (kRom707<Name>). */
inline constexpr EngineSectionSpec kEngine707Sections[] {
    { "KICKA",   "Rom707Data", "kDefault707KickAData",   kRom707Fields, std::size (kRom707Fields) },
    { "KICKB",   "Rom707Data", "kDefault707KickBData",   kRom707Fields, std::size (kRom707Fields) },
    { "SNAREA",  "Rom707Data", "kDefault707SnareAData",  kRom707Fields, std::size (kRom707Fields) },
    { "SNAREB",  "Rom707Data", "kDefault707SnareBData",  kRom707Fields, std::size (kRom707Fields) },
    { "CLAP",    "Rom707Data", "kDefault707ClapData",    kRom707Fields, std::size (kRom707Fields) },
    { "RIM",     "Rom707Data", "kDefault707RimData",     kRom707Fields, std::size (kRom707Fields) },
    { "LOWTOM",  "Rom707Data", "kDefault707LowTomData",  kRom707Fields, std::size (kRom707Fields) },
    { "MIDTOM",  "Rom707Data", "kDefault707MidTomData",  kRom707Fields, std::size (kRom707Fields) },
    { "HIGHTOM", "Rom707Data", "kDefault707HighTomData", kRom707Fields, std::size (kRom707Fields) },
    { "CH",      "Rom707Data", "kDefault707ChData",      kRom707Fields, std::size (kRom707Fields) },
    { "OH",      "Rom707Data", "kDefault707OhData",      kRom707Fields, std::size (kRom707Fields) },
    { "CRASH",   "Rom707Data", "kDefault707CrashData",   kRom707Fields, std::size (kRom707Fields) },
    { "RIDE",    "Rom707Data", "kDefault707RideData",    kRom707Fields, std::size (kRom707Fields) },
    { "COWBELL", "Rom707Data", "kDefault707CowbellData", kRom707Fields, std::size (kRom707Fields) },
    { "SHAKER",  "Rom707Data", "kDefault707ShakerData",  kRom707Fields, std::size (kRom707Fields) },
    { "CONGA",   "Conga707Data", "kDefault707CongaData", kConga707Fields, std::size (kConga707Fields) }
};

/** Number of 707 ROM tables: every section but the Conga. */
inline constexpr std::size_t kNumRomTables707 = std::size (kEngine707Sections) - 1;

// SYN: one circuit for the 16 slots, one profile per family. The profiles share every field; only the
// number of base frequencies changes (Kick and Snare: A;B, Tom: Low/Mid/High, the rest: one).
#define REZA_SYN_PROFILE_FIELDS(baseLen) \
    { "baseHz",          false, true, baseLen }, \
    { "depthOct",        false }, \
    { "pmIndex",         false }, \
    { "tauMs",           false }, \
    { "rateMinHz",       false }, \
    { "rateMaxHz",       false }, \
    { "bodyT60Ms",       false, true, 3 }, \
    { "noiseDecayRatio", false }, \
    { "noiseCutHz",      true }, \
    { "noiseQ",          false }, \
    { "noiseMix",        false }, \
    { "noiseClap",       false }, \
    { "noiseAttackMs",   false }, \
    { "level",           false }, \
    { "diceTuneSt",      false }, \
    { "diceModeWeights", false, true, 4 }

inline constexpr EngineFieldSpec kSynProfile1Fields[] { REZA_SYN_PROFILE_FIELDS (1) };
inline constexpr EngineFieldSpec kSynProfile2Fields[] { REZA_SYN_PROFILE_FIELDS (2) };
inline constexpr EngineFieldSpec kSynProfile3Fields[] { REZA_SYN_PROFILE_FIELDS (3) };

#undef REZA_SYN_PROFILE_FIELDS

/** The 12 SYN profiles. Kick B and Snare B take the second base of their row. */
inline constexpr EngineSectionSpec kEngineSynSections[] {
    { "KICK",    "SynProfileData", "kDefaultSynKickData",    kSynProfile2Fields, std::size (kSynProfile2Fields) },
    { "SNARE",   "SynProfileData", "kDefaultSynSnareData",   kSynProfile2Fields, std::size (kSynProfile2Fields) },
    { "CLAP",    "SynProfileData", "kDefaultSynClapData",    kSynProfile1Fields, std::size (kSynProfile1Fields) },
    { "TOM",     "SynProfileData", "kDefaultSynTomData",     kSynProfile3Fields, std::size (kSynProfile3Fields) },
    { "RIM",     "SynProfileData", "kDefaultSynRimData",     kSynProfile1Fields, std::size (kSynProfile1Fields) },
    { "CH",      "SynProfileData", "kDefaultSynChData",      kSynProfile1Fields, std::size (kSynProfile1Fields) },
    { "OH",      "SynProfileData", "kDefaultSynOhData",      kSynProfile1Fields, std::size (kSynProfile1Fields) },
    { "CRASH",   "SynProfileData", "kDefaultSynCrashData",   kSynProfile1Fields, std::size (kSynProfile1Fields) },
    { "RIDE",    "SynProfileData", "kDefaultSynRideData",    kSynProfile1Fields, std::size (kSynProfile1Fields) },
    { "COWBELL", "SynProfileData", "kDefaultSynCowbellData", kSynProfile1Fields, std::size (kSynProfile1Fields) },
    { "CONGA",   "SynProfileData", "kDefaultSynCongaData",   kSynProfile1Fields, std::size (kSynProfile1Fields) },
    { "SHAKER",  "SynProfileData", "kDefaultSynShakerData",  kSynProfile1Fields, std::size (kSynProfile1Fields) }
};

/** One engine data file: its id (`<ENGINE id>`), its sections and the header the generator writes. */
struct EngineSpec
{
    const char* id;
    const EngineSectionSpec* sections;
    std::size_t sectionCount;
    /** Non-null when the engine plays another engine's circuits: its header includes this one and reuses its
     *  structs instead of declaring them. */
    const char* structHeader = nullptr;
};

inline constexpr EngineSpec kEngine909Spec { "club", kEngine909Sections, std::size (kEngine909Sections) };
inline constexpr EngineSpec kEngine808Spec { "warm", kEngine808Sections, std::size (kEngine808Sections) };
inline constexpr EngineSpec kEngine606Spec { "snap", kEngine606Sections, std::size (kEngine606Sections), "RezaEngine808Data.h" };
inline constexpr EngineSpec kEngine707Spec { "pcm", kEngine707Sections, std::size (kEngine707Sections) };
inline constexpr EngineSpec kEngineSynSpec { "reza", kEngineSynSections, std::size (kEngineSynSections) };

struct ParsedEngineSection
{
    std::map<std::string, float> params;
    std::map<std::string, dsp::EngineCurve> curves;
    std::map<std::string, std::array<float, 8>> arrays;
    std::map<std::string, std::size_t> arrayLengths;
};

struct ParsedEngine
{
    std::map<std::string, ParsedEngineSection> sections;
};

using ParsedEngine909 = ParsedEngine;

namespace engine_xml_detail
{

inline bool requireAttrFloat (const xml::XmlTag& tag, const char* key, float& outVal, std::string& error)
{
    const auto it = tag.attrs.find (key);
    if (it == tag.attrs.end())
    {
        error = "missing attribute '" + std::string (key) + "' on <" + tag.name + ">";
        return false;
    }
    if (! xml::parseStrictFloat (it->second, outVal))
    {
        error = "invalid float attribute '" + std::string (key) + "'='" + it->second + "' on <" + tag.name + ">";
        return false;
    }
    return true;
}

inline bool checkOnlyAttrs (const xml::XmlTag& tag, std::initializer_list<const char*> allowed, std::string& error)
{
    for (const auto& kv : tag.attrs)
    {
        bool ok = false;
        for (const char* a : allowed)
        {
            if (kv.first == a)
            {
                ok = true;
                break;
            }
        }
        if (! ok)
        {
            error = "unexpected attribute '" + kv.first + "' on <" + tag.name + ">";
            return false;
        }
    }
    return true;
}

inline const EngineSectionSpec* findSectionSpec (const EngineSpec& spec, const std::string& xmlTag)
{
    for (std::size_t i = 0; i < spec.sectionCount; ++i)
        if (xmlTag == spec.sections[i].xmlTag)
            return &spec.sections[i];
    return nullptr;
}

inline const EngineFieldSpec* findFieldSpec (const EngineSectionSpec& sec, const std::string& name)
{
    for (std::size_t i = 0; i < sec.fieldCount; ++i)
        if (name == sec.fields[i].name)
            return &sec.fields[i];
    return nullptr;
}

inline bool parseCurveTag (const xml::XmlTag& tag, dsp::EngineCurve& out, std::string& error)
{
    const auto typeIt = tag.attrs.find ("type");
    if (typeIt == tag.attrs.end())
    {
        error = "missing 'type' attribute on <CURVE>";
        return false;
    }
    const std::string& type = typeIt->second;
    if (type == "lin")
    {
        if (! checkOnlyAttrs (tag, { "name", "type", "a", "b" }, error))
            return false;
        float a = 0.0f, b = 0.0f;
        if (! requireAttrFloat (tag, "a", a, error) || ! requireAttrFloat (tag, "b", b, error))
            return false;
        out = dsp::EngineCurve::lin (a, b);
        return true;
    }
    if (type == "exp")
    {
        if (! checkOnlyAttrs (tag, { "name", "type", "lo", "hi" }, error))
            return false;
        float lo = 0.0f, hi = 0.0f;
        if (! requireAttrFloat (tag, "lo", lo, error) || ! requireAttrFloat (tag, "hi", hi, error))
            return false;
        if (lo <= 0.0f || hi <= 0.0f)
        {
            error = "<CURVE type=\"exp\"> requires lo > 0 and hi > 0";
            return false;
        }
        out = dsp::EngineCurve::exp (lo, hi);
        return true;
    }
    if (type == "knots5")
    {
        if (! checkOnlyAttrs (tag, { "name", "type", "k0", "k1", "k2", "k3", "k4" }, error))
            return false;
        float k0 = 0.0f, k1 = 0.0f, k2 = 0.0f, k3 = 0.0f, k4 = 0.0f;
        if (! requireAttrFloat (tag, "k0", k0, error)
            || ! requireAttrFloat (tag, "k1", k1, error)
            || ! requireAttrFloat (tag, "k2", k2, error)
            || ! requireAttrFloat (tag, "k3", k3, error)
            || ! requireAttrFloat (tag, "k4", k4, error))
            return false;
        out = dsp::EngineCurve::knots5 (k0, k1, k2, k3, k4);
        return true;
    }

    error = "unknown curve type '" + type + "' (expected lin, exp or knots5)";
    return false;
}

inline bool parseArray8Tag (const xml::XmlTag& tag, std::array<float, 8>& out, std::size_t& outLen, std::string& error)
{
    out.fill (0.0f);
    outLen = 0;
    if (! checkOnlyAttrs (tag, { "name", "values" }, error))
        return false;
    const auto it = tag.attrs.find ("values");
    if (it == tag.attrs.end() || it->second.empty())
    {
        error = "missing or empty 'values' attribute on <ARRAY>";
        return false;
    }

    const std::string& s = it->second;
    std::size_t pos = 0;
    while (pos <= s.size())
    {
        const std::size_t comma = s.find (',', pos);
        const std::size_t end = (comma == std::string::npos) ? s.size() : comma;
        std::size_t a = pos;
        std::size_t b = end;
        while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
        while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;

        if (a == b)
        {
            error = "empty element in 'values' on <ARRAY>";
            return false;
        }
        if (outLen >= out.size())
        {
            error = "<ARRAY> exceeds maximum length of 8";
            return false;
        }
        float v = 0.0f;
        if (! xml::parseStrictFloat (s.substr (a, b - a), v))
        {
            error = "invalid float '" + s.substr (a, b - a) + "' in <ARRAY>";
            return false;
        }
        out[outLen++] = v;

        if (comma == std::string::npos)
            break;
        pos = comma + 1;
    }

    if (outLen == 0)
    {
        error = "<ARRAY> must contain at least one value";
        return false;
    }
    return true;
}

} // namespace engine_xml_detail

/** Parses and validates library/engines/<spec.id>.xml strictly against the sections of `spec`. */
inline bool parseEngineXml (const std::string& xmlText, const EngineSpec& spec, ParsedEngine& out, std::string& error)
{
    using namespace engine_xml_detail;
    out = {};
    error.clear();

    xml::MiniXmlParser parser (xmlText);
    xml::XmlTag root;
    if (! parser.parseNextTag (root) || root.isClosing || root.isSelfClosing || root.name != "ENGINE")
    {
        error = "expected opening <ENGINE> root element";
        return false;
    }
    if (! checkOnlyAttrs (root, { "id", "version" }, error))
        return false;

    const auto idIt = root.attrs.find ("id");
    if (idIt == root.attrs.end() || idIt->second != spec.id)
    {
        error = std::string ("expected <ENGINE id=\"") + spec.id + "\">";
        return false;
    }
    const bool is909 = std::string (spec.id) == "club";
    int version = 0;
    if (! xml::requireIntAttr (root, "version", 1, 1, version))
    {
        error = "expected <ENGINE version=\"1\">";
        return false;
    }

    bool sawClose = false;
    xml::XmlTag tag;
    while (parser.parseNextTag (tag))
    {
        if (tag.isClosing && tag.name == "ENGINE")
        {
            sawClose = true;
            break;
        }
        if (tag.isClosing || tag.isSelfClosing)
        {
            error = "unexpected tag </" + tag.name + "> inside <ENGINE>";
            return false;
        }
        const auto* secSpec = findSectionSpec (spec, tag.name);
        if (secSpec == nullptr)
        {
            error = "unknown engine section <" + tag.name + ">";
            return false;
        }
        if (! tag.attrs.empty())
        {
            error = "section <" + tag.name + "> must not have attributes";
            return false;
        }
        if (out.sections.count (tag.name) != 0)
        {
            error = "duplicate engine section <" + tag.name + ">";
            return false;
        }

        ParsedEngineSection parsedSec;
        bool sawSecClose = false;
        xml::XmlTag child;
        while (parser.parseNextTag (child))
        {
            if (child.isClosing && child.name == tag.name)
            {
                sawSecClose = true;
                break;
            }
            if (child.isClosing || ! child.isSelfClosing)
            {
                error = "expected self-closing <PARAM> or <CURVE> inside <" + tag.name + ">";
                return false;
            }
            const auto nameIt = child.attrs.find ("name");
            if (nameIt == child.attrs.end() || nameIt->second.empty())
            {
                error = "missing 'name' attribute on <" + child.name + "> in <" + tag.name + ">";
                return false;
            }
            const std::string& fieldName = nameIt->second;
            const auto* fieldSpec = findFieldSpec (*secSpec, fieldName);
            if (fieldSpec == nullptr)
            {
                error = "unknown field '" + fieldName + "' in <" + tag.name + ">";
                return false;
            }

            if (child.name == "PARAM")
            {
                if (fieldSpec->isCurve || fieldSpec->isArray)
                {
                    error = "field '" + fieldName + "' in <" + tag.name + "> must be "
                          + (fieldSpec->isCurve ? "<CURVE>" : "<ARRAY>") + ", not <PARAM>";
                    return false;
                }
                if (! checkOnlyAttrs (child, { "name", "value" }, error))
                    return false;
                float val = 0.0f;
                if (! requireAttrFloat (child, "value", val, error))
                    return false;
                if (! parsedSec.params.emplace (fieldName, val).second)
                {
                    error = "duplicate parameter '" + fieldName + "' in <" + tag.name + ">";
                    return false;
                }
            }
            else if (child.name == "CURVE")
            {
                if (! fieldSpec->isCurve)
                {
                    error = "field '" + fieldName + "' in <" + tag.name + "> must not be <CURVE>";
                    return false;
                }
                dsp::EngineCurve curve {};
                if (! parseCurveTag (child, curve, error))
                {
                    error = fieldName + ": " + error;
                    return false;
                }
                if (! parsedSec.curves.emplace (fieldName, curve).second)
                {
                    error = "duplicate curve '" + fieldName + "' in <" + tag.name + ">";
                    return false;
                }
            }
            else if (child.name == "ARRAY")
            {
                if (! fieldSpec->isArray)
                {
                    error = "field '" + fieldName + "' in <" + tag.name + "> must not be <ARRAY>";
                    return false;
                }
                std::array<float, 8> arr {};
                std::size_t arrLen = 0;
                if (! parseArray8Tag (child, arr, arrLen, error))
                {
                    error = fieldName + ": " + error;
                    return false;
                }
                if (! parsedSec.arrays.emplace (fieldName, arr).second)
                {
                    error = "duplicate array '" + fieldName + "' in <" + tag.name + ">";
                    return false;
                }
                if (fieldSpec->exactLen != 0 && arrLen != fieldSpec->exactLen)
                {
                    error = "<" + tag.name + "> " + fieldName + " must have exactly " + std::to_string (fieldSpec->exactLen) + " entries";
                    return false;
                }
                parsedSec.arrayLengths.emplace (fieldName, arrLen);
            }
            else
            {
                error = "unexpected element <" + child.name + "> inside <" + tag.name + ">";
                return false;
            }
        }

        if (! sawSecClose)
        {
            error = "unclosed <" + tag.name + ">";
            return false;
        }

        for (std::size_t i = 0; i < secSpec->fieldCount; ++i)
        {
            const auto& f = secSpec->fields[i];
            const bool present = f.isCurve
                ? (parsedSec.curves.count (f.name) != 0)
                : (f.isArray ? (parsedSec.arrays.count (f.name) != 0)
                             : (parsedSec.params.count (f.name) != 0));
            if (! present)
            {
                error = std::string ("missing required ")
                      + (f.isCurve ? "<CURVE>" : (f.isArray ? "<ARRAY>" : "<PARAM>"))
                      + " '" + f.name + "' in <" + tag.name + ">";
                return false;
            }
        }

        if (is909 && (tag.name == "CLAP"))
        {
            const float n = parsedSec.params.at ("numBursts");
            if (n < 1.0f || n > 8.0f || std::floor (n) != n)
            {
                error = "<CLAP> numBursts must be an integer in [1, 8]";
                return false;
            }
            const auto count = static_cast<std::size_t> (n);
            if (parsedSec.arrayLengths.at ("burstTimesMs") < count
                || parsedSec.arrayLengths.at ("burstWeights") < count)
            {
                error = "<CLAP> burstTimesMs and burstWeights must have at least numBursts entries";
                return false;
            }
        }
        if (is909 && (tag.name == "RIM"))
        {
            if (parsedSec.arrayLengths.at ("modeHz") != 3
                || parsedSec.arrayLengths.at ("modeDecayScale") != 3)
            {
                error = "<RIM> modeHz and modeDecayScale must have exactly 3 entries";
                return false;
            }
        }
        if (is909 && (tag.name == "TOM"))
        {
            for (const char* arrName : { "baseFreqHz", "decayScale", "lowRatio", "highRatio", "lowAmp", "highAmp", "oscAsym", "regGain" })
            {
                if (parsedSec.arrayLengths.at (arrName) != 3)
                {
                    error = std::string ("<TOM> ") + arrName + " must have exactly 3 entries (Low, Mid, High)";
                    return false;
                }
            }
        }
        if (is909 && (tag.name == "HAT" || tag.name == "CRASH" || tag.name == "RIDE"))
        {
            if (parsedSec.arrayLengths.at ("romMetalFreqs") != 6)
            {
                error = "<" + tag.name + "> romMetalFreqs must have exactly 6 entries";
                return false;
            }
        }

        out.sections.emplace (tag.name, std::move (parsedSec));
    }

    if (! sawClose)
    {
        error = "unclosed <ENGINE>";
        return false;
    }
    xml::XmlTag trailing;
    if (parser.parseNextTag (trailing))
    {
        error = "unexpected trailing tag <" + trailing.name + "> after </ENGINE>";
        return false;
    }

    for (std::size_t i = 0; i < spec.sectionCount; ++i)
    {
        const auto& secSpec = spec.sections[i];
        if (out.sections.count (secSpec.xmlTag) == 0)
        {
            error = std::string ("missing required section <") + secSpec.xmlTag + ">";
            return false;
        }
    }

    return true;
}

/** library/engines/909.xml (kept for the 909 ROM generator and its tests). */
inline bool parseEngine909Xml (const std::string& xmlText, ParsedEngine909& out, std::string& error)
{
    return parseEngineXml (xmlText, kEngine909Spec, out, error);
}

} // namespace reza::audit
