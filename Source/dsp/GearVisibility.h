#pragma once

// Which Gear knobs act on each engine x voice. The drawer shows only these.
// The values are what slow_gear_visibility_matches_the_render measures: never edit them by reading the DSP.
// Pure C++17 header-only: zero JUCE dependencies.

#include "../RezaParams.h"

#include <array>
#include <cstddef>

namespace reza::dsp
{

/** The trimpots of the voice editor (VoiceTrimpotsPanel), in panel order. */
inline constexpr std::array<VoiceParam, 5> kGearKnobs {{
    VoiceParam::Humanize, VoiceParam::GearVelCurve, VoiceParam::GearPitchDepth,
    VoiceParam::GearPitchTime, VoiceParam::GearBodyNoise }};

namespace detail
{

// One bit per kGearKnobs entry.
inline constexpr unsigned kGearHum = 1u, kGearVel = 2u, kGearDepth = 4u,
                          kGearTime = 8u, kGearBody = 16u;

inline constexpr unsigned kGearCommon = kGearHum | kGearVel;
inline constexpr unsigned kGearDrum   = kGearCommon | kGearDepth | kGearTime | kGearBody; // kicks, snares
inline constexpr unsigned kGearPitch  = kGearCommon | kGearDepth | kGearTime;             // toms, conga

/** Indexed by VoiceId. */
inline constexpr std::array<unsigned, kNumVoices> kGear909 {{
    kGearDrum,   kGearDrum,   kGearCommon,             kGearCommon, // Kick, Snare, Clap, Closed Hat
    kGearCommon, kGearPitch,  kGearCommon,             kGearCommon, // Open Hat, Low Tom, Rimshot, Crash
    kGearDrum,   kGearDrum,   kGearPitch,              kGearPitch,  // Kick B, Snare B, High Tom, Conga
    kGearCommon | kGearTime,  kGearCommon, kGearCommon, kGearPitch  // Cowbell, Ride, Shaker, Mid Tom
}};

/** Indexed by VoiceId. The 808 has no ROM: its hats and cymbals only take the common knobs. */
inline constexpr std::array<unsigned, kNumVoices> kGear808 {{
    kGearDrum,   kGearDrum,   kGearCommon,             kGearCommon, // Kick, Snare, Clap, Closed Hat
    kGearCommon, kGearPitch,  kGearCommon | kGearTime, kGearCommon, // Open Hat, Low Tom, Rimshot, Crash
    kGearDrum,   kGearDrum,   kGearPitch,              kGearPitch,  // Kick B, Snare B, High Tom, Conga
    kGearCommon | kGearTime,  kGearCommon, kGearCommon, kGearPitch  // Cowbell, Ride, Shaker, Mid Tom
}};

/** Indexed by VoiceId. The 606 plays the 808 circuits: measured the same as the 808. */
inline constexpr std::array<unsigned, kNumVoices> kGear606 = kGear808;

/** Indexed by VoiceId. The 707 is one ROM per voice: no pitch envelope or body/noise balance. */
inline constexpr std::array<unsigned, kNumVoices> kGear707 {{
    kGearCommon, kGearCommon, kGearCommon, kGearCommon, // Kick, Snare, Clap, Closed Hat
    kGearCommon, kGearCommon, kGearCommon, kGearCommon, // Open Hat, Low Tom, Rimshot, Crash
    kGearCommon, kGearCommon, kGearCommon, kGearCommon, // Kick B, Snare B, High Tom, Conga
    kGearCommon, kGearCommon, kGearCommon, kGearCommon  // Cowbell, Ride, Shaker, Mid Tom
}};

/** Indexed by VoiceId. SYN: Humanize, Vel Curve, Pitch Depth, Pitch Time and Body/Noise act on all 16 slots. */
inline constexpr std::array<unsigned, kNumVoices> kGearSyn {{
    kGearDrum, kGearDrum, kGearDrum, kGearDrum, // Kick, Snare, Clap, Closed Hat
    kGearDrum, kGearDrum, kGearDrum, kGearDrum, // Open Hat, Low Tom, Rimshot, Crash
    kGearDrum, kGearDrum, kGearDrum, kGearDrum, // Kick B, Snare B, High Tom, Conga
    kGearDrum, kGearDrum, kGearDrum, kGearDrum  // Cowbell, Ride, Shaker, Mid Tom
}};

} // namespace detail

/** True when moving `knob` changes the sound of `voice` on `model`. False for non-Gear parameters. */
inline constexpr bool gearKnobActs (Model model, int voice, VoiceParam knob) noexcept
{
    if (voice < 0 || voice >= kNumVoices)
        return false;

    unsigned mask = 0u;
    // No `default`: -Wswitch flags a new engine that lacks its row.
    switch (model)
    {
        case Model::MClub:  mask = detail::kGear909[static_cast<std::size_t> (voice)]; break;
        case Model::MWarm:  mask = detail::kGear808[static_cast<std::size_t> (voice)]; break;
        case Model::MSnap:  mask = detail::kGear606[static_cast<std::size_t> (voice)]; break;
        case Model::MPcm:  mask = detail::kGear707[static_cast<std::size_t> (voice)]; break;
        case Model::MReza:  mask = detail::kGearSyn[static_cast<std::size_t> (voice)]; break;
        case Model::Count: break;
    }

    for (std::size_t i = 0; i < kGearKnobs.size(); ++i)
        if (kGearKnobs[i] == knob)
            return (mask & (1u << i)) != 0u;
    return false;
}

} // namespace reza::dsp
