#include "RezaWidgets.h"
#include "../RezaSynUi.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace reza::ui
{

namespace
{

juce::String formatUnitTag (NumericUnitKind kind)
{
    switch (kind)
    {
        case NumericUnitKind::Percent:      return "%";
        case NumericUnitKind::Decibels:     return "dB";
        case NumericUnitKind::Semitones:    return "st";
        case NumericUnitKind::Kilohertz:    return "kHz";
        case NumericUnitKind::Hertz:        return "Hz";
        case NumericUnitKind::Milliseconds: return "ms";
        case NumericUnitKind::Pan:          return "L/R";
        case NumericUnitKind::Filter:       return "LP/HP";
        case NumericUnitKind::BodyNoise:    return "B/N";
        case NumericUnitKind::Generic:      break;
    }
    return {};
}

juce::String formatInitialEditValue (float v, NumericUnitKind kind)
{
    if (kind == NumericUnitKind::Decibels && v <= -59.5f)
        return "-inf";
    if (kind == NumericUnitKind::Pan)
    {
        const int r = static_cast<int> (std::lround (v));
        if (r == 0) return "0";
        return (r < 0) ? ("L" + juce::String (-r)) : ("R" + juce::String (r));
    }
    if (std::fabs (v - std::round (v)) < 0.05f)
        return juce::String (static_cast<int> (std::lround (v)));
    return juce::String (v, 1);
}

class NumericEntryOverlay final : public juce::Component,
                                  private juce::TextEditor::Listener,
                                  private juce::ComponentListener
{
public:
    NumericEntryOverlay (juce::Component& host,
                           juce::Rectangle<int> cardBounds,
                           const reza::NumericParamSpec& paramSpec,
                           float currentValue,
                           juce::Colour accent,
                           std::function<void (float)> commitFn)
        : hostComponent (host),
          popupBounds (cardBounds),
          spec (paramSpec),
          accentColour (accent),
          onCommit (std::move (commitFn))
    {
        setInterceptsMouseClicks (true, true);
        setWantsKeyboardFocus (false);
        hostComponent.addComponentListener (this);

        editor.setMultiLine (false);
        editor.setReturnKeyStartsNewLine (false);
        editor.setScrollbarsShown (false);
        editor.setPopupMenuEnabled (false);
        editor.setJustification (juce::Justification::centred);
        editor.setFont (juce::FontOptions (12.5f, juce::Font::bold));
        editor.setColour (juce::TextEditor::backgroundColourId, Palette::bgWell);
        editor.setColour (juce::TextEditor::textColourId, Palette::textPrimary);
        editor.setColour (juce::TextEditor::outlineColourId, Palette::borderBright);
        editor.setColour (juce::TextEditor::focusedOutlineColourId, accentColour);
        editor.setColour (juce::TextEditor::highlightColourId, accentColour.withAlpha (0.32f));
        editor.setText (formatInitialEditValue (currentValue, spec.unitKind), juce::dontSendNotification);
        editor.addListener (this);
        addAndMakeVisible (editor);

        setBounds (hostComponent.getLocalBounds());
        editor.setBounds (popupBounds.getX() + 8, popupBounds.getY() + 21, popupBounds.getWidth() - 16, 23);

        hostComponent.addAndMakeVisible (this);
        toFront (true);

        juce::Component::SafePointer<NumericEntryOverlay> safeSelf (this);
        juce::MessageManager::callAsync ([safeSelf]
        {
            if (safeSelf != nullptr)
            {
                safeSelf->editor.grabKeyboardFocus();
                safeSelf->editor.selectAll();
            }
        });
    }

    ~NumericEntryOverlay() override
    {
        hostComponent.removeComponentListener (this);
        editor.removeListener (this);
    }

    void dismissNow()
    {
        if (dismissed)
            return;
        dismissed = true;
        setVisible (false);
        hostComponent.removeComponentListener (this);
        if (auto* parent = getParentComponent())
            parent->removeChildComponent (this);
        juce::Component::SafePointer<NumericEntryOverlay> safeSelf (this);
        juce::MessageManager::callAsync ([safeSelf]
        {
            delete safeSelf.getComponent();
        });
    }

    void paint (juce::Graphics& g) override
    {
        const auto rf = popupBounds.toFloat();
        g.setColour (Palette::bgDeep.withAlpha (0.28f));
        g.fillRect (getLocalBounds());

        g.setColour (Palette::bgRack);
        g.fillRoundedRectangle (rf, 7.0f);
        g.setColour (invalidFlash ? Palette::ledRed : accentColour.withAlpha (0.85f));
        g.drawRoundedRectangle (rf.reduced (0.5f), 7.0f, 1.3f);

        const juce::String unit = formatUnitTag (spec.unitKind);
        const juce::String title = juce::String (spec.label).toUpperCase()
            + (unit.isNotEmpty() ? (" (" + unit + ")") : "");
        g.setColour (Palette::textSecondary);
        g.setFont (juce::FontOptions (9.8f, juce::Font::bold));
        g.drawText (title,
                    popupBounds.getX() + 8, popupBounds.getY() + 4,
                    popupBounds.getWidth() - 16, 15,
                    juce::Justification::centredLeft, true);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! popupBounds.contains (e.getPosition()))
            dismissNow();
    }

private:
    void textEditorReturnKeyPressed (juce::TextEditor&) override
    {
        const juce::String raw = editor.getText().trim();
        if (raw.isEmpty())
        {
            dismissNow();
            return;
        }

        float parsed = spec.defaultVal;
        if (reza::parseNumericParamInput (raw.toStdString(), spec, parsed))
        {
            if (onCommit)
                onCommit (parsed);
            dismissNow();
        }
        else
        {
            invalidFlash = true;
            editor.selectAll();
            repaint (popupBounds);
        }
    }

    void textEditorEscapeKeyPressed (juce::TextEditor&) override
    {
        dismissNow();
    }

    void textEditorFocusLost (juce::TextEditor&) override
    {
        if (! dismissed)
            dismissNow();
    }

    void componentBeingDeleted (juce::Component& comp) override
    {
        if (&comp == &hostComponent)
        {
            dismissed = true;
            hostComponent.removeComponentListener (this);
            delete this;
        }
    }

    juce::Component& hostComponent;
    juce::Rectangle<int> popupBounds;
    reza::NumericParamSpec spec;
    juce::Colour accentColour;
    std::function<void (float)> onCommit;
    juce::TextEditor editor;
    bool invalidFlash = false;
    bool dismissed = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NumericEntryOverlay)
};

juce::Component::SafePointer<NumericEntryOverlay>& activeNumericOverlay()
{
    static juce::Component::SafePointer<NumericEntryOverlay> active;
    return active;
}

} // namespace

void showNumericEntryPopup (juce::Component& anchor,
                            const reza::NumericParamSpec& spec,
                            float currentValue,
                            juce::Colour accentColour,
                            std::function<void (float)> onCommit)
{
    if (auto* prev = activeNumericOverlay().getComponent())
        prev->dismissNow();

    juce::Component* container = anchor.getTopLevelComponent();
    if (auto* ed = anchor.findParentComponentOfClass<juce::AudioProcessorEditor>())
    {
        if (ed->getNumChildComponents() > 0)
            container = ed->getChildComponent (0);
        else
            container = ed;
    }

    if (container == nullptr || container->getWidth() <= 20 || container->getHeight() <= 20)
        return;

    const auto localInHost = container->getLocalArea (&anchor, anchor.getLocalBounds());
    constexpr int popW = 136;
    constexpr int popH = 52;
    int px = localInHost.getCentreX() - popW / 2;
    int py = localInHost.getCentreY() - popH / 2;
    px = std::clamp (px, 6, std::max (6, container->getWidth() - popW - 6));
    py = std::clamp (py, 6, std::max (6, container->getHeight() - popH - 6));

    auto* overlay = new NumericEntryOverlay (
        *container,
        { px, py, popW, popH },
        spec,
        currentValue,
        accentColour,
        std::move (onCommit));
    activeNumericOverlay() = overlay;
}

// ============================================================================
// RotaryKnob
// ============================================================================

RotaryKnob::RotaryKnob (juce::String labelText,
                        float minVal,
                        float maxVal,
                        float defaultVal,
                        bool isBipolar,
                        bool isCompact)
    : label (std::move (labelText)),
      minValue (minVal),
      maxValue (maxVal),
      defaultValue (std::clamp (defaultVal, minVal, maxVal)),
      value (std::clamp (defaultVal, minVal, maxVal)),
      bipolar (isBipolar),
      compact (isCompact)
{
    setRepaintsOnMouseActivity (true);
}

void RotaryKnob::setValue (float newValue, bool notify)
{
    const float clamped = std::clamp (newValue, minValue, maxValue);
    if (std::fabs (clamped - value) > 1.0e-5f)
    {
        value = clamped;
        repaint();
        if (notify && onValueChange)
            onValueChange (value);
    }
}

void RotaryKnob::setAccentColour (juce::Colour c)
{
    if (accentColour != c)
    {
        accentColour = c;
        repaint();
    }
}

void RotaryKnob::setValueFormatter (std::function<juce::String (float)> fn)
{
    formatter = std::move (fn);
    repaint();
}

void RotaryKnob::setLabel (const juce::String& newLabel)
{
    if (label != newLabel)
    {
        label = newLabel;
        repaint();
    }
}

float RotaryKnob::valueToNorm (float v) const noexcept
{
    if (maxValue <= minValue)
        return 0.0f;
    if (logTaper)
        return std::clamp (std::log (std::max (v, minValue) / minValue) / std::log (maxValue / minValue), 0.0f, 1.0f);
    return std::clamp ((v - minValue) / (maxValue - minValue), 0.0f, 1.0f);
}

float RotaryKnob::normToValue (float n) const noexcept
{
    if (logTaper)
        return minValue * std::pow (maxValue / minValue, std::clamp (n, 0.0f, 1.0f));
    return minValue + std::clamp (n, 0.0f, 1.0f) * (maxValue - minValue);
}

void RotaryKnob::setCcState (const CcKnobState& s)
{
    const bool wasLearning = ccState.learning;
    const bool changed = ! (s == ccState);
    ccState = s;
    if (s.learning && ! wasLearning)
    {
        setWantsKeyboardFocus (true);
        if (isShowing())
            grabKeyboardFocus();
    }
    else if (! s.learning && wasLearning)
        setWantsKeyboardFocus (false);

    if (changed || s.learning)
        repaint();
}

bool RotaryKnob::keyPressed (const juce::KeyPress& key)
{
    if (ccState.learning && key == juce::KeyPress::escapeKey)
    {
        if (onLearnCancel)
            onLearnCancel();
        return true;
    }
    return false;
}

