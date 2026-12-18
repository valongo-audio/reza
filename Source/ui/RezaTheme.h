#pragma once

#include <JuceHeader.h>
#include "../RezaParams.h"
#include "../dsp/DrumEngine.h"

#include <cmath>

namespace reza::ui
{

// Neo-Analog Rack palette (Maqueta B)
namespace Palette
{
    inline const juce::Colour bgDeep          { 0xff18161a };
    inline const juce::Colour bgRack          { 0xff201d23 };
    inline const juce::Colour bgModule        { 0xff26222a };
    inline const juce::Colour bgModuleHover   { 0xff2c2832 };
    inline const juce::Colour bgWell          { 0xff131116 };
    inline const juce::Colour bgControl       { 0xff1b181f };

    inline const juce::Colour borderSubtle    { 0xff322d38 };
    inline const juce::Colour borderBright    { 0xff494252 };

    inline const juce::Colour accentCoral     { 0xffff6b4a };
    inline const juce::Colour accentCoralDim  { 0xffb84c35 };

    inline const juce::Colour textPrimary     { 0xfff2eff5 };
    inline const juce::Colour textSecondary   { 0xffa69eb0 };
    inline const juce::Colour textMuted       { 0xff6e6678 };

    inline const juce::Colour ledGreen        { 0xff3ec48f };
    inline const juce::Colour ledAmber        { 0xfff0c14b };
    inline const juce::Colour ledRed          { 0xffe85d50 };
}

inline juce::Colour voiceColour (int voiceIndex) noexcept
{
    if (voiceIndex < 0 || voiceIndex >= kNumVoices)
        return Palette::accentCoral;
    return juce::Colour (kVoiceInfo[static_cast<std::size_t> (voiceIndex)].colour);
}

/** Engine identity accent: CLUB coral, WARM amber, PCM ice blue, SNAP steel, REZA violet. */
inline juce::Colour engineColour (Model m) noexcept
{
    switch (m)
    {
        case Model::MClub: return juce::Colour (0xffff8a6b);
        case Model::MWarm: return juce::Colour (0xfff5b841);
        case Model::MSnap: return juce::Colour (0xffc8d0dc);
        case Model::MPcm: return juce::Colour (0xff62b8ff);
        case Model::MReza: return juce::Colour (0xffa98bff);
        case Model::Count: break;
    }
    return Palette::accentCoral;
}

/** NOISE accent of REZA's Synth Deck; the BODY one is `engineColour (Model::MReza)`. */
inline juce::Colour synNoiseColour() noexcept { return juce::Colour (0xff4ad6e0); }

inline juce::String midiNoteToName (int midiNote)
{
    static constexpr const char* kNoteNames[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    const int clamped = std::clamp (midiNote, 0, 127);
    const int pitchClass = clamped % 12;
    const int octave = (clamped / 12) - 2; // GM standard: 36 = C1, 60 = C3
    return juce::String (kNoteNames[pitchClass]) + juce::String (octave);
}

inline juce::String freqHzToNoteName (float hz)
{
    if (! std::isfinite (hz) || hz <= 8.0f)
        return "--";
    const float midiFloat = 69.0f + 12.0f * std::log2 (hz / 440.0f);
    const int nearestMidi = std::clamp (static_cast<int> (std::lround (midiFloat)), 0, 127);
    return midiNoteToName (nearestMidi);
}

inline juce::String formatTuneReadout (int voiceIndex, Model model, float semitones)
{
    const float baseHz = dsp::DrumEngine::voiceBaseFreqHz (voiceIndex, model);
    const float tunedHz = baseHz * std::pow (2.0f, semitones / 12.0f);
    const juce::String note = freqHzToNoteName (tunedHz);
    const juce::String sign = (semitones >= -0.04f) ? "+" : "";
    const float cleanSt = (std::fabs (semitones) < 0.05f) ? 0.0f : semitones;
    return note + juce::String::fromUTF8 (" · ") + sign + juce::String (cleanSt, 1) + " st";
}

inline juce::String formatKitKeyNote (Model kickModel, float kickTuneSt, float macroTuneSt)
{
    const float baseHz = dsp::DrumEngine::voiceBaseFreqHz (0, kickModel);
    const float tunedHz = baseHz * std::pow (2.0f, (kickTuneSt + macroTuneSt) / 12.0f);
    return freqHzToNoteName (tunedHz);
}

inline juce::String formatKitKeyReadout (Model kickModel, float kickTuneSt, float macroTuneSt)
{
    const juce::String note = formatKitKeyNote (kickModel, kickTuneSt, macroTuneSt);
    const juce::String sign = (macroTuneSt >= -0.04f) ? "+" : "";
    const float cleanSt = (std::fabs (macroTuneSt) < 0.05f) ? 0.0f : macroTuneSt;
    return note + juce::String::fromUTF8 (" · ") + sign + juce::String (cleanSt, 1) + " st";
}

/** Computes the closest Global Tune semitone value in [-12, +12] that tunes Kick A to targetPitchClass (0=C .. 11=B). */
inline float computeMacroTuneForKey (Model kickModel, float kickTuneSt, int targetPitchClass0To11) noexcept
{
    const float baseHz = dsp::DrumEngine::voiceBaseFreqHz (0, kickModel);
    const float kickHz = baseHz * std::pow (2.0f, kickTuneSt / 12.0f);
    const float kickMidi = 69.0f + 12.0f * std::log2 (std::max (8.0f, kickHz) / 440.0f);
    const float currentPc = std::fmod (std::fmod (kickMidi, 12.0f) + 12.0f, 12.0f);
    float delta = static_cast<float> (std::clamp (targetPitchClass0To11, 0, 11)) - currentPc;
    while (delta > 6.0f)  delta -= 12.0f;
    while (delta < -6.0f) delta += 12.0f;
    return std::clamp (std::round (delta * 10.0f) * 0.1f, -12.0f, 12.0f);
}

inline juce::String formatDbReadout (float db)
{
    if (db <= -59.5f)
        return "-inf";
    const juce::String sign = (db > 0.05f) ? "+" : "";
    const float cleanDb = (std::fabs (db) < 0.05f) ? 0.0f : db;
    return sign + juce::String (cleanDb, 1) + " dB";
}

inline juce::String formatPanReadout (float panPct)
{
    const int rounded = static_cast<int> (std::lround (panPct));
    if (rounded == 0)
        return "C";
    if (rounded < 0)
        return "L" + juce::String (-rounded);
    return "R" + juce::String (rounded);
}

inline juce::String formatFilterReadout (float filterPct)
{
    const int rounded = static_cast<int> (std::lround (filterPct));
    if (std::abs (rounded) < 2)
        return "OFF";
    if (rounded < 0)
        return "LP " + juce::String (-rounded) + "%";
    return "HP " + juce::String (rounded) + "%";
}

inline juce::String formatTiltReadout (float tiltPct)
{
    const int rounded = static_cast<int> (std::lround (tiltPct));
    if (rounded == 0)
        return "0%";
    return (rounded > 0 ? "+" : "") + juce::String (rounded) + "%";
}

inline juce::String formatFreqHzReadout (float hz)
{
    if (hz >= 1000.0f)
        return juce::String (hz * 0.001f, 2) + " kHz";
    return juce::String (static_cast<int> (std::lround (hz))) + " Hz";
}

/** Draws clean geometric vector icons for each of the 16 Reza drum voices. */
inline void drawVoiceIcon (juce::Graphics& g,
                           int voiceIndex,
                           juce::Rectangle<float> bounds,
                           juce::Colour colour,
                           float strokeWidth = 1.7f)
{
    g.setColour (colour);
    const float cx = bounds.getCentreX();
    const float cy = bounds.getCentreY();
    const float r  = std::min (bounds.getWidth(), bounds.getHeight()) * 0.44f;

    juce::PathStrokeType stroke (strokeWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

    switch (voiceIndex)
    {
        case 0: // Kick A
        case 8: // Kick B: bass drum shell + inner resonant ring + beater
        {
            g.drawEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f, strokeWidth);
            g.drawEllipse (cx - r * 0.58f, cy - r * 0.58f, r * 1.16f, r * 1.16f, strokeWidth * 0.75f);
            g.fillEllipse (cx - r * 0.18f, cy - r * 0.18f, r * 0.36f, r * 0.36f);
            g.drawLine (cx, cy + r * 0.18f, cx, cy + r * 0.92f, strokeWidth);
            break;
        }
        case 1: // Snare A
        case 9: // Snare B: drum shell + top rim + snare wires
        {
            const float w = r * 1.85f;
            const float h = r * 1.1f;
            g.drawEllipse (cx - w * 0.5f, cy - h * 0.65f, w, h * 0.52f, strokeWidth);
            juce::Path body;
            body.startNewSubPath (cx - w * 0.5f, cy - h * 0.39f);
            body.lineTo (cx - w * 0.5f, cy + h * 0.35f);
            body.quadraticTo (cx, cy + h * 0.78f, cx + w * 0.5f, cy + h * 0.35f);
            body.lineTo (cx + w * 0.5f, cy - h * 0.39f);
            g.strokePath (body, stroke);
            // Cross snare wires
            g.drawLine (cx - w * 0.25f, cy + h * 0.02f, cx + w * 0.25f, cy + h * 0.42f, strokeWidth * 0.75f);
            g.drawLine (cx + w * 0.25f, cy + h * 0.02f, cx - w * 0.25f, cy + h * 0.42f, strokeWidth * 0.75f);
            break;
        }
        case 2: // Clap: crisp acoustic burst / dual-hand wave
        {
            juce::Path p;
            p.startNewSubPath (cx - r * 0.75f, cy + r * 0.55f);
            p.lineTo (cx - r * 0.15f, cy - r * 0.55f);
            p.lineTo (cx + r * 0.35f, cy + r * 0.15f);
            g.strokePath (p, stroke);

            // Burst rays
            g.drawLine (cx + r * 0.05f, cy - r * 0.85f, cx + r * 0.05f, cy - r * 0.42f, strokeWidth);
            g.drawLine (cx + r * 0.55f, cy - r * 0.62f, cx + r * 0.28f, cy - r * 0.32f, strokeWidth);
            g.drawLine (cx + r * 0.82f, cy - r * 0.15f, cx + r * 0.46f, cy - r * 0.08f, strokeWidth);
            g.drawLine (cx - r * 0.55f, cy - r * 0.55f, cx - r * 0.30f, cy - r * 0.25f, strokeWidth);
            break;
        }
        case 3: // Closed Hat: tightly closed cymbal pair on rod
        case 14: // Shaker
        {
            g.drawLine (cx, cy - r * 0.9f, cx, cy + r * 0.9f, strokeWidth * 0.85f);
            g.drawLine (cx - r * 0.92f, cy - r * 0.08f, cx + r * 0.92f, cy - r * 0.08f, strokeWidth * 1.15f);
            g.drawLine (cx - r * 0.92f, cy + r * 0.14f, cx + r * 0.92f, cy + r * 0.14f, strokeWidth * 1.15f);
            // Small dome
            juce::Path dome;
            dome.addCentredArc (cx, cy - r * 0.08f, r * 0.32f, r * 0.24f, 0.0f, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
            g.strokePath (dome, stroke);
            break;
        }
        case 4: // Open Hat: separated cymbal pair with shimmer arcs
        {
            g.drawLine (cx, cy - r * 0.92f, cx, cy + r * 0.92f, strokeWidth * 0.85f);
            g.drawLine (cx - r * 0.90f, cy - r * 0.34f, cx + r * 0.90f, cy - r * 0.18f, strokeWidth * 1.15f);
            g.drawLine (cx - r * 0.90f, cy + r * 0.30f, cx + r * 0.90f, cy + r * 0.30f, strokeWidth * 1.15f);
            g.drawLine (cx - r * 0.35f, cy + r * 0.04f, cx + r * 0.35f, cy + r * 0.04f, strokeWidth * 0.7f);
            break;
        }
        case 5:  // Low Tom
        case 10: // High Tom
        case 15: // Mid Tom
        case 11: // Conga: deeper cylindrical tom/conga shell
        {
            const float w = r * 1.65f;
            const float h = r * 1.45f;
            g.drawEllipse (cx - w * 0.5f, cy - h * 0.55f, w, h * 0.38f, strokeWidth);
            juce::Path shell;
            shell.startNewSubPath (cx - w * 0.5f, cy - h * 0.36f);
            shell.lineTo (cx - w * 0.44f, cy + h * 0.38f);
            shell.quadraticTo (cx, cy + h * 0.68f, cx + w * 0.44f, cy + h * 0.38f);
            shell.lineTo (cx + w * 0.5f, cy - h * 0.36f);
            g.strokePath (shell, stroke);
            g.drawLine (cx, cy - h * 0.15f, cx, cy + h * 0.42f, strokeWidth * 0.75f);
            break;
        }
        case 6:  // Rimshot
        case 12: // Cowbell: cowbell trapezoid + rim strike
        {
            juce::Path bell;
            bell.startNewSubPath (cx - r * 0.44f, cy - r * 0.68f);
            bell.lineTo (cx + r * 0.44f, cy - r * 0.68f);
            bell.lineTo (cx + r * 0.74f, cy + r * 0.64f);
            bell.lineTo (cx - r * 0.74f, cy + r * 0.64f);
            bell.closeSubPath();
            g.strokePath (bell, stroke);
            g.drawLine (cx - r * 0.32f, cy + r * 0.25f, cx + r * 0.32f, cy + r * 0.25f, strokeWidth * 0.85f);
            g.fillEllipse (cx - r * 0.14f, cy - r * 0.92f, r * 0.28f, r * 0.28f);
            break;
        }
        case 7:  // Crash
        case 13: // Ride: tilted crash/ride disc + stand
        {
            g.drawLine (cx, cy - r * 0.40f, cx, cy + r * 0.88f, strokeWidth * 0.85f);
            g.drawLine (cx - r * 0.42f, cy + r * 0.88f, cx + r * 0.42f, cy + r * 0.88f, strokeWidth * 0.85f);
            g.drawLine (cx - r * 0.95f, cy - r * 0.04f, cx + r * 0.95f, cy - r * 0.50f, strokeWidth * 1.25f);
            // Bell + shimmer arc
            g.fillEllipse (cx - r * 0.18f, cy - r * 0.42f, r * 0.36f, r * 0.24f);
            juce::Path arc;
            arc.addCentredArc (cx, cy - r * 0.28f, r * 0.68f, r * 0.68f, 0.0f, -0.95f, -0.25f, true);
            g.strokePath (arc, juce::PathStrokeType (strokeWidth * 0.7f));
            break;
        }
        default:
            g.drawEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f, strokeWidth);
            break;
    }
}

namespace icons
{

inline void drawPadGrid (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float s = std::min (r.getWidth(), r.getHeight()) * 0.62f;
    const float x0 = r.getCentreX() - s * 0.5f;
    const float y0 = r.getCentreY() - s * 0.5f;
    const float cell = s * 0.42f;
    const float gap = s * 0.16f;
    for (int row = 0; row < 2; ++row)
        for (int colIdx = 0; colIdx < 2; ++colIdx)
            g.fillRoundedRectangle (x0 + static_cast<float> (colIdx) * (cell + gap),
                                    y0 + static_cast<float> (row) * (cell + gap),
                                    cell, cell, 1.2f);
}

inline void drawMixerFaders (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float w = std::min (r.getWidth(), r.getHeight()) * 0.68f;
    const float h = w * 0.85f;
    const float x0 = r.getCentreX() - w * 0.5f;
    const float y0 = r.getCentreY() - h * 0.5f;
    const float xs[3] = { x0 + w * 0.18f, x0 + w * 0.50f, x0 + w * 0.82f };
    const float knobs[3] = { 0.30f, 0.72f, 0.46f };
    for (int i = 0; i < 3; ++i)
    {
        g.drawLine (xs[i], y0, xs[i], y0 + h, 1.3f);
        const float ky = y0 + knobs[i] * h;
        g.fillRoundedRectangle (xs[i] - 2.2f, ky - 1.5f, 4.4f, 3.0f, 1.0f);
    }
}

inline void drawAllMain (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    const float s = std::min (r.getWidth(), r.getHeight()) * 0.36f;
    g.drawLine (cx - s, cy - s * 0.7f, cx + s * 0.15f, cy, 1.4f);
    g.drawLine (cx - s, cy,            cx + s * 0.15f, cy, 1.4f);
    g.drawLine (cx - s, cy + s * 0.7f, cx + s * 0.15f, cy, 1.4f);
    g.fillRoundedRectangle (cx + s * 0.25f, cy - s * 0.6f, s * 0.75f, s * 1.2f, 1.5f);
}

inline void drawDirectSplit (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    const float s = std::min (r.getWidth(), r.getHeight()) * 0.36f;
    g.drawLine (cx - s, cy - s * 0.65f, cx + s, cy - s * 0.65f, 1.4f);
    g.drawLine (cx - s, cy,             cx + s, cy,             1.4f);
    g.drawLine (cx - s, cy + s * 0.65f, cx + s, cy + s * 0.65f, 1.4f);
    g.fillEllipse (cx + s - 2.0f, cy - s * 0.65f - 1.5f, 3.0f, 3.0f);
    g.fillEllipse (cx + s - 2.0f, cy - 1.5f,             3.0f, 3.0f);
    g.fillEllipse (cx + s - 2.0f, cy + s * 0.65f - 1.5f, 3.0f, 3.0f);
}

inline void drawResetArrow (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    const float rad = std::min (r.getWidth(), r.getHeight()) * 0.32f;
    juce::Path p;
    p.addCentredArc (cx, cy, rad, rad, 0.0f, 0.4f, juce::MathConstants<float>::twoPi - 0.5f, true);
    g.strokePath (p, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.fillEllipse (cx + rad * 0.55f, cy - rad * 0.85f, 3.2f, 3.2f);
}

inline void drawInsertRack (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float w = std::min (r.getWidth(), r.getHeight()) * 0.64f;
    const float h = w * 0.72f;
    const float x = r.getCentreX() - w * 0.5f;
    const float y = r.getCentreY() - h * 0.5f;
    g.drawRoundedRectangle (x, y, w, h, 1.5f, 1.2f);
    g.drawLine (x + 1.5f, y + h * 0.5f, x + w - 1.5f, y + h * 0.5f, 1.0f);
}

inline void drawOutputRouting (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    const float s = std::min (r.getWidth(), r.getHeight()) * 0.36f;
    g.drawEllipse (cx - s * 0.95f, cy - s * 0.35f, s * 0.7f, s * 0.7f, 1.3f);
    g.drawLine (cx - s * 0.25f, cy, cx + s * 0.85f, cy, 1.4f);
    juce::Path arrow;
    arrow.startNewSubPath (cx + s * 0.35f, cy - s * 0.45f);
    arrow.lineTo (cx + s * 0.90f, cy);
    arrow.lineTo (cx + s * 0.35f, cy + s * 0.45f);
    g.strokePath (arrow, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

inline void drawVoicePreset (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float s = std::min (r.getWidth(), r.getHeight()) * 0.62f;
    const float x = r.getCentreX() - s * 0.48f;
    const float y = r.getCentreY() - s * 0.45f;
    const float w = s * 0.96f;
    const float h = s * 0.90f;

    juce::Path doc;
    doc.startNewSubPath (x, y + h * 0.16f);
    doc.lineTo (x + w * 0.38f, y + h * 0.16f);
    doc.lineTo (x + w * 0.48f, y);
    doc.lineTo (x + w, y);
    doc.lineTo (x + w, y + h);
    doc.lineTo (x, y + h);
    doc.closeSubPath();
    g.strokePath (doc, juce::PathStrokeType (1.35f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Tiny waveform pulse inside preset folder
    const float wy = y + h * 0.58f;
    juce::Path wave;
    wave.startNewSubPath (x + w * 0.20f, wy);
    wave.lineTo (x + w * 0.36f, wy - h * 0.18f);
    wave.lineTo (x + w * 0.52f, wy + h * 0.20f);
    wave.lineTo (x + w * 0.68f, wy - h * 0.12f);
    wave.lineTo (x + w * 0.80f, wy);
    g.strokePath (wave, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

inline void drawChevronDownSmall (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    juce::Path p;
    p.startNewSubPath (cx - 2.8f, cy - 1.4f);
    p.lineTo (cx, cy + 1.8f);
    p.lineTo (cx + 2.8f, cy - 1.4f);
    g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

inline void drawAudioDragExport (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float s = std::min (r.getWidth(), r.getHeight()) * 0.64f;
    const float x0 = r.getCentreX() - s * 0.50f;
    const float y0 = r.getCentreY() - s * 0.45f;

    // 3 compact waveform bars on bottom-left
    const float baseY = y0 + s * 0.88f;
    const float heights[3] = { s * 0.36f, s * 0.64f, s * 0.46f };
    for (int i = 0; i < 3; ++i)
    {
        const float bx = x0 + static_cast<float> (i) * (s * 0.22f);
        g.drawLine (bx, baseY, bx, baseY - heights[i], 1.55f);
    }

    // Outward drag arrow at top-right
    const float ax0 = x0 + s * 0.44f;
    const float ay0 = y0 + s * 0.46f;
    const float ax1 = x0 + s * 0.96f;
    const float ay1 = y0 + s * 0.02f;
    g.drawLine (ax0, ay0, ax1, ay1, 1.5f);

    juce::Path head;
    head.startNewSubPath (ax1 - s * 0.32f, ay1);
    head.lineTo (ax1, ay1);
    head.lineTo (ax1, ay1 + s * 0.32f);
    g.strokePath (head, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

inline void drawAll16Channels (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float w = std::min (r.getWidth(), r.getHeight()) * 0.86f;
    const float h = w * 0.72f;
    const float x0 = r.getCentreX() - w * 0.5f;
    const float y0 = r.getCentreY() - h * 0.5f;
    const float halfW = (w - 2.0f) * 0.5f;

    // Two side-by-side bank frames (Bank A | Bank B) with mini channel fader bars
    g.drawRoundedRectangle (x0, y0, halfW, h, 1.3f, 1.15f);
    g.drawRoundedRectangle (x0 + halfW + 2.0f, y0, halfW, h, 1.3f, 1.15f);

    for (int bank = 0; bank < 2; ++bank)
    {
        const float bx = x0 + static_cast<float> (bank) * (halfW + 2.0f);
        for (int i = 0; i < 2; ++i)
        {
            const float lx = bx + halfW * (i == 0 ? 0.34f : 0.66f);
            g.drawLine (lx, y0 + 2.0f, lx, y0 + h - 2.0f, 1.1f);
        }
    }
}

inline void drawUndoArrow (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    const float s = std::min (r.getWidth(), r.getHeight()) * 0.54f;
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    const float rad = s * 0.44f;

    juce::Path arc;
    arc.addCentredArc (cx + rad * 0.14f, cy + rad * 0.16f, rad, rad, 0.0f,
                       -juce::MathConstants<float>::pi * 0.82f,
                        juce::MathConstants<float>::pi * 0.55f, true);
    g.setColour (col);
    g.strokePath (arc, juce::PathStrokeType (1.65f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float ax = cx + rad * 0.14f + std::sin (-juce::MathConstants<float>::pi * 0.82f) * rad;
    const float ay = cy + rad * 0.16f - std::cos (-juce::MathConstants<float>::pi * 0.82f) * rad;
    juce::Path head;
    head.startNewSubPath (ax - 0.6f, ay - 3.5f);
    head.lineTo (ax - 2.8f, ay + 1.6f);
    head.lineTo (ax + 2.6f, ay + 0.8f);
    head.closeSubPath();
    g.fillPath (head);
}

inline void drawRedoArrow (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    const float s = std::min (r.getWidth(), r.getHeight()) * 0.54f;
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    const float rad = s * 0.44f;

    juce::Path arc;
    arc.addCentredArc (cx - rad * 0.14f, cy + rad * 0.16f, rad, rad, 0.0f,
                       -juce::MathConstants<float>::pi * 0.55f,
                        juce::MathConstants<float>::pi * 0.82f, true);
    g.setColour (col);
    g.strokePath (arc, juce::PathStrokeType (1.65f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float ax = cx - rad * 0.14f + std::sin (juce::MathConstants<float>::pi * 0.82f) * rad;
    const float ay = cy + rad * 0.16f - std::cos (juce::MathConstants<float>::pi * 0.82f) * rad;
    juce::Path head;
    head.startNewSubPath (ax + 0.6f, ay - 3.5f);
    head.lineTo (ax + 2.8f, ay + 1.6f);
    head.lineTo (ax - 2.6f, ay + 0.8f);
    head.closeSubPath();
    g.fillPath (head);
}

inline void drawAbCopy (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col, bool aToB)
{
    g.setColour (col);
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    const float w = std::min (r.getWidth(), r.getHeight()) * 0.72f;
    const float h = w * 0.62f;

    // Two slot bars on left/right + directional arrow between them
    const float boxW = w * 0.22f;
    const float leftX = cx - w * 0.48f;
    const float rightX = cx + w * 0.48f - boxW;
    const float topY = cy - h * 0.5f;

    if (aToB)
    {
        g.fillRoundedRectangle (leftX, topY, boxW, h, 1.0f);
        g.drawRoundedRectangle (rightX, topY, boxW, h, 1.0f, 1.1f);
        const float ax0 = leftX + boxW + 1.8f;
        const float ax1 = rightX - 1.8f;
        g.drawLine (ax0, cy, ax1, cy, 1.4f);
        juce::Path head;
        head.startNewSubPath (ax1 - 2.4f, cy - 2.4f);
        head.lineTo (ax1, cy);
        head.lineTo (ax1 - 2.4f, cy + 2.4f);
        g.strokePath (head, juce::PathStrokeType (1.35f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    else
    {
        g.drawRoundedRectangle (leftX, topY, boxW, h, 1.0f, 1.1f);
        g.fillRoundedRectangle (rightX, topY, boxW, h, 1.0f);
        const float ax0 = rightX - 1.8f;
        const float ax1 = leftX + boxW + 1.8f;
        g.drawLine (ax0, cy, ax1, cy, 1.4f);
        juce::Path head;
        head.startNewSubPath (ax1 + 2.4f, cy - 2.4f);
        head.lineTo (ax1, cy);
        head.lineTo (ax1 + 2.4f, cy + 2.4f);
        g.strokePath (head, juce::PathStrokeType (1.35f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
}

inline void drawUiScale (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float s = std::min (r.getWidth(), r.getHeight()) * 0.66f;
    const float x0 = r.getCentreX() - s * 0.5f;
    const float y0 = r.getCentreY() - s * 0.5f;
    const float x1 = x0 + s;
    const float y1 = y0 + s;
    const float arm = s * 0.34f;

    juce::PathStrokeType st (1.45f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

    // Top-right expand corner
    juce::Path tr;
    tr.startNewSubPath (x1 - arm, y0);
    tr.lineTo (x1, y0);
    tr.lineTo (x1, y0 + arm);
    g.strokePath (tr, st);

    // Bottom-left expand corner
    juce::Path bl;
    bl.startNewSubPath (x0, y1 - arm);
    bl.lineTo (x0, y1);
    bl.lineTo (x0 + arm, y1);
    g.strokePath (bl, st);

    // Diagonal resize line
    g.drawLine (x0 + s * 0.16f, y1 - s * 0.16f, x1 - s * 0.16f, y0 + s * 0.16f, 1.35f);
}

inline void drawOscilloscope (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float w = std::min (r.getWidth(), r.getHeight()) * 0.78f;
    const float h = w * 0.68f;
    const float x0 = r.getCentreX() - w * 0.5f;
    const float y0 = r.getCentreY() - h * 0.5f;
    const float cy = r.getCentreY();

    g.drawRoundedRectangle (x0, y0, w, h, 1.8f, 1.15f);

    juce::Path trace;
    trace.startNewSubPath (x0 + w * 0.10f, cy);
    trace.lineTo (x0 + w * 0.28f, cy);
    trace.lineTo (x0 + w * 0.40f, cy - h * 0.34f);
    trace.lineTo (x0 + w * 0.56f, cy + h * 0.34f);
    trace.lineTo (x0 + w * 0.72f, cy - h * 0.18f);
    trace.lineTo (x0 + w * 0.90f, cy);
    g.strokePath (trace, juce::PathStrokeType (1.35f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

inline void drawMixerGrid2x8 (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float w = std::min (r.getWidth(), r.getHeight()) * 0.84f;
    const float h = w * 0.70f;
    const float x0 = r.getCentreX() - w * 0.5f;
    const float y0 = r.getCentreY() - h * 0.5f;
    const float gapX = 1.6f;
    const float gapY = 2.0f;
    const float cellW = (w - gapX * 3.0f) / 4.0f;
    const float cellH = (h - gapY) / 2.0f;

    for (int row = 0; row < 2; ++row)
        for (int c = 0; c < 4; ++c)
            g.fillRoundedRectangle (x0 + static_cast<float> (c) * (cellW + gapX),
                                    y0 + static_cast<float> (row) * (cellH + gapY),
                                    cellW, cellH, 1.0f);
}

inline void drawChannelStripIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float w = std::min (r.getWidth(), r.getHeight()) * 0.72f;
    const float h = w * 0.96f;
    const float x0 = r.getCentreX() - w * 0.5f;
    const float y0 = r.getCentreY() - h * 0.5f;

    g.drawRoundedRectangle (x0, y0, w, h, 1.8f, 1.25f);
    const float kr = w * 0.20f;
    g.drawEllipse (r.getCentreX() - kr, y0 + h * 0.16f, kr * 2.0f, kr * 2.0f, 1.2f);
    const float fx = r.getCentreX();
    g.drawLine (fx, y0 + h * 0.50f, fx, y0 + h * 0.88f, 1.25f);
    g.fillRoundedRectangle (fx - w * 0.24f, y0 + h * 0.62f, w * 0.48f, 2.6f, 0.9f);
}

inline void drawOpenChannelStrip (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float s = std::min (r.getWidth(), r.getHeight()) * 0.68f;
    const float x0 = r.getCentreX() - s * 0.5f;
    const float y0 = r.getCentreY() - s * 0.5f;

    // Two mini rotary/fader bars + subtle focus corner
    g.drawLine (x0 + s * 0.25f, y0 + s * 0.12f, x0 + s * 0.25f, y0 + s * 0.88f, 1.3f);
    g.fillRoundedRectangle (x0 + s * 0.08f, y0 + s * 0.30f, s * 0.34f, 2.5f, 0.9f);

    g.drawLine (x0 + s * 0.72f, y0 + s * 0.12f, x0 + s * 0.72f, y0 + s * 0.88f, 1.3f);
    g.fillRoundedRectangle (x0 + s * 0.55f, y0 + s * 0.56f, s * 0.34f, 2.5f, 0.9f);
}

inline void drawDrumBussIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float w = std::min (r.getWidth(), r.getHeight()) * 0.78f;
    const float h = w * 0.74f;
    const float x0 = r.getCentreX() - w * 0.5f;
    const float y0 = r.getCentreY() - h * 0.5f;
    g.drawRoundedRectangle (x0, y0, w, h, 1.8f, 1.2f);
    // Compact VU needle arc inside mini bus chassis
    const float cx = r.getCentreX();
    const float by = y0 + h * 0.78f;
    juce::Path arc;
    arc.addCentredArc (cx, by, w * 0.34f, h * 0.44f, 0.0f, -0.95f, 0.95f, true);
    g.strokePath (arc, juce::PathStrokeType (1.15f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.drawLine (cx, by, cx + w * 0.18f, y0 + h * 0.30f, 1.3f);
}

inline void drawSpaceRoomIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    const float rad = std::min (r.getWidth(), r.getHeight()) * 0.42f;
    // Source dot + expanding concentric room reflection arcs
    g.fillEllipse (cx - rad * 0.85f, cy - 1.6f, 3.2f, 3.2f);
    juce::PathStrokeType st (1.25f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    const float radii[3] = { rad * 0.58f, rad * 1.02f, rad * 1.46f };
    for (int i = 0; i < 3; ++i)
    {
        juce::Path arc;
        arc.addCentredArc (cx - rad * 0.65f, cy, radii[i], radii[i], 0.0f, 0.72f, 2.42f, true);
        g.strokePath (arc, st);
    }
}

inline void drawMacroIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float s = std::min (r.getWidth(), r.getHeight()) * 0.78f;
    const float x0 = r.getCentreX() - s * 0.5f;
    const float y0 = r.getCentreY() - s * 0.5f;
    const float rad = s * 0.19f;
    const float xs[2] = { x0 + s * 0.26f, x0 + s * 0.74f };
    const float ys[2] = { y0 + s * 0.26f, y0 + s * 0.74f };
    for (int iy = 0; iy < 2; ++iy)
    {
        for (int ix = 0; ix < 2; ++ix)
        {
            g.drawEllipse (xs[ix] - rad, ys[iy] - rad, rad * 2.0f, rad * 2.0f, 1.2f);
            g.drawLine (xs[ix], ys[iy], xs[ix] + rad * 0.65f, ys[iy] - rad * 0.65f, 1.15f);
        }
    }
}

inline void drawMusicKeyIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float s = std::min (r.getWidth(), r.getHeight()) * 0.76f;
    const float x0 = r.getCentreX() - s * 0.45f;
    const float y0 = r.getCentreY() - s * 0.50f;
    g.fillEllipse (x0, y0 + s * 0.62f, s * 0.36f, s * 0.28f);
    g.drawLine (x0 + s * 0.32f, y0 + s * 0.74f, x0 + s * 0.32f, y0 + s * 0.12f, 1.35f);
    juce::Path flag;
    flag.startNewSubPath (x0 + s * 0.32f, y0 + s * 0.12f);
    flag.lineTo (x0 + s * 0.82f, y0 + s * 0.28f);
    flag.lineTo (x0 + s * 0.82f, y0 + s * 0.48f);
    g.strokePath (flag, juce::PathStrokeType (1.35f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

inline void drawResetIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    const float rad = std::min (r.getWidth(), r.getHeight()) * 0.34f;
    juce::Path arc;
    arc.addCentredArc (cx, cy, rad, rad, 0.0f, 0.55f, juce::MathConstants<float>::twoPi - 0.35f, true);
    g.strokePath (arc, juce::PathStrokeType (1.35f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    // Small arrow head at top-right
    juce::Path head;
    const float ax = cx + std::sin (0.55f) * rad;
    const float ay = cy - std::cos (0.55f) * rad;
    head.startNewSubPath (ax - 3.2f, ay - 0.5f);
    head.lineTo (ax + 0.8f, ay + 0.4f);
    head.lineTo (ax - 0.8f, ay - 3.4f);
    g.strokePath (head, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

inline void drawReverseIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float s = std::min (r.getWidth(), r.getHeight()) * 0.72f;
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    // Vertical bar on left + left-pointing triangle
    g.drawLine (cx - s * 0.44f, cy - s * 0.38f, cx - s * 0.44f, cy + s * 0.38f, 1.5f);
    juce::Path tri;
    tri.addTriangle (cx - s * 0.28f, cy,
                     cx + s * 0.42f, cy - s * 0.40f,
                     cx + s * 0.42f, cy + s * 0.40f);
    g.fillPath (tri);
}

inline void drawPhaseInvertIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float rad = std::min (r.getWidth(), r.getHeight()) * 0.33f;
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    g.drawEllipse (cx - rad, cy - rad, rad * 2.0f, rad * 2.0f, 1.35f);
    g.drawLine (cx - rad * 1.15f, cy + rad * 1.15f, cx + rad * 1.15f, cy - rad * 1.15f, 1.35f);
}

inline void drawChromaticIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float w = std::min (r.getWidth(), r.getHeight()) * 0.82f;
    const float h = w * 0.68f;
    const float x0 = r.getCentreX() - w * 0.5f;
    const float y0 = r.getCentreY() - h * 0.5f;
    g.drawRoundedRectangle (x0, y0, w, h, 1.5f, 1.2f);
    // 2 vertical dividers (3 white keys) + 2 filled black keys
    g.drawLine (x0 + w * 0.333f, y0 + h * 0.55f, x0 + w * 0.333f, y0 + h, 1.0f);
    g.drawLine (x0 + w * 0.666f, y0 + h * 0.55f, x0 + w * 0.666f, y0 + h, 1.0f);
    g.fillRect (x0 + w * 0.24f, y0 + 0.8f, w * 0.19f, h * 0.54f);
    g.fillRect (x0 + w * 0.58f, y0 + 0.8f, w * 0.19f, h * 0.54f);
}

} // namespace icons

/**
 * Shared BANK A / BANK B tab renderer with differentiated M (Mute) and S (Solo) micro-badges,
 * keeping KIT and MIXER views visually coherent.
 */
inline void drawBankTabContent (juce::Graphics& g,
                                juce::Rectangle<int> bounds,
                                const juce::String& label,
                                bool isOn,
                                bool dimmedText,
                                bool hasMute,
                                bool hasSolo)
{
    const int badgeSize = 12;
    const int badgeGap  = 2;
    const int numBadges = (hasMute ? 1 : 0) + (hasSolo ? 1 : 0);
    const int badgesW   = numBadges > 0 ? (numBadges * badgeSize + (numBadges - 1) * badgeGap + 5) : 0;

    const auto textCol = isOn ? Palette::bgDeep
                              : (dimmedText ? Palette::textMuted : Palette::textSecondary);
    g.setColour (textCol);
    g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
    g.drawText (label,
                bounds.withTrimmedLeft (4).withTrimmedRight (badgesW > 0 ? badgesW + 2 : 4),
                juce::Justification::centred,
                true);

    if (numBadges > 0)
    {
        float dx = static_cast<float> (bounds.getRight() - 4);
        const float by = static_cast<float> (bounds.getCentreY()) - static_cast<float> (badgeSize) * 0.5f;

        auto drawBadge = [&] (const char* letter, juce::Colour bgCol)
        {
            dx -= static_cast<float> (badgeSize);
            const juce::Rectangle<float> br (dx, by, static_cast<float> (badgeSize), static_cast<float> (badgeSize));
            g.setColour (isOn ? Palette::bgDeep.withAlpha (0.88f) : bgCol);
            g.fillRoundedRectangle (br, 3.0f);
            g.setColour (isOn ? bgCol : Palette::bgDeep);
            g.setFont (juce::FontOptions (8.4f, juce::Font::bold));
            g.drawText (letter, br, juce::Justification::centred, false);
            dx -= static_cast<float> (badgeGap);
        };

        if (hasSolo)
            drawBadge ("S", Palette::ledAmber);
        if (hasMute)
            drawBadge ("M", Palette::ledRed);
    }
}

} // namespace reza::ui
