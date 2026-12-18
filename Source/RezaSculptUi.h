#pragma once

// Pure helpers behind the KIT view of Neo-Analog v2. No JUCE: unit-tested in reza_tests.
// Values come in parameter units (percent, Hz, choice index), as the ParamBank stores them.

#include "dsp/DspPrimitives.h"
#include "dsp/GearVisibility.h"
#include "dsp/VoiceChain.h"
#include "RezaSynUi.h"

#include <algorithm>
#include <cmath>

namespace reza::sculptui
{

// The same thresholds as the VoiceChain bypass (kBypassEps on 0..1 amounts), in percent.
inline constexpr float kAmountEpsPct = dsp::VoiceChain::kBypassEps * 100.0f;

inline bool colorActive (float colorAmountPct) noexcept   { return colorAmountPct > kAmountEpsPct; }
inline bool filterActive (float filterModeIndex) noexcept { return filterModeIndex >= 0.5f; }
inline bool snapActive (float snapPct) noexcept           { return snapPct > kAmountEpsPct; }
inline bool exciteActive (float excitePct) noexcept       { return excitePct > kAmountEpsPct; }

/** True when some SCULPT block changes the signal (the SC pad LED and the SCULPT tab LED). */
inline bool sculptActive (float colorAmountPct, float filterModeIndex, float snapPct, float excitePct) noexcept
{
    return colorActive (colorAmountPct) || filterActive (filterModeIndex) || snapActive (snapPct) || exciteActive (excitePct);
}

/** True when the Sample Layer plays: a sample is loaded and Mix is above 0 (the SM LED and the SAMPLE tab LED). */
inline bool sampleActive (bool hasSample, float sampleMixPct) noexcept
{
    return hasSample && sampleMixPct > 0.0f;
}

/** True when a trimpot (Gear knob, Humanize, Vel Curve) is off its default (the amber LED of the trimpots button). */
inline bool trimpotOffDefault (float value, float defaultValue) noexcept
{
    return std::fabs (value - defaultValue) > 0.005f;
}

/**
 * True when the inline micro-bar of ENGINE shows the pill of `p` for `voice` on `model`: exactly the trimpots
 * that act (dsp/GearVisibility.h); on SYN, Body/Noise and Pitch Time live in the Synth Deck header, so only
 * MOD RANGE (Pitch Depth), VEL CURVE and HUMANIZE remain.
 */
inline bool microPillShown (Model model, int voice, VoiceParam p) noexcept
{
    if (model == Model::MReza)
        return synui::microPillShown (p);
    return dsp::gearKnobActs (model, voice, p);
}

/**
 * Live mini-graph of the COLOR block, sampled at t in [0, 1] across the graph.
 *  - Sub:   gain in dB of the clean low shelf (two one-pole low-passes at 110 Hz added back in phase), with t on a
 *           log axis from 20 Hz to 2 kHz.
 *  - Fold:  static transfer curve (input -1..1 -> output) of the wavefolder at this Amount (gain match left out).
 *  - Metal: a decaying test burst through the equal-power ring blend (time axis), output -1..1.
 *  - Bits:  static transfer curve of the quantiser (12 -> 4 bits) blended like the DSP.
 * At Amount 0 every curve is the dry one (0 dB, identity, the dry burst).
 */
inline float colorCurve (dsp::SculptColorMode mode, float amountPct, float t) noexcept
{
    const float a = std::clamp (amountPct * 0.01f, 0.0f, 1.0f);
    const float tt = std::clamp (t, 0.0f, 1.0f);
    constexpr float kPi = 3.14159265358979323846f;

    switch (mode)
    {
        case dsp::SculptColorMode::Sub:
        {
            const float hz = 20.0f * std::pow (100.0f, tt);
            const float w = hz / dsp::VoiceChain::kSubHz;
            // H(jw) = 1 / (1 + jw)^2 ; |1 + g H|
            const float re1 = 1.0f - w * w, im1 = 2.0f * w;            // (1 + jw)^2
            const float den = re1 * re1 + im1 * im1;
            const float hRe = re1 / den, hIm = -im1 / den;
            const float g = dsp::VoiceChain::kSubMaxGain * a;
            const float re = 1.0f + g * hRe, im = g * hIm;
            return 10.0f * std::log10 (std::max (1.0e-9f, re * re + im * im));
        }
        case dsp::SculptColorMode::Fold:
        {
            const float x = 2.0f * tt - 1.0f;
            const float drive = 1.0f + dsp::VoiceChain::kFoldDrive * a;
            const float slope = drive * (1.0f + 2.10f * a) * (1.0f - 0.54f * a + 0.54f * 1.42f * a) / (1.0f + 0.48f * a);
            const float wet = dsp::wavefoldTek (x * drive, a) / std::sqrt (slope);
            const float m = std::min (1.0f, 2.0f * a);
            return x + m * (wet - x);
        }
        case dsp::SculptColorMode::Metal:
        {
            const float burst = std::sin (2.0f * kPi * 5.0f * tt) * std::exp (-3.2f * tt);
            const float ring = 1.41421356f * burst * std::cos (2.0f * kPi * 1.6f * tt);
            const float th = 0.5f * kPi * a;
            return std::cos (th) * burst + std::sin (th) * ring;
        }
        case dsp::SculptColorMode::Bits:
        {
            const float x = 2.0f * tt - 1.0f;
            const float bits = dsp::VoiceChain::kBitsMax - (dsp::VoiceChain::kBitsMax - dsp::VoiceChain::kBitsMin) * a;
            const float step = std::exp2 (1.0f - bits);
            const float held = step * std::round (x / step);
            const float m = std::min (1.0f, 4.0f * a);
            return x + m * (held - x);
        }
    }
    return 0.0f;
}

/** Bit depth that COLOR Bits reaches at this Amount (12 at 0 %, 4 at 100 %), for the graph caption. */
inline float colorBitsDepth (float amountPct) noexcept
{
    const float a = std::clamp (amountPct * 0.01f, 0.0f, 1.0f);
    return dsp::VoiceChain::kBitsMax - (dsp::VoiceChain::kBitsMax - dsp::VoiceChain::kBitsMin) * a;
}

} // namespace reza::sculptui
