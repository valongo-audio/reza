#pragma once

// Pure helpers behind the REZA (SYN engine) UI of Neo-Analog v2. No JUCE: unit-tested in
// reza_tests (tests/test_syn_ui.cpp). Which knobs wear a BODY / NOISE dot, which pills the inline micro-bar shows on
// SYN, the geometry rules of the five-segment engine selector, the live mini-curves of the Synth Deck (pitch m(t) and
// noise SVF response, the latter with the very coefficients of the circuit) and the text of its read-outs.
// Values come in parameter units (percent, choice index), as the ParamBank stores them.

#include "RezaParams.h"
#include "engines/syn/SynCircuit.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace reza::synui
{

using dsp::SynProfileData;

// ---- Which parts of the UI change with the engine -------------------------------------------------------------

/** The Synth Deck replaces the oscilloscope on ENGINE (and its toggle button is hidden) only with REZA. */
inline bool showsSynthDeck (Model m) noexcept { return m == Model::MReza; }
inline bool showsScopeToggle (Model m) noexcept { return m != Model::MReza; }

/** Pills of the inline micro-bar on SYN: Body/Noise and Pitch Time live in the Synth Deck (TIME/RATE). */
inline bool microPillShown (VoiceParam p) noexcept
{
    return p == VoiceParam::GearPitchDepth || p == VoiceParam::GearVelCurve || p == VoiceParam::Humanize;
}

// ---- Colour dots next to the six main knobs (body violet, noise cyan, both on Decay) ----------------------------

enum class KnobDot : std::uint8_t { None, Body, Noise, Both };

inline KnobDot knobDot (VoiceParam p) noexcept
{
    switch (p)
    {
        case VoiceParam::Tune:
        case VoiceParam::Punch: return KnobDot::Body;
        case VoiceParam::Tone:  return KnobDot::Noise;
        case VoiceParam::Decay: return KnobDot::Both;
        default:                return KnobDot::None; // Drive and Filter act on the whole voice
    }
}

// ---- Layout rules ---------------------------------------------------------------------------------------------

inline constexpr int kDeckHeight        = 94;   // normal view: BODY card | fader | NOISE card
inline constexpr int kDeckCompactHeight = 98;   // 270 px column: BODY row 38 + 4 + NOISE row 34 + 4 + fader bar 18
inline constexpr int kCompactBelowPx    = 330;  // panels narrower than this use the compact deck (and short pill names)

inline bool useCompactDeck (int panelWidth) noexcept { return panelWidth < kCompactBelowPx; }
inline int deckHeight (int panelWidth) noexcept { return useCompactDeck (panelWidth) ? kDeckCompactHeight : kDeckHeight; }

/** Engine selector `[CLUB] [WARM] [PCM] [SNAP] | [REZA]` (214 px): four equal segments, a separator, REZA. */
inline constexpr int kSelectorWidth = 214;
inline constexpr float kSelectorSepW = 7.0f;
inline constexpr float kSelectorRezaW = 48.0f;
inline constexpr float kSelectorPad = 3.0f;

inline float selectorClassicW (float innerWidth) noexcept
{
    return std::max (1.0f, (innerWidth - kSelectorSepW - kSelectorRezaW) * 0.25f);
}

/** Left edge and width of the segment of `model` (0..4) inside a strip of `innerWidth` (padding already removed). */
inline float selectorSegmentX (int model, float innerWidth) noexcept
{
    const float rw = selectorClassicW (innerWidth);
    return model < 4 ? rw * static_cast<float> (model) : rw * 4.0f + kSelectorSepW;
}

inline float selectorSegmentW (int model, float innerWidth) noexcept
{
    return model < 4 ? selectorClassicW (innerWidth) : kSelectorRezaW;
}

/** Segment under `x` (strip coordinates, padding removed) or -1. The separator belongs to no segment. */
inline int selectorSegmentAt (float x, float innerWidth) noexcept
{
    if (x < 0.0f || x >= innerWidth)
        return -1;
    const float rw = selectorClassicW (innerWidth);
    if (x < rw * 4.0f)
        return static_cast<int> (x / rw);
    if (x < rw * 4.0f + kSelectorSepW)
        return -1;
    return 4;
}

// ---- Profile of a slot (compiled defaults; the live mini-curves draw the family's circuit) ---------------------

inline const SynProfileData& profileForSlot (int voice) noexcept
{
    const auto id = kVoiceInfo[static_cast<std::size_t> (std::clamp (voice, 0, kNumVoices - 1))].id;
    switch (id)
    {
        case VoiceId::Kick:
        case VoiceId::KickB:     return dsp::kDefaultSynKickData;
        case VoiceId::Snare:
        case VoiceId::SnareB:    return dsp::kDefaultSynSnareData;
        case VoiceId::Clap:      return dsp::kDefaultSynClapData;
        case VoiceId::ClosedHat: return dsp::kDefaultSynChData;
        case VoiceId::OpenHat:   return dsp::kDefaultSynOhData;
        case VoiceId::Tom:
        case VoiceId::HighTom:
        case VoiceId::MidTom:    return dsp::kDefaultSynTomData;
        case VoiceId::Perc:      return dsp::kDefaultSynRimData;
        case VoiceId::Cymbal:    return dsp::kDefaultSynCrashData;
        case VoiceId::Ride:      return dsp::kDefaultSynRideData;
        case VoiceId::Cowbell:   return dsp::kDefaultSynCowbellData;
        case VoiceId::Conga:     return dsp::kDefaultSynCongaData;
        case VoiceId::Shaker:    return dsp::kDefaultSynShakerData;
    }
    return dsp::kDefaultSynKickData;
}

// ---- Pitch mini-curve m(t) --------------------------------------------------------------------------------------

/** Drop and Rise are glides (TIME); Sine and Random are movements (RATE). */
inline bool modIsTime (int modIndex) noexcept { return modIndex <= 1; }
inline const char* timeLabel (int modIndex) noexcept { return modIsTime (modIndex) ? "TIME" : "RATE"; }

/** Drop/Rise decay constant over the drawn window (7.5 time constants at Pitch Time 100 %, as `tauMs * 7.5`). */
inline constexpr float kGlideWindowTaus = 7.5f;

/** Cycles of Sine / Random drawn across the window: 7 at the fastest rate (Pitch Time 25) to 1.5 at the slowest (250). */
inline float modCycles (float pitchTimePct) noexcept
{
    const float u = std::clamp ((pitchTimePct - 25.0f) / 225.0f, 0.0f, 1.0f);
    return 7.0f - 5.5f * u;
}

/** Deterministic value in [-1, 1] for hold step `i` of the Random curve. */
inline float holdValue (int i) noexcept
{
    std::uint32_t x = static_cast<std::uint32_t> (i) * 2654435761u + 0x9e3779b9u;
    x ^= x >> 15;
    x *= 2246822519u;
    x ^= x >> 13;
    return static_cast<float> (x & 0xffffu) * (2.0f / 65535.0f) - 1.0f;
}

/**
 * Shape of the pitch modulation over the window, t in [0, 1], result in [-1, 1] (in units of the depth):
 *  - Drop (0): 1 -> 0 exponential; Rise (1): its mirror, -1 -> 0 (the pitch starts below and climbs).
 *  - Sine (2): sin(2 pi cycles t); Random (3): smoothed sample-and-hold, one step every 1/(1.5 cycles).
 * Pitch Time % scales the glide time (or sets the rate), as the circuit does (`tauMs * PT`, `modRateHz`).
 */
inline float modCurve (int modIndex, float pitchTimePct, float t) noexcept
{
    const float tt = std::clamp (t, 0.0f, 1.0f);
    const float pt = std::clamp (pitchTimePct, 25.0f, 250.0f) * 0.01f;
    constexpr float kTwoPi = 6.28318530717958647692f;
    switch (modIndex)
    {
        case 0: return std::exp (-kGlideWindowTaus * tt / pt);
        case 1: return -std::exp (-kGlideWindowTaus * tt / pt);
        case 2: return std::sin (kTwoPi * modCycles (pitchTimePct) * tt);
        default:
        {
            const float pos = tt * modCycles (pitchTimePct) * 1.5f;
            const int i = static_cast<int> (std::floor (pos));
            const float f = pos - static_cast<float> (i);
            const float s = f * f * (3.0f - 2.0f * f);
            return holdValue (i) + (holdValue (i + 1) - holdValue (i)) * s;
        }
    }
}

/** Where the unmodulated pitch sits in the curve box (0 = bottom, 1 = top) and how much of it the curve uses. */
inline float modBaseline (int modIndex) noexcept { return modIndex == 0 ? 0.0f : (modIndex == 1 ? 1.0f : 0.5f); }
inline float modSpan (int modIndex) noexcept { return modIndex <= 1 ? 1.0f : 0.42f; }

/** Glide time in ms (Drop/Rise: the circuit's `tauMs * Pitch Time`). */
inline float glideMs (const SynProfileData& p, float pitchTimePct) noexcept { return p.tauMs * pitchTimePct * 0.01f; }
/** Rate in Hz of Sine / Random (the circuit's `modRateHz`). */
inline float modRateHz (const SynProfileData& p, float pitchTimePct) noexcept
{
    return dsp::SynCircuit::modRateHz (p, pitchTimePct * 0.01f);
}

// ---- Noise SVF mini-curve -------------------------------------------------------------------------------------

inline constexpr float kCurveMinHz = 20.0f;
inline constexpr float kCurveMaxHz = 20000.0f;
inline constexpr float kCurveMinDb = -24.0f;
inline constexpr float kCurveMaxDb = 12.0f;
inline constexpr float kCurveSampleRate = 48000.0f; // the display assumes 48 kHz

struct NoiseFilterSettings
{
    float cutHz;
    float q;
};

/** Cutoff and Q the circuit runs at (steady state, Humanize off): Tone drives the profile curve, Reso the Q law. */
inline NoiseFilterSettings noiseFilterSettings (const SynProfileData& p, float tonePct, float resoPct) noexcept
{
    const float tone01 = std::clamp (tonePct * 0.01f, 0.0f, 1.0f);
    return { std::max (1.0f, p.noiseCutHz.eval (tone01)), dsp::SynCircuit::noiseQ (p, std::clamp (resoPct * 0.01f, 0.0f, 1.0f)) };
}

/**
 * Magnitude in dB of the noise path (TPT SVF output times the circuit's `1/sqrt(max(1, Q))` compensation) at `hz`.
 * The same clamps and `g = tan(pi fc / fs)`, `k = 1 / Q` as `dsp::SvfFilter`; the response is the bilinear one, so it
 * bends toward Nyquist exactly like the DSP (`mode`: 0 LP, 1 BP, 2 HP).
 */
inline float noiseResponseDb (int mode, float cutHz, float q, float hz, float sampleRate) noexcept
{
    const double fs = sampleRate;
    const double fc = std::clamp (static_cast<double> (cutHz), 15.0, fs * 0.45);
    const double qq = std::clamp (static_cast<double> (q), 0.35, 20.0);
    const double g = std::tan (3.14159265358979323846 * fc / fs);
    const double k = 1.0 / qq;
    const double w = 3.14159265358979323846 * std::clamp (static_cast<double> (hz), 1.0, fs * 0.4999) / fs;
    const double x = std::tan (w) / g;
    const double re = 1.0 - x * x;
    const double im = k * x;
    const double den = std::sqrt (re * re + im * im);
    double mag = 1.0 / den;               // LP
    if (mode == 1)      mag = x / den;    // BP (peak gain Q)
    else if (mode >= 2) mag = x * x / den; // HP
    mag /= std::sqrt (std::max (1.0, static_cast<double> (q)));
    return static_cast<float> (20.0 * std::log10 (std::max (1.0e-6, mag)));
}

/** Frequency at position u in [0, 1] across the curve box (log axis, 20 Hz .. 20 kHz). */
inline float curveHz (float u) noexcept
{
    return kCurveMinHz * std::pow (kCurveMaxHz / kCurveMinHz, std::clamp (u, 0.0f, 1.0f));
}

/** Height of a dB value in the curve box, 0 = bottom, 1 = top (clamped to the -24 .. +12 dB window). */
inline float curveNormY (float db) noexcept
{
    return std::clamp ((db - kCurveMinDb) / (kCurveMaxDb - kCurveMinDb), 0.0f, 1.0f);
}

// ---- Labels ---------------------------------------------------------------------------------------------------

/** Read-only envelope badge of the NOISE card: `GATE` when the gate is on, `CLAP` for the clap profile, else `EXP`. */
inline const char* envLabel (const SynProfileData& p, bool gateOn) noexcept
{
    if (gateOn)
        return "GATE";
    return p.noiseClap >= 0.5f ? "CLAP" : "EXP";
}

/** Fader read-out: `B 82%` toward the body, `BAL` in the middle, `N 60%` toward the noise. */
inline std::string bodyNoiseText (float pct)
{
    const int r = static_cast<int> (std::lround (std::clamp (pct, -100.0f, 100.0f)));
    if (r == 0)
        return "BAL";
    return std::string (r < 0 ? "B " : "N ") + std::to_string (std::abs (r)) + "%";
}

/** Fader position, 0 = full body (top / left) .. 1 = full noise (bottom / right). */
inline float bodyNoiseNorm (float pct) noexcept { return std::clamp ((pct + 100.0f) * 0.005f, 0.0f, 1.0f); }

} // namespace reza::synui
