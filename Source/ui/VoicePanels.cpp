#include "VoicePanels.h"

#include "../RezaSculptUi.h"
#include "../RezaSynUi.h"
#include "../dsp/GearVisibility.h"
#include "../dsp/SampleLayer.h"

#include <algorithm>
#include <cmath>

namespace reza::ui
{

namespace
{
juce::String signedPercent (float v)
{
    const int r = static_cast<int> (std::lround (v));
    if (r == 0)
        return "0%";
    return (r > 0 ? "+" : "") + juce::String (r) + "%";
}

juce::String compactHz (float hz)
{
    if (hz >= 1000.0f)
        return juce::String (hz * 0.001f, hz >= 10000.0f ? 1 : 2) + " kHz";
    return juce::String (static_cast<int> (std::lround (hz))) + " Hz";
}

void styleSegment (juce::TextButton& b, juce::Colour onColour)
{
    b.setClickingTogglesState (false);
    b.getProperties().set ("segmentPill", true);
    b.setColour (juce::TextButton::buttonColourId, Palette::bgWell);
    b.setColour (juce::TextButton::buttonOnColourId, onColour);
    b.setColour (juce::TextButton::textColourOffId, Palette::textMuted);
    b.setColour (juce::TextButton::textColourOnId, Palette::bgDeep);
}

void styleToggle (juce::TextButton& b, juce::Colour onColour)
{
    b.setButtonText ("");
    b.setClickingTogglesState (false);
    b.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
    b.setColour (juce::TextButton::buttonOnColourId, onColour);
    b.setColour (juce::TextButton::textColourOffId, Palette::textSecondary);
    b.setColour (juce::TextButton::textColourOnId, Palette::bgDeep);
}

juce::String trimpotHelp (reza::Model model, reza::VoiceParam p)
{
    if (p == reza::VoiceParam::Humanize)
        return "Voice Humanize: organic per-hit micro-drift in pitch, tone and phase (scaled by global HUMANIZE).";
    if (p == reza::VoiceParam::GearVelCurve)
        return "Velocity Curve: 0% (Linear) = natural dynamics; negative softens accents, positive exaggerates ghost notes vs accents.";
    if (p == reza::VoiceParam::GearPitchDepth)
    {
        switch (model)
        {
            case reza::Model::MClub: return "Pitch Sweep Depth (CLUB): intensity of the attack pitch drop into the drum body (100% = default).";
            case reza::Model::MWarm: return "Pitch Sweep Depth (WARM): depth of the bridged-T pitch drop into the body (100% = default).";
            case reza::Model::MSnap: return "Pitch Sweep Depth (SNAP): depth of the bridged-T pitch drop into the body (100% = default).";
            case reza::Model::MPcm: return "Pitch Sweep Depth (PCM): no pitch envelope on a ROM voice.";
            case reza::Model::MReza: return "Mod Range (REZA): scales how far Punch bends body pitch (or Sine PM index).";
            case reza::Model::Count: break;
        }
    }
    if (p == reza::VoiceParam::GearPitchTime)
    {
        switch (model)
        {
            case reza::Model::MClub: return "Pitch Sweep Time (CLUB): how fast the attack sweep settles into the fundamental pitch (100% = default).";
            case reza::Model::MWarm: return "Pitch Sweep Time (WARM): glide length of the pitch drop (also cowbell strike and rimshot flick).";
            case reza::Model::MSnap: return "Pitch Sweep Time (SNAP): glide length of the pitch drop (also cowbell strike and rimshot flick).";
            case reza::Model::MPcm: return "Pitch Sweep Time (PCM): no pitch envelope on a ROM voice.";
            case reza::Model::MReza: return "Mod Time / Rate (REZA): length of the Drop/Rise glide, or speed of Sine and Random.";
            case reza::Model::Count: break;
        }
    }
    if (p == reza::VoiceParam::GearBodyNoise)
        return "Body / Noise Balance: negative = more tonal Body (B), center = Balanced (BAL), positive = more Noise/Click (N). Double-click = Balanced.";
    return {};
}
} // namespace

// ===============================================================================================================
RotaryKnob& VoiceKnobSet::add (juce::Component& parent, std::unique_ptr<RotaryKnob> knob, reza::VoiceParam param)
{
    auto& ref = *knob;
    parent.addAndMakeVisible (ref);
    entries.push_back ({ std::move (knob), param });
    return ref;
}

void VoiceKnobSet::bind (const VoiceKnobBinder& binder)
{
    for (auto& e : entries)
        binder (*e.knob, e.param);
}

void VoiceKnobSet::forEach (const VoiceKnobVisitor& fn)
{
    for (auto& e : entries)
        fn (*e.knob, e.param);
}

void VoiceKnobSet::sync (const reza::ParamBank& bank, int voice, int activeDragParamIndex)
{
    for (auto& e : entries)
    {
        const int idx = reza::voiceParamIndex (voice, e.param);
        if (idx != activeDragParamIndex)
            e.knob->setValue (bank.get (idx), false);
    }
}

void VoiceKnobSet::setAccent (juce::Colour c)
{
    for (auto& e : entries)
        e.knob->setAccentColour (c);
}

// ===============================================================================================================
// SynDeck (REZA)
// ===============================================================================================================
namespace
{
juce::Font deckFont (float px, bool bold = true)
{
    return juce::Font (juce::FontOptions (px, bold ? juce::Font::bold : juce::Font::plain));
}

void drawCurveFrame (juce::Graphics& g, juce::Rectangle<float> r)
{
    g.setColour (Palette::bgWell);
    g.fillRoundedRectangle (r, 4.5f);
    g.setColour (Palette::borderSubtle.withAlpha (0.8f));
    g.drawRoundedRectangle (r.reduced (0.5f), 4.5f, 0.8f);
}
} // namespace

/** Live m(t) of the pitch modulation of the selected mode (RezaSynUi.h `modCurve`). */
class SynDeck::PitchCurve final : public juce::Component
{
public:
    void set (int newMod, float newPitchTimePct)
    {
        if (newMod != mod || std::fabs (newPitchTimePct - pitchTime) > 0.05f)
        {
            mod = newMod;
            pitchTime = newPitchTimePct;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto accent = engineColour (reza::Model::MReza);
        const auto r = getLocalBounds().toFloat();
        drawCurveFrame (g, r);
        const auto p = r.reduced (4.0f, 4.0f);
        const float usable = mod <= 1 ? p.getHeight() - 5.0f : p.getHeight() * synui::modSpan (mod);
        const float baseY = mod == 0 ? p.getBottom() - 3.0f : (mod == 1 ? p.getY() + 3.0f : p.getCentreY());

        g.setColour (Palette::borderBright.withAlpha (0.45f));
        g.drawHorizontalLine (juce::roundToInt (baseY), p.getX(), p.getRight());

        juce::Path curve, fill;
        constexpr int steps = 56;
        for (int i = 0; i <= steps; ++i)
        {
            const float u = static_cast<float> (i) / static_cast<float> (steps);
            const float x = p.getX() + u * p.getWidth();
            const float y = baseY - usable * synui::modCurve (mod, pitchTime, u);
            if (i == 0)
            {
                curve.startNewSubPath (x, y);
                fill.startNewSubPath (x, baseY);
                fill.lineTo (x, y);
            }
            else
            {
                curve.lineTo (x, y);
                fill.lineTo (x, y);
            }
        }
        fill.lineTo (p.getRight(), baseY);
        fill.closeSubPath();
        g.setColour (accent.withAlpha (0.16f));
        g.fillPath (fill);
        g.setColour (accent);
        g.strokePath (curve, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

private:
    int mod = 0;
    float pitchTime = 100.0f;
};

/** Live response of the noise path: the circuit's SVF at the cutoff of Tone and the Q of Reso (`noiseResponseDb`). */
class SynDeck::FilterCurve final : public juce::Component
{
public:
    void set (int newVoice, int newMode, float newTone, float newReso)
    {
        if (newVoice != voice || newMode != mode || std::fabs (newTone - tone) > 0.05f || std::fabs (newReso - reso) > 0.05f)
        {
            voice = newVoice;
            mode = newMode;
            tone = newTone;
            reso = newReso;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto accent = synNoiseColour();
        const auto r = getLocalBounds().toFloat();
        drawCurveFrame (g, r);
        const auto p = r.reduced (4.0f, 4.0f);
        const auto st = synui::noiseFilterSettings (synui::profileForSlot (voice), tone, reso);

        // Cutoff marker
        const float u0 = std::log (st.cutHz / synui::kCurveMinHz) / std::log (synui::kCurveMaxHz / synui::kCurveMinHz);
        g.setColour (Palette::borderBright.withAlpha (0.45f));
        g.drawVerticalLine (juce::roundToInt (p.getX() + std::clamp (u0, 0.0f, 1.0f) * p.getWidth()), p.getY(), p.getBottom());

        juce::Path curve, fill;
        constexpr int steps = 64;
        for (int i = 0; i <= steps; ++i)
        {
            const float u = static_cast<float> (i) / static_cast<float> (steps);
            const float db = synui::noiseResponseDb (mode, st.cutHz, st.q, synui::curveHz (u), synui::kCurveSampleRate);
            const float x = p.getX() + u * p.getWidth();
            const float y = p.getBottom() - synui::curveNormY (db) * p.getHeight();
            if (i == 0)
            {
                curve.startNewSubPath (x, y);
                fill.startNewSubPath (x, p.getBottom());
                fill.lineTo (x, y);
            }
            else
            {
                curve.lineTo (x, y);
                fill.lineTo (x, y);
            }
        }
        fill.lineTo (p.getRight(), p.getBottom());
        fill.closeSubPath();
        g.setColour (accent.withAlpha (0.16f));
        g.fillPath (fill);
        g.setColour (accent);
        g.strokePath (curve, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

private:
    int voice = 0;
    int mode = 1;
    float tone = 50.0f;
    float reso = 0.0f;
};

SynDeck::SynDeck()
    : waveSeg ({ "SIN", "TRI", "SAW" }, engineColour (reza::Model::MReza)),
      modSeg ({ "DROP", "RISE", "SINE", "RND" }, engineColour (reza::Model::MReza)),
      filterSeg ({ "LP", "BP", "HP" }, synNoiseColour()),
      gateBtn ({ "GATE" }, synNoiseColour(), true)
{
    using VP = reza::VoiceParam;
    pitchCurve = std::make_unique<PitchCurve>();
    filterCurve = std::make_unique<FilterCurve>();
    addAndMakeVisible (*pitchCurve);
    addAndMakeVisible (*filterCurve);

    const auto violet = engineColour (reza::Model::MReza);
    const auto cyan = synNoiseColour();

    // Mini dials (cap radius 13 px) and, for the compact deck, the same parameters as pills
    timeDial = &knobs.add (*this, std::make_unique<RotaryKnob> ("Time", 25.0f, 250.0f, 100.0f, false, true), VP::GearPitchTime);
    resoDial = &knobs.add (*this, std::make_unique<RotaryKnob> ("Reso",  0.0f, 100.0f,   0.0f, false, true), VP::SynNoiseReso);
    timePill = &knobs.add (*this, std::make_unique<RotaryKnob> ("Time", 25.0f, 250.0f, 100.0f, false, true), VP::GearPitchTime);
    resoPill = &knobs.add (*this, std::make_unique<RotaryKnob> ("Reso",  0.0f, 100.0f,   0.0f, false, true), VP::SynNoiseReso);
    faderV   = &knobs.add (*this, std::make_unique<RotaryKnob> ("Body/Noise", -100.0f, 100.0f, 0.0f, true, true), VP::GearBodyNoise);
    faderH   = &knobs.add (*this, std::make_unique<RotaryKnob> ("Body/Noise", -100.0f, 100.0f, 0.0f, true, true), VP::GearBodyNoise);

    for (auto* k : { timeDial, timePill }) k->setAccentColour (violet);
    for (auto* k : { resoDial, resoPill }) k->setAccentColour (cyan);
    for (auto* k : { timeDial, resoDial })
        k->setMiniCap (13.0f);
    for (auto* k : { timePill, resoPill })
        k->setPillMode (true);
    timePill->setPillText ("TIME");
    resoPill->setPillText ("RESO");
    faderV->setFaderStyle (RotaryKnob::FaderStyle::Vertical);
    faderH->setFaderStyle (RotaryKnob::FaderStyle::Horizontal);
    faderV->setAccentColour (violet);
    faderH->setAccentColour (violet);
    for (auto* k : { faderV, faderH })
    {
        k->setValueFormatter ([] (float v) { return juce::String (synui::bodyNoiseText (v)); });
        k->setNumericUnitKind (reza::NumericUnitKind::BodyNoise);
        k->setTooltip ("BODY <> NOISE: balance between the tonal body and the filtered noise (constant power). Double-click = centre");
    }
    resoDial->setTooltip ("RESO: resonance of the noise filter (0 = the Q of the family profile)");
    resoPill->setTooltip (resoDial->getTooltip());

    const auto timeFormatter = [this] (float pct)
    {
        const auto& prof = synui::profileForSlot (voice);
        if (synui::modIsTime (modIdx))
        {
            const float ms = synui::glideMs (prof, pct);
            return juce::String (ms, ms < 10.0f ? 1 : 0) + " ms";
        }
        const float hz = synui::modRateHz (prof, pct);
        return hz < 10.0f ? juce::String (hz, 1) + " Hz" : compactHz (hz);
    };
    timeDial->setValueFormatter (timeFormatter);
    timePill->setValueFormatter (timeFormatter);
    refreshTimeTexts();

    addAndMakeVisible (waveSeg);
    addAndMakeVisible (modSeg);
    addAndMakeVisible (filterSeg);
    addAndMakeVisible (gateBtn);
    waveSeg.setTooltip ("Wave of the body: sine, triangle or saw (same level)");
    modSeg.setTooltip ("Pitch modulation of the body: Drop (falls), Rise (climbs), Sine (vibrato / PM) or Random");
    filterSeg.setTooltip ("Filter of the noise: low-pass, band-pass or high-pass");
    gateBtn.setTooltip ("GATE: hold the noise at full level and close it in 3 ms (off = the envelope of the family profile)");

    waveSeg.onSelect   = [this] (int i) { if (onChoiceChange) onChoiceChange (VP::SynWave, static_cast<float> (i)); };
    modSeg.onSelect    = [this] (int i) { if (onChoiceChange) onChoiceChange (VP::SynMod, static_cast<float> (i)); };
    filterSeg.onSelect = [this] (int i) { if (onChoiceChange) onChoiceChange (VP::SynNoiseFilter, static_cast<float> (i)); };
    gateBtn.onSelect   = [this] (int i) { if (onChoiceChange) onChoiceChange (VP::SynNoiseGate, static_cast<float> (i)); };

    applyCompact (false);
}

SynDeck::~SynDeck() = default;

void SynDeck::refreshTimeTexts()
{
    const bool time = synui::modIsTime (modIdx);
    for (auto* k : { timeDial, timePill })
        k->setLabel (synui::timeLabel (modIdx));
    timePill->setPillText (time ? "TIME" : "RATE");
    timeDial->setTooltip (time ? "Mod Time: length of the Drop / Rise glide (100% = family default)"
                               : "Mod Rate: speed of Sine / Random (higher % = slower rate)");
    timePill->setTooltip (timeDial->getTooltip());
}

void SynDeck::syncFromBank (const reza::ParamBank& bank, int newVoice, int activeDragParamIndex)
{
    using VP = reza::VoiceParam;
    voice = newVoice;
    knobs.sync (bank, newVoice, activeDragParamIndex);

    const int wave = static_cast<int> (std::lround (bank.getVoice (newVoice, VP::SynWave)));
    const int mod = static_cast<int> (std::lround (bank.getVoice (newVoice, VP::SynMod)));
    const int filt = static_cast<int> (std::lround (bank.getVoice (newVoice, VP::SynNoiseFilter)));
    const bool gate = bank.getVoice (newVoice, VP::SynNoiseGate) >= 0.5f;
    pitchTimePct = bank.getVoice (newVoice, VP::GearPitchTime);

    waveSeg.setIndex (wave);
    modSeg.setIndex (mod);
    filterSeg.setIndex (filt);
    gateBtn.setIndex (gate ? 1 : 0);

    if (mod != modIdx)
    {
        modIdx = mod;
        refreshTimeTexts();
    }
    // The envelope badge follows the gate and, when the voice changes, the profile of the family (CLAP)
    const bool badgeChanged = gate != gateOn || newVoice != badgeVoice;
    gateOn = gate;
    badgeVoice = newVoice;
    if (badgeChanged)
        repaint (envBadge.toNearestInt());

    pitchCurve->set (mod, pitchTimePct);
    filterCurve->set (newVoice, filt, bank.getVoice (newVoice, VP::Tone), bank.getVoice (newVoice, VP::SynNoiseReso));
    timeDial->repaint();
    timePill->repaint();
}

void SynDeck::applyCompact (bool shouldBeCompact)
{
    compact = shouldBeCompact;
    timeDial->setVisible (! compact);
    resoDial->setVisible (! compact);
    faderV->setVisible (! compact);
    timePill->setVisible (compact);
    resoPill->setVisible (compact);
    faderH->setVisible (compact);
    pitchCurve->setVisible (! compact);
    filterCurve->setVisible (! compact);
    modSeg.setLabels (compact ? std::initializer_list<const char*> { "DRP", "RIS", "SIN", "RND" }
                              : std::initializer_list<const char*> { "DROP", "RISE", "SINE", "RND" });
    waveSeg.setFontSize (compact ? 7.4f : 7.8f);
    modSeg.setFontSize (compact ? 7.2f : 7.6f);
    filterSeg.setFontSize (compact ? 7.4f : 7.8f);
    gateBtn.setFontSize (compact ? 7.4f : 7.8f);
}

void SynDeck::resized()
{
    const auto r = getLocalBounds().toFloat();
    const bool shouldBeCompact = synui::useCompactDeck (getWidth());
    if (shouldBeCompact != compact)
        applyCompact (shouldBeCompact);
    if (compact)
        layoutCompact (r.toNearestInt());
    else
        layoutNormal (r.toNearestInt());
}

void SynDeck::layoutNormal (juce::Rectangle<int> r)
{
    const int faderW = 48, gap = 6;
    const int sideW = (r.getWidth() - faderW - gap * 2) / 2;
    const juce::Rectangle<int> body (r.getX(), r.getY(), sideW, r.getHeight());
    const juce::Rectangle<int> mix (body.getRight() + gap, r.getY(), faderW, r.getHeight());
    const juce::Rectangle<int> noise (mix.getRight() + gap, r.getY(), r.getRight() - (mix.getRight() + gap), r.getHeight());
    bodyBox = body.toFloat();
    mixBox = mix.toFloat();
    noiseBox = noise.toFloat();
    bodyRow = noiseRow = fadeRow = {};

    constexpr int kKnobW = 52;

    {   // BODY card
        auto in = body.reduced (6, 5);
        auto top = in.removeFromTop (16);
        waveSeg.setBounds (top.removeFromRight (102));
        in.removeFromTop (4);
        auto knobCol = in.removeFromRight (kKnobW);
        in.removeFromRight (4);
        modSeg.setBounds (in.removeFromTop (16));
        in.removeFromTop (4);
        pitchCurve->setBounds (in);
        timeDial->setBounds (knobCol);
    }

    faderV->setBounds (mix);

    {   // NOISE card
        auto in = noise.reduced (6, 5);
        auto top = in.removeFromTop (16);
        envBadge = top.removeFromRight (34).reduced (0, 1).toFloat();
        in.removeFromTop (4);
        auto knobCol = in.removeFromRight (kKnobW);
        in.removeFromRight (4);
        auto row = in.removeFromTop (16);
        gateBtn.setBounds (row.removeFromRight (42));
        row.removeFromRight (4);
        filterSeg.setBounds (row);
        in.removeFromTop (4);
        filterCurve->setBounds (in);
        resoDial->setBounds (knobCol);
    }
}

void SynDeck::layoutCompact (juce::Rectangle<int> r)
{
    bodyBox = noiseBox = mixBox = {};

    {   // Row 1: BODY (38 px)
        const auto box = r.removeFromTop (38);
        bodyRow = box.toFloat();
        auto in = box.reduced (5, 4);
        auto top = in.removeFromTop (14);
        waveSeg.setBounds (top.removeFromRight (92));
        in.removeFromTop (3);
        timePill->setBounds (in.removeFromRight (76));
        in.removeFromRight (4);
        modSeg.setBounds (in);
    }
    r.removeFromTop (4);

    {   // Row 2: NOISE (34 px)
        const auto box = r.removeFromTop (34);
        noiseRow = box.toFloat();
        auto in = box.reduced (5, 4);
        auto top = in.removeFromTop (11);
        envBadge = top.removeFromRight (50).toFloat();
        in.removeFromTop (2);
        resoPill->setBounds (in.removeFromRight (74));
        in.removeFromRight (4);
        gateBtn.setBounds (in.removeFromRight (38));
        in.removeFromRight (4);
        filterSeg.setBounds (in);
    }
    r.removeFromTop (4);

    fadeRow = r.toFloat();
    faderH->setBounds (r);
}

void SynDeck::paint (juce::Graphics& g)
{
    const auto violet = engineColour (reza::Model::MReza);
    const auto cyan = synNoiseColour();
    const auto& prof = synui::profileForSlot (voice);
    const juce::String env (synui::envLabel (prof, gateOn));

    const auto card = [&] (juce::Rectangle<float> box, juce::Colour col, float radius, float alpha)
    {
        g.setColour (Palette::bgModule.withAlpha (alpha));
        g.fillRoundedRectangle (box, radius);
        g.setColour (col.withAlpha (0.42f));
        g.drawRoundedRectangle (box.reduced (0.5f), radius, 1.0f);
    };
    const auto title = [&] (juce::Rectangle<float> row, juce::Colour col, const char* text, float font, float dot, float textW)
    {
        g.setColour (col);
        g.fillEllipse (row.getX(), row.getCentreY() - dot * 0.5f, dot, dot);
        g.setFont (deckFont (font));
        g.drawText (text, row.withTrimmedLeft (dot + 3.0f).withWidth (textW), juce::Justification::centredLeft, false);
    };

    if (! compact)
    {
        card (bodyBox, violet, 6.5f, 0.85f);
        card (noiseBox, cyan, 6.5f, 0.85f);
        title (bodyBox.reduced (6.0f, 5.0f).removeFromTop (16.0f), violet, "BODY", 8.8f, 5.0f, 40.0f);
        title (noiseBox.reduced (6.0f, 5.0f).removeFromTop (16.0f), cyan, "NOISE", 8.8f, 5.0f, 46.0f);

        g.setColour (Palette::bgWell);
        g.fillRoundedRectangle (envBadge, 3.0f);
        g.setColour (Palette::borderSubtle);
        g.drawRoundedRectangle (envBadge, 3.0f, 0.7f);
        g.setColour (Palette::textMuted);
        g.setFont (deckFont (8.0f));
        g.drawText (env, envBadge, juce::Justification::centred, false);
    }
    else
    {
        card (bodyRow, violet, 6.0f, 0.88f);
        card (noiseRow, cyan, 6.0f, 0.88f);
        title (bodyRow.reduced (5.0f, 4.0f).removeFromTop (14.0f), violet, "BODY", 8.0f, 4.2f, 36.0f);
        title (noiseRow.reduced (5.0f, 4.0f).removeFromTop (11.0f), cyan, "NOISE", 8.0f, 4.2f, 42.0f);
        g.setColour (Palette::textMuted);
        g.setFont (deckFont (7.8f));
        g.drawText ("ENV: " + env, envBadge, juce::Justification::centredRight, false);
    }
}

// ===============================================================================================================
EnginePanel::EnginePanel (std::function<juce::String (float)> tuneFormatter)
{
    addAndMakeVisible (scope);
    addChildComponent (deck);

    using VP = reza::VoiceParam;
    auto& tune   = knobs.add (*this, std::make_unique<RotaryKnob> ("Tune",   -12.0f,  12.0f,  0.0f, true,  false), VP::Tune);
    auto& decay  = knobs.add (*this, std::make_unique<RotaryKnob> ("Decay",    0.0f, 100.0f, 50.0f, false, false), VP::Decay);
    auto& tone   = knobs.add (*this, std::make_unique<RotaryKnob> ("Tone",     0.0f, 100.0f, 50.0f, false, false), VP::Tone);
    auto& punch  = knobs.add (*this, std::make_unique<RotaryKnob> ("Punch",    0.0f, 100.0f, 50.0f, false, false), VP::Punch);
    auto& drive  = knobs.add (*this, std::make_unique<RotaryKnob> ("Drive",    0.0f, 100.0f,  0.0f, false, false), VP::Drive);
    auto& filter = knobs.add (*this, std::make_unique<RotaryKnob> ("Filter", -100.0f, 100.0f, 0.0f, true,  false), VP::Filter);

    for (auto* k : { &tune, &decay, &tone, &punch, &drive, &filter })
        k->setCcBadgeAside (true); // the CC strip would cost 11 px of dial at the default size

    tune.setValueFormatter (std::move (tuneFormatter));
    tune.setNumericUnitKind (reza::NumericUnitKind::Semitones);
    filter.setValueFormatter ([] (float f) { return formatFilterReadout (f); });
    filter.setNumericUnitKind (reza::NumericUnitKind::Filter);

    tune.setTooltip ("Tune: pitch of the voice in semitones (shows the note). Double-click = 0, right-click = numeric entry");
    decay.setTooltip ("Decay: length of the hit");
    tone.setTooltip ("Tone: brightness of the engine circuit");
    punch.setTooltip ("Punch: attack emphasis of the engine");
    drive.setTooltip ("Drive: saturation of the voice inside the engine");
    filter.setTooltip ("Filter: bipolar DJ filter (< 0 LPF, 0 = off, > 0 HPF)");

    grid = { &tune, &decay, &tone, &punch, &drive, &filter };

    // Inline micro-bar: the trimpots as pills, in the order of the mock-up
    auto& depth = pills.add (*this, std::make_unique<RotaryKnob> ("Pitch Dep",   0.0f, 200.0f, 100.0f, false, true), VP::GearPitchDepth);
    auto& time  = pills.add (*this, std::make_unique<RotaryKnob> ("Pitch Time", 25.0f, 250.0f, 100.0f, false, true), VP::GearPitchTime);
    auto& body  = pills.add (*this, std::make_unique<RotaryKnob> ("Body/Noise", -100.0f, 100.0f, 0.0f, true,  true), VP::GearBodyNoise);
    auto& vel   = pills.add (*this, std::make_unique<RotaryKnob> ("Vel Curve", -100.0f, 100.0f, 0.0f, true,  true), VP::GearVelCurve);
    auto& hum   = pills.add (*this, std::make_unique<RotaryKnob> ("Humanize",    0.0f, 100.0f, 20.0f, false, true), VP::Humanize);
    pillKnobs = { &depth, &time, &body, &vel, &hum };
    pillParams = { VP::GearPitchDepth, VP::GearPitchTime, VP::GearBodyNoise, VP::GearVelCurve, VP::Humanize };
    for (auto* k : pillKnobs)
    {
        k->setPillMode (true);
        k->setAccentColour (Palette::ledAmber);
    }

    body.setValueFormatter ([] (float v)
    {
        return juce::String (synui::bodyNoiseText (v));
    });
    body.setNumericUnitKind (reza::NumericUnitKind::BodyNoise);
    vel.setValueFormatter ([velPtr = &vel] (float v)
    {
        const int r = static_cast<int> (std::lround (v));
        if (std::abs (r) < 2)
            return juce::String (velPtr->getWidth() >= 115 ? "0% (LIN)" : "0%");
        return (r > 0 ? "+" : "") + juce::String (r) + "%";
    });
}

void EnginePanel::syncFromBank (const reza::ParamBank& bank, int newVoice, int activeDragParamIndex)
{
    knobs.sync (bank, newVoice, activeDragParamIndex);
    pills.sync (bank, newVoice, activeDragParamIndex);

    const auto newModel = bank.getVoiceModel (newVoice);
    if (newModel == reza::Model::MReza)
        deck.syncFromBank (bank, newVoice, activeDragParamIndex);
    if (newModel != model || newVoice != voice)
    {
        const bool modelChanged = newModel != model;
        model = newModel;
        voice = newVoice;
        if (modelChanged)
        {
            applyKnobStyle();
            // Amber on the four classic engines, violet on REZA
            const auto accent = model == reza::Model::MReza ? engineColour (reza::Model::MReza) : Palette::ledAmber;
            for (std::size_t i = 0; i < pillKnobs.size(); ++i)
            {
                pillKnobs[i]->setAccentColour (accent);
                pillKnobs[i]->setTooltip (model == reza::Model::Count ? juce::String() : trimpotHelp (model, pillParams[i]));
            }
        }
        resized();
        repaint();
    }
}

void EnginePanel::setAccent (juce::Colour c)
{
    voiceAccent = c;
    applyKnobStyle();
}

/** The six knobs wear the voice colour; on REZA they wear the violet and the BODY / NOISE dots of the Synth Deck. */
void EnginePanel::applyKnobStyle()
{
    const bool syn = synui::showsSynthDeck (model);
    knobs.setAccent (syn ? engineColour (reza::Model::MReza) : voiceAccent);
    knobs.forEach ([syn] (RotaryKnob& k, reza::VoiceParam p)
    {
        const auto dot = syn ? synui::knobDot (p) : synui::KnobDot::None;
        const auto body = engineColour (reza::Model::MReza);
        const auto noise = synNoiseColour();
        switch (dot)
        {
            case synui::KnobDot::Body:  k.setLabelDots (body); break;
            case synui::KnobDot::Noise: k.setLabelDots (noise); break;
            case synui::KnobDot::Both:  k.setLabelDots (body, noise); break;
            case synui::KnobDot::None:  k.setLabelDots (juce::Colours::transparentBlack); break;
        }
    });
}

bool EnginePanel::isPillShown (reza::VoiceParam param) const
{
    return voice >= 0 && model != reza::Model::Count && sculptui::microPillShown (model, voice, param);
}

void EnginePanel::paint (juce::Graphics& g)
{
    if (microBarBounds.isEmpty())
        return;
    const auto bar = microBarBounds.toFloat();
    g.setColour (Palette::bgWell.withAlpha (0.92f));
    g.fillRoundedRectangle (bar, 6.0f);
    g.setColour (Palette::borderSubtle);
    g.drawRoundedRectangle (bar.reduced (0.5f), 6.0f, 0.9f);
}

void EnginePanel::layoutPills (juce::Rectangle<int> bar)
{
    const bool syn = model == reza::Model::MReza;
    static constexpr const char* kClassicWide[5]   = { "PITCH DEPTH", "PITCH TIME", "BODY / NOISE", "VEL CURVE", "HUMANIZE" };
    static constexpr const char* kClassicMed[5]    = { "SWEEP", "P.TIME", "B/N", "VEL", "HUMAN" };
    static constexpr const char* kClassicNarrow[5] = { "DEP", "TIM", "B/N", "VEL", "HUM" };
    static constexpr const char* kSynWide[5]       = { "MOD RANGE", "", "", "VEL CURVE", "HUMANIZE" };
    static constexpr const char* kSynMed[5]        = { "RANGE", "", "", "VEL", "HUMAN" };
    static constexpr const char* kSynNarrow[5]     = { "RNG", "", "", "VEL", "HUM" };

    std::array<std::size_t, 5> shownIdx {};
    int count = 0;
    for (std::size_t i = 0; i < pillKnobs.size(); ++i)
    {
        const bool acts = isPillShown (pillParams[i]);
        pillKnobs[i]->setVisible (acts);
        if (acts)
            shownIdx[static_cast<std::size_t> (count++)] = i;
    }
    if (count == 0)
        return;

    constexpr int gap = 4;
    auto inner = bar.reduced (4, 3);
    const int pw = (inner.getWidth() - gap * (count - 1)) / count;
    const char* const* names = syn
        ? (pw >= 115 ? kSynWide : (pw >= 72 ? kSynMed : kSynNarrow))
        : (pw >= 115 ? kClassicWide : (pw >= 72 ? kClassicMed : kClassicNarrow));

    for (int i = 0; i < count; ++i)
    {
        const auto idx = shownIdx[static_cast<std::size_t> (i)];
        pillKnobs[idx]->setPillText (names[idx]);
        pillKnobs[idx]->setBounds (inner.getX() + i * (pw + gap), inner.getY(), pw, inner.getHeight());
    }
}

void EnginePanel::resized()
{
    auto area = getLocalBounds();
    const bool syn = synui::showsSynthDeck (model);
    scope.setVisible (! syn);
    deck.setVisible (syn);
    if (syn)
        deck.setBounds (area.removeFromTop (synui::deckHeight (area.getWidth())));
    else
        scope.setBounds (area.removeFromTop (68));
    area.removeFromTop (6);
    microBarBounds = area.removeFromBottom (kMicroBarH);
    area.removeFromBottom (6);
    layoutPills (microBarBounds);

    // 3x2 grid, capped so a large window never creates oversized knobs
    const int kCols = 3, kRows = 2;
    const int kW = std::min (128, area.getWidth() / kCols);
    const int kH = std::min (104, area.getHeight() / kRows);
    const int gx = area.getX() + (area.getWidth() - kW * kCols) / 2;
    const int gy = area.getY() + (area.getHeight() - kH * kRows) / 2;
    for (int i = 0; i < 6; ++i)
        grid[static_cast<std::size_t> (i)]->setBounds (gx + (i % kCols) * kW + 2, gy + (i / kCols) * kH + 1, kW - 4, kH - 2);
}

// ===============================================================================================================
SamplePanel::SamplePanel()
{
    addAndMakeVisible (preview);

    using VP = reza::VoiceParam;
    mixKnob    = &knobs.add (*this, std::make_unique<RotaryKnob> ("Mix",       0.0f, 100.0f,  0.0f, false, true), VP::SampleMix);
    pitchKnob  = &knobs.add (*this, std::make_unique<RotaryKnob> ("Pitch",   -24.0f,  24.0f,  0.0f, true,  true), VP::SamplePitch);
    filterKnob = &knobs.add (*this, std::make_unique<RotaryKnob> ("Filter", -100.0f, 100.0f,  0.0f, true,  true), VP::SampleFilter);
    startKnob  = &knobs.add (*this, std::make_unique<RotaryKnob> ("Start",     0.0f,  90.0f,  0.0f, false, true), VP::SampleStart);
    decayKnob  = &knobs.add (*this, std::make_unique<RotaryKnob> ("Decay",     0.0f, 100.0f, 80.0f, false, true), VP::SampleDecay);

    pitchKnob->setValueFormatter ([] (float st)
    {
        const float clean = (std::fabs (st) < 0.05f) ? 0.0f : st;
        return (clean >= 0.0f ? "+" : "") + juce::String (clean, 1) + " st";
    });
    pitchKnob->setNumericUnitKind (reza::NumericUnitKind::Semitones);
    filterKnob->setValueFormatter ([] (float f) { return formatFilterReadout (f); });
    filterKnob->setNumericUnitKind (reza::NumericUnitKind::Filter);
    mixKnob->setTooltip ("Sample Layer level mixed with the engine (0 = off)");
    pitchKnob->setTooltip ("Sample pitch in semitones");
    filterKnob->setTooltip ("Dedicated bipolar DJ filter for Sample Layer (< 0 LPF, 0 = exact bypass, > 0 HPF)");
    startKnob->setTooltip ("Sample start offset (trims the attack)");
    decayKnob->setTooltip ("Sample decay envelope");

    browseBtn.setTooltip ("Browse WAV or AIFF sample for this voice (or drag & drop onto editor)");
    browseBtn.onClick = [this] { if (onBrowse) onBrowse(); };
    clearBtn.setTooltip ("Unload sample layer for this voice");
    clearBtn.onClick = [this] { if (onClear) onClear(); };

    styleToggle (reverseBtn, Palette::accentCoral);
    styleToggle (phaseBtn, Palette::accentCoral);
    styleToggle (chromaticBtn, Palette::ledAmber);
    reverseBtn.setTooltip ("Reverse sample playback (zero allocs, Start trims from reversed attack)");
    phaseBtn.setTooltip ("Invert sample polarity (Phase \xc3\x98) to align with synthesized drum body");
    chromaticBtn.setTooltip ("Chromatic MIDI Mode: pitch-track incoming MIDI notes around this voice's root note (for sub bass and melodic toms)");
    reverseBtn.onClick   = [this] { if (onToggle) onToggle (reza::VoiceParam::SampleReverse); };
    phaseBtn.onClick     = [this] { if (onToggle) onToggle (reza::VoiceParam::SamplePhaseInvert); };
    chromaticBtn.onClick = [this] { if (onToggle) onToggle (reza::VoiceParam::SampleChromatic); };

    chromRangeBtn.setButtonText (juce::String::fromUTF8 ("\xc2\xb1" "12 st"));
    chromRangeBtn.setTooltip (juce::String::fromUTF8 ("Chromatic MIDI tracking range (\xc2\xb1" "1..24 semitones around voice root note)"));
    chromRangeBtn.setColour (juce::TextButton::buttonColourId, Palette::bgWell);
    chromRangeBtn.setColour (juce::TextButton::textColourOffId, Palette::textPrimary);
    chromRangeBtn.onClick = [this] { if (onChromaticRange) onChromaticRange (chromRangeBtn); };

    for (auto* b : { &browseBtn, &clearBtn, &reverseBtn, &phaseBtn, &chromaticBtn, &chromRangeBtn })
        addAndMakeVisible (*b);
}

void SamplePanel::syncFromBank (const reza::ParamBank& bank, int voice, int activeDragParamIndex,
                                bool hasSample, const std::string& samplePath)
{
    knobs.sync (bank, voice, activeDragParamIndex);

    juce::String fileText;
    if (hasSample)
    {
        fileText = juce::String (reza::formatSampleBadgeLabel (samplePath));
        if (fileText.isEmpty())
            fileText = "Loaded Sample";
    }
    else if (! samplePath.empty())
        fileText = "Missing: " + juce::String (reza::formatSampleBadgeLabel (samplePath));
    else
        fileText = "Drop WAV / AIFF or Browse...";
    if (browseBtn.getButtonText() != fileText)
        browseBtn.setButtonText (fileText);
    clearBtn.setEnabled (hasSample || ! samplePath.empty());

    const auto setToggle = [] (juce::TextButton& b, bool on)
    {
        if (b.getToggleState() != on)
            b.setToggleState (on, juce::dontSendNotification);
    };
    setToggle (reverseBtn, bank.getVoice (voice, reza::VoiceParam::SampleReverse) > 0.5f);
    setToggle (phaseBtn, bank.getVoice (voice, reza::VoiceParam::SamplePhaseInvert) > 0.5f);
    const bool chromOn = bank.getVoice (voice, reza::VoiceParam::SampleChromatic) > 0.5f;
    setToggle (chromaticBtn, chromOn);

    const int chromSt = std::clamp (static_cast<int> (std::lround (
        bank.getVoice (voice, reza::VoiceParam::SampleChromaticRange))), 1, 24);
    const juce::String rangeTxt = juce::String::fromUTF8 ("\xc2\xb1") + juce::String (chromSt) + " st";
    if (chromRangeBtn.getButtonText() != rangeTxt)
        chromRangeBtn.setButtonText (rangeTxt);
    chromRangeBtn.setAlpha (chromOn ? 1.0f : 0.45f);
}

void SamplePanel::resized()
{
    auto area = getLocalBounds();
    preview.setBounds (area.removeFromTop (76));
    area.removeFromTop (6);

    auto fileBar = area.removeFromTop (26);
    clearBtn.setBounds (fileBar.removeFromRight (42));
    fileBar.removeFromRight (6);
    browseBtn.setBounds (fileBar);
    area.removeFromTop (5);

    auto utilBar = area.removeFromTop (24);
    chromRangeBtn.setBounds (utilBar.removeFromRight (54));
    utilBar.removeFromRight (4);
    const int btnGap = 5;
    const int btnW = (utilBar.getWidth() - btnGap * 2) / 3;
    reverseBtn.setBounds (utilBar.removeFromLeft (btnW));
    utilBar.removeFromLeft (btnGap);
    phaseBtn.setBounds (utilBar.removeFromLeft (btnW));
    utilBar.removeFromLeft (btnGap);
    chromaticBtn.setBounds (utilBar);
    area.removeFromTop (4);

    const int rowH = std::min (86, area.getHeight() / 2);
    auto row1 = area.removeFromTop (rowH);
    auto row2 = area.withHeight (rowH);

    const int kW3 = std::min (116, row1.getWidth() / 3);
    const int sx3 = row1.getX() + (row1.getWidth() - kW3 * 3) / 2;
    mixKnob->setBounds    (sx3 + 0 * kW3 + 2, row1.getY(), kW3 - 4, row1.getHeight());
    pitchKnob->setBounds  (sx3 + 1 * kW3 + 2, row1.getY(), kW3 - 4, row1.getHeight());
    filterKnob->setBounds (sx3 + 2 * kW3 + 2, row1.getY(), kW3 - 4, row1.getHeight());

    const int kW2 = std::min (128, row2.getWidth() / 2);
    const int sx2 = row2.getX() + (row2.getWidth() - kW2 * 2) / 2;
    startKnob->setBounds (sx2 + 0 * kW2 + 4, row2.getY(), kW2 - 8, row2.getHeight());
    decayKnob->setBounds (sx2 + 1 * kW2 + 4, row2.getY(), kW2 - 8, row2.getHeight());
}

void SamplePanel::paintOverChildren (juce::Graphics& g)
{
    const auto drawToggle = [&] (const juce::TextButton& btn, const char* txt, auto iconFn)
    {
        const auto b = btn.getBounds();
        const bool on = btn.getToggleState();
        iconFn (g, { static_cast<float> (b.getX() + 6), static_cast<float> (b.getCentreY() - 6), 12.0f, 12.0f },
                on ? Palette::bgDeep : Palette::textSecondary);
        g.setColour (on ? Palette::bgDeep : Palette::textPrimary);
        g.setFont (juce::FontOptions (9.8f, juce::Font::bold));
        g.drawText (juce::String::fromUTF8 (txt), b.withTrimmedLeft (19).withTrimmedRight (4), juce::Justification::centredLeft);
    };
    drawToggle (reverseBtn,   "REV",   icons::drawReverseIcon);
    drawToggle (phaseBtn,     "PHASE", icons::drawPhaseInvertIcon);
    drawToggle (chromaticBtn, "CHROM", icons::drawChromaticIcon);
}

// ===============================================================================================================
/** Mini oscilloscope of the SCULPT tab: live trace of the voice, SCULPT ACTIVE badge and the chain of blocks. */
class SculptPanel::ScopeView final : public juce::Component
{
public:
    void setState (const std::array<bool, 4>& on, int voiceIdx)
    {
        if (on != blocks || voiceIdx != voice)
        {
            blocks = on;
            voice = voiceIdx;
            repaint();
        }
    }

    void setEnabled (bool shouldEnable)
    {
        enabled = shouldEnable;
        repaint();
    }

    void updateSamples (const float* samples, std::size_t count)
    {
        if (! enabled || samples == nullptr || count == 0)
            return;
        const std::size_t n = std::min (count, trace.size());
        // keep the newest samples, right-aligned
        std::copy (trace.begin() + static_cast<std::ptrdiff_t> (n), trace.end(), trace.begin());
        std::copy (samples + (count - n), samples + count, trace.end() - static_cast<std::ptrdiff_t> (n));
        float pk = 0.0f;
        for (const float s : trace)
            pk = std::max (pk, std::fabs (s));
        peak = std::max (pk, peak * 0.9f);
        if (isShowing())
            repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        g.setColour (Palette::bgWell);
        g.fillRoundedRectangle (r, 7.0f);
        g.setColour (Palette::borderSubtle);
        g.drawRoundedRectangle (r.reduced (0.5f), 7.0f, 1.0f);
        g.setColour (Palette::borderSubtle.withAlpha (0.45f));
        for (int i = 1; i < 4; ++i)
            g.drawVerticalLine (static_cast<int> (r.getX() + r.getWidth() * i / 4.0f), r.getY() + 3.0f, r.getBottom() - 3.0f);

        const bool active = blocks[0] || blocks[1] || blocks[2] || blocks[3];
        const auto accent = voiceColour (voice);

        // live trace, normalised to the recent peak
        if (enabled)
        {
            // below the badge / chain row, so the trace never runs over the labels
            const auto traceArea = r.withTrimmedTop (22.0f).reduced (0.0f, 3.0f);
            const float midY = traceArea.getCentreY();
            const float half = traceArea.getHeight() * 0.5f;
            const float amp = (half * 0.9f) / std::max (0.05f, peak);
            juce::Path p;
            const int w = std::max (2, static_cast<int> (r.getWidth()) - 8);
            for (int x = 0; x <= w; ++x)
            {
                const auto idx = static_cast<std::size_t> ((static_cast<float> (x) / static_cast<float> (w)) * (trace.size() - 1));
                const float y = midY - std::clamp (trace[idx] * amp, -half, half);
                if (x == 0) p.startNewSubPath (r.getX() + 4.0f, y);
                else        p.lineTo (r.getX() + 4.0f + static_cast<float> (x), y);
            }
            g.setColour (accent.withAlpha (active ? 0.95f : 0.55f));
            g.strokePath (p, juce::PathStrokeType (1.4f));
        }

        // badge
        const juce::String badge = active ? "SCULPT ACTIVE" : "SCULPT BYPASS";
        const juce::Font badgeFont (juce::FontOptions (8.6f, juce::Font::bold));
        const float bw = juce::GlyphArrangement::getStringWidth (badgeFont, badge) + 12.0f;
        const juce::Rectangle<float> br (r.getX() + 8.0f, r.getY() + 6.0f, bw, 14.0f);
        const auto badgeCol = active ? Palette::accentCoral : Palette::textMuted;
        g.setColour (Palette::bgDeep.withAlpha (0.85f));
        g.fillRoundedRectangle (br, 3.0f);
        g.setColour (badgeCol.withAlpha (0.8f));
        g.drawRoundedRectangle (br, 3.0f, 0.9f);
        g.setFont (badgeFont);
        g.setColour (badgeCol);
        g.drawText (badge, br, juce::Justification::centred);

        // chain, right-aligned: each block lit when it acts
        static const char* const names[4] = { "COLOR", "FILTER ENV", "SNAP", "EXCITE" };
        const juce::Font chainFont (juce::FontOptions (8.4f, juce::Font::bold));
        g.setFont (chainFont);
        const juce::String arrow = juce::String::fromUTF8 (" \xe2\x86\x92 ");
        const float arrowW = juce::GlyphArrangement::getStringWidth (chainFont, arrow);
        float x = r.getRight() - 10.0f;
        for (int i = 3; i >= 0; --i)
        {
            const float w = juce::GlyphArrangement::getStringWidth (chainFont, names[i]);
            x -= w;
            g.setColour (blocks[static_cast<std::size_t> (i)] ? blockColour (i) : Palette::textMuted);
            g.drawText (names[i], juce::Rectangle<float> (x, r.getY() + 6.0f, w + 1.0f, 14.0f), juce::Justification::centredLeft);
            if (i > 0)
            {
                x -= arrowW;
                g.setColour (Palette::textMuted);
                g.drawText (arrow, juce::Rectangle<float> (x, r.getY() + 6.0f, arrowW + 1.0f, 14.0f), juce::Justification::centred);
            }
        }
    }

private:
    std::array<float, 512> trace {};
    std::array<bool, 4> blocks {};
    int voice = 0;
    float peak = 0.0f;
    bool enabled = true;
};

// ===============================================================================================================
/** Live mini-graph of COLOR: the curve of the mode at its Amount (sculptui::colorCurve). */
class SculptPanel::ColorCurveView final : public juce::Component
{
public:
    void setState (int modeIndex, float amountPct, float metalHz)
    {
        if (modeIndex != mode || std::fabs (amountPct - amount) > 0.05f || metalHz != ringHz)
        {
            mode = modeIndex;
            amount = amountPct;
            ringHz = metalHz;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        g.setColour (Palette::bgWell);
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (Palette::borderSubtle);
        g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 0.9f);

        const auto m = static_cast<dsp::SculptColorMode> (std::clamp (mode, 0, dsp::kSculptColorModes - 1));
        juce::String caption, footer;
        switch (m)
        {
            case dsp::SculptColorMode::Sub:   caption = "SUB  <110 Hz";  footer = "Phase-locked body"; break;
            case dsp::SculptColorMode::Fold:  caption = "FOLD  WAVEFOLDER"; footer = "Analog folder, gain matched"; break;
            case dsp::SculptColorMode::Metal: caption = "METAL  RING " + juce::String (static_cast<int> (ringHz)) + " Hz"; footer = "Ring tuned to the family"; break;
            case dsp::SculptColorMode::Bits:  caption = "BITS  " + juce::String (sculptui::colorBitsDepth (amount), 1) + " BIT"; footer = "Vintage DAC grain"; break;
        }

        g.setColour (Palette::textMuted);
        g.setFont (juce::FontOptions (8.8f, juce::Font::bold));
        g.drawText (caption, r.reduced (7.0f, 4.0f).removeFromTop (11.0f), juce::Justification::centredLeft);
        g.setColour (Palette::textSecondary);
        g.setFont (juce::FontOptions (9.0f));
        g.drawText (footer, r.reduced (7.0f, 4.0f).removeFromBottom (11.0f), juce::Justification::centredLeft, true);

        auto plot = r.reduced (8.0f, 4.0f).withTrimmedTop (13.0f).withTrimmedBottom (13.0f);
        if (plot.getHeight() < 6.0f)
            return;

        const bool active = sculptui::colorActive (amount);
        const auto col = blockColour (0);
        const int n = std::max (8, static_cast<int> (plot.getWidth()));
        juce::Path curve;
        const float maxSubDb = 20.0f * std::log10 (1.0f + dsp::VoiceChain::kSubMaxGain);
        for (int i = 0; i <= n; ++i)
        {
            const float t = static_cast<float> (i) / static_cast<float> (n);
            const float v = sculptui::colorCurve (m, amount, t);
            float yNorm; // 0 = bottom, 1 = top
            if (m == dsp::SculptColorMode::Sub)
                yNorm = 0.15f + 0.8f * std::clamp (v / maxSubDb, 0.0f, 1.0f);
            else
                yNorm = 0.5f + 0.45f * std::clamp (v, -1.1f, 1.1f);
            const float px = plot.getX() + t * plot.getWidth();
            const float py = plot.getBottom() - yNorm * plot.getHeight();
            if (i == 0) curve.startNewSubPath (px, py);
            else        curve.lineTo (px, py);
        }

        if (m == dsp::SculptColorMode::Sub)
        {
            juce::Path fill (curve);
            fill.lineTo (plot.getRight(), plot.getBottom());
            fill.lineTo (plot.getX(), plot.getBottom());
            fill.closeSubPath();
            g.setColour (col.withAlpha (active ? 0.18f : 0.06f));
            g.fillPath (fill);
        }
        else
        {
            g.setColour (Palette::borderSubtle.withAlpha (0.6f));
            g.drawHorizontalLine (static_cast<int> (plot.getCentreY()), plot.getX(), plot.getRight());
        }
        g.setColour (active ? col : Palette::textMuted);
        g.strokePath (curve, juce::PathStrokeType (1.5f));
    }

private:
    int mode = 0;
    float amount = 0.0f;
    float ringHz = 35.0f;
};

// ===============================================================================================================
juce::Colour SculptPanel::blockColour (int block) noexcept
{
    switch (block)
    {
        case 0:  return juce::Colour (0xffff5a4e); // COLOR
        case 1:  return Palette::ledAmber;          // FILTER ENV
        case 2:  return juce::Colour (0xff3cc8c8); // SNAP
        default: return juce::Colour (0xffff8a5c); // EXCITE
    }
}

SculptPanel::SculptPanel()
{
    scopeView = std::make_unique<ScopeView>();
    curveView = std::make_unique<ColorCurveView>();
    addAndMakeVisible (*scopeView);
    addAndMakeVisible (*curveView);

    using VP = reza::VoiceParam;
    const auto make = [this] (const char* label, VP p, bool bipolar) -> RotaryKnob&
    {
        const auto& d = reza::kVoiceParamDescs[static_cast<std::size_t> (p)];
        return knobs.add (*this, std::make_unique<RotaryKnob> (label, d.minVal, d.maxVal, d.defaultVal, bipolar, true), p);
    };

    amountKnob   = &make ("Amount", VP::SculptColorAmount, false);
    cutoffKnob   = &make ("Cutoff", VP::SculptCutoff,      false);
    envKnob      = &make ("Env",    VP::SculptEnv,         true);
    resoKnob     = &make ("Reso",   VP::SculptReso,        false);
    snapKnob     = &make ("Snap",   VP::SculptSnap,        false);
    snapFreqKnob = &make ("Freq",   VP::SculptSnapFreq,    false);
    exciterKnob   = &make ("Excite", VP::SculptExcite,      false);
    focusKnob    = &make ("Focus",  VP::SculptFocus,       false);

    for (auto* k : { cutoffKnob, snapFreqKnob, focusKnob })
    {
        k->setLogTaper (true);
        k->setNumericUnitKind (reza::NumericUnitKind::Hertz);
        k->setValueFormatter ([] (float hz) { return compactHz (hz); });
    }
    envKnob->setValueFormatter ([] (float v) { return signedPercent (v); });

    amountKnob->setAccentColour (blockColour (0));
    for (auto* k : { cutoffKnob, envKnob, resoKnob })
        k->setAccentColour (blockColour (1));
    for (auto* k : { snapKnob, snapFreqKnob })
        k->setAccentColour (blockColour (2));
    for (auto* k : { exciterKnob, focusKnob })
        k->setAccentColour (blockColour (3));

    amountKnob->setTooltip ("COLOR Amount: how much of the mode (0 = bypass). Sub adds weight under 110 Hz, Fold an analog wavefolder, "
                            "Metal a ring tuned to the voice family, Bits an old DAC (12 -> 4 bits)");
    cutoffKnob->setTooltip ("FILTER ENV Cutoff: base frequency of the resonant filter (80 Hz - 16 kHz)");
    envKnob->setTooltip ("FILTER ENV Env: envelope depth on the cutoff, up to +/-4 octaves, scaled by velocity");
    resoKnob->setTooltip ("FILTER ENV Reso: resonance (never self-oscillates; the voice always ends clean)");
    snapKnob->setTooltip ("SNAP: all-pass disperser (0 = bypass). Up to ~45% elastic club punch, above that electro / laser zaps");
    snapFreqKnob->setTooltip ("SNAP Freq: centre of the phase dispersion (150 - 1000 Hz)");
    exciterKnob->setTooltip ("EXCITE: parallel harmonic exciter, gain compensated (0 = bypass)");
    focusKnob->setTooltip ("EXCITE Focus: excited band, from warm body (500 Hz) to air (6 kHz)");

    static const char* const colorNames[reza::dsp::kSculptColorModes] = { "SUB", "FOLD", "METAL", "BITS" };
    static const char* const colorTips[reza::dsp::kSculptColorModes] = {
        "COLOR Sub: clean, in-phase weight under 110 Hz",
        "COLOR Fold: analog sine wavefolder, gain matched",
        "COLOR Metal: ring modulation at a frequency tuned to the voice family (35-260 Hz)",
        "COLOR Bits: vintage DAC, 12 -> 4 bits and a 26 -> 8 kHz clock" };
    for (int i = 0; i < reza::dsp::kSculptColorModes; ++i)
    {
        auto& b = colorModeBtns[static_cast<std::size_t> (i)];
        styleSegment (b, blockColour (0));
        b.setButtonText (colorNames[i]);
        b.setTooltip (colorTips[i]);
        b.onClick = [this, i] { if (onChoiceChange) onChoiceChange (reza::VoiceParam::SculptColorMode, static_cast<float> (i)); };
        addAndMakeVisible (b);
    }

    static const char* const filterNames[3] = { "OFF", "LP", "BP" };
    static const char* const filterTips[3] = { "FILTER ENV off (bypass)", "FILTER ENV low-pass", "FILTER ENV band-pass" };
    for (int i = 0; i < 3; ++i)
    {
        auto& b = filterModeBtns[static_cast<std::size_t> (i)];
        styleSegment (b, blockColour (1));
        b.setButtonText (filterNames[i]);
        b.setTooltip (filterTips[i]);
        b.onClick = [this, i] { if (onChoiceChange) onChoiceChange (reza::VoiceParam::SculptFilterMode, static_cast<float> (i)); };
        addAndMakeVisible (b);
    }
}

SculptPanel::~SculptPanel() = default;

void SculptPanel::syncFromBank (const reza::ParamBank& bank, int voice, int activeDragParamIndex)
{
    knobs.sync (bank, voice, activeDragParamIndex);

    using VP = reza::VoiceParam;
    const int colorMode = std::clamp (static_cast<int> (std::lround (bank.getVoice (voice, VP::SculptColorMode))), 0, reza::dsp::kSculptColorModes - 1);
    const int filterMode = std::clamp (static_cast<int> (std::lround (bank.getVoice (voice, VP::SculptFilterMode))), 0, 2);
    for (int i = 0; i < reza::dsp::kSculptColorModes; ++i)
    {
        auto& b = colorModeBtns[static_cast<std::size_t> (i)];
        if (b.getToggleState() != (i == colorMode))
            b.setToggleState (i == colorMode, juce::dontSendNotification);
    }
    for (int i = 0; i < 3; ++i)
    {
        auto& b = filterModeBtns[static_cast<std::size_t> (i)];
        if (b.getToggleState() != (i == filterMode))
            b.setToggleState (i == filterMode, juce::dontSendNotification);
    }

    const float amount = bank.getVoice (voice, VP::SculptColorAmount);
    const std::array<bool, 4> on {
        sculptui::colorActive (amount),
        sculptui::filterActive (static_cast<float> (filterMode)),
        sculptui::snapActive (bank.getVoice (voice, VP::SculptSnap)),
        sculptui::exciteActive (bank.getVoice (voice, VP::SculptExcite)) };

    // Cutoff, Env and Reso do nothing with the filter Off: dim them so the block reads as bypassed
    const float filterAlpha = on[1] ? 1.0f : 0.55f;
    for (auto* k : { cutoffKnob, envKnob, resoKnob })
        if (k->getAlpha() != filterAlpha)
            k->setAlpha (filterAlpha);

    curveView->setState (colorMode, amount, reza::dsp::sculptMetalHz (reza::dsp::sculptFamilyForSlot (voice)));
    scopeView->setState (on, voice);
    if (on != blockOn)
    {
        blockOn = on;
        repaint();
    }
}

void SculptPanel::updateScopeSamples (const float* samples, std::size_t count)
{
    scopeView->updateSamples (samples, count);
}

void SculptPanel::setScopeEnabled (bool shouldEnable)
{
    scopeView->setEnabled (shouldEnable);
}

void SculptPanel::paint (juce::Graphics& g)
{
    static const char* const titles[4] = { "1 \xc2\xb7 COLOR", "2 \xc2\xb7 FILTER ENV", "3 \xc2\xb7 SNAP", "4 \xc2\xb7 EXCITE" };
    static const char* const tags[4] = { nullptr, nullptr, "CLUB \xe2\x86\x92 LASER", "GAIN COMP" };

    for (int i = 0; i < 4; ++i)
    {
        const auto rect = blockRects[static_cast<std::size_t> (i)].toFloat();
        if (rect.isEmpty())
            continue;
        const bool on = blockOn[static_cast<std::size_t> (i)];
        const auto col = blockColour (i);

        g.setColour (Palette::bgRack.interpolatedWith (col, on ? 0.07f : 0.03f));
        g.fillRoundedRectangle (rect, 8.0f);
        g.setColour (col.withAlpha (on ? 0.62f : 0.22f));
        g.drawRoundedRectangle (rect.reduced (0.5f), 8.0f, 1.0f);

        // LED + title
        const float ledX = rect.getX() + 10.0f;
        const float ledY = rect.getY() + 12.0f;
        if (on)
        {
            g.setColour (col.withAlpha (0.30f));
            g.fillEllipse (ledX - 2.5f, ledY - 2.5f, 10.0f, 10.0f);
        }
        g.setColour (on ? col : Palette::textMuted.withAlpha (0.6f));
        g.fillEllipse (ledX, ledY, 5.0f, 5.0f);

        g.setColour (Palette::textPrimary);
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.drawText (juce::String::fromUTF8 (titles[i]),
                    juce::Rectangle<float> (rect.getX() + 20.0f, rect.getY() + 6.0f, 110.0f, 17.0f),
                    juce::Justification::centredLeft);

        if (tags[i] != nullptr)
        {
            const juce::String tag = juce::String::fromUTF8 (tags[i]);
            const juce::Font f (juce::FontOptions (8.4f, juce::Font::bold));
            const float tw = juce::GlyphArrangement::getStringWidth (f, tag) + 10.0f;
            const juce::Rectangle<float> tr (rect.getRight() - 8.0f - tw, rect.getY() + 7.0f, tw, 14.0f);
            g.setColour (Palette::bgWell.withAlpha (0.9f));
            g.fillRoundedRectangle (tr, 3.0f);
            g.setColour (Palette::textMuted);
            g.setFont (f);
            g.drawText (tag, tr, juce::Justification::centred);
        }
    }
}

void SculptPanel::resized()
{
    auto area = getLocalBounds();
    scopeView->setBounds (area.removeFromTop (std::clamp (area.getHeight() / 7, 34, 60)));
    area.removeFromTop (6);

    const int gap = 8;
    const int colW = (area.getWidth() - gap) / 2;
    const int rowH = (area.getHeight() - gap) / 2;
    blockRects[0] = { area.getX(), area.getY(), colW, rowH };
    blockRects[1] = { area.getX() + colW + gap, area.getY(), area.getWidth() - colW - gap, rowH };
    blockRects[2] = { area.getX(), area.getY() + rowH + gap, colW, area.getHeight() - rowH - gap };
    blockRects[3] = { blockRects[1].getX(), blockRects[2].getY(), blockRects[1].getWidth(), blockRects[2].getHeight() };

    const auto header = [] (juce::Rectangle<int> r) { return r.reduced (6, 0).removeFromTop (28).reduced (0, 6); };
    const auto body = [] (juce::Rectangle<int> r) { return r.reduced (6, 4).withTrimmedTop (24); };
    const auto knobCell = [] (juce::Rectangle<int> cell, int maxW, int maxH)
    {
        return cell.withSizeKeepingCentre (std::min (cell.getWidth(), maxW), std::min (cell.getHeight(), maxH));
    };
    constexpr int kKnobW = 76, kKnobH = 92;

    // 1 · COLOR: mode segment (METAL gets extra width so it never clips), Amount and the live curve
    {
        auto h = header (blockRects[0]);
        const int avail = std::max (80, h.getWidth() - 72);
        const int totalW = std::min (144, avail);
        // Proportional weights for SUB, FOLD, METAL, BITS
        constexpr int weights[4] = { 23, 25, 29, 23 };
        auto seg = h.removeFromRight (totalW);
        for (int i = 0; i < reza::dsp::kSculptColorModes; ++i)
        {
            const int w = (i == reza::dsp::kSculptColorModes - 1) ? seg.getWidth() : (totalW * weights[i]) / 100;
            colorModeBtns[static_cast<std::size_t> (i)].setBounds (seg.removeFromLeft (w).reduced (1, 0));
        }

        auto b = body (blockRects[0]);
        auto knobArea = b.removeFromLeft (std::min (kKnobW, b.getWidth() * 2 / 5));
        amountKnob->setBounds (knobCell (knobArea, kKnobW, kKnobH));
        b.removeFromLeft (4);
        curveView->setBounds (b.withSizeKeepingCentre (b.getWidth(), std::min (b.getHeight(), 78)).reduced (0, 2));
    }
    // 2 · FILTER ENV: OFF | LP | BP, Cutoff, Env, Reso
    {
        auto h = header (blockRects[1]);
        const int segW = std::min (28, (h.getWidth() - 100) / 3);
        auto seg = h.removeFromRight (segW * 3);
        for (auto& b : filterModeBtns)
            b.setBounds (seg.removeFromLeft (segW).reduced (1, 0));

        auto b = body (blockRects[1]);
        const int cw = b.getWidth() / 3;
        cutoffKnob->setBounds (knobCell (b.removeFromLeft (cw), kKnobW, kKnobH));
        envKnob->setBounds    (knobCell (b.removeFromLeft (cw), kKnobW, kKnobH));
        resoKnob->setBounds   (knobCell (b, kKnobW, kKnobH));
    }
    // 3 · SNAP and 4 · EXCITE: two knobs each
    {
        auto b = body (blockRects[2]);
        const int cw = b.getWidth() / 2;
        snapKnob->setBounds     (knobCell (b.removeFromLeft (cw), kKnobW, kKnobH));
        snapFreqKnob->setBounds (knobCell (b, kKnobW, kKnobH));
    }
    {
        auto b = body (blockRects[3]);
        const int cw = b.getWidth() / 2;
        exciterKnob->setBounds (knobCell (b.removeFromLeft (cw), kKnobW, kKnobH));
        focusKnob->setBounds  (knobCell (b, kKnobW, kKnobH));
    }
}

} // namespace reza::ui
