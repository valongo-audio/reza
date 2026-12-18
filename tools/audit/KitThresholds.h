#pragma once

// Per-family audit thresholds.

#include "RezaParams.h"

#include <array>

namespace reza::audit
{

struct FamilyThresholds
{
    const char* family;
    double targetVsKickDb; // expected r50 relative to Kick A
    double relTolDb;       // WARN when |rel| exceeds this
    double crestMin, crestMax;
    double subMin, subMax;
    double midMin, midMax;
    double hiMin, hiMax;
};

/** One row per voice slot (0..15). */
inline constexpr std::array<FamilyThresholds, kNumVoices> kVoiceThresholds {{
    { "Kick",       0.0,  4.0,  2.5, 11.0,  60, 100,   0,  40,   0,   5 },
    { "Snare",     -8.1,  5.0, 10.5, 17.0,   0,   6,  55,  97,   3,  45 },
    { "Clap",     -13.7,  4.0, 11.0, 19.0,   0,   2,  55,  95,   5,  45 },
    { "ClosedHat",-21.1,  6.0, 15.0, 24.0,   0,   1,   0,  25,  75, 100 },
    { "OpenHat",  -13.4,  6.0, 11.0, 17.0,   0,   1,   0,  35,  65, 100 },
    { "LowTom",    -3.8,  4.0,  6.5, 11.0,  20,  95,   5,  80,   0,   5 },
    { "Rimshot",  -12.7,  6.0, 12.0, 22.0,   0,   2,  85, 100,   0,  15 },
    { "Crash",    -11.0,  4.0,  9.5, 15.5,   0,   1,   0,  60,  40, 100 },
    { "Kick",      -0.8,  4.0,  2.5, 11.0,  60, 100,   0,  40,   0,   5 },
    { "Snare",     -8.6,  5.0, 10.5, 17.0,   0,   6,  55,  97,   3,  45 },
    { "HighTom",   -5.2,  4.0,  7.0, 12.0,   0,   5,  90, 100,   0,   5 },
    { "Conga",     -5.1,  4.0,  7.0, 13.0,   0,   5,  90, 100,   0,  10 },
    { "Cowbell",  -10.1,  4.0, 11.0, 18.5,   0,   2,  70, 100,   0,  30 },
    { "Ride",     -12.8,  5.5, 12.0, 17.5,   0,   1,   0,  45,  55, 100 },
    { "Shaker",   -12.4,  5.5, 12.0, 18.0,   0,   1,   0,  30,  70, 100 },
    { "MidTom",    -4.5,  4.0,  6.5, 11.5,   0,  15,  85, 100,   0,   5 },
}};

// Kit-level and hard limits.
inline constexpr double kRefKickR50Db        = -9.7;  // median Kick A r50 on Main at velocity 127
inline constexpr double kKitOffsetWarnDb     = 4.0;
inline constexpr double kMainPeakWarnDb      = -0.8;
inline constexpr double kMainPeakFailClipDb  = -0.45; // MasterBus ceiling is -0.5 dBFS
inline constexpr double kDirectPeakWarnDb    = -3.0;
inline constexpr double kDirectPeakFailDb    = 0.0;
inline constexpr double kSilentFailDb        = -40.0;
inline constexpr double kVelRangeMinDb       = 12.0;  // peak(127) - peak(40)
inline constexpr double kVelRangeMaxDb       = 25.0;
inline constexpr double kDcWarn              = 0.001;
inline constexpr double kDcFail              = 0.005;
inline constexpr double kCliffFailDb         = 40.0;

} // namespace reza::audit
