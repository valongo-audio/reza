#pragma once

// Shared per-voice DSP parameter snapshot and helper curves.

#include "../RezaParams.h"
#include "DspPrimitives.h"

#include <cstdint>

namespace reza::dsp
{

/** Per-voice control snapshot passed to each voice generator (normalized ranges). */
struct VoiceControl
{
    Model model = Model::MClub;
    float tuneSt  = 0.0f;  // -24 .. +24 semitones (knob + macro + chromaticSt)
    float chromaticSt = 0.0f; // Part of tuneSt that is note offset + pitch bend (VoicePool); 0 = knob only
    float decay01 = 0.5f;  // 0 .. 1
    float tone01  = 0.5f;  // 0 .. 1
    float punch01 = 0.5f;  // 0 .. 1
    float drive01 = 0.0f;  // 0 .. 1

    // Analog Life (Humanize) & deep "Gear" circuit controls
    float humanize01      = 0.25f;   // 0 .. 1 combined effective humanize (0.25 = default anti-machine-gun subtlety)
    float humanizeHand    = 0.0f;    // 0 = auto alternating parity, +1 = dominant (R) hand, -1 = off (L) hand
    float gearPitchDepth  = 1.0f;    // 0.0 .. 2.0 multiplier on pitch envelope depth
    float gearPitchTime   = 1.0f;    // 0.25 .. 2.5 multiplier on pitch envelope decay time
    float gearBodyNoise   = 0.0f;    // -1.0 (more body) .. +1.0 (more noise/transient)
    float gearVelCurve    = 0.0f;    // -1.0 (soft/compressed) .. +1.0 (steep/dynamic)