void RotaryKnob::paintPill (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    const bool off = std::fabs (value - defaultValue) > 0.005f;
    const juce::Colour accent = accentColour;

    g.setColour (off ? accent.withAlpha (0.11f) : Palette::bgControl);
    g.fillRoundedRectangle (r, 4.0f);
    if (ccState.learning)
    {
        const float pulse = 0.5f + 0.5f * std::sin (static_cast<float> (juce::Time::getMillisecondCounter() % 100000u) * 0.0075f);
        g.setColour (Palette::accentCoral.withAlpha (0.14f));
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (Palette::accentCoral.withAlpha (0.18f + 0.30f * pulse));
        g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 2.4f);
        g.setColour (Palette::accentCoral);
        g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.2f);
    }
    else
    {
        const bool lit = hovered || dragging;
        g.setColour (lit ? (off ? accent : Palette::borderBright)
                         : (off ? accent.withAlpha (0.48f) : Palette::borderSubtle.withAlpha (0.75f)));
        g.drawRoundedRectangle (r.reduced (0.4f), 4.0f, 0.8f);
    }

    // Thin value bar along the bottom edge (centre-out for bipolar)
    const float trackX = r.getX() + 4.0f;
    const float trackW = r.getWidth() - 8.0f;
    const float trackY = r.getBottom() - 2.6f;
    const float norm = valueToNorm (value);
    g.setColour (Palette::borderSubtle.withAlpha (0.65f));
    g.fillRoundedRectangle (trackX, trackY, trackW, 1.8f, 0.9f);
    g.setColour (off ? accent : Palette::textMuted.brighter (0.2f));
    if (bipolar)
    {
        const float mid = trackX + trackW * 0.5f;
        const float x1 = trackX + trackW * norm;
        g.fillRoundedRectangle (std::min (mid, x1), trackY, std::max (1.5f, std::fabs (x1 - mid)), 1.8f, 0.9f);
    }
    else
        g.fillRoundedRectangle (trackX, trackY, std::max (1.5f, trackW * norm), 1.8f, 0.9f);

    const bool narrowPill = r.getWidth() < 62.0f;
    auto txt = r.reduced (narrowPill ? 3.5f : 5.0f, 0.0f).withTrimmedBottom (2.0f);
    if (ccState.cc >= 0 && ! ccState.learning)
    {
        g.setColour (ccState.flash ? Palette::accentCoral : Palette::accentCoral.withAlpha (0.55f));
        g.fillEllipse (txt.getX() - 1.0f, txt.getCentreY() - 1.75f, 3.5f, 3.5f);
        txt.removeFromLeft (4.5f);
    }
    const juce::String valueText = ccState.learning ? juce::String (juce::CharPointer_UTF8 ("LEARN\xe2\x80\xa6"))
                                  : (formatter ? formatter (value) : (juce::String (static_cast<int> (std::lround (value))) + "%"));
    const juce::Font valueFont (juce::FontOptions (narrowPill ? 8.5f : 9.2f, juce::Font::bold));
    const juce::Font nameFont (juce::FontOptions (narrowPill ? 7.9f : 8.6f, juce::Font::bold));
    const float valueW = juce::GlyphArrangement::getStringWidth (valueFont, valueText);
    const float nameW = juce::GlyphArrangement::getStringWidth (nameFont, pillText);
    // Narrow pill (expanded column): the value wins the space, the name is clipped only if still wider
    const bool nameFits = nameW + valueW + (narrowPill ? 2.5f : 6.0f) <= txt.getWidth();
    g.setColour (Palette::textMuted);
    g.setFont (nameFont);
    g.drawText (pillText, nameFits ? txt : txt.withTrimmedRight (valueW + 2.5f), juce::Justification::centredLeft, true);
    g.setColour (ccState.learning ? Palette::accentCoral : (off ? accent.brighter (0.25f) : Palette::textPrimary.withAlpha (0.90f)));
    g.setFont (valueFont);
    g.drawText (valueText, txt, juce::Justification::centredRight, false);
}

void RotaryKnob::paintFader (juce::Graphics& g)
{
    const auto bodyCol = engineColour (reza::Model::MReza);
    const auto noiseCol = synNoiseColour();
    const float norm = valueToNorm (value);
    const juce::Colour thumbCol = bodyCol.interpolatedWith (noiseCol, norm);
    const auto all = getLocalBounds().toFloat();
    const bool lit = hovered || dragging;
    const juce::String text = ccState.learning ? juce::String (juce::CharPointer_UTF8 ("LEARN\xe2\x80\xa6"))
                                               : (formatter ? formatter (value) : juce::String (static_cast<int> (std::lround (value))));

    auto frame = [&] (float radius)
    {
        g.setColour (Palette::bgWell.withAlpha (0.95f));
        g.fillRoundedRectangle (all, radius);
        if (ccState.learning)
        {
            const float pulse = 0.5f + 0.5f * std::sin (static_cast<float> (juce::Time::getMillisecondCounter() % 100000u) * 0.0075f);
            g.setColour (Palette::accentCoral.withAlpha (0.18f + 0.30f * pulse));
            g.drawRoundedRectangle (all.reduced (0.5f), radius, 2.4f);
            g.setColour (Palette::accentCoral);
            g.drawRoundedRectangle (all.reduced (0.5f), radius, 1.2f);
        }
        else
        {
            g.setColour (lit ? Palette::borderBright : Palette::borderSubtle);
            g.drawRoundedRectangle (all.reduced (0.5f), radius, 0.9f);
        }
    };

    if (fader == FaderStyle::Vertical)
    {
        frame (6.5f);
        auto r = all.reduced (3.0f, 4.0f);
        g.setColour (bodyCol);
        g.setFont (juce::FontOptions (7.6f, juce::Font::bold));
        g.drawText ("BODY", r.removeFromTop (10.0f), juce::Justification::centred, false);

        auto readArea = r.removeFromBottom (11.0f);
        g.setColour (ccState.learning ? Palette::accentCoral : (ccState.cc >= 0 ? Palette::accentCoral.withAlpha (ccState.flash ? 1.0f : 0.8f)
                                                                                : Palette::textSecondary));
        g.drawText (text, readArea.expanded (3.0f, 0.0f), juce::Justification::centred, false);

        g.setColour (noiseCol);
        g.drawText ("NOISE", r.removeFromBottom (10.0f), juce::Justification::centred, false);

        const auto track = r.reduced (0.0f, 3.0f);
        const float cx = track.getCentreX();
        const float topY = track.getY() + 2.0f;
        const float botY = track.getBottom() - 2.0f;
        g.setColour (Palette::borderSubtle.brighter (0.15f));
        g.fillRoundedRectangle (cx - 2.0f, topY, 4.0f, botY - topY, 2.0f);
        const float midY = (topY + botY) * 0.5f;
        g.setColour (Palette::borderBright);
        g.drawHorizontalLine (juce::roundToInt (midY), cx - 7.0f, cx + 7.0f);

        const float ty = topY + norm * (botY - topY);
        g.setColour (thumbCol.withAlpha (0.45f));
        g.fillRoundedRectangle (cx - 2.0f, std::min (midY, ty), 4.0f, std::max (1.0f, std::fabs (ty - midY)), 2.0f);
        const juce::Rectangle<float> thumb (cx - 9.0f, ty - 4.0f, 18.0f, 8.0f);
        g.setColour ((lit ? Palette::bgModuleHover : Palette::bgModule).brighter (0.25f));
        g.fillRoundedRectangle (thumb, 3.0f);
        g.setColour (thumbCol);
        g.drawRoundedRectangle (thumb, 3.0f, 1.1f);
        return;
    }

    // Horizontal bar (expanded view)
    frame (5.0f);
    auto in = all.reduced (6.0f, 2.0f);
    g.setFont (juce::FontOptions (7.6f, juce::Font::bold));
    g.setColour (bodyCol);
    g.drawText ("BODY", in.removeFromLeft (28.0f), juce::Justification::centredLeft, false);
    g.setColour (noiseCol);
    g.drawText ("NOISE", in.removeFromRight (32.0f), juce::Justification::centredRight, false);

    const float cy = in.getCentreY();
    const float x0 = in.getX() + 4.0f, x1 = in.getRight() - 4.0f;
    const float mid = (x0 + x1) * 0.5f;
    const float tx = x0 + norm * (x1 - x0);
    g.setColour (Palette::borderSubtle.brighter (0.15f));
    g.fillRoundedRectangle (x0, cy - 1.5f, x1 - x0, 3.0f, 1.5f);
    g.setColour (thumbCol.withAlpha (0.65f));
    g.fillRoundedRectangle (std::min (mid, tx), cy - 1.5f, std::max (1.0f, std::fabs (tx - mid)), 3.0f, 1.5f);
    g.setColour (Palette::borderBright);
    g.drawVerticalLine (juce::roundToInt (mid), cy - 4.0f, cy + 4.0f);
    const juce::Rectangle<float> thumb (tx - 5.0f, cy - 5.0f, 10.0f, 10.0f);
    g.setColour ((lit ? Palette::bgModuleHover : Palette::bgModule).brighter (0.25f));
    g.fillRoundedRectangle (thumb, 3.0f);
    g.setColour (thumbCol);
    g.drawRoundedRectangle (thumb, 3.0f, 1.0f);

    if (lit || ccState.learning || ccState.cc >= 0)
    {
        // Read-out over the track while the pointer is on it (the bar has no room for a permanent one)
        const float tw = juce::GlyphArrangement::getStringWidth (juce::Font (juce::FontOptions (8.0f, juce::Font::bold)), text) + 8.0f;
        const juce::Rectangle<float> box (std::clamp (tx - tw * 0.5f, in.getX(), in.getRight() - tw), all.getY() - 12.0f, tw, 12.0f);
        g.setColour (Palette::bgDeep.withAlpha (0.92f));
        g.fillRoundedRectangle (box, 3.0f);
        g.setColour (ccState.learning || ccState.cc >= 0 ? Palette::accentCoral : Palette::textPrimary);
        g.setFont (juce::FontOptions (8.0f, juce::Font::bold));
        g.drawText (text, box, juce::Justification::centred, false);
    }
}