    // SYN engine; ignored by the other engines. Wave, mod, filter and gate are latched at the hit.
    std::uint8_t synWave   = 0;      // SynWave: Sine, Tri, Saw
    std::uint8_t synMod    = 0;      // SynMod: Drop, Rise, Sine, Random
    std::uint8_t synFilter = 1;      // SynNoiseFilter: LP, BP, HP
    bool synGate           = false;
    float synReso01        = 0.0f;   // 0 .. 1 noise filter resonance (read live)
};

/** Musical velocity mapping with configurable Gear velocity curve (-1..+1). */
inline float velocityGain (float vel01, float velCurveNeg1To1 = 0.0f) noexcept
{
    const float v = clampf (vel01, 0.01f, 1.0f);
    const float c = clampf (velCurveNeg1To1, -1.0f, 1.0f);
    // Low floor (~0.014) and tuned exponent (~1.66) yield ~20-24 dB real snare contrast
    // between ghost notes (vel 15-30) and accents (vel 127) through Drum Buss.
    // c = -1 -> exp 0.78 (compressed/loud ghosts); c = 0 -> exp 1.66; c = +1 -> exp 2.54 (wide dynamic range)
    const float exponent  = 1.66f + c * 0.88f;
    const float floorGain = clampf (0.014f - c * 0.025f, 0.005f, 0.06f);
    return floorGain + (1.0f - floorGain) * std::pow (v, exponent);
}

/** Musical velocity-to-brightness/punch helper (0..1) scaled by Gear velocity curve. */
inline float velocityBright (float vel01, float velCurveNeg1To1 = 0.0f) noexcept
{
    const float v = clampf (vel01, 0.01f, 1.0f);
    const float c = clampf (velCurveNeg1To1, -1.0f, 1.0f);
    return std::pow (v, clampf (1.15f + c * 0.45f, 0.50f, 1.80f));
}

/** Velocity-to-decay scaling: ghost notes stay noticeably drier (~0.49-0.56x at vel 15-30) while accents bloom. */
inline float velocityDecayScale (float vel01) noexcept
{
    const float v = clampf (vel01, 0.01f, 1.0f);
    return 0.40f + 0.60f * std::pow (v, 0.90f);
}

/**
 * Velocity-to-attack softening:
 * Fast incisive attack (~0.25 ms) on accents, softly rounded attack (~1.0-1.8 ms) on ghost notes.
 */
inline float velocityAttackMs (float velBright01, float accentMs = 0.25f, float ghostMs = 1.50f) noexcept
{
    const float vb = clampf (velBright01, 0.0f, 1.0f);
    return accentMs + (ghostMs - accentMs) * std::pow (1.0f - vb, 1.35f);
}

/** Analog continuous-retrigger engines use free-running oscillators & envelope re-charge. */
inline constexpr bool isAnalogRetriggerModel (Model m) noexcept
{
    // No `default`: -Wswitch flags a new engine that has not decided its retrigger policy.
    switch (m)
    {
        case Model::MClub:
        case Model::MWarm:
        case Model::MSnap:
        case Model::MReza: // continuous recharge of the SynEnv envelopes
            return true;
        case Model::MPcm: // PCM: a new hit restarts the ROM on a fresh pool slot
            return false;
        case Model::Count:
            break;
    }
    return false;
}

/** Deterministic per-hit micro-variation sequence scaled by Humanize amount (including the L/R Hand Groove and the ACO Hit Pos). */
struct MicroVariation
{
    float pitchRatio  = 1.0f;  // subtle +/- cents
    float filterScale = 1.0f;  // subtle +/- filter/noise color tilt
    float decayScale  = 1.0f;  // subtle +/- envelope breathing
    float phaseOffset = 0.0f;  // subtle phase jitter for secondary/noise oscillators
    float gainScale   = 1.0f;  // subtle +/- per-hit dynamic accent breathing
    float attackScale = 1.0f;  // Subtle L/R hand attack feel (<1 crisper dominant hand, >1 softer off hand)
    float hitPosDelta = 0.0f;  // Subtle radial strike position shift (center <-> edge) per L/R hand
};

inline MicroVariation nextMicroVariation (std::uint32_t& state,
                                          float humanize01 = 0.25f,
                                          float handOverride = 0.0f) noexcept
{
    // SplitMix32-style deterministic step: completely reproducible after reset(), zero global state.
    // Increment 0x9e3779b9u is odd, so (state & 1u) strictly alternates even/odd on every call (L/R Hand Groove).
    state += 0x9e3779b9u;
    std::uint32_t z = state;
    z = (z ^ (z >> 16)) * 0x85ebca6bu;
    z = (z ^ (z >> 13)) * 0xc2b2ae35u;
    z = z ^ (z >> 16);

    const float h = clampf (humanize01, 0.0f, 1.0f);
    if (h <= 1.0e-5f)
        return {};

    // Tuned so default (~0.18-0.25) gives subtle anti-machine-gun movement + organic L/R hand alternation
    // for 16th-note hats, snare rolls, and Note Repeat, while 100% opens up expressive analog drift
    // without ever destabilizing groove pocket or tuning.
    const float scale = h * 4.4f;
    const float hand  = (std::fabs (handOverride) > 0.5f)
        ? (handOverride > 0.0f ? 1.0f : -1.0f)
        : (((state & 1u) == 0u) ? 1.0f : -1.0f);
    const float b0 = (static_cast<float> (z & 0x3FFu) / 511.5f) - 1.0f;         // [-1, 1]
    const float b1 = (static_cast<float> ((z >> 10) & 0x3FFu) / 511.5f) - 1.0f; // [-1, 1]
    const float b2 = (static_cast<float> ((z >> 20) & 0x3FFu) / 511.5f) - 1.0f; // [-1, 1]
    const float b3 = ((static_cast<float> ((z >> 28) & 0xFu) / 7.5f) - 1.0f);   // [-1, 1]

    MicroVariation mv;
    mv.pitchRatio  = semitonesToRatio ((b0 * 0.082f + hand * 0.026f) * scale);
    mv.filterScale = clampf (1.0f + (b1 * 0.052f + hand * 0.036f) * scale, 0.72f, 1.32f);
    mv.decayScale  = clampf (1.0f + (b2 * 0.044f + hand * 0.022f) * scale, 0.78f, 1.26f);
    mv.phaseOffset = (b0 + 1.0f) * 0.075f * std::min (2.2f, scale);
    // Dominant hand hits near nominal level (preserving headroom); off-hand sits subtly softer for organic groove.
    const float offHandDip = (hand < 0.0f) ? (0.044f * std::min (2.2f, scale)) : 0.0f;
    mv.gainScale   = clampf (1.0f + b3 * 0.018f * scale - offHandDip, 0.86f, 1.06f);
    mv.attackScale = clampf (1.0f + (b1 * 0.025f - hand * 0.065f) * std::min (2.4f, scale), 0.76f, 1.30f);
    mv.hitPosDelta = clampf ((b2 * 0.032f - hand * 0.042f) * std::min (2.4f, scale), -0.22f, 0.22f);
    return mv;
}

} // namespace reza::dsp