void RotaryKnob::paint (juce::Graphics& g)
{
    if (pill)
    {
        paintPill (g);
        return;
    }
    if (fader != FaderStyle::None)
    {
        paintFader (g);
        return;
    }

    auto bounds = getLocalBounds().toFloat();
    const float labelH = compact ? 13.0f : 15.0f;
    const float readoutH = compact ? 13.0f : 15.0f;

    if (ccState.learning)
    {
        // Pulsing coral border (the same family as the pad's LEARN...)
        const float pulse = 0.5f + 0.5f * std::sin (static_cast<float> (juce::Time::getMillisecondCounter() % 100000u) * 0.0075f);
        g.setColour (Palette::accentCoral.withAlpha (0.16f));
        g.fillRoundedRectangle (bounds, 7.0f);
        g.setColour (Palette::accentCoral.withAlpha (0.12f + 0.26f * pulse));
        g.drawRoundedRectangle (bounds.reduced (0.5f), 7.0f, 3.0f);
        g.setColour (Palette::accentCoral);
        g.drawRoundedRectangle (bounds.reduced (0.5f), 7.0f, 1.6f);
    }

    auto labelArea = bounds.removeFromTop (labelH);
    auto readoutArea = bounds.removeFromBottom (readoutH);
    // The CCnn pill sits under the label; assignable knobs always keep the strip.
    const float badgeH = 10.0f;
    juce::Rectangle<float> badgeArea;
    if (miniCap <= 0.0f && ! ccBadgeAside && (ccAssignable || ccState.cc >= 0))
        badgeArea = bounds.removeFromTop (badgeH + 1.0f);
    auto dialArea = bounds.reduced (2.0f, 1.0f);

    const float maxDiameter = compact ? 56.0f : 84.0f;
    const float diameter = std::clamp (std::min (dialArea.getWidth(), dialArea.getHeight()), 18.0f, maxDiameter);
    // Mini dial (Synth Deck): the cap radius is fixed (arcR = cap + 4.2, radius = arcR + 2.5 as below)
    const float radius = miniCap > 0.0f ? miniCap + 4.2f + 2.5f : diameter * 0.5f;
    const float cx = dialArea.getCentreX();
    const float cy = dialArea.getCentreY();

    constexpr float startAngle = juce::MathConstants<float>::pi * 1.25f;
    constexpr float endAngle   = juce::MathConstants<float>::pi * 2.75f;
    const float norm = valueToNorm (value);
    const float valAngle = startAngle + norm * (endAngle - startAngle);
    const float arcR = radius - 2.5f;
    const float arcThickness = compact ? 2.8f : 3.4f;

    // Background arc track
    juce::Path trackArc;
    trackArc.addCentredArc (cx, cy, arcR, arcR, 0.0f, startAngle, endAngle, true);
    g.setColour (Palette::bgWell);
    g.strokePath (trackArc, juce::PathStrokeType (arcThickness + 1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (Palette::borderSubtle);
    g.strokePath (trackArc, juce::PathStrokeType (arcThickness * 0.75f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Luminous active arc (dimmed while a CC override holds the value: the host value stays visible)
    const float anchorAngle = bipolar ? (startAngle + 0.5f * (endAngle - startAngle)) : startAngle;
    const float hostArcAlpha = ccState.live ? 0.55f : 1.0f;
    if (std::fabs (valAngle - anchorAngle) > 0.015f)
    {
        juce::Path valArc;
        const float a0 = std::min (anchorAngle, valAngle);
        const float a1 = std::max (anchorAngle, valAngle);
        valArc.addCentredArc (cx, cy, arcR, arcR, 0.0f, a0, a1, true);

        // Soft outer glow
        g.setColour (accentColour.withAlpha (0.26f * hostArcAlpha));
        g.strokePath (valArc, juce::PathStrokeType (arcThickness + 3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        g.setColour (accentColour.withAlpha (hostArcAlpha));
        g.strokePath (valArc, juce::PathStrokeType (arcThickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // Live CC arc (chosen variant A): thin coral arc just inside the track, from the anchor to the CC value
    if (ccState.live)
    {
        const float liveAngle = startAngle + valueToNorm (ccState.liveValue) * (endAngle - startAngle);
        if (std::fabs (liveAngle - anchorAngle) > 0.015f)
        {
            const float liveR = arcR - (compact ? 3.9f : 4.6f);
            juce::Path live;
            live.addCentredArc (cx, cy, liveR, liveR, 0.0f, std::min (anchorAngle, liveAngle), std::max (anchorAngle, liveAngle), true);
            g.setColour (Palette::accentCoral.withAlpha (0.28f));
            g.strokePath (live, juce::PathStrokeType (compact ? 3.2f : 4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (Palette::accentCoral);
            g.strokePath (live, juce::PathStrokeType (compact ? 1.5f : 1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }

    // Center detent tick for bipolar knobs
    if (bipolar)
    {
        const float midAngle = startAngle + 0.5f * (endAngle - startAngle);
        const float x0 = cx + std::sin (midAngle) * (arcR + 1.5f);
        const float y0 = cy - std::cos (midAngle) * (arcR + 1.5f);
        const float x1 = cx + std::sin (midAngle) * (arcR + 4.0f);
        const float y1 = cy - std::cos (midAngle) * (arcR + 4.0f);
        g.setColour (Palette::textMuted);
        g.drawLine (x0, y0, x1, y1, 1.2f);
    }

    // Brushed dark aluminum cap
    const float capR = std::max (6.0f, arcR - (compact ? 4.2f : 5.5f));
    juce::ColourGradient capGrad (
        (hovered || dragging ? Palette::bgModuleHover : Palette::bgModule).brighter (0.10f),
        cx, cy - capR,
        Palette::bgWell,
        cx, cy + capR,
        false);
    g.setGradientFill (capGrad);
    g.fillEllipse (cx - capR, cy - capR, capR * 2.0f, capR * 2.0f);

    g.setColour (dragging ? accentColour.withAlpha (0.85f) : (hovered ? Palette::borderBright : Palette::borderSubtle));
    g.drawEllipse (cx - capR, cy - capR, capR * 2.0f, capR * 2.0f, 1.1f);

    // Pointer indicator line
    const float ptrInner = capR * 0.25f;
    const float ptrOuter = capR * 0.82f;
    const float px0 = cx + std::sin (valAngle) * ptrInner;
    const float py0 = cy - std::cos (valAngle) * ptrInner;
    const float px1 = cx + std::sin (valAngle) * ptrOuter;
    const float py1 = cy - std::cos (valAngle) * ptrOuter;

    g.setColour (accentColour.brighter (0.25f));
    g.drawLine (px0, py0, px1, py1, compact ? 1.8f : 2.2f);

    // Label (top), with the BODY / NOISE dots of the Synth Deck when set. A mini dial has no CC strip: an assigned CC
    // tints its label coral instead (brighter while a CC arrives).
    const bool miniCc = miniCap > 0.0f && ccState.cc >= 0;
    g.setColour (miniCc ? (ccState.flash ? Palette::accentCoral.brighter (0.2f) : Palette::accentCoral.withAlpha (0.8f))
                        : Palette::textSecondary);
    const juce::Font labelFont (juce::FontOptions (compact ? 10.0f : 10.8f, juce::Font::bold));
    g.setFont (labelFont);
    if (dotA.isTransparent())
        g.drawText (label.toUpperCase(), labelArea, juce::Justification::centred, false);
    else
    {
        const auto labelText = label.toUpperCase();
        const float textW = juce::GlyphArrangement::getStringWidth (labelFont, labelText);
        const float dotsW = dotB.isTransparent() ? 7.0f : 12.0f;
        float tx = labelArea.getCentreX() - (textW + dotsW) * 0.5f;
        const float dotY = labelArea.getCentreY() - 2.2f;
        g.setColour (dotA);
        g.fillEllipse (tx, dotY, 4.4f, 4.4f);
        tx += 5.5f;
        if (! dotB.isTransparent())
        {
            g.setColour (dotB);
            g.fillEllipse (tx, dotY, 4.4f, 4.4f);
            tx += 6.0f;
        }
        else
            tx += 1.5f;
        g.setColour (miniCc ? (ccState.flash ? Palette::accentCoral.brighter (0.2f) : Palette::accentCoral.withAlpha (0.8f))
                            : Palette::textSecondary);
        g.drawText (labelText, juce::Rectangle<float> (tx, labelArea.getY(), textW + 4.0f, labelArea.getHeight()),
                    juce::Justification::centredLeft, false);
    }

    // CCnn badge (chosen variant A): pill under the label, or beside the dial; lit while a CC has just arrived
    if (ccState.cc >= 0 && (ccBadgeAside || ! badgeArea.isEmpty()))
    {
        const juce::String badgeText ("CC" + juce::String (ccState.cc));
        const float asideW = 30.0f;
        const auto pillR = ccBadgeAside
            ? juce::Rectangle<float> (std::min (cx + radius * 0.75f, static_cast<float> (getWidth()) - asideW - 1.0f),
                                      dialArea.getY(), asideW, badgeH)
            : juce::Rectangle<float> (badgeArea.getCentreX() - 18.0f, badgeArea.getY() + 0.5f, 36.0f, badgeH);
        if (ccState.flash)
        {
            g.setColour (Palette::accentCoral.withAlpha (0.30f));
            g.fillRoundedRectangle (pillR.expanded (2.5f), pillR.getHeight());
        }
        g.setColour (ccState.flash ? Palette::accentCoral : Palette::accentCoral.withAlpha (0.14f));
        g.fillRoundedRectangle (pillR, pillR.getHeight() * 0.5f);
        g.setColour (ccState.flash ? Palette::accentCoral.brighter (0.3f) : Palette::accentCoralDim);
        g.drawRoundedRectangle (pillR.reduced (0.5f), pillR.getHeight() * 0.5f, 1.0f);
        g.setColour (ccState.flash ? juce::Colours::white : Palette::accentCoral);
        g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
        g.drawText (badgeText, pillR, juce::Justification::centred, false);
    }

    // Readout (bottom)
    if (ccState.learning)
    {
        g.setColour (Palette::accentCoral);
        g.setFont (juce::FontOptions (compact ? 10.2f : 11.0f, juce::Font::bold));
        g.drawText (juce::String ("LEARN") + juce::String::fromUTF8 ("\xe2\x80\xa6"), readoutArea.expanded (6.0f, 0.0f), juce::Justification::centred, false);
        return;
    }
    const juce::String text = formatter ? formatter (value) : (juce::String (static_cast<int> (std::lround (value))) + "%");
    g.setColour (dragging ? Palette::textPrimary : Palette::textPrimary.withAlpha (0.88f));
    g.setFont (juce::FontOptions (compact ? 10.2f : 11.0f));
    g.drawText (text, readoutArea, juce::Justification::centred, true);
}

void RotaryKnob::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isRightButtonDown() || e.mods.isPopupMenu())
    {
        if (onContextMenu)
            onContextMenu();
        else
            openNumericEntry();
        return;
    }

    dragging = true;
    dragStartNorm = valueToNorm (value);
    dragStartY = e.position.y;
    dragStartX = e.position.x;
    if (onDragStart)
        onDragStart();
    repaint();
}

void RotaryKnob::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging)
        return;

    // Pills drag horizontally (right = up), knobs vertically; the BODY <-> NOISE faders follow the pointer along their
    // track (vertical: down = toward the noise)
    const bool fine = e.mods.isShiftDown() || e.mods.isCommandDown();
    float dy = pill ? e.position.x - dragStartX : dragStartY - e.position.y;
    float sensitivity = fine ? (1.0f / 520.0f) : (pill ? 1.0f / 160.0f : 1.0f / 140.0f);
    if (fader != FaderStyle::None)
    {
        const bool vertical = fader == FaderStyle::Vertical;
        dy = vertical ? e.position.y - dragStartY : e.position.x - dragStartX;
        const float track = std::max (24.0f, vertical ? static_cast<float> (getHeight()) - 36.0f : static_cast<float> (getWidth()) - 80.0f);
        sensitivity = (fine ? 0.2f : 1.0f) / track;
    }
    const float nextNorm = std::clamp (dragStartNorm + dy * sensitivity, 0.0f, 1.0f);
    setValue (normToValue (nextNorm), true);
}

void RotaryKnob::mouseUp (const juce::MouseEvent&)
{
    if (dragging)
    {
        dragging = false;
        if (onDragEnd)
            onDragEnd();
        repaint();
    }
}

void RotaryKnob::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.mods.isShiftDown())
    {
        openNumericEntry();
        return;
    }

    if (onDragStart)
        onDragStart();
    setValue (defaultValue, true);
    if (onDragEnd)
        onDragEnd();
}

void RotaryKnob::mouseEnter (const juce::MouseEvent&)
{
    hovered = true;
    if (onHoverChange)
        onHoverChange (true);
    repaint();
}

void RotaryKnob::mouseExit (const juce::MouseEvent&)
{
    hovered = false;
    if (onHoverChange)
        onHoverChange (false);
    repaint();
}

void RotaryKnob::openNumericEntry()
{
    const std::string labelCopy = label.toStdString();
    NumericParamSpec spec { labelCopy.c_str(), minValue, maxValue, defaultValue, unitKind };
    juce::Component::SafePointer<RotaryKnob> safeSelf (this);
    showNumericEntryPopup (*this, spec, value, accentColour, [safeSelf] (float newVal)
    {
        if (safeSelf == nullptr)
            return;
        if (safeSelf->onDragStart)
            safeSelf->onDragStart();
        safeSelf->setValue (newVal, true);
        if (safeSelf->onDragEnd)
            safeSelf->onDragEnd();
    });
}

void RotaryKnob::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const float step = e.mods.isShiftDown() ? 0.006f : 0.028f;
    const float delta = (wheel.deltaY >= 0.0f ? 1.0f : -1.0f) * step * std::max (0.4f, std::fabs (wheel.deltaY) * 3.0f);
    if (onDragStart)
        onDragStart();
    setValue (normToValue (valueToNorm (value) + delta), true);
    if (onDragEnd)
        onDragEnd();
}

// ============================================================================
// EnvelopePreview
// ============================================================================

void EnvelopePreview::updateParameters (int voiceIdx,
                                        reza::Model m,
                                        float tuneSt,
                                        float decayPct,
                                        float tonePct,
                                        float punchPct,
                                        float drivePct,
                                        float filterPct,
                                        float activityLevel)
{
    const bool changed = voiceIndex != voiceIdx || model != m
        || std::fabs (tune - tuneSt) > 0.02f
        || std::fabs (decay - decayPct) > 0.1f
        || std::fabs (tone - tonePct) > 0.1f
        || std::fabs (punch - punchPct) > 0.1f
        || std::fabs (drive - drivePct) > 0.1f
        || std::fabs (filter - filterPct) > 0.1f
        || std::fabs (activity - activityLevel) > 0.01f;

    if (! changed)
        return;

    if (voiceIndex != voiceIdx)
    {
        scopeSamples.fill (0.0f);
        scopeAlpha = 0.0f;
        scopePeak = 0.0f;
    }

    voiceIndex = voiceIdx;
    model = m;
    tune = tuneSt;
    decay = decayPct;
    tone = tonePct;
    punch = punchPct;
    drive = drivePct;
    filter = filterPct;
    activity = std::clamp (activityLevel, 0.0f, 1.0f);
    repaint();
}

void EnvelopePreview::updateSampleLayer (std::shared_ptr<const reza::dsp::SampleBuffer> buf,
                                         float mixPct,
                                         float startPct,
                                         float decayPct,
                                         bool sampleMode,
                                         bool dragHover,
                                         bool reverse,
                                         bool phaseInvert,
                                         bool chromatic,
                                         int chromaticRangeSt)
{
    const bool bufChanged = (sampleBuf.get() != buf.get());
    const bool changed = bufChanged
        || std::fabs (sampleMix - mixPct) > 0.1f
        || std::fabs (sampleStart - startPct) > 0.1f
        || std::fabs (sampleDecay - decayPct) > 0.1f
        || inSampleMode != sampleMode
        || isDragHover != dragHover
        || sampleReverse != reverse
        || samplePhaseInvert != phaseInvert
        || sampleChromatic != chromatic
        || sampleChromaticRange != chromaticRangeSt;

    if (! changed)
        return;

    sampleBuf = std::move (buf);
    sampleMix = mixPct;
    sampleStart = startPct;
    sampleDecay = decayPct;
    inSampleMode = sampleMode;
    isDragHover = dragHover;
    sampleReverse = reverse;
    samplePhaseInvert = phaseInvert;
    sampleChromatic = chromatic;
    sampleChromaticRange = chromaticRangeSt;

    if (bufChanged)
        rebuildWaveformCache();

    repaint();
}

void EnvelopePreview::setScopeEnabled (bool shouldEnable)
{
    if (scopeEnabled != shouldEnable)
    {
        scopeEnabled = shouldEnable;
        repaint();
    }
}

void EnvelopePreview::updateScopeSamples (const float* samples, std::size_t count)
{
    const float prevAlpha = scopeAlpha;
    float windowPeak = 0.0f;

    if (samples != nullptr && count > 0)
    {
        const std::size_t n = std::min (count, kScopeBufferSamples);
        const std::size_t offset = kScopeBufferSamples - n;
        if (offset > 0)
            std::fill (scopeSamples.begin(), scopeSamples.begin() + static_cast<std::ptrdiff_t> (offset), 0.0f);

        for (std::size_t i = 0; i < n; ++i)
        {
            const float s = std::isfinite (samples[i]) ? samples[i] : 0.0f;
            scopeSamples[offset + i] = s;
            const float a = std::fabs (s);
            if (a > windowPeak)
                windowPeak = a;
        }
    }
    else
    {
        scopeSamples.fill (0.0f);
    }

    if (windowPeak > 0.0025f)
    {
        scopeAlpha = 1.0f;
        scopePeak = std::max (windowPeak, scopePeak * 0.85f);
    }
    else
    {
        scopeAlpha *= 0.84f;
        scopePeak *= 0.86f;
        if (scopeAlpha < 0.01f)
        {
            scopeAlpha = 0.0f;
            scopePeak = 0.0f;
        }
    }

    if (scopeEnabled && (scopeAlpha > 0.0f || prevAlpha > 0.0f))
        repaint();
}

void EnvelopePreview::rebuildWaveformCache()
{
    waveMin.clear();
    waveMax.clear();
    if (sampleBuf == nullptr || sampleBuf->isEmpty())
        return;

    constexpr int kBins = 128;
    waveMin.assign (kBins, 0.0f);
    waveMax.assign (kBins, 0.0f);

    const auto& samples = sampleBuf->samples;
    const std::size_t total = samples.size();
    for (int b = 0; b < kBins; ++b)
    {
        const std::size_t i0 = (static_cast<std::size_t> (b) * total) / kBins;
        const std::size_t i1 = std::max (i0 + 1, (static_cast<std::size_t> (b + 1) * total) / kBins);
        float mn = 0.0f;
        float mx = 0.0f;
        for (std::size_t i = i0; i < i1 && i < total; ++i)
        {
            const float s = samples[i];
            if (s < mn) mn = s;
            if (s > mx) mx = s;
        }
        waveMin[static_cast<std::size_t> (b)] = std::clamp (mn, -1.0f, 1.0f);
        waveMax[static_cast<std::size_t> (b)] = std::clamp (mx, -1.0f, 1.0f);
    }
}

void EnvelopePreview::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const auto col = voiceColour (voiceIndex);

    // Recessed oscilloscope well
    g.setColour (Palette::bgWell);
    g.fillRoundedRectangle (bounds, 8.0f);
    g.setColour (isDragHover ? Palette::accentCoral : Palette::borderSubtle);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 8.0f, isDragHover ? 1.8f : 1.0f);

    auto inner = bounds.reduced (10.0f, 8.0f);
    const float w = inner.getWidth();
    const float h = inner.getHeight();
    const float x0 = inner.getX();
    const float midY = inner.getCentreY();

    // Subtle grid lines
    g.setColour (Palette::borderSubtle.withAlpha (0.45f));
    g.drawHorizontalLine (static_cast<int> (midY), x0, inner.getRight());
    for (int i = 1; i <= 3; ++i)
    {
        const float gx = x0 + w * (static_cast<float> (i) * 0.25f);
        g.drawVerticalLine (static_cast<int> (gx), inner.getY(), inner.getBottom());
    }

    const bool hasSample = (sampleBuf != nullptr && ! sampleBuf->isEmpty() && ! waveMax.empty());
    const bool showLiveScope = scopeEnabled && scopeAlpha > 0.01f;
    const float scopeDim = showLiveScope ? (1.0f - 0.34f * scopeAlpha) : 1.0f;
    const float synthAlpha = (inSampleMode ? (hasSample ? 0.18f : 0.30f) : 1.0f) * scopeDim;

    // Envelope & harmonic wave contour (synth layer)
    const float decayNorm = std::clamp (decay * 0.01f, 0.05f, 1.0f);
    const float punchNorm = std::clamp (punch * 0.01f, 0.0f, 1.0f);
    const float toneNorm  = std::clamp (tone * 0.01f, 0.0f, 1.0f);
    const float driveNorm = std::clamp (drive * 0.01f, 0.0f, 1.0f);

    const float decayRate = 1.6f + (1.0f - decayNorm) * 8.5f;
    const float cycles = (voiceIndex == 0 || voiceIndex == 5 || voiceIndex == 8 || voiceIndex == 10)
        ? (4.0f + toneNorm * 6.0f + (tune + 12.0f) * 0.14f)
        : (12.0f + toneNorm * 16.0f);
    const float ampMax = h * 0.44f;

    juce::Path envUpper;
    juce::Path envFill;
    juce::Path wavePath;

    constexpr int kSteps = 96;
    for (int i = 0; i <= kSteps; ++i)
    {
        const float t = static_cast<float> (i) / static_cast<float> (kSteps);
        const float x = x0 + t * w;

        const float attack = std::min (1.0f, t / 0.03f);
        const float bodyEnv = std::exp (-t * decayRate);
        const float punchBump = punchNorm * 0.35f * std::exp (-t * 24.0f);
        float env = std::min (1.0f, attack * (bodyEnv + punchBump));
        if (driveNorm > 0.01f)
            env = std::tanh (env * (1.0f + driveNorm * 1.4f)) / std::tanh (1.0f + driveNorm * 1.4f);

        const float yTop = midY - env * ampMax;
        if (i == 0)
        {
            envUpper.startNewSubPath (x, yTop);
            envFill.startNewSubPath (x, midY);
            envFill.lineTo (x, yTop);
        }
        else
        {
            envUpper.lineTo (x, yTop);
            envFill.lineTo (x, yTop);
        }

        const float pitchSweep = (voiceIndex == 0 || voiceIndex == 5 || voiceIndex == 8 || voiceIndex == 10)
            ? (punchNorm * 2.2f * std::exp (-t * 14.0f)) : 0.0f;
        const float phase = t * cycles * juce::MathConstants<float>::twoPi + pitchSweep * juce::MathConstants<float>::twoPi;
        float osc = std::sin (phase);
        if (driveNorm > 0.1f)
            osc = std::tanh (osc * (1.0f + driveNorm * 2.0f));

        const float yWave = midY - osc * env * ampMax * 0.82f;
        if (i == 0)
            wavePath.startNewSubPath (x, yWave);
        else
            wavePath.lineTo (x, yWave);
    }

    for (int i = kSteps; i >= 0; --i)
    {
        const float t = static_cast<float> (i) / static_cast<float> (kSteps);
        const float x = x0 + t * w;
        const float attack = std::min (1.0f, t / 0.03f);
        const float bodyEnv = std::exp (-t * decayRate);
        const float punchBump = punchNorm * 0.35f * std::exp (-t * 24.0f);
        float env = std::min (1.0f, attack * (bodyEnv + punchBump));
        if (driveNorm > 0.01f)
            env = std::tanh (env * (1.0f + driveNorm * 1.4f)) / std::tanh (1.0f + driveNorm * 1.4f);
        envFill.lineTo (x, midY + env * ampMax);
    }
    envFill.closeSubPath();

    const float glowBoost = (0.14f + activity * 0.22f) * synthAlpha;
    g.setColour (col.withAlpha (glowBoost));
    g.fillPath (envFill);

    g.setColour (col.withAlpha ((0.48f + activity * 0.35f) * synthAlpha));
    g.strokePath (wavePath, juce::PathStrokeType (1.25f));

    g.setColour (col.brighter (0.2f).withAlpha (synthAlpha));
    g.strokePath (envUpper, juce::PathStrokeType (1.7f));

    // Sample Layer waveform overlay (shown prominently in SAMPLE mode or blended when Mix > 0)
    if (hasSample && (inSampleMode || sampleMix > 0.5f))
    {
        const float sampleAlpha = inSampleMode ? 0.92f : std::clamp (0.28f + sampleMix * 0.006f, 0.28f, 0.85f);
        const juce::Colour waveCol = Palette::accentCoral.interpolatedWith (col.brighter (0.3f), 0.35f);
        const float startFrac = std::clamp (sampleStart * 0.01f, 0.0f, 0.90f);
        const float startX = x0 + startFrac * w;

        if (startFrac > 0.005f)
        {
            g.setColour (Palette::bgDeep.withAlpha (0.55f));
            g.fillRect (x0, inner.getY(), startX - x0, h);
        }

        const int bins = static_cast<int> (waveMax.size());
        const float binW = w / static_cast<float> (bins);
        for (int b = 0; b < bins; ++b)
        {
            const float t = static_cast<float> (b) / static_cast<float> (std::max (1, bins - 1));
            const float bx = x0 + t * w;
            const bool beforeStart = (t < startFrac);
            const float decayFactor = beforeStart
                ? 0.28f
                : std::exp (-std::max (0.0f, t - startFrac) * (1.2f + (1.0f - sampleDecay * 0.01f) * 6.5f));

            const int srcBin = sampleReverse ? (bins - 1 - b) : b;
            float mn = waveMin[static_cast<std::size_t> (srcBin)] * decayFactor;
            float mx = waveMax[static_cast<std::size_t> (srcBin)] * decayFactor;
            if (samplePhaseInvert)
            {
                const float invMin = -mx;
                const float invMax = -mn;
                mn = invMin;
                mx = invMax;
            }
            const float yTop = midY - mx * ampMax * 0.95f;
            const float yBot = midY - mn * ampMax * 0.95f;
            const float barH = std::max (1.5f, yBot - yTop);

            g.setColour (waveCol.withAlpha (beforeStart ? sampleAlpha * 0.25f : sampleAlpha));
            g.fillRect (bx, yTop, std::max (1.2f, binW - 0.6f), barH);
        }

        // Start marker
        g.setColour (Palette::textPrimary.withAlpha (0.85f));
        g.drawVerticalLine (static_cast<int> (std::lround (startX)), inner.getY(), inner.getBottom());
    }
    else if (inSampleMode)
    {
        g.setColour (isDragHover ? Palette::accentCoral : Palette::textMuted);
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.drawText ("DROP WAV / AIFF HERE OR CLICK BROWSE", inner.toNearestInt(), juce::Justification::centred);
    }

    // Live zero-crossing-stabilized oscilloscope trace
    if (showLiveScope)
    {
        std::size_t trigIdx = kScopeBufferSamples - kScopeDisplaySamples;
        const float triggerThreshold = std::max (0.002f, scopePeak * 0.02f);
        for (std::size_t i = kScopeBufferSamples - kScopeDisplaySamples; i >= 1; --i)
        {
            if (scopeSamples[i - 1] <= 0.0f && scopeSamples[i] > triggerThreshold)
            {
                trigIdx = i;
                break;
            }
        }

        const float normGain = std::clamp (0.90f / std::max (0.55f, scopePeak), 0.75f, 1.60f);
        juce::Path scopePath;
        constexpr int kTracePts = 160;
        for (int p = 0; p < kTracePts; ++p)
        {
            const float frac = static_cast<float> (p) / static_cast<float> (kTracePts - 1);
            const std::size_t sIdx = std::min (
                kScopeBufferSamples - 1,
                trigIdx + static_cast<std::size_t> (frac * static_cast<float> (kScopeDisplaySamples - 1)));
            const float val = std::clamp (scopeSamples[sIdx] * normGain, -1.0f, 1.0f);
            const float sx = x0 + frac * w;
            const float sy = midY - val * ampMax * 0.92f;
            if (p == 0)
                scopePath.startNewSubPath (sx, sy);
            else
                scopePath.lineTo (sx, sy);
        }

        const juce::Colour scopeCol = col.interpolatedWith (Palette::textPrimary, 0.58f);
        g.setColour (scopeCol.withAlpha (0.24f * scopeAlpha));
        g.strokePath (scopePath, juce::PathStrokeType (3.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (scopeCol.withAlpha (0.94f * scopeAlpha));
        g.strokePath (scopePath, juce::PathStrokeType (1.55f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // Corner tags: engine/sample status + filter status
    g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
    g.setColour (Palette::textMuted);
    juce::String tag = juce::String (modelName (model)) + " ENGINE";
    if (inSampleMode)
        tag = hasSample ? ("SAMPLE MIX " + juce::String (static_cast<int> (std::lround (sampleMix))) + "%") : "SAMPLE LAYER";
    else if (hasSample && sampleMix > 0.5f)
        tag = juce::String (modelName (model)) + " + SMP " + juce::String (static_cast<int> (std::lround (sampleMix))) + "%";

    g.drawText (tag, inner.toNearestInt().removeFromTop (14), juce::Justification::topRight);

    if (std::fabs (filter) >= 2.0f)
    {
        g.setColour (col.withAlpha (0.85f));
        g.drawText (formatFilterReadout (filter),
                    inner.toNearestInt().removeFromBottom (14),
                    juce::Justification::bottomRight);
    }
}

// ============================================================================
// MasterMeterWidget
// ============================================================================

void MasterMeterWidget::setLevels (float peakL, float peakR, float gainReductionDb)
{
    // Smooth ballistic falloff at ~30 Hz
    smoothL = std::max (peakL, smoothL * 0.84f);
    smoothR = std::max (peakR, smoothR * 0.84f);
    smoothGrDb = std::max (gainReductionDb, smoothGrDb * 0.82f);
    repaint();
}

void MasterMeterWidget::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().toFloat();

    // Top row: GR readout + bar
    auto grRow = area.removeFromTop (18.0f);
    auto grLabel = grRow.removeFromLeft (68.0f);
    g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
    g.setColour (Palette::textSecondary);
    g.drawText ("GR " + (smoothGrDb > 0.05f ? ("-" + juce::String (smoothGrDb, 1)) : "0.0") + " dB",
                grLabel, juce::Justification::centredLeft);

    auto grTrack = grRow.reduced (2.0f, 5.0f);
    g.setColour (Palette::bgWell);
    g.fillRoundedRectangle (grTrack, 3.0f);

    const float grNorm = std::clamp (smoothGrDb / 12.0f, 0.0f, 1.0f);
    if (grNorm > 0.005f)
    {
        auto grFill = grTrack.removeFromRight (grTrack.getWidth() * grNorm);
        g.setColour (Palette::accentCoral);
        g.fillRoundedRectangle (grFill, 3.0f);
    }

    area.removeFromTop (4.0f);

    // Stereo L / R peak bars
    const auto drawBar = [&] (juce::Rectangle<float> row, const char* chLabel, float level)
    {
        auto lbl = row.removeFromLeft (14.0f);
        g.setColour (Palette::textMuted);
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.drawText (chLabel, lbl, juce::Justification::centredLeft);

        auto track = row.reduced (2.0f, 3.0f);
        g.setColour (Palette::bgWell);
        g.fillRoundedRectangle (track, 3.0f);

        const float db = (level > 1.0e-5f) ? (20.0f * std::log10 (level)) : -60.0f;
        const float norm = std::clamp ((db + 48.0f) / 48.0f, 0.0f, 1.0f);
        if (norm > 0.005f)
        {
            juce::ColourGradient grad (Palette::ledGreen, track.getX(), track.getY(),
                                       Palette::ledRed, track.getRight(), track.getY(), false);
            grad.addColour (0.72, Palette::ledAmber);
            g.setGradientFill (grad);
            g.fillRoundedRectangle (track.withWidth (track.getWidth() * norm), 3.0f);
        }
    };

    const float rowH = area.getHeight() * 0.5f;
    drawBar (area.removeFromTop (rowH), "L", smoothL);
    drawBar (area, "R", smoothR);
}

// ============================================================================
// VoicePadCard
// ============================================================================

VoicePadCard::VoicePadCard (int voiceIdx)
    : voiceIndex (std::clamp (voiceIdx, 0, kNumVoices - 1))
{
    setRepaintsOnMouseActivity (true);
}

void VoicePadCard::setSelected (bool shouldBeSelected)
{
    if (selected != shouldBeSelected)
    {
        selected = shouldBeSelected;
        repaint();
    }
}

void VoicePadCard::updateState (reza::Model model,
                                int midiNote,
                                float volDb,
                                bool muted,
                                bool soloed,
                                bool dimmedByOtherSolo,
                                float peakLevel,
                                int outputBus,
                                bool locked,
                                bool midiLearning)
{
    const int clampedBus = std::clamp (outputBus, 0, kNumVoices);
    const float nextPeak = std::max (peakLevel, displayPeak * 0.80f);
    const float nextFlash = std::max (peakLevel, hitFlash * 0.72f);

    const bool changed = currentModel != model
        || currentMidiNote != midiNote
        || currentOutputBus != clampedBus
        || std::fabs (currentVolDb - volDb) > 0.05f
        || isMuted != muted
        || isSoloed != soloed
        || isDimmed != dimmedByOtherSolo
        || isLocked != locked
        || isMidiLearning != midiLearning
        || std::fabs (nextPeak - displayPeak) > 0.001f
        || std::fabs (nextFlash - hitFlash) > 0.001f
        || (displayPeak > 0.0f && nextPeak < 0.003f)
        || (hitFlash > 0.0f && nextFlash < 0.003f);

    currentModel = model;
    currentMidiNote = midiNote;
    currentOutputBus = clampedBus;
    currentVolDb = volDb;
    isMuted = muted;
    isSoloed = soloed;
    isDimmed = dimmedByOtherSolo;
    isLocked = locked;
    isMidiLearning = midiLearning;
    displayPeak = nextPeak < 0.003f ? 0.0f : nextPeak;
    hitFlash = nextFlash < 0.003f ? 0.0f : nextFlash;

    if (changed)
        repaint();
}

void VoicePadCard::setLayerLeds (bool sculpt, bool sample, bool fx)
{
    if (ledSculpt != sculpt || ledSample != sample || ledFx != fx)
    {
        ledSculpt = sculpt;
        ledSample = sample;
        ledFx = fx;
        repaint();
    }
}

void VoicePadCard::resized()
{
    const int btnSize = 20;
    const int topY = 8;
    const int rightX = getWidth() - 8;
    soloRect = { rightX - btnSize, topY, btnSize, btnSize };
    muteRect = { soloRect.getX() - btnSize - 4, topY, btnSize, btnSize };
    dragExportRect = { soloRect.getX(), soloRect.getBottom() + 5, btnSize, btnSize };

    const int ledW = 20, ledH = 14, ledGap = 3;
    const int ledY = dragExportRect.getCentreY() - ledH / 2;
    scLedRect = { 9, ledY, ledW, ledH };
    smLedRect = { scLedRect.getRight() + ledGap, ledY, ledW, ledH };
    fxLedRect = { smLedRect.getRight() + ledGap, ledY, ledW, ledH };
}

void VoicePadCard::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const auto vCol = voiceColour (voiceIndex);
    const auto& info = kVoiceInfo[static_cast<std::size_t> (voiceIndex)];
    const float alphaScale = (isMuted || isDimmed) ? 0.48f : 1.0f;

    // Card surface
    juce::Colour bg = selected ? Palette::bgModule : Palette::bgRack;
    if (hovered)
        bg = bg.brighter (0.04f);
    if (dropTarget)
        bg = Palette::bgModuleHover;

    g.setColour (bg);
    g.fillRoundedRectangle (bounds.reduced (0.5f), 10.0f);

    // Subtle top selection LED bar
    if (selected)
    {
        g.setColour (vCol.withAlpha (0.85f));
        g.fillRoundedRectangle (bounds.getX() + 14.0f, bounds.getY() + 1.0f, bounds.getWidth() - 28.0f, 2.5f, 1.2f);
    }

    // Border
    const juce::Colour borderCol = (isMidiLearning || dropTarget)
        ? Palette::accentCoral
        : (selected ? vCol.withAlpha (0.85f) : (hovered ? Palette::borderBright : Palette::borderSubtle));
    g.setColour (borderCol);
    g.drawRoundedRectangle (bounds.reduced (0.75f), 10.0f, (selected || isMidiLearning || dropTarget) ? 1.6f : 1.0f);

    // Top-left engine badge pill
    const juce::Rectangle<float> badgeRect (9.0f, 8.0f, 34.0f, 18.0f);
    const auto eCol = engineColour (currentModel); // engine identity accent
    g.setColour (Palette::bgWell);
    g.fillRoundedRectangle (badgeRect, 4.0f);
    g.setColour (eCol.withAlpha (0.14f));
    g.fillRoundedRectangle (badgeRect, 4.0f);
    g.setColour (eCol.withAlpha (0.70f));
    g.drawRoundedRectangle (badgeRect, 4.0f, 0.9f);
    g.setColour (eCol);
    g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
    g.drawText (modelName (currentModel), badgeRect, juce::Justification::centred);

    // Optional amber lock indicator badge (Smart Randomize protection)
    if (isLocked)
    {
        const juce::Rectangle<float> lockRect (47.0f, 8.0f, 18.0f, 18.0f);
        g.setColour (Palette::ledAmber.withAlpha (0.20f));
        g.fillRoundedRectangle (lockRect, 4.0f);
        g.setColour (Palette::ledAmber);
        g.drawRoundedRectangle (lockRect, 4.0f, 0.9f);
        // Tiny padlock glyph
        const float cx = lockRect.getCentreX();
        const float cy = lockRect.getCentreY();
        g.drawRoundedRectangle (cx - 3.5f, cy - 0.5f, 7.0f, 5.2f, 1.2f, 1.1f);
        juce::Path shackle;
        shackle.addCentredArc (cx, cy - 0.8f, 2.3f, 2.6f, 0.0f, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
        g.strokePath (shackle, juce::PathStrokeType (1.1f));
    }

    // SC / SM / FX micro-LEDs; MIDI Learn takes their place while it waits
    if (! isMidiLearning)
    {
        const auto drawLed = [&] (const juce::Rectangle<int>& r, const char* txt, bool on, juce::Colour onCol)
        {
            const auto rf = r.toFloat();
            g.setColour (on ? onCol.withAlpha (0.18f) : Palette::bgControl);
            g.fillRoundedRectangle (rf, 3.0f);
            g.setColour (on ? onCol.withAlpha (0.88f) : Palette::borderBright.withAlpha (0.78f));
            g.drawRoundedRectangle (rf.reduced (0.5f), 3.0f, 0.9f);
            g.setColour (on ? onCol : Palette::textMuted);
            g.setFont (juce::FontOptions (8.4f, juce::Font::bold));
            g.drawText (txt, rf, juce::Justification::centred);
        };
        drawLed (scLedRect, "SC", ledSculpt, vCol);
        drawLed (smLedRect, "SM", ledSample, Palette::textPrimary);
        drawLed (fxLedRect, "FX", ledFx, juce::Colour (0xff62b8ff));
    }

    if (isMidiLearning)
    {
        const juce::Rectangle<float> learnRect (9.0f, 30.0f, 56.0f, 16.0f);
        g.setColour (Palette::accentCoral.withAlpha (0.22f));
        g.fillRoundedRectangle (learnRect, 4.0f);
        g.setColour (Palette::accentCoral);
        g.drawRoundedRectangle (learnRect, 4.0f, 0.9f);
        g.setFont (juce::FontOptions (8.8f, juce::Font::bold));
        g.drawText ("LEARN...", learnRect, juce::Justification::centred);
    }

    // M / S micro-toggles
    const auto drawMiniToggle = [&] (const juce::Rectangle<int>& r, const char* txt, bool active, juce::Colour activeCol)
    {
        const auto rf = r.toFloat();
        g.setColour (active ? activeCol : Palette::bgControl);
        g.fillRoundedRectangle (rf, 4.0f);
        g.setColour (active ? activeCol.brighter (0.2f) : Palette::borderBright.withAlpha (0.78f));
        g.drawRoundedRectangle (rf, 4.0f, 0.9f);
        g.setColour (active ? Palette::bgDeep : Palette::textMuted);
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.drawText (txt, rf, juce::Justification::centred);
    };
    drawMiniToggle (muteRect, "M", isMuted, Palette::ledRed);
    drawMiniToggle (soloRect, "S", isSoloed, Palette::ledAmber);

    // Subtle draggable WAV export handle below M/S
    {
        const auto df = dragExportRect.toFloat();
        g.setColour (dragHover ? Palette::bgModuleHover : Palette::bgControl.withAlpha (0.72f));
        g.fillRoundedRectangle (df, 4.0f);
        g.setColour (dragHover ? Palette::accentCoral : Palette::borderSubtle);
        g.drawRoundedRectangle (df, 4.0f, 0.9f);
        icons::drawAudioDragExport (g, df.reduced (2.5f),
                                    dragHover ? Palette::accentCoral : Palette::textMuted.brighter (0.15f));
    }

    // Center luminous LED halo ring + voice icon
    const float cx = bounds.getCentreX();
    const float cy = bounds.getCentreY() - 6.0f;
    const float haloR = std::min (34.0f, std::min (bounds.getWidth(), bounds.getHeight()) * 0.24f);

    // Outer activity glow
    if (hitFlash > 0.02f || selected)
    {
        const float glowAlpha = std::min (0.42f, (selected ? 0.12f : 0.0f) + hitFlash * 0.36f) * alphaScale;
        g.setColour (vCol.withAlpha (glowAlpha));
        g.fillEllipse (cx - haloR * 1.28f, cy - haloR * 1.28f, haloR * 2.56f, haloR * 2.56f);
    }

    // Inner recessed circle
    g.setColour (Palette::bgWell);
    g.fillEllipse (cx - haloR, cy - haloR, haloR * 2.0f, haloR * 2.0f);

    // LED ring stroke
    const float ringAlpha = std::min (1.0f, 0.42f + hitFlash * 0.58f) * alphaScale;
    g.setColour (vCol.withAlpha (ringAlpha));
    g.drawEllipse (cx - haloR, cy - haloR, haloR * 2.0f, haloR * 2.0f, selected ? 2.0f : 1.5f);

    // Voice vector icon
    const float iconSize = haloR * 1.28f;
    drawVoiceIcon (g, voiceIndex,
                   { cx - iconSize * 0.5f, cy - iconSize * 0.5f, iconSize, iconSize },
                   vCol.brighter (0.18f).withAlpha (alphaScale),
                   1.65f);

    // Voice name
    const float bottomY = bounds.getBottom() - 42.0f;
    g.setColour (Palette::textPrimary.withAlpha (alphaScale));
    g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
    g.drawText (info.name, juce::Rectangle<float> (10.0f, bottomY, bounds.getWidth() - 20.0f, 16.0f),
                juce::Justification::centredLeft, true);

    // MIDI note + output bus + dB readout row
    const float metaY = bounds.getBottom() - 25.0f;
    g.setFont (juce::FontOptions (10.2f));
    g.setColour (Palette::textMuted);
    const juce::String busText = (currentOutputBus <= 0)
        ? "MAIN"
        : (juce::String (currentOutputBus * 2 + 1) + "-" + juce::String (currentOutputBus * 2 + 2));
    g.drawText (midiNoteToName (currentMidiNote) + juce::String::fromUTF8 (" · ") + busText,
                juce::Rectangle<float> (10.0f, metaY, bounds.getWidth() * 0.56f, 13.0f),
                juce::Justification::centredLeft, true);

    g.setColour (Palette::textSecondary);
    g.drawText (formatDbReadout (currentVolDb),
                juce::Rectangle<float> (bounds.getWidth() * 0.52f, metaY, bounds.getWidth() * 0.48f - 10.0f, 13.0f),
                juce::Justification::centredRight, true);

    // Bottom real-time peak bar
    const juce::Rectangle<float> meterRect (10.0f, bounds.getBottom() - 9.0f, bounds.getWidth() - 20.0f, 4.0f);
    g.setColour (Palette::bgWell);
    g.fillRoundedRectangle (meterRect, 2.0f);

    if (displayPeak > 0.003f)
    {
        const float db = 20.0f * std::log10 (std::max (1.0e-4f, displayPeak));
        const float norm = std::clamp ((db + 48.0f) / 48.0f, 0.0f, 1.0f);
        const float fillW = std::max (3.0f, meterRect.getWidth() * norm);
        const juce::Colour meterCol = (norm > 0.90f) ? Palette::ledRed : (norm > 0.74f ? Palette::ledAmber : vCol);
        g.setColour (meterCol.withAlpha (alphaScale * 0.92f));
        g.fillRoundedRectangle (meterRect.withWidth (fillW), 2.0f);
        // Crisp leading peak cap
        g.setColour (Palette::textPrimary.withAlpha (alphaScale * 0.85f));
        g.fillRoundedRectangle (meterRect.getX() + std::max (0.0f, fillW - 2.2f), meterRect.getY(), 2.2f, meterRect.getHeight(), 1.0f);
    }
}

void VoicePadCard::mouseMove (const juce::MouseEvent& e)
{
    const auto pt = e.getPosition();
    const bool overDrag = dragExportRect.contains (pt);
    if (overDrag != dragHover)
    {
        dragHover = overDrag;
        repaint();
    }

    juce::String tip;
    if (overDrag)
        tip = "Drag to DAW as 24-bit WAV (respects Tune, Decay, trimpots, SCULPT, Sample Layer & optional Master Buss)";
    else if (muteRect.contains (pt))
        tip = isMuted ? "Unmute this voice" : "Mute this voice";
    else if (soloRect.contains (pt))
        tip = isSoloed ? "Unsolo this voice" : "Solo this voice";
    else if (scLedRect.contains (pt))
        tip = ledSculpt ? "SC (Sculpt): shaping this voice. Click to open SCULPT." : "SC (Sculpt): neutral. Click to open SCULPT.";
    else if (smLedRect.contains (pt))
        tip = ledSample ? "SM (Sample Layer): playing (Mix > 0%). Click to open SAMPLE." : "SM (Sample Layer): off. Click to open SAMPLE.";
    else if (fxLedRect.contains (pt))
        tip = ledFx ? "FX (Channel Strip): EQ/Comp active. Click to open CHANNEL STRIP." : "FX (Channel Strip): EQ/Comp neutral. Click to open CHANNEL STRIP.";
    if (getTooltip() != tip)
        setTooltip (tip);
}

void VoicePadCard::mouseDown (const juce::MouseEvent& e)
{
    const auto pt = e.getPosition();
    dragExportArmed = false;
    dragExportTriggered = false;

    if (muteRect.contains (pt))
    {
        if (onMuteToggle)
            onMuteToggle (voiceIndex, ! isMuted);
        return;
    }

    if (soloRect.contains (pt))
    {
        if (onSoloToggle)
            onSoloToggle (voiceIndex, ! isSoloed);
        return;
    }

    if (! isMidiLearning && ! e.mods.isPopupMenu())
    {
        if (scLedRect.contains (pt))
        {
            if (onSculptLedClick)
                onSculptLedClick (voiceIndex);
            return;
        }
        if (smLedRect.contains (pt))
        {
            if (onSampleLedClick)
                onSampleLedClick (voiceIndex);
            return;
        }
        if (fxLedRect.contains (pt))
        {
            if (onFxLedClick)
                onFxLedClick (voiceIndex);
            return;
        }
    }

    if (e.mods.isRightButtonDown() || e.mods.isPopupMenu())
    {
        if (onSelectOnly)
            onSelectOnly (voiceIndex);
        if (onContextMenu)
            onContextMenu (voiceIndex);
        return;
    }

    if (dragExportRect.contains (pt))
    {
        dragExportArmed = true;
        if (onSelectOnly)
            onSelectOnly (voiceIndex);
        return;
    }

    // Vertical position controls audition velocity: top = soft (0.35), bottom = hard (1.0)
    const float yNorm = std::clamp (e.position.y / std::max (1.0f, static_cast<float> (getHeight())), 0.0f, 1.0f);
    const float vel01 = 0.35f + yNorm * 0.65f;
    hitFlash = std::max (hitFlash, vel01);
    repaint();

    if (onPadTrigger)
        onPadTrigger (voiceIndex, vel01);
}

void VoicePadCard::mouseDrag (const juce::MouseEvent& e)
{
    if (dragExportArmed && ! dragExportTriggered && e.getDistanceFromDragStart() >= 4)
    {
        dragExportTriggered = true;
        if (onDragExport)
            onDragExport (voiceIndex);
    }
}

void VoicePadCard::mouseUp (const juce::MouseEvent&)
{
    if (dragExportArmed && ! dragExportTriggered)
    {
        hitFlash = std::max (hitFlash, 0.85f);
        repaint();
        if (onPadTrigger)
            onPadTrigger (voiceIndex, 0.85f);
    }
    dragExportArmed = false;
    dragExportTriggered = false;
}

// ============================================================================
// ChoiceSegments
// ============================================================================

ChoiceSegments::ChoiceSegments (std::initializer_list<const char*> segmentLabels, juce::Colour accentColour, bool toggleMode)
    : accent (accentColour), toggle (toggleMode)
{
    setLabels (segmentLabels);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void ChoiceSegments::setLabels (std::initializer_list<const char*> segmentLabels)
{
    labels.clear();
    for (const char* l : segmentLabels)
        labels.emplace_back (l);
    repaint();
}

void ChoiceSegments::setIndex (int newIndex)
{
    if (index != newIndex)
    {
        index = newIndex;
        repaint();
    }
}

int ChoiceSegments::segmentAt (juce::Point<int> p) const noexcept
{
    const auto inner = getLocalBounds().reduced (toggle ? 0 : 2);
    if (labels.empty() || ! inner.contains (p))
        return -1;
    const int w = std::max (1, inner.getWidth() / static_cast<int> (labels.size()));
    return std::clamp ((p.x - inner.getX()) / w, 0, static_cast<int> (labels.size()) - 1);
}

void ChoiceSegments::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    const juce::Font font (juce::FontOptions (fontSize, juce::Font::bold));
    g.setFont (font);

    if (toggle)
    {
        const bool on = index != 0;
        const bool hot = hover == 0;
        if (on)
        {
            g.setColour (accent.withAlpha (0.20f));
            g.fillRoundedRectangle (r, 4.0f);
            g.setColour (accent.withAlpha (0.88f));
            g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);
            g.setColour (accent.brighter (0.25f));
        }
        else
        {
            g.setColour (hot ? Palette::bgControl : Palette::bgWell);
            g.fillRoundedRectangle (r, 4.0f);
            g.setColour (hot ? Palette::borderBright : Palette::borderSubtle.withAlpha (0.8f));
            g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 0.8f);
            g.setColour (hot ? accent.withAlpha (0.85f) : Palette::textMuted);
        }
        g.drawText (labels.empty() ? juce::String() : labels.front(), r, juce::Justification::centred, false);
        return;
    }

    g.setColour (Palette::bgWell);
    g.fillRoundedRectangle (r, 4.5f);
    g.setColour (Palette::borderSubtle);
    g.drawRoundedRectangle (r.reduced (0.5f), 4.5f, 0.8f);

    const auto inner = r.reduced (2.0f);
    const float w = inner.getWidth() / static_cast<float> (std::max<std::size_t> (1, labels.size()));
    for (std::size_t i = 0; i < labels.size(); ++i)
    {
        const juce::Rectangle<float> seg (inner.getX() + w * static_cast<float> (i), inner.getY(), w, inner.getHeight());
        const bool on = static_cast<int> (i) == index;
        if (on)
        {
            g.setColour (accent.withAlpha (0.22f));
            g.fillRoundedRectangle (seg.reduced (0.5f), 3.2f);
            g.setColour (accent.withAlpha (0.85f));
            g.drawRoundedRectangle (seg.reduced (0.8f), 3.2f, 0.9f);
        }
        else if (static_cast<int> (i) == hover)
        {
            g.setColour (accent.withAlpha (0.08f));
            g.fillRoundedRectangle (seg.reduced (0.5f), 3.2f);
        }
        g.setColour (on ? accent.brighter (0.25f) : (static_cast<int> (i) == hover ? accent.withAlpha (0.8f) : Palette::textMuted));
        g.drawText (labels[i], seg, juce::Justification::centred, false);
    }
}

void ChoiceSegments::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        return;
    const int seg = segmentAt (e.getPosition());
    if (seg < 0)
        return;
    if (toggle)
    {
        if (onSelect)
            onSelect (index != 0 ? 0 : 1);
        return;
    }
    if (seg == index)
        return;
    if (onSelect)
        onSelect (seg);
}

void ChoiceSegments::mouseMove (const juce::MouseEvent& e)
{
    const int seg = segmentAt (e.getPosition());
    if (seg != hover)
    {
        hover = seg;
        repaint();
    }
}

// ============================================================================
// EngineSelector
// ============================================================================

EngineSelector::EngineSelector()
{
    setTooltip ("Engine of this voice: CLUB, WARM, PCM, SNAP or REZA, the free synth (one Undo step)");
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void EngineSelector::setModel (reza::Model m)
{
    if (current != m)
    {
        current = m;
        repaint();
    }
}

int EngineSelector::segmentAt (juce::Point<int> p) const noexcept
{
    const auto b = getLocalBounds().reduced (static_cast<int> (synui::kSelectorPad));
    if (! b.contains (p))
        return -1;
    return synui::selectorSegmentAt (static_cast<float> (p.x - b.getX()), static_cast<float> (b.getWidth()));
}

void EngineSelector::paint (juce::Graphics& g)
{
    const auto all = getLocalBounds().toFloat();
    g.setColour (Palette::bgWell);
    g.fillRoundedRectangle (all, 7.0f);
    g.setColour (Palette::borderBright);
    g.drawRoundedRectangle (all.reduced (0.5f), 7.0f, 1.0f);

    const auto b = getLocalBounds().reduced (static_cast<int> (synui::kSelectorPad)).toFloat();
    for (int i = 0; i < reza::kNumModels; ++i)
    {
        const auto m = static_cast<reza::Model> (i);
        const auto col = engineColour (m);
        const bool isRezaSeg = m == reza::Model::MReza;
        const juce::Rectangle<float> seg (b.getX() + synui::selectorSegmentX (i, b.getWidth()), b.getY(),
                                          synui::selectorSegmentW (i, b.getWidth()), b.getHeight());
        const bool on = (m == current);
        if (on)
        {
            g.setColour (col.withAlpha (isRezaSeg ? 0.20f : 0.16f));
            g.fillRoundedRectangle (seg.reduced (1.0f), 5.0f);
            g.setColour (col.withAlpha (0.90f));
            g.drawRoundedRectangle (seg.reduced (1.0f), 5.0f, 1.2f);
        }
        else if (i == hoverSegment)
        {
            g.setColour (col.withAlpha (0.07f));
            g.fillRoundedRectangle (seg.reduced (1.0f), 5.0f);
        }
        g.setColour (on ? (isRezaSeg ? col.brighter (0.2f) : col)
                        : (i == hoverSegment ? col.withAlpha (0.90f) : (isRezaSeg ? col.withAlpha (0.82f) : Palette::textMuted)));
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.drawText (reza::modelName (m), seg, juce::Justification::centred, false);

        // Thin separator between the four classic engines and the own synth
        if (i == 3)
        {
            const float sepX = seg.getRight() + synui::kSelectorSepW * 0.5f;
            g.setColour (Palette::borderBright.withAlpha (0.85f));
            g.drawVerticalLine (juce::roundToInt (sepX), b.getY() + 3.0f, b.getBottom() - 3.0f);
        }
    }
}

void EngineSelector::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        return;
    const int seg = segmentAt (e.getPosition());
    if (seg < 0)
        return;
    const auto m = static_cast<reza::Model> (seg);
    if (m == current)
        return;
    current = m;
    repaint();
    if (onSelect)
        onSelect (m);
}

void EngineSelector::mouseMove (const juce::MouseEvent& e)
{
    const int seg = segmentAt (e.getPosition());
    if (seg != hoverSegment)
    {
        hoverSegment = seg;
        repaint();
    }
}

// ============================================================================
// VoiceDragExportButton
// ============================================================================

VoiceDragExportButton::VoiceDragExportButton()
{
    setRepaintsOnMouseActivity (true);
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    setIncludeMasterBus (true);
}

void VoiceDragExportButton::setIncludeMasterBus (bool shouldInclude)
{
    includeMasterBus = shouldInclude;
    setTooltip (includeMasterBus
        ? "Drag to DAW as 24-bit WAV (Master Drum Buss ON · click for options)"
        : "Drag to DAW as 24-bit WAV (Dry Pre-Master · click for options)");
    repaint();
}

void VoiceDragExportButton::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    const float radius = 6.0f;

    juce::Colour fill = Palette::bgControl;
    if (pressed)
        fill = fill.brighter (0.12f);
    else if (hovered)
        fill = fill.brighter (0.06f);

    g.setColour (fill);
    g.fillRoundedRectangle (bounds, radius);

    g.setColour (hovered ? Palette::accentCoral : Palette::borderBright);
    g.drawRoundedRectangle (bounds, radius, 1.0f);

    icons::drawAudioDragExport (g, bounds.reduced (4.0f, 3.5f),
                                hovered ? Palette::accentCoral : Palette::textSecondary);

    // Subtle status dot indicating whether Master Drum Buss is included
    g.setColour (includeMasterBus ? Palette::accentCoral : Palette::textMuted);
    g.fillEllipse (bounds.getRight() - 6.0f, bounds.getBottom() - 6.0f, 3.5f, 3.5f);
}

void VoiceDragExportButton::mouseDown (const juce::MouseEvent& e)
{
    pressed = true;
    dragTriggered = false;
    repaint();
    if (e.mods.isRightButtonDown() || e.mods.isPopupMenu())
    {
        pressed = false;
        repaint();
        if (onMenuClick)
            onMenuClick();
    }
}

void VoiceDragExportButton::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragTriggered && ! e.mods.isRightButtonDown() && e.getDistanceFromDragStart() >= 4)
    {
        dragTriggered = true;
        if (onStartDrag)
            onStartDrag();
    }
}

void VoiceDragExportButton::mouseUp (const juce::MouseEvent& e)
{
    const bool wasPressed = pressed;
    const bool wasDragged = dragTriggered;
    pressed = false;
    dragTriggered = false;
    repaint();

    if (wasPressed && ! wasDragged && ! e.mods.isRightButtonDown())
    {
        if (onMenuClick)
            onMenuClick();
    }
}

// ============================================================================
// InlinePercentPill
// ============================================================================

InlinePercentPill::InlinePercentPill (juce::String labelText, float defaultPct)
    : label (std::move (labelText)),
      defaultValue (std::clamp (defaultPct, 0.0f, 100.0f)),
      value (std::clamp (defaultPct, 0.0f, 100.0f))
{
    setRepaintsOnMouseActivity (true);
    setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
}

void InlinePercentPill::setValue (float newValue, bool notify)
{
    const float clamped = std::clamp (newValue, 0.0f, 100.0f);
    if (std::fabs (clamped - value) > 1.0e-3f)
    {
        value = clamped;
        repaint();
        if (notify && onValueChange)
            onValueChange (value);
    }
}

void InlinePercentPill::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    const float radius = 6.0f;

    g.setColour (Palette::bgWell);
    g.fillRoundedRectangle (r, radius);

    const float frac = std::clamp (value * 0.01f, 0.0f, 1.0f);
    if (frac > 0.002f)
    {
        auto fillArea = r.reduced (1.5f);
        fillArea.setWidth (fillArea.getWidth() * frac);
        g.setColour (Palette::accentCoral.withAlpha (dragging ? 0.36f : 0.24f));
        g.fillRoundedRectangle (fillArea, radius - 1.5f);

        auto bottomBar = r.reduced (3.0f, 1.5f);
        bottomBar = bottomBar.removeFromBottom (2.5f);
        bottomBar.setWidth (bottomBar.getWidth() * frac);
        g.setColour (Palette::accentCoral);
        g.fillRoundedRectangle (bottomBar, 1.2f);
    }

    g.setColour (dragging ? Palette::accentCoral : (hovered ? Palette::borderBright : Palette::borderSubtle));
    g.drawRoundedRectangle (r, radius, 1.0f);

    auto inner = getLocalBounds().reduced (9, 0);
    g.setColour (Palette::textSecondary);
    g.setFont (juce::FontOptions (9.8f, juce::Font::bold));
    g.drawText (label, inner.removeFromLeft (68), juce::Justification::centredLeft);

    g.setColour (Palette::textPrimary);
    g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
    g.drawText (juce::String (static_cast<int> (std::lround (value))) + "%",
                inner, juce::Justification::centredRight);
}

void InlinePercentPill::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isRightButtonDown() || e.mods.isPopupMenu())
    {
        const std::string labelCopy = label.toStdString();
        NumericParamSpec spec { labelCopy.c_str(), 0.0f, 100.0f, defaultValue, NumericUnitKind::Percent };
        juce::Component::SafePointer<InlinePercentPill> safeSelf (this);
        showNumericEntryPopup (*this, spec, value, Palette::accentCoral, [safeSelf] (float newVal)
        {
            if (safeSelf == nullptr)
                return;
            if (safeSelf->onDragStart) safeSelf->onDragStart();
            safeSelf->setValue (newVal, true);
            if (safeSelf->onDragEnd) safeSelf->onDragEnd();
        });
        return;
    }

    if (e.mods.isLeftButtonDown())
    {
        dragging = true;
        dragStartValue = value;
        dragStartX = e.position.x;
        if (onDragStart)
            onDragStart();
        repaint();
    }
}

void InlinePercentPill::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging)
        return;
    const float dx = e.position.x - dragStartX;
    const float sensitivity = e.mods.isShiftDown() ? 0.18f : 0.72f;
    setValue (dragStartValue + dx * sensitivity, true);
}

void InlinePercentPill::mouseUp (const juce::MouseEvent&)
{
    if (dragging)
    {
        dragging = false;
        if (onDragEnd)
            onDragEnd();
        repaint();
    }
}

void InlinePercentPill::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.mods.isShiftDown())
    {
        const std::string labelCopy = label.toStdString();
        NumericParamSpec spec { labelCopy.c_str(), 0.0f, 100.0f, defaultValue, NumericUnitKind::Percent };
        juce::Component::SafePointer<InlinePercentPill> safeSelf (this);
        showNumericEntryPopup (*this, spec, value, Palette::accentCoral, [safeSelf] (float newVal)
        {
            if (safeSelf == nullptr)
                return;
            if (safeSelf->onDragStart) safeSelf->onDragStart();
            safeSelf->setValue (newVal, true);
            if (safeSelf->onDragEnd) safeSelf->onDragEnd();
        });
        return;
    }

    if (onDragStart) onDragStart();
    setValue (defaultValue, true);
    if (onDragEnd) onDragEnd();
}

void InlinePercentPill::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const float step = e.mods.isShiftDown() ? 1.0f : 4.0f;
    if (onDragStart) onDragStart();
    setValue (value + (wheel.deltaY >= 0.0f ? step : -step), true);
    if (onDragEnd) onDragEnd();
}

} // namespace reza::ui
