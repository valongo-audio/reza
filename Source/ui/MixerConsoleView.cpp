#include "MixerConsoleView.h"
#include "../PluginProcessor.h"
#include "../RezaChannelStripUi.h"
#include "RezaLookAndFeel.h"

#include <algorithm>
#include <cmath>

namespace reza::ui
{

namespace
{

constexpr const char* kCellShortNames[kNumVoices] = {
    "KICK A", "SNARE A", "CLAP", "CL HAT", "OP HAT", "LOW TOM", "RIMSHOT", "CRASH",
    "KICK B", "SNARE B", "HI TOM", "CONGA", "COWBELL", "RIDE", "SHAKER", "MID TOM"
};

juce::String formatOutShortLabel (int outBus)
{
    if (outBus <= 0)
        return "MAIN";
    return "D" + juce::String (outBus);
}

juce::String formatOutTooltip (int outBus, bool dawBusActive)
{
    if (outBus <= 0)
        return "Output: MAIN Drum Buss (1-2). Click to route to Direct Out.";
    const int chStart = outBus * 2 + 1;
    const int chEnd   = outBus * 2 + 2;
    if (dawBusActive)
        return "Direct Out D" + juce::String (outBus) + " (CH " + juce::String (chStart)
               + "-" + juce::String (chEnd) + ", active in DAW). Click to change.";
    return "Assigned to D" + juce::String (outBus) + " (CH " + juce::String (chStart)
           + "-" + juce::String (chEnd) + ", disabled in DAW -> MAIN). Click to change.";
}

void styleMuteSoloButton (juce::TextButton& btn, bool isSolo)
{
    btn.setButtonText ("");
    btn.setClickingTogglesState (false);
    btn.setTooltip (isSolo ? "Solo voice" : "Mute voice");
    btn.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
    btn.setColour (juce::TextButton::buttonOnColourId, isSolo ? Palette::ledAmber : Palette::ledRed);
    btn.setColour (juce::TextButton::textColourOffId, Palette::textMuted);
    btn.setColour (juce::TextButton::textColourOnId, Palette::bgDeep);
}

void drawMuteSoloLabel (juce::Graphics& g, const juce::TextButton& btn, const char* letter, float fontSize = 10.2f)
{
    const bool on = btn.getToggleState();
    g.setColour (on ? Palette::bgDeep : Palette::textMuted);
    g.setFont (juce::FontOptions (fontSize, juce::Font::bold));
    g.drawText (letter, btn.getBounds().toFloat(), juce::Justification::centred, false);
}

void showVoiceOutputMenu (RezaAudioProcessor& processor,
                          int voiceIndex,
                          juce::Component& target,
                          std::function<void()> onChanged)
{
    auto& bank = processor.getParamBank();
    const int curBus = bank.getOutputBus (voiceIndex);
    const auto& selfInfo = kVoiceInfo[static_cast<std::size_t> (voiceIndex)];

    juce::PopupMenu menu;
    menu.addSectionHeader (juce::String (selfInfo.name).toUpperCase() + " OUTPUT");
    menu.addItem (1, juce::String::fromUTF8 ("MAIN \xc2\xb7 Drum Buss (1-2)"), true, curBus == 0);
    menu.addSeparator();

    for (int b = 1; b <= kNumVoices; ++b)
    {
        const int chStart = b * 2 + 1;
        const int chEnd   = b * 2 + 2;
        const auto& vInfo = kVoiceInfo[static_cast<std::size_t> (b - 1)];
        const bool active = processor.isOutputBusActiveInHost (b);
        juce::String label = "D" + juce::String (b) + " (CH " + juce::String (chStart) + "-" + juce::String (chEnd)
            + juce::String::fromUTF8 (") \xc2\xb7 ") + vInfo.name;
        if (! active)
            label += " [DAW off]";
        menu.addItem (100 + b, label, true, curBus == b);
    }

    reza::ui::menus::show (menu, target, juce::PopupMenu::Options().withTargetComponent (&target),
                                         [&processor, voiceIndex, cb = std::move (onChanged)] (int chosenId)
    {
        if (chosenId == 0)
            return;

        int nextBus = -1;
        if (chosenId == 1)
            nextBus = 0;
        else if (chosenId >= 101 && chosenId <= 100 + kNumVoices)
            nextBus = chosenId - 100;
        else
            return;

        processor.beginUndoTransaction ("Channel Output");
        processor.getParamBank().setOutputBus (voiceIndex, nextBus);
        processor.commitUndoTransaction();
        processor.notifyKitRoutingChanged();
        if (cb)
            cb();
    });
}

void drawOutRoutingPill (juce::Graphics& g,
                         juce::Rectangle<float> outPill,
                         int currentOutBus,
                         bool dawBusActive,
                         const juce::String& labelText,
                         float fontSize)
{
    const bool isDirect = (currentOutBus > 0);
    const bool isDirectActive = isDirect && dawBusActive;
    const bool isDirectInactive = isDirect && ! dawBusActive;

    g.setColour (isDirect ? Palette::bgModuleHover : Palette::bgControl);
    g.fillRoundedRectangle (outPill, 4.0f);
    g.setColour (isDirectActive ? Palette::ledGreen.withAlpha (0.75f)
                                : (isDirectInactive ? Palette::ledAmber.withAlpha (0.75f) : Palette::borderBright));
    g.drawRoundedRectangle (outPill, 4.0f, 0.9f);

    const float dotX = outPill.getX() + 7.0f;
    const float dotY = outPill.getCentreY() - 2.3f;
    if (isDirectActive)
    {
        g.setColour (Palette::ledGreen);
        g.fillEllipse (dotX, dotY, 4.6f, 4.6f);
    }
    else if (isDirectInactive)
    {
        g.setColour (Palette::ledAmber);
        g.drawEllipse (dotX, dotY, 4.6f, 4.6f, 1.1f);
    }
    else
    {
        g.setColour (Palette::accentCoral.withAlpha (0.85f));
        g.fillEllipse (dotX, dotY, 4.6f, 4.6f);
    }

    g.setColour (isDirectInactive ? Palette::ledAmber : Palette::textPrimary);
    g.setFont (juce::FontOptions (fontSize, juce::Font::bold));
    g.drawText (labelText,
                outPill.withTrimmedLeft (13.0f).withTrimmedRight (12.0f),
                juce::Justification::centred);

    const float cx = outPill.getRight() - 8.0f;
    const float cy = outPill.getCentreY();
    juce::Path ch;
    ch.startNewSubPath (cx - 2.4f, cy - 1.1f);
    ch.lineTo (cx, cy + 1.6f);
    ch.lineTo (cx + 2.4f, cy - 1.1f);
    g.setColour (Palette::textMuted);
    g.strokePath (ch, juce::PathStrokeType (1.25f));
}

const juce::Colour kEqAccent { 0xff5ab4ff };

void drawEngineChip (juce::Graphics& g, juce::Rectangle<float> r, reza::Model m, float alpha = 1.0f, float fontSize = 9.4f)
{
    const auto col = engineColour (m);
    g.setColour (col.withAlpha (0.13f * alpha));
    g.fillRoundedRectangle (r, 3.5f);
    g.setColour (col.withAlpha (0.70f * alpha));
    g.drawRoundedRectangle (r.reduced (0.5f), 3.5f, 0.9f);
    g.setColour (col.withAlpha (alpha));
    g.setFont (juce::FontOptions (fontSize, juce::Font::bold));
    g.drawText (modelName (m), r, juce::Justification::centred, false);
}

void drawModulePanel (juce::Graphics& g, juce::Rectangle<int> bounds, const char* title, juce::Colour accent)
{
    const auto mf = bounds.toFloat();
    g.setColour (Palette::bgModule);
    g.fillRoundedRectangle (mf, 7.0f);
    g.setColour (Palette::borderBright.withAlpha (0.75f));
    g.drawRoundedRectangle (mf.reduced (0.5f), 7.0f, 1.0f);

    g.setColour (accent.withAlpha (0.90f));
    g.fillRoundedRectangle (mf.getX() + 10.0f, mf.getY() + 8.0f, 3.0f, 14.0f, 1.5f);

    g.setColour (Palette::textPrimary);
    g.setFont (juce::FontOptions (10.8f, juce::Font::bold));
    g.drawText (title, bounds.getX() + 18, bounds.getY() + 6, bounds.getWidth() - 26, 18,
                juce::Justification::centredLeft);
}

/** Small mono badge at the right of a module title (TPT SVF, PRE-EQ, POST-FADER...). */
void drawModuleBadge (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& text, juce::Colour col)
{
    g.setColour (col.withAlpha (0.12f));
    g.fillRoundedRectangle (r, 3.5f);
    g.setColour (col);
    g.setFont (juce::FontOptions (8.6f, juce::Font::bold));
    g.drawText (text, r, juce::Justification::centred, false);
}

juce::String formatHzReadout (float hz)
{
    if (hz >= 1000.0f)
        return juce::String (hz / 1000.0f, hz >= 10000.0f ? 1 : 1) + " kHz";
    return juce::String (static_cast<int> (std::lround (hz))) + " Hz";
}

juce::String formatSignedDb (float db)
{
    if (std::fabs (db) < 0.05f)
        return "0.0 dB";
    return juce::String (db > 0.0f ? "+" : "") + juce::String (db, 1) + " dB";
}

void drawAuditionSpeakerIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    g.setColour (col);
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    const float s  = std::min (r.getWidth(), r.getHeight()) * 0.38f;

    juce::Path play;
    play.startNewSubPath (cx - s * 0.65f, cy - s * 0.72f);
    play.lineTo (cx + s * 0.82f, cy);
    play.lineTo (cx - s * 0.65f, cy + s * 0.72f);
    play.closeSubPath();
    g.fillPath (play);
}

} // namespace

// ============================================================================
// StripPanDial (Horizontal L / C / R pan slider)
// ============================================================================

StripPanDial::StripPanDial()
{
    setRepaintsOnMouseActivity (true);
    setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
}

void StripPanDial::setValue (float newPanPct, bool notify)
{
    const float clamped = std::clamp (newPanPct, -100.0f, 100.0f);
    if (std::fabs (clamped - value) > 1.0e-3f)
    {
        value = clamped;
        repaint();
        if (notify && onValueChange)
            onValueChange (value);
    }
}

void StripPanDial::setAccentColour (juce::Colour c)
{
    if (accentColour != c)
    {
        accentColour = c;
        repaint();
    }
}

void StripPanDial::setDimmed (bool shouldDim)
{
    if (dimmed != shouldDim)
    {
        dimmed = shouldDim;
        repaint();
    }
}

void StripPanDial::paint (juce::Graphics& g)
{
    const float alpha = dimmed ? 0.50f : 1.0f;
    auto area = getLocalBounds().toFloat();
    auto topRow = area.removeFromTop (12.0f);

    g.setColour (Palette::textMuted.withAlpha (alpha));
    g.setFont (juce::FontOptions (9.2f, juce::Font::bold));
    g.drawText ("PAN", topRow.removeFromLeft (28.0f), juce::Justification::centredLeft);

    g.setColour ((dragging ? Palette::textPrimary : Palette::textSecondary).withAlpha (alpha));
    g.setFont (juce::FontOptions (10.2f, juce::Font::bold));
    g.drawText (formatPanReadout (value), topRow, juce::Justification::centredRight);

    auto trackBox = area.reduced (0.5f, 1.0f);
    g.setColour (Palette::bgWell);
    g.fillRoundedRectangle (trackBox, 3.5f);
    g.setColour (dragging ? accentColour : (hovered ? Palette::borderBright : Palette::borderSubtle));
    g.drawRoundedRectangle (trackBox, 3.5f, 0.8f);

    const float padX = 5.0f;
    const float trackLeft = trackBox.getX() + padX;
    const float trackRight = trackBox.getRight() - padX;
    const float trackW = std::max (8.0f, trackRight - trackLeft);
    const float midX = trackLeft + trackW * 0.5f;
    const float norm = std::clamp ((value + 100.0f) / 200.0f, 0.0f, 1.0f);
    const float thumbX = trackLeft + norm * trackW;

    g.setColour (Palette::borderBright.withAlpha (0.65f));
    g.drawVerticalLine (static_cast<int> (trackLeft),  trackBox.getY() + 2.0f, trackBox.getBottom() - 2.0f);
    g.drawVerticalLine (static_cast<int> (midX),       trackBox.getY() + 1.5f, trackBox.getBottom() - 1.5f);
    g.drawVerticalLine (static_cast<int> (trackRight), trackBox.getY() + 2.0f, trackBox.getBottom() - 2.0f);

    if (std::fabs (thumbX - midX) > 1.0f)
    {
        const float fx = std::min (midX, thumbX);
        const float fw = std::fabs (thumbX - midX);
        g.setColour (accentColour.withAlpha (0.34f * alpha));
        g.fillRect (fx, trackBox.getY() + 2.0f, fw, trackBox.getHeight() - 4.0f);
    }

    const float thumbW = 6.5f;
    const juce::Rectangle<float> thumb (thumbX - thumbW * 0.5f, trackBox.getY() + 1.2f, thumbW, trackBox.getHeight() - 2.4f);
    g.setColour (Palette::bgModuleHover);
    g.fillRoundedRectangle (thumb, 1.8f);
    g.setColour ((dragging ? accentColour : Palette::textPrimary).withAlpha (alpha));
    g.drawRoundedRectangle (thumb, 1.8f, 0.9f);
}

void StripPanDial::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isRightButtonDown() || e.mods.isPopupMenu())
    {
        NumericParamSpec spec { "Pan", -100.0f, 100.0f, 0.0f, NumericUnitKind::Pan };
        juce::Component::SafePointer<StripPanDial> safeSelf (this);
        showNumericEntryPopup (*this, spec, value, accentColour, [safeSelf] (float newVal)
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
        dragStartVal = value;
        dragStartX = e.position.x;
        if (onDragStart)
            onDragStart();
        repaint();
    }
}

void StripPanDial::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging)
        return;
    const float dx = e.position.x - dragStartX;
    const float sensitivity = e.mods.isShiftDown() ? 0.45f : 1.75f;
    setValue (dragStartVal + dx * sensitivity, true);
}

void StripPanDial::mouseUp (const juce::MouseEvent&)
{
    if (dragging)
    {
        dragging = false;
        if (onDragEnd)
            onDragEnd();
        repaint();
    }
}

void StripPanDial::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.mods.isShiftDown())
    {
        NumericParamSpec spec { "Pan", -100.0f, 100.0f, 0.0f, NumericUnitKind::Pan };
        juce::Component::SafePointer<StripPanDial> safeSelf (this);
        showNumericEntryPopup (*this, spec, value, accentColour, [safeSelf] (float newVal)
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
    setValue (0.0f, true);
    if (onDragEnd) onDragEnd();
}

void StripPanDial::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const float step = e.mods.isShiftDown() ? 1.5f : 6.0f;
    if (onDragStart) onDragStart();
    setValue (value + (wheel.deltaY >= 0.0f ? step : -step), true);
    if (onDragEnd) onDragEnd();
}

// ============================================================================
// StripVolFader
// ============================================================================

StripVolFader::StripVolFader()
{
    setRepaintsOnMouseActivity (true);
    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
}

float StripVolFader::dbToNorm (float db) noexcept
{
    if (db <= -59.5f)
        return 0.0f;
    const float lin = std::clamp ((db + 60.0f) / 66.0f, 0.0f, 1.0f);
    return std::pow (lin, 1.65f);
}

float StripVolFader::normToDb (float norm) noexcept
{
    const float n = std::clamp (norm, 0.0f, 1.0f);
    if (n <= 0.001f)
        return -60.0f;
    const float lin = std::pow (n, 1.0f / 1.65f);
    return std::clamp (-60.0f + lin * 66.0f, -60.0f, 6.0f);
}

void StripVolFader::getTrackGeometry (float& trackTop, float& trackBot, float& trackCx) const noexcept
{
    const auto r = getLocalBounds().toFloat();
    trackTop = r.getY() + 6.0f;
    trackBot = r.getBottom() - 6.0f;
    trackCx  = r.getX() + r.getWidth() * 0.54f;
}

void StripVolFader::setValueDb (float db, bool notify)
{
    const float clamped = std::clamp (db, -60.0f, 6.0f);
    if (std::fabs (clamped - valueDb) > 1.0e-3f)
    {
        valueDb = clamped;
        repaint();
        if (notify && onValueChange)
            onValueChange (valueDb);
    }
}

void StripVolFader::setPeakLevel (float peakLinear)
{
    const float clamped = std::clamp (peakLinear, 0.0f, 1.25f);
    float normPeak = 0.0f;
    if (clamped > 0.004f)
    {
        const float db = 20.0f * std::log10 (std::max (1.0e-4f, clamped));
        normPeak = std::clamp ((db + 48.0f) / 51.0f, 0.0f, 1.0f);
    }
    const float next = (normPeak > smoothPeak) ? normPeak : (smoothPeak * 0.80f);
    if (std::fabs (next - smoothPeak) > 0.004f || next > 0.005f)
    {
        smoothPeak = (next < 0.005f) ? 0.0f : next;
        repaint();
    }
}

void StripVolFader::setGainReductionDb (float grDb)
{
    const float target = std::clamp (grDb, 0.0f, 24.0f);
    const float next = (target > smoothGrDb) ? target : (smoothGrDb * 0.82f);
    const float settled = (next < 0.05f) ? 0.0f : next;
    if (std::fabs (settled - smoothGrDb) > 0.02f)
    {
        smoothGrDb = settled;
        repaint();
    }
}

void StripVolFader::setAccentColour (juce::Colour c)
{
    if (accentColour != c)
    {
        accentColour = c;
        repaint();
    }
}

void StripVolFader::setSelected (bool isSelected)
{
    if (selected != isSelected)
    {
        selected = isSelected;
        repaint();
    }
}

void StripVolFader::setDimmed (bool shouldDim)
{
    if (dimmed != shouldDim)
    {
        dimmed = shouldDim;
        repaint();
    }
}

void StripVolFader::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    const float alpha = dimmed ? 0.50f : 1.0f;

    g.setColour (Palette::bgWell);
    g.fillRoundedRectangle (r, 4.5f);
    g.setColour (dragging ? accentColour : (hovered ? Palette::borderBright : Palette::borderSubtle));
    g.drawRoundedRectangle (r, 4.5f, 0.8f);

    float trackTop = 0.0f;
    float trackBot = 0.0f;
    float trackCx = 0.0f;
    getTrackGeometry (trackTop, trackBot, trackCx);
    const float trackH = std::max (18.0f, trackBot - trackTop);

    struct DbTick { float db; const char* label; };
    constexpr DbTick compactTicks[3] = {
        {   0.0f, "0"   },
        { -12.0f, "-12" },
        { -24.0f, "-24" }
    };
    constexpr DbTick fullTicks[4] = {
        {   0.0f, "0"   },
        {  -6.0f, "-6"  },
        { -12.0f, "-12" },
        { -24.0f, "-24" }
    };
    const bool showFullTicks = (trackH >= 74.0f);
    const DbTick* ticksPtr = showFullTicks ? fullTicks : compactTicks;
    const int tickCount = showFullTicks ? 4 : 3;

    const float labelRight = r.getX() + 26.0f;
    const float tickLeft   = labelRight + 2.0f;
    const float tickRight  = trackCx - 13.0f;

    g.setFont (juce::FontOptions (8.6f, juce::Font::bold));
    for (int i = 0; i < tickCount; ++i)
    {
        const auto& tk = ticksPtr[i];
        const float ty = trackBot - dbToNorm (tk.db) * trackH;
        const bool isUnity = (std::fabs (tk.db) < 0.1f);
        g.setColour (isUnity ? Palette::textSecondary : Palette::borderBright.withAlpha (0.72f));
        if (tickRight > tickLeft)
            g.drawHorizontalLine (static_cast<int> (ty), tickLeft, tickRight);
        g.drawHorizontalLine (static_cast<int> (ty), trackCx + 13.0f, trackCx + 19.0f);

        g.setColour (isUnity ? Palette::textSecondary : Palette::textMuted);
        g.drawText (tk.label,
                    juce::Rectangle<float> (r.getX() + 2.0f, ty - 5.0f, labelRight - r.getX() - 2.0f, 10.0f),
                    juce::Justification::centredRight, false);
    }

    // Fader slot groove
    g.setColour (Palette::bgDeep);
    g.fillRoundedRectangle (trackCx - 2.0f, trackTop, 4.0f, trackH, 2.0f);

    // Active fill below fader thumb
    const float faderNorm = dbToNorm (valueDb);
    const float capY = trackBot - faderNorm * trackH;
    g.setColour (accentColour.withAlpha (0.45f * alpha));
    g.fillRoundedRectangle (trackCx - 1.5f, capY, 3.0f, trackBot - capY, 1.5f);

    // Hardware fader cap
    const float capW = 24.0f;
    const float capH = 12.0f;
    const juce::Rectangle<float> cap (trackCx - capW * 0.5f, capY - capH * 0.5f, capW, capH);
    g.setColour (hovered || dragging ? Palette::bgModuleHover.brighter (0.06f) : Palette::bgModuleHover);
    g.fillRoundedRectangle (cap, 2.5f);
    g.setColour ((selected || dragging) ? accentColour : Palette::borderBright);
    g.drawRoundedRectangle (cap, 2.5f, 1.0f);
    g.setColour (accentColour.brighter (0.25f).withAlpha (alpha));
    g.fillRect (cap.getX() + 3.0f, cap.getCentreY() - 0.8f, cap.getWidth() - 6.0f, 1.6f);

    // Integrated vertical peak meter on right side of well
    const float meterW = 10.0f;
    const float meterRightPad = 7.0f;
    const juce::Rectangle<float> meterBg (r.getRight() - meterRightPad - meterW, trackTop, meterW, trackH);
    g.setColour (Palette::bgDeep);
    g.fillRoundedRectangle (meterBg, 2.5f);
    if (smoothPeak > 0.008f)
    {
        const float mh = meterBg.getHeight() * std::clamp (smoothPeak, 0.0f, 1.0f);
        const juce::Rectangle<float> mFill (meterBg.getX(), meterBg.getBottom() - mh, meterBg.getWidth(), mh);
        juce::ColourGradient grad (Palette::ledRed,   meterBg.getX(), meterBg.getY(),
                                   Palette::ledGreen, meterBg.getX(), meterBg.getBottom(), false);
        grad.addColour (0.28, Palette::ledAmber);
        g.setGradientFill (grad);
        g.setOpacity (alpha);
        g.fillRoundedRectangle (mFill, 2.5f);
    }

    // Gain-reduction micro-bar (ChannelComp), hanging from the top of the well beside the meter
    {
        const juce::Rectangle<float> grBg (meterBg.getRight() + 2.0f, trackTop, 3.0f, trackH);
        g.setColour (Palette::bgDeep);
        g.fillRoundedRectangle (grBg, 1.5f);
        if (smoothGrDb > 0.05f)
        {
            const float gh = grBg.getHeight() * std::clamp (smoothGrDb / 12.0f, 0.0f, 1.0f);
            g.setColour (Palette::accentCoral.withAlpha (alpha));
            g.fillRoundedRectangle (grBg.getX(), grBg.getY(), grBg.getWidth(), std::max (2.0f, gh), 1.5f);
        }
    }
}

void StripVolFader::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isRightButtonDown() || e.mods.isPopupMenu())
    {
        NumericParamSpec spec { "Volume", -60.0f, 6.0f, 0.0f, NumericUnitKind::Decibels };
        juce::Component::SafePointer<StripVolFader> safeSelf (this);
        showNumericEntryPopup (*this, spec, valueDb, accentColour, [safeSelf] (float newVal)
        {
            if (safeSelf == nullptr)
                return;
            if (safeSelf->onDragStart) safeSelf->onDragStart();
            safeSelf->setValueDb (newVal, true);
            if (safeSelf->onDragEnd) safeSelf->onDragEnd();
        });
        return;
    }

    if (! e.mods.isLeftButtonDown())
        return;

    dragging = true;
    dragStartY = e.position.y;
    if (onDragStart)
        onDragStart();

    if (! e.mods.isShiftDown())
    {
        float trackTop = 0.0f;
        float trackBot = 0.0f;
        float trackCx = 0.0f;
        getTrackGeometry (trackTop, trackBot, trackCx);
        const float trackH = std::max (18.0f, trackBot - trackTop);
        const float curCapY = trackBot - dbToNorm (valueDb) * trackH;
        if (std::fabs (e.position.y - curCapY) > 9.0f)
        {
            const float targetNorm = std::clamp ((trackBot - e.position.y) / trackH, 0.0f, 1.0f);
            setValueDb (normToDb (targetNorm), true);
        }
    }

    dragStartNorm = dbToNorm (valueDb);
    repaint();
}

void StripVolFader::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging)
        return;
    float trackTop = 0.0f;
    float trackBot = 0.0f;
    float trackCx = 0.0f;
    getTrackGeometry (trackTop, trackBot, trackCx);
    const float trackH = std::max (18.0f, trackBot - trackTop);
    const float dy = dragStartY - e.position.y;
    const float scale = e.mods.isShiftDown() ? 0.25f : 1.0f;
    setValueDb (normToDb (dragStartNorm + (dy / trackH) * scale), true);
}

void StripVolFader::mouseUp (const juce::MouseEvent&)
{
    if (dragging)
    {
        dragging = false;
        if (onDragEnd)
            onDragEnd();
        repaint();
    }
}

void StripVolFader::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.mods.isShiftDown())
    {
        NumericParamSpec spec { "Volume", -60.0f, 6.0f, 0.0f, NumericUnitKind::Decibels };
        juce::Component::SafePointer<StripVolFader> safeSelf (this);
        showNumericEntryPopup (*this, spec, valueDb, accentColour, [safeSelf] (float newVal)
        {
            if (safeSelf == nullptr)
                return;
            if (safeSelf->onDragStart) safeSelf->onDragStart();
            safeSelf->setValueDb (newVal, true);
            if (safeSelf->onDragEnd) safeSelf->onDragEnd();
        });
        return;
    }

    if (onDragStart) onDragStart();
    setValueDb (0.0f, true);
    if (onDragEnd) onDragEnd();
}

void StripVolFader::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const float stepDb = e.mods.isShiftDown() ? 0.3f : 1.2f;
    if (onDragStart) onDragStart();
    setValueDb (valueDb + (wheel.deltaY >= 0.0f ? stepDb : -stepDb), true);
    if (onDragEnd) onDragEnd();
}

// ============================================================================
// MixGridCell (2x8 MIX grid cell)
// ============================================================================

MixGridCell::MixGridCell (int voiceIdx, RezaAudioProcessor& processor)
    : voiceIndex (std::clamp (voiceIdx, 0, kNumVoices - 1)),
      processorRef (processor)
{
    const auto vCol = voiceColour (voiceIndex);
    setRepaintsOnMouseActivity (true);

    openStripBtn.setButtonText ("");
    openStripBtn.setTooltip ("Open CHANNEL STRIP for " + juce::String (kVoiceInfo[static_cast<std::size_t> (voiceIndex)].name));
    openStripBtn.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
    openStripBtn.setColour (juce::TextButton::buttonOnColourId, Palette::bgModuleHover);
    openStripBtn.onClick = [this]
    {
        if (onSelectVoice)
            onSelectVoice (voiceIndex);
        if (onOpenChannelStrip)
            onOpenChannelStrip (voiceIndex);
    };
    addAndMakeVisible (openStripBtn);

    volFader.setAccentColour (vCol);
    volFader.setTooltip ("Channel Volume (-inf to +6.0 dB, double-click = 0.0 dB, right-click = numeric)");
    volFader.onDragStart = [this]
    {
        const int idx = voiceParamIndex (voiceIndex, VoiceParam::Volume);
        if (activeDragParamPtr != nullptr) *activeDragParamPtr = idx;
        processorRef.beginUndoTransaction ("Channel Volume");
        if (auto* hp = processorRef.getHostParam (idx)) hp->beginChangeGesture();
    };
    volFader.onValueChange = [this] (float db)
    {
        const int idx = voiceParamIndex (voiceIndex, VoiceParam::Volume);
        processorRef.getParamBank().set (idx, db);
        if (auto* hp = processorRef.getHostParam (idx))
            hp->setValueNotifyingHost (hp->convertTo0to1 (db));
        currentVolDb = db;
        repaint (dbPillArea);
    };
    volFader.onDragEnd = [this]
    {
        const int idx = voiceParamIndex (voiceIndex, VoiceParam::Volume);
        if (auto* hp = processorRef.getHostParam (idx)) hp->endChangeGesture();
        if (activeDragParamPtr != nullptr) *activeDragParamPtr = -1;
        processorRef.commitUndoTransaction();
        if (onStateChanged) onStateChanged();
    };
    addAndMakeVisible (volFader);

    panDial.setAccentColour (vCol);
    panDial.setTooltip ("Channel Stereo Pan (drag horizontally, double-click = Center, right-click = numeric)");
    panDial.onDragStart = [this]
    {
        const int idx = voiceParamIndex (voiceIndex, VoiceParam::Pan);
        if (activeDragParamPtr != nullptr) *activeDragParamPtr = idx;
        processorRef.beginUndoTransaction ("Channel Pan");
        if (auto* hp = processorRef.getHostParam (idx)) hp->beginChangeGesture();
    };
    panDial.onValueChange = [this] (float v)
    {
        const int idx = voiceParamIndex (voiceIndex, VoiceParam::Pan);
        processorRef.getParamBank().set (idx, v);
        if (auto* hp = processorRef.getHostParam (idx))
            hp->setValueNotifyingHost (hp->convertTo0to1 (v));
    };
    panDial.onDragEnd = [this]
    {
        const int idx = voiceParamIndex (voiceIndex, VoiceParam::Pan);
        if (auto* hp = processorRef.getHostParam (idx)) hp->endChangeGesture();
        if (activeDragParamPtr != nullptr) *activeDragParamPtr = -1;
        processorRef.commitUndoTransaction();
        if (onStateChanged) onStateChanged();
    };
    addAndMakeVisible (panDial);

    for (auto* ind : { &eqIndBtn, &cmpIndBtn, &roomIndBtn })
    {
        ind->setButtonText ("");
        ind->setAlpha (0.01f); // Clickable target over custom-drawn EQ / CMP / RM pills
        ind->onClick = [this]
        {
            if (onSelectVoice)
                onSelectVoice (voiceIndex);
            if (onOpenChannelStrip)
                onOpenChannelStrip (voiceIndex);
        };
        addAndMakeVisible (*ind);
    }

    styleMuteSoloButton (muteBtn, false);
    muteBtn.setButtonText ("");
    muteBtn.onClick = [this]
    {
        processorRef.setParamFromUi (voiceParamIndex (voiceIndex, VoiceParam::Mute), isMuted ? 0.0f : 1.0f);
        if (onStateChanged) onStateChanged();
    };
    addAndMakeVisible (muteBtn);

    styleMuteSoloButton (soloBtn, true);
    soloBtn.setButtonText ("");
    soloBtn.onClick = [this]
    {
        processorRef.setParamFromUi (voiceParamIndex (voiceIndex, VoiceParam::Solo), isSoloed ? 0.0f : 1.0f);
        if (onStateChanged) onStateChanged();
    };
    addAndMakeVisible (soloBtn);

    outBtn.setButtonText ("");
    outBtn.setAlpha (0.01f);
    outBtn.onClick = [this]
    {
        showVoiceOutputMenu (processorRef, voiceIndex, outBtn, [this]
        {
            if (onStateChanged)
                onStateChanged();
        });
    };
    addAndMakeVisible (outBtn);
}

void MixGridCell::syncState (bool isSelected, bool anySoloActive, float peakLevel, float gainReductionDb)
{
    const auto& bank = processorRef.getParamBank();
    selected = isSelected;
    currentModel = bank.getVoiceModel (voiceIndex);
    isMuted = bank.getVoice (voiceIndex, VoiceParam::Mute) > 0.5f;
    isSoloed = bank.getVoice (voiceIndex, VoiceParam::Solo) > 0.5f;
    isDimmed = isMuted || (anySoloActive && ! isSoloed);
    currentPeak = std::clamp (peakLevel, 0.0f, 1.5f);
    hitFlash = std::max (hitFlash * 0.72f, std::min (1.0f, currentPeak * 1.4f));

    if (muteBtn.getToggleState() != isMuted)
        muteBtn.setToggleState (isMuted, juce::dontSendNotification);
    if (soloBtn.getToggleState() != isSoloed)
        soloBtn.setToggleState (isSoloed, juce::dontSendNotification);

    const int activeDrag = (activeDragParamPtr != nullptr) ? *activeDragParamPtr : -1;

    currentRoomSendPct = bank.getVoice (voiceIndex, VoiceParam::RoomSend);
    eqOn = chanui::eqActive (bank.getVoice (voiceIndex, VoiceParam::EqHpf),
                             bank.getVoice (voiceIndex, VoiceParam::EqLow),
                             bank.getVoice (voiceIndex, VoiceParam::EqMid),
                             bank.getVoice (voiceIndex, VoiceParam::EqHigh));
    compOn = chanui::compActive (bank.getVoice (voiceIndex, VoiceParam::CompThresh),
                                 bank.getVoice (voiceIndex, VoiceParam::CompMakeup));
    eqIndBtn.setTooltip (juce::String ("EQ (Channel EQ): ") + (eqOn ? "active" : "neutral")
                         + " — click to open Channel Strip");
    cmpIndBtn.setTooltip (juce::String ("CMP (Channel Comp): ") + (compOn ? "active" : "off")
                          + (gainReductionDb > 0.05f ? ", GR " + juce::String (gainReductionDb, 1) + " dB" : juce::String())
                          + " — click to open Channel Strip");
    roomIndBtn.setTooltip ("RM (Room Send): " + juce::String (static_cast<int> (std::lround (currentRoomSendPct)))
                           + "% — click to open Channel Strip");

    const int panIdx = voiceParamIndex (voiceIndex, VoiceParam::Pan);
    if (panIdx != activeDrag)
        panDial.setValue (bank.get (panIdx), false);
    panDial.setDimmed (isDimmed);

    const int volIdx = voiceParamIndex (voiceIndex, VoiceParam::Volume);
    const float volVal = bank.get (volIdx);
    if (volIdx != activeDrag)
        volFader.setValueDb (volVal, false);
    currentVolDb = volFader.getValueDb();
    volFader.setSelected (selected);
    volFader.setDimmed (isDimmed);
    volFader.setPeakLevel (isDimmed ? 0.0f : currentPeak);
    volFader.setGainReductionDb (isDimmed ? 0.0f : gainReductionDb);

    currentOutBus = bank.getOutputBus (voiceIndex);
    dawBusActive = (currentOutBus <= 0) || processorRef.isOutputBusActiveInHost (currentOutBus);
    outBtn.setTooltip (formatOutTooltip (currentOutBus, dawBusActive));

    repaint();
}

void MixGridCell::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    const auto vCol = voiceColour (voiceIndex);
    const float dimAlpha = isDimmed ? 0.50f : 1.0f;

    juce::Colour bg = selected ? Palette::bgModule : Palette::bgRack;
    if (hovered && ! selected)
        bg = bg.brighter (0.025f);
    g.setColour (bg);
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (selected ? vCol.withAlpha (0.90f) : (hovered ? Palette::borderBright : Palette::borderSubtle));
    g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, selected ? 1.3f : 1.0f);

    // Top family colour bar
    g.setColour (vCol.withAlpha (selected ? 0.95f : 0.72f));
    g.fillRoundedRectangle (r.getX() + 5.0f, r.getY() + 2.0f, r.getWidth() - 10.0f, 2.5f, 1.2f);

    // Header: mini hit-flash LED + legible voice name + vector icon inside openStripBtn
    {
        const auto hdr = headerArea.toFloat();
        const float ledR = 3.2f;
        const float ledX = hdr.getX() + 2.0f;
        const float ledY = hdr.getCentreY() - ledR;
        if (hitFlash > 0.05f)
        {
            g.setColour (vCol.withAlpha (hitFlash * 0.45f * dimAlpha));
            g.fillEllipse (ledX - 2.0f, ledY - 2.0f, (ledR + 2.0f) * 2.0f, (ledR + 2.0f) * 2.0f);
        }
        g.setColour (hitFlash > 0.05f ? vCol.brighter (0.25f) : vCol.withAlpha (0.70f));
        g.fillEllipse (ledX, ledY, ledR * 2.0f, ledR * 2.0f);

        const auto nameRect = hdr.withTrimmedLeft (11.0f).withTrimmedRight (static_cast<float> (chipArea.getWidth()) + 3.0f);
        g.setColour (Palette::textPrimary.withAlpha (dimAlpha));
        g.setFont (juce::FontOptions (11.2f, juce::Font::bold));
        g.drawText (kCellShortNames[voiceIndex], nameRect, juce::Justification::centredLeft, true);

        drawEngineChip (g, chipArea.toFloat(), currentModel, dimAlpha);
    }

    // dB readout pill
    {
        const auto dbf = dbPillArea.toFloat();
        g.setColour (Palette::bgWell);
        g.fillRoundedRectangle (dbf, 3.5f);
        g.setColour (Palette::borderSubtle.withAlpha (0.75f));
        g.drawRoundedRectangle (dbf, 3.5f, 0.7f);
        g.setColour (Palette::textPrimary.withAlpha (dimAlpha));
        g.setFont (juce::FontOptions (10.8f, juce::Font::bold));
        g.drawText (formatDbReadout (currentVolDb), dbf, juce::Justification::centred);
    }

    // EQ / CMP / RM pills: lit when the block acts
    auto drawIndPill = [&] (const juce::TextButton& btn, const char* text, bool active, juce::Colour activeCol)
    {
        const auto bf = btn.getBounds().toFloat();
        g.setColour (active ? activeCol.withAlpha (0.22f * dimAlpha) : Palette::bgControl);
        g.fillRoundedRectangle (bf, 3.5f);
        g.setColour (active ? activeCol.withAlpha (0.88f * dimAlpha)
                            : (btn.isMouseOver() ? Palette::borderBright : Palette::borderBright.withAlpha (0.72f)));
        g.drawRoundedRectangle (bf, 3.5f, 0.85f);

        g.setColour (active ? activeCol.brighter (0.20f).withAlpha (dimAlpha) : Palette::textMuted);
        g.setFont (juce::FontOptions (9.6f, juce::Font::bold));
        g.drawText (text, bf, juce::Justification::centred);
    };

    drawIndPill (eqIndBtn,  "EQ",  eqOn,                            kEqAccent);
    drawIndPill (cmpIndBtn, "CMP", compOn,                          Palette::accentCoral);
    drawIndPill (roomIndBtn, "RM", currentRoomSendPct >= 1.0f,      Palette::ledGreen);

    // Quick OUT routing pill
    drawOutRoutingPill (g, outBtn.getBounds().toFloat(),
                        currentOutBus, dawBusActive,
                        formatOutShortLabel (currentOutBus), 10.6f);
}

void MixGridCell::paintOverChildren (juce::Graphics& g)
{
    const auto vCol = voiceColour (voiceIndex);
    const auto osb = openStripBtn.getBounds().toFloat();
    icons::drawOpenChannelStrip (g, osb.reduced (2.5f),
                                 openStripBtn.isMouseOver() ? vCol.brighter (0.25f) : Palette::textSecondary);
    drawMuteSoloLabel (g, muteBtn, "M", 10.4f);
    drawMuteSoloLabel (g, soloBtn, "S", 10.4f);
}

void MixGridCell::resized()
{
    auto area = getLocalBounds().reduced (5, 4);
    area.removeFromTop (2); // top accent bar clearance

    headerArea = area.removeFromTop (22);
    chipArea = juce::Rectangle<int> (headerArea.getRight() - 30, headerArea.getY() + 2, 30, headerArea.getHeight() - 5);

    area.removeFromTop (2);
    dbPillArea = area.removeFromTop (16);
    openStripBtn.setBounds (dbPillArea.getRight() - 16, dbPillArea.getY(), 16, 16);
    dbPillArea.removeFromRight (20);
    area.removeFromTop (2);

    // Bottom stack: OUT -> M/S -> EQ/CMP/RM -> PAN
    outBtn.setBounds (area.removeFromBottom (19));
    area.removeFromBottom (3);

    auto msRow = area.removeFromBottom (19);
    const int msW = (msRow.getWidth() - 4) / 2;
    muteBtn.setBounds (msRow.removeFromLeft (msW));
    msRow.removeFromLeft (4);
    soloBtn.setBounds (msRow);
    area.removeFromBottom (3);

    auto indRow = area.removeFromBottom (16);
    const int indGap = 3;
    const int indW = (indRow.getWidth() - indGap * 2) / 3;
    eqIndBtn.setBounds (indRow.removeFromLeft (indW));
    indRow.removeFromLeft (indGap);
    cmpIndBtn.setBounds (indRow.removeFromLeft (indW));
    indRow.removeFromLeft (indGap);
    roomIndBtn.setBounds (indRow);
    area.removeFromBottom (3);

    panDial.setBounds (area.removeFromBottom (25));
    area.removeFromBottom (3);

    volFader.setBounds (area);
}

void MixGridCell::mouseDown (const juce::MouseEvent& e)
{
    if (headerArea.contains (e.getPosition()))
    {
        if (onSelectVoice)
            onSelectVoice (voiceIndex);

        if (! e.mods.isRightButtonDown())
        {
            const float xNorm = std::clamp (static_cast<float> (e.x - headerArea.getX())
                                            / std::max (1.0f, static_cast<float> (headerArea.getWidth())), 0.0f, 1.0f);
            const float vel01 = 0.60f + xNorm * 0.35f;
            hitFlash = 1.0f;
            repaint();
            if (onAuditionVoice)
                onAuditionVoice (voiceIndex, vel01);
        }
    }
}

// ============================================================================
// EqCurveView
// ============================================================================

void EqCurveView::setSettings (const reza::dsp::ChannelEqSettings& newSettings, bool isActive, juce::Colour accent)
{
    const auto same = [] (float a, float b) noexcept { return std::fabs (a - b) < 1.0e-6f; };
    if (isActive == active && accent == accentColour
        && same (newSettings.hpfHz, settings.hpfHz) && same (newSettings.lowDb, settings.lowDb)
        && same (newSettings.midDb, settings.midDb) && same (newSettings.midFreqHz, settings.midFreqHz)
        && same (newSettings.highDb, settings.highDb))
        return;
    settings = newSettings;
    active = isActive;
    accentColour = accent;
    repaint();
}

float EqCurveView::hzToX (float hz, juce::Rectangle<float> area) const noexcept
{
    const float t = std::log (std::clamp (hz, 20.0f, 20000.0f) / 20.0f) / std::log (1000.0f);
    return area.getX() + t * area.getWidth();
}

float EqCurveView::dbToY (float db, juce::Rectangle<float> area) const noexcept
{
    const float t = (std::clamp (db, -15.0f, 15.0f) + 15.0f) / 30.0f;
    return area.getBottom() - t * area.getHeight();
}

void EqCurveView::paint (juce::Graphics& g)
{
    const auto outer = getLocalBounds().toFloat();
    g.setColour (Palette::bgWell);
    g.fillRoundedRectangle (outer, 5.0f);
    g.setColour (Palette::borderSubtle);
    g.drawRoundedRectangle (outer.reduced (0.5f), 5.0f, 0.9f);

    auto plot = outer.reduced (1.0f);
    const auto labelStrip = plot.removeFromBottom (13.0f);
    plot = plot.reduced (0.0f, 3.0f);

    // Frequency grid and labels
    struct GridLine { float hz; const char* label; };
    constexpr GridLine grid[] = { { 40.0f, "40 Hz" }, { 100.0f, "100" }, { 1000.0f, "1 kHz" },
                                  { 7000.0f, "7 kHz" }, { 20000.0f, "20k" } };
    g.setFont (juce::FontOptions (8.6f, juce::Font::plain));
    for (const auto& gl : grid)
    {
        const float x = hzToX (gl.hz, plot);
        g.setColour (Palette::borderSubtle.withAlpha (0.55f));
        g.drawVerticalLine (static_cast<int> (x), plot.getY(), plot.getBottom());
        g.setColour (Palette::textMuted);
        const auto lr = juce::Rectangle<float> (x - 22.0f, labelStrip.getY(), 44.0f, labelStrip.getHeight());
        const auto clipped = lr.getRight() > outer.getRight() ? lr.withRightX (outer.getRight() - 1.0f) : lr;
        g.drawText (gl.label, clipped, gl.hz >= 20000.0f ? juce::Justification::centredRight : juce::Justification::centred, false);
    }

    // 0 dB reference
    {
        const float y0 = dbToY (0.0f, plot);
        float dash[2] = { 3.0f, 3.0f };
        g.setColour (Palette::borderBright.withAlpha (0.60f));
        g.drawDashedLine (juce::Line<float> (plot.getX(), y0, plot.getRight(), y0), dash, 2, 1.0f);
    }

    // Response curve (same TPT SVF maths as ChannelEq)
    const int steps = std::max (24, static_cast<int> (plot.getWidth() / 2.0f));
    juce::Path line;
    juce::Path area;
    for (int i = 0; i <= steps; ++i)
    {
        const float t = static_cast<float> (i) / static_cast<float> (steps);
        const float hz = 20.0f * std::pow (1000.0f, t);
        const float db = reza::chanui::eqResponseDb (settings, hz);
        const float x = plot.getX() + t * plot.getWidth();
        const float y = dbToY (db, plot);
        if (i == 0)
        {
            line.startNewSubPath (x, y);
            area.startNewSubPath (x, plot.getBottom());
            area.lineTo (x, y);
        }
        else
        {
            line.lineTo (x, y);
            area.lineTo (x, y);
        }
    }
    area.lineTo (plot.getRight(), plot.getBottom());
    area.closeSubPath();

    const auto curveCol = active ? accentColour : Palette::textMuted;
    {
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (plot.toNearestInt());
        juce::ColourGradient fill (curveCol.withAlpha (active ? 0.28f : 0.10f), plot.getX(), plot.getY(),
                                   curveCol.withAlpha (0.02f), plot.getX(), plot.getBottom(), false);
        g.setGradientFill (fill);
        g.fillPath (area);
        g.setColour (curveCol.withAlpha (active ? 0.95f : 0.55f));
        g.strokePath (line, juce::PathStrokeType (1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // Band handles: HPF, Low shelf, Mid bell, High shelf (shown only for the bands that act)
    auto handle = [&] (float hz, bool on)
    {
        const float x = hzToX (hz, plot);
        const float y = dbToY (reza::chanui::eqResponseDb (settings, hz), plot);
        g.setColour (Palette::bgDeep);
        g.fillEllipse (x - 4.2f, y - 4.2f, 8.4f, 8.4f);
        g.setColour (on ? curveCol : Palette::textMuted.withAlpha (0.6f));
        g.drawEllipse (x - 4.2f, y - 4.2f, 8.4f, 8.4f, 1.5f);
    };
    handle (settings.hpfHz > reza::dsp::ChannelEq::kHpfOffHz ? settings.hpfHz : 20.0f,
            settings.hpfHz > reza::dsp::ChannelEq::kHpfOffHz);
    handle (reza::dsp::ChannelEq::kLowShelfHz, std::fabs (settings.lowDb) > reza::dsp::ChannelEq::kBandOffDb);
    handle (settings.midFreqHz, std::fabs (settings.midDb) > reza::dsp::ChannelEq::kBandOffDb);
    handle (reza::dsp::ChannelEq::kHighShelfHz, std::fabs (settings.highDb) > reza::dsp::ChannelEq::kBandOffDb);
}

// ============================================================================
// GrMeterBar
// ============================================================================

void GrMeterBar::setGainReductionDb (float grDb)
{
    const float target = std::clamp (grDb, 0.0f, 24.0f);
    const float next = (target > smoothGrDb) ? target : (smoothGrDb * 0.84f);
    const float settled = (next < 0.05f) ? 0.0f : next;
    holdGrDb = (target > 0.05f) ? target : std::max (0.0f, holdGrDb - 0.12f);
    if (std::fabs (settled - smoothGrDb) > 0.02f)
        smoothGrDb = settled;
    repaint();
}

void GrMeterBar::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    const auto labelRect = r.removeFromTop (13.0f);
    const auto readRect = r.removeFromBottom (15.0f);

    g.setColour (Palette::textMuted);
    g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
    g.drawText ("GR", labelRect, juce::Justification::centred, false);

    const auto well = r.withSizeKeepingCentre (14.0f, r.getHeight()).reduced (0.0f, 2.0f);
    g.setColour (Palette::bgWell);
    g.fillRoundedRectangle (well, 3.0f);
    g.setColour (Palette::borderSubtle);
    g.drawRoundedRectangle (well, 3.0f, 0.8f);

    if (smoothGrDb > 0.05f)
    {
        const float h = std::max (3.0f, (well.getHeight() - 2.0f) * reza::chanui::grBarNorm (smoothGrDb));
        const juce::Rectangle<float> fill (well.getX() + 2.0f, well.getY() + 1.0f, well.getWidth() - 4.0f, h);
        juce::ColourGradient grad (Palette::accentCoral.brighter (0.15f), fill.getX(), fill.getY(),
                                   Palette::accentCoralDim, fill.getX(), fill.getBottom(), false);
        g.setGradientFill (grad);
        g.fillRoundedRectangle (fill, 2.5f);
    }

    g.setColour (smoothGrDb > 0.05f ? Palette::accentCoral : Palette::textMuted);
    g.setFont (juce::FontOptions (9.6f, juce::Font::bold));
    g.drawText (smoothGrDb > 0.05f ? "-" + juce::String (smoothGrDb, 1) : juce::String ("0.0"),
                readRect, juce::Justification::centred, false);
}

// ============================================================================
// BlockPowerButton
// ============================================================================

void BlockPowerButton::setOn (bool shouldBeOn, juce::Colour accent)
{
    if (on != shouldBeOn || accentColour != accent)
    {
        on = shouldBeOn;
        accentColour = accent;
        repaint();
    }
}

void BlockPowerButton::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (on ? accentColour.withAlpha (0.16f) : Palette::bgControl);
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (on ? accentColour.withAlpha (0.85f) : (hovered ? Palette::borderBright : Palette::borderSubtle));
    g.drawRoundedRectangle (r, 6.0f, 1.0f);

    const auto c = r.getCentre();
    const float rad = std::min (r.getWidth(), r.getHeight()) * 0.27f;
    juce::Path arc;
    arc.addCentredArc (c.x, c.y + 0.5f, rad, rad, 0.0f,
                       juce::MathConstants<float>::pi * 0.28f, juce::MathConstants<float>::pi * 1.72f, true);
    g.setColour (on ? accentColour : Palette::textMuted);
    g.strokePath (arc, juce::PathStrokeType (1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.drawLine (c.x, c.y - rad - 1.2f, c.x, c.y - 0.5f, 1.7f);
}

void BlockPowerButton::mouseUp (const juce::MouseEvent& e)
{
    if (getLocalBounds().contains (e.getPosition()) && ! e.mods.isRightButtonDown() && onClick)
        onClick();
}

// ============================================================================
// TwoWaySegment
// ============================================================================

TwoWaySegment::TwoWaySegment (juce::String leftText, juce::String rightText)
    : left (std::move (leftText)), right (std::move (rightText))
{
}

void TwoWaySegment::setSecondSelected (bool second, juce::Colour accent)
{
    if (secondOn != second || accentColour != accent)
    {
        secondOn = second;
        accentColour = accent;
        repaint();
    }
}

void TwoWaySegment::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (Palette::bgWell);
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (Palette::borderSubtle);
    g.drawRoundedRectangle (r, 5.0f, 0.9f);

    auto inner = r.reduced (2.0f);
    auto leftHalf = inner.removeFromLeft (inner.getWidth() * 0.5f);
    const auto selected = secondOn ? inner : leftHalf;
    g.setColour (accentColour);
    g.fillRoundedRectangle (selected, 3.5f);

    g.setFont (juce::FontOptions (9.4f, juce::Font::bold));
    g.setColour (secondOn ? Palette::textSecondary : Palette::bgDeep);
    g.drawText (left, leftHalf, juce::Justification::centred, false);
    g.setColour (secondOn ? Palette::bgDeep : Palette::textSecondary);
    g.drawText (right, inner, juce::Justification::centred, false);
}

void TwoWaySegment::mouseUp (const juce::MouseEvent& e)
{
    if (! getLocalBounds().contains (e.getPosition()) || e.mods.isRightButtonDown())
        return;
    const bool second = e.x >= getWidth() / 2;
    if (second != secondOn && onChange)
        onChange (second);
}

// ============================================================================
// VoiceSelectorCard (16-voice rail in CHANNEL STRIP view)
// ============================================================================

VoiceSelectorCard::VoiceSelectorCard (int voiceIdx, RezaAudioProcessor& processor)
    : voiceIndex (std::clamp (voiceIdx, 0, kNumVoices - 1)),
      processorRef (processor)
{
    setRepaintsOnMouseActivity (true);
}

void VoiceSelectorCard::syncState (bool isSelected, bool anySoloActive, float peakLevel)
{
    const auto& bank = processorRef.getParamBank();
    selected = isSelected;
    currentModel = bank.getVoiceModel (voiceIndex);
    const bool muted = bank.getVoice (voiceIndex, VoiceParam::Mute) > 0.5f;
    const bool soloed = bank.getVoice (voiceIndex, VoiceParam::Solo) > 0.5f;
    isDimmed = muted || (anySoloActive && ! soloed);
    hitFlash = std::max (hitFlash * 0.72f, std::min (1.0f, std::clamp (peakLevel, 0.0f, 1.5f) * 1.4f));
    repaint();
}

void VoiceSelectorCard::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    const auto vCol = voiceColour (voiceIndex);
    const float dimAlpha = isDimmed ? 0.50f : 1.0f;

    juce::Colour bg = selected ? vCol.withAlpha (0.14f).overlaidWith (Palette::bgModule) : Palette::bgRack;
    if (hovered && ! selected)
        bg = bg.brighter (0.03f);
    g.setColour (bg);
    g.fillRoundedRectangle (r, 5.5f);
    g.setColour (selected ? vCol : (hovered ? Palette::borderBright : Palette::borderSubtle));
    g.drawRoundedRectangle (r.reduced (0.5f), 5.5f, selected ? 1.5f : 1.0f);

    // Voice dot with hit flash halo
    const float dotR = 3.4f;
    const float dx = r.getX() + 9.0f;
    const float dy = r.getCentreY();
    if (hitFlash > 0.05f)
    {
        g.setColour (vCol.withAlpha (hitFlash * 0.40f * dimAlpha));
        g.fillEllipse (dx - dotR - 2.5f, dy - dotR - 2.5f, (dotR + 2.5f) * 2.0f, (dotR + 2.5f) * 2.0f);
    }
    g.setColour (vCol.withAlpha ((hitFlash > 0.05f ? 1.0f : 0.80f) * dimAlpha));
    g.fillEllipse (dx - dotR, dy - dotR, dotR * 2.0f, dotR * 2.0f);

    // Engine plate (right) and name
    const float chipW = 24.0f;
    const auto chip = juce::Rectangle<float> (r.getRight() - chipW - 4.0f, r.getCentreY() - 7.0f, chipW, 14.0f);
    drawEngineChip (g, chip, currentModel, dimAlpha, 8.6f);

    const auto nameRect = juce::Rectangle<float> (dx + 8.0f, r.getY(), chip.getX() - dx - 9.0f, r.getHeight());
    g.setColour (Palette::textPrimary.withAlpha (dimAlpha));
    g.setFont (juce::FontOptions (9.8f, juce::Font::bold));
    g.drawText (kVoiceInfo[static_cast<std::size_t> (voiceIndex)].name, nameRect,
                juce::Justification::centredLeft, true);
}

void VoiceSelectorCard::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isRightButtonDown())
    {
        hitFlash = 1.0f;
        repaint();
        if (onSelectAndAudition)
            onSelectAndAudition (voiceIndex);
    }
}

// ============================================================================
// VoiceRail (16 selector cards in two bank columns; CHANNEL STRIP and the expanded KIT view)
// ============================================================================

VoiceRail::VoiceRail (RezaAudioProcessor& processor)
{
    for (int v = 0; v < kNumVoices; ++v)
    {
        auto card = std::make_unique<VoiceSelectorCard> (v, processor);
        card->onSelectAndAudition = [this] (int idx)
        {
            if (onSelectAndAudition)
                onSelectAndAudition (idx);
        };
        addAndMakeVisible (*card);
        cards[static_cast<std::size_t> (v)] = std::move (card);
    }
}

void VoiceRail::syncState (int selectedVoice, bool anySoloActive, const std::array<float, kNumVoices>& voicePeaks)
{
    for (int v = 0; v < kNumVoices; ++v)
        cards[static_cast<std::size_t> (v)]->syncState (v == selectedVoice, anySoloActive,
                                                        voicePeaks[static_cast<std::size_t> (v)]);
}

void VoiceRail::paint (juce::Graphics& g)
{
    const auto spf = getLocalBounds().toFloat();
    g.setColour (Palette::bgRack.withAlpha (0.65f));
    g.fillRoundedRectangle (spf, 8.0f);
    g.setColour (Palette::borderSubtle);
    g.drawRoundedRectangle (spf.reduced (0.5f), 8.0f, 1.0f);

    auto hdr = headerBounds;
    const int colW = hdr.getWidth() / 2;
    g.setColour (Palette::textSecondary);
    g.setFont (juce::FontOptions (10.2f, juce::Font::bold));
    g.drawText ("BANK A (1-8)", hdr.removeFromLeft (colW), juce::Justification::centred);
    g.drawText ("BANK B (9-16)", hdr, juce::Justification::centred);
}

void VoiceRail::resized()
{
    auto selInner = getLocalBounds().reduced (6, 5);
    headerBounds = selInner.removeFromTop (18);
    selInner.removeFromTop (3);

    constexpr int kSelCols = 2;
    constexpr int kSelRows = 8;
    constexpr int kColGap = 6;
    constexpr int kRowGap = 4;

    const int colW = (selInner.getWidth() - kColGap) / kSelCols;
    const int rowH = (selInner.getHeight() - (kSelRows - 1) * kRowGap) / kSelRows;

    for (int col = 0; col < kSelCols; ++col)
    {
        const int x = selInner.getX() + col * (colW + kColGap);
        const int w = (col == kSelCols - 1) ? (selInner.getRight() - x) : colW;
        for (int row = 0; row < kSelRows; ++row)
        {
            const int v = col * kSelRows + row;
            const int y = selInner.getY() + row * (rowH + kRowGap);
            const int h = (row == kSelRows - 1) ? (selInner.getBottom() - y) : rowH;
            cards[static_cast<std::size_t> (v)]->setBounds (x, y, w, h);
        }
    }
}

// ============================================================================
// ChannelStripPanel (CHANNEL EQ + CHANNEL COMP over DJ FILTER, ROOM SEND, OUTPUT & METER)
// ============================================================================

ChannelStripPanel::ChannelStripPanel (RezaAudioProcessor& processor)
    : processorRef (processor)
{
    auto makeKnob = [this] (std::unique_ptr<RotaryKnob>& slot, const juce::String& label, float lo, float hi, float def,
                            bool bipolar, NumericUnitKind kind, VoiceParam param, const char* undoLabel,
                            const char* tip, std::function<juce::String (float)> fmt)
    {
        slot = std::make_unique<RotaryKnob> (label, lo, hi, def, bipolar, false);
        slot->setNumericUnitKind (kind);
        slot->setValueFormatter (std::move (fmt));
        slot->setTooltip (tip);
        bindKnobToVoiceParam (*slot, param, undoLabel);
        addAndMakeVisible (*slot);
    };

    // DJ FILTER, ROOM SEND, OUTPUT
    makeKnob (filterKnob, juce::String::fromUTF8 ("LPF \xc2\xb7 HPF"), -100.0f, 100.0f, 0.0f, true, NumericUnitKind::Filter, VoiceParam::Filter,
              "Channel Filter",
              "Channel DJ Filter before the EQ (-100% LP .. OFF .. +100% HP, double-click = OFF, right-click = numeric)",
              [] (float v) { return formatFilterReadout (v); });
    makeKnob (roomSendKnob, "SEND", 0.0f, 100.0f, 0.0f, false, NumericUnitKind::Percent, VoiceParam::RoomSend, "Room Send",
              "Space / Room Reverb Send, post-fader and post-pan, before the Master Bus (0% to 100%, double-click = 0%, right-click = numeric)",
              [] (float v) { return juce::String (static_cast<int> (std::lround (v))) + "%"; });
    makeKnob (panKnob, "PAN", -100.0f, 100.0f, 0.0f, true, NumericUnitKind::Pan, VoiceParam::Pan, "Channel Pan",
              "Channel Stereo Pan (L100 .. C .. R100, double-click = Center, right-click = numeric)",
              [] (float v) { return formatPanReadout (v); });
    makeKnob (levelKnob, "LEVEL", -60.0f, 6.0f, 0.0f, false, NumericUnitKind::Decibels, VoiceParam::Volume, "Channel Volume",
              "Channel Output Level (-inf to +6.0 dB, double-click = 0.0 dB, right-click = numeric)",
              [] (float v) { return formatDbReadout (v); });

    // CHANNEL EQ
    makeKnob (eqHpfKnob, "HPF", 20.0f, 400.0f, 20.0f, false, NumericUnitKind::Hertz, VoiceParam::EqHpf, "EQ HPF",
              "Channel EQ high-pass, 12 dB/oct, 20 - 400 Hz (double-click = OFF, right-click = numeric)",
              [] (float v) { return v <= 20.5f ? juce::String ("OFF") : formatHzReadout (v); });
    eqHpfKnob->setLogTaper (true);
    makeKnob (eqLowKnob, "LOW 95", -12.0f, 12.0f, 0.0f, true, NumericUnitKind::Decibels, VoiceParam::EqLow, "EQ Low",
              "Channel EQ low shelf at 95 Hz, -12 .. +12 dB (double-click = 0 dB, right-click = numeric)",
              [] (float v) { return formatSignedDb (v); });
    makeKnob (eqMidKnob, "MID", -12.0f, 12.0f, 0.0f, true, NumericUnitKind::Decibels, VoiceParam::EqMid, "EQ Mid",
              "Channel EQ mid bell (Q 1.0), -12 .. +12 dB (double-click = 0 dB, right-click = numeric)",
              [] (float v) { return formatSignedDb (v); });
    makeKnob (eqMidFreqKnob, "MID FRQ", 250.0f, 4500.0f, 1000.0f, false, NumericUnitKind::Hertz, VoiceParam::EqMidFreq,
              "EQ Mid Freq",
              "Channel EQ mid bell frequency, 250 Hz - 4.5 kHz (double-click = 1 kHz, right-click = numeric)",
              [] (float v) { return formatHzReadout (v); });
    eqMidFreqKnob->setLogTaper (true);
    makeKnob (eqHighKnob, "HIGH 7K", -12.0f, 12.0f, 0.0f, true, NumericUnitKind::Decibels, VoiceParam::EqHigh, "EQ High",
              "Channel EQ high shelf at 7 kHz, -12 .. +12 dB (double-click = 0 dB, right-click = numeric)",
              [] (float v) { return formatSignedDb (v); });

    // CHANNEL COMP
    makeKnob (compThreshKnob, "THRESH", -42.0f, 0.0f, 0.0f, false, NumericUnitKind::Decibels, VoiceParam::CompThresh,
              "Comp Thresh",
              "Channel Comp threshold, -42 .. 0 dB (0 dB = compressor OFF, double-click = OFF, right-click = numeric)",
              [] (float v) { return v >= -0.05f ? juce::String ("OFF") : juce::String (static_cast<int> (std::lround (v))) + " dB"; });
    makeKnob (compRatioKnob, "RATIO", 1.5f, 12.0f, 4.0f, false, NumericUnitKind::Generic, VoiceParam::CompRatio,
              "Comp Ratio", "Channel Comp ratio, 1.5:1 .. 12:1 (double-click = 4:1, right-click = numeric)",
              [] (float v) { return juce::String (v, 1) + ":1"; });
    makeKnob (compMakeupKnob, "MAKEUP", 0.0f, 12.0f, 0.0f, false, NumericUnitKind::Decibels, VoiceParam::CompMakeup,
              "Comp Makeup", "Channel Comp makeup gain, 0 .. +12 dB (double-click = 0 dB, right-click = numeric)",
              [] (float v) { return formatSignedDb (v); });

    addAndMakeVisible (eqCurve);
    addAndMakeVisible (grBar);
    grBar.setTooltip ("Channel Comp gain reduction (0 .. 12 dB, peak-hold)");

    eqPowerBtn.setTooltip ("CHANNEL EQ on/off. Off sets HPF OFF and the three gains to 0 dB (one Undo step); "
                           "on restores the previous values while this editor stays open.");
    eqPowerBtn.onClick = [this] { toggleEqPower(); };
    addAndMakeVisible (eqPowerBtn);

    compPowerBtn.setTooltip ("CHANNEL COMP on/off. Off sets Thresh to OFF and Makeup to 0 dB (one Undo step); "
                             "on restores the previous values while this editor stays open.");
    compPowerBtn.onClick = [this] { toggleCompPower(); };
    addAndMakeVisible (compPowerBtn);

    compModeSegment.setTooltip ("PUNCH: attack 12 ms, release 75 ms (lets the transient through). "
                                "FAST: attack 1.5 ms, release 55 ms (controls peaks, fattens the body).");
    compModeSegment.onChange = [this] (bool fast) { setCompMode (fast); };
    addAndMakeVisible (compModeSegment);

    openSpaceRackBtn.setButtonText ("");
    openSpaceRackBtn.setTooltip ("Open SPACE / ROOM controls (Size, Damp, HPF, Return) in Master Rack");
    openSpaceRackBtn.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
    openSpaceRackBtn.setColour (juce::TextButton::buttonOnColourId, Palette::bgModuleHover);
    openSpaceRackBtn.onClick = [this]
    {
        if (onOpenSpaceRack)
            onOpenSpaceRack();
    };
    addAndMakeVisible (openSpaceRackBtn);

    for (auto* btn : { &prevVoiceBtn, &nextVoiceBtn, &auditionBtn })
    {
        btn->setButtonText ("");
        btn->setColour (juce::TextButton::buttonColourId, Palette::bgControl);
        btn->setColour (juce::TextButton::buttonOnColourId, Palette::bgModuleHover);
        addAndMakeVisible (*btn);
    }
    prevVoiceBtn.setTooltip ("Previous voice channel");
    nextVoiceBtn.setTooltip ("Next voice channel");
    auditionBtn.setTooltip ("Audition selected voice");
    prevVoiceBtn.onClick = [this]
    {
        const int nextIdx = (voiceIndex + kNumVoices - 1) % kNumVoices;
        if (onSelectVoice) onSelectVoice (nextIdx);
    };
    nextVoiceBtn.onClick = [this]
    {
        const int nextIdx = (voiceIndex + 1) % kNumVoices;
        if (onSelectVoice) onSelectVoice (nextIdx);
    };
    auditionBtn.onClick = [this]
    {
        hitFlash = 1.0f;
        repaint();
        if (onAuditionVoice) onAuditionVoice (voiceIndex, 0.90f);
    };

    styleMuteSoloButton (muteBtn, false);
    muteBtn.setButtonText ("");
    muteBtn.onClick = [this]
    {
        processorRef.setParamFromUi (voiceParamIndex (voiceIndex, VoiceParam::Mute), isMuted ? 0.0f : 1.0f);
        if (onStateChanged) onStateChanged();
    };
    addAndMakeVisible (muteBtn);

    styleMuteSoloButton (soloBtn, true);
    soloBtn.setButtonText ("");
    soloBtn.onClick = [this]
    {
        processorRef.setParamFromUi (voiceParamIndex (voiceIndex, VoiceParam::Solo), isSoloed ? 0.0f : 1.0f);
        if (onStateChanged) onStateChanged();
    };
    addAndMakeVisible (soloBtn);

    headerOutBtn.setButtonText ("");
    headerOutBtn.setAlpha (0.01f);
    headerOutBtn.onClick = [this]
    {
        showVoiceOutputMenu (processorRef, voiceIndex, headerOutBtn, [this]
        {
            if (onStateChanged)
                onStateChanged();
        });
    };
    addAndMakeVisible (headerOutBtn);

    refreshKnobAccentAndFormatters();
}

void ChannelStripPanel::bindKnobToVoiceParam (RotaryKnob& knob, VoiceParam param, const char* undoLabel)
{
    knob.onDragStart = [this, param, undoLabel]
    {
        const int idx = voiceParamIndex (voiceIndex, param);
        if (activeDragParamPtr != nullptr) *activeDragParamPtr = idx;
        processorRef.beginUndoTransaction (undoLabel);
        if (auto* hp = processorRef.getHostParam (idx)) hp->beginChangeGesture();
    };
    knob.onValueChange = [this, param] (float val)
    {
        const int idx = voiceParamIndex (voiceIndex, param);
        processorRef.getParamBank().set (idx, val);
        if (auto* hp = processorRef.getHostParam (idx))
            hp->setValueNotifyingHost (hp->convertTo0to1 (val));
    };
    knob.onDragEnd = [this, param]
    {
        const int idx = voiceParamIndex (voiceIndex, param);
        if (auto* hp = processorRef.getHostParam (idx)) hp->endChangeGesture();
        if (activeDragParamPtr != nullptr) *activeDragParamPtr = -1;
        processorRef.commitUndoTransaction();
        if (onStateChanged) onStateChanged();
    };
}

void ChannelStripPanel::refreshKnobAccentAndFormatters()
{
    const auto vCol = voiceColour (voiceIndex);
    filterKnob->setAccentColour (Palette::ledAmber);
    roomSendKnob->setAccentColour (Palette::ledGreen);
    panKnob->setAccentColour (vCol);
    levelKnob->setAccentColour (Palette::ledAmber);
    for (auto* k : { eqHpfKnob.get(), eqLowKnob.get(), eqMidKnob.get(), eqMidFreqKnob.get(), eqHighKnob.get() })
        k->setAccentColour (kEqAccent);
    for (auto* k : { compThreshKnob.get(), compRatioKnob.get(), compMakeupKnob.get() })
        k->setAccentColour (Palette::accentCoral);
}

void ChannelStripPanel::setVoiceIndex (int voiceIdx)
{
    const int clamped = std::clamp (voiceIdx, 0, kNumVoices - 1);
    if (voiceIndex != clamped)
    {
        voiceIndex = clamped;
        smoothPeak = 0.0f;
        peakHoldDb = -60.0f;
        refreshKnobAccentAndFormatters();
        repaint();
    }
}

void ChannelStripPanel::toggleEqPower()
{
    auto& bank = processorRef.getParamBank();
    const auto idxOf = [this] (VoiceParam p) { return voiceParamIndex (voiceIndex, p); };
    auto& mem = eqMemory[static_cast<std::size_t> (voiceIndex)];

    const juce::String kit (processorRef.getCurrentKitName());
    if (kit != memoryKitName)
    {
        memoryKitName = kit;
        for (auto& m : eqMemory)   m.valid = false;
        for (auto& m : compMemory) m.valid = false;
    }

    if (eqIsOn)
    {
        mem.values = { bank.get (idxOf (VoiceParam::EqHpf)),  bank.get (idxOf (VoiceParam::EqLow)),
                       bank.get (idxOf (VoiceParam::EqMid)),  bank.get (idxOf (VoiceParam::EqMidFreq)),
                       bank.get (idxOf (VoiceParam::EqHigh)) };
        mem.valid = true;
        processorRef.beginUndoTransaction ("Channel EQ Off");
        processorRef.setParamFromUi (idxOf (VoiceParam::EqHpf),  chanui::kEqHpfOffHz);
        processorRef.setParamFromUi (idxOf (VoiceParam::EqLow),  chanui::kEqBandNeutralDb);
        processorRef.setParamFromUi (idxOf (VoiceParam::EqMid),  chanui::kEqBandNeutralDb);
        processorRef.setParamFromUi (idxOf (VoiceParam::EqHigh), chanui::kEqBandNeutralDb);
        processorRef.commitUndoTransaction();
    }
    else if (mem.valid)
    {
        processorRef.beginUndoTransaction ("Channel EQ On");
        processorRef.setParamFromUi (idxOf (VoiceParam::EqHpf),     mem.values[0]);
        processorRef.setParamFromUi (idxOf (VoiceParam::EqLow),     mem.values[1]);
        processorRef.setParamFromUi (idxOf (VoiceParam::EqMid),     mem.values[2]);
        processorRef.setParamFromUi (idxOf (VoiceParam::EqMidFreq), mem.values[3]);
        processorRef.setParamFromUi (idxOf (VoiceParam::EqHigh),    mem.values[4]);
        processorRef.commitUndoTransaction();
        mem.valid = false;
    }
    if (onStateChanged)
        onStateChanged();
}

void ChannelStripPanel::toggleCompPower()
{
    auto& bank = processorRef.getParamBank();
    const auto idxOf = [this] (VoiceParam p) { return voiceParamIndex (voiceIndex, p); };
    auto& mem = compMemory[static_cast<std::size_t> (voiceIndex)];

    const juce::String kit (processorRef.getCurrentKitName());
    if (kit != memoryKitName)
    {
        memoryKitName = kit;
        for (auto& m : eqMemory)   m.valid = false;
        for (auto& m : compMemory) m.valid = false;
    }

    if (compIsOn)
    {
        mem.values = { bank.get (idxOf (VoiceParam::CompThresh)), bank.get (idxOf (VoiceParam::CompRatio)),
                       bank.get (idxOf (VoiceParam::CompMakeup)), bank.get (idxOf (VoiceParam::CompMode)), 0.0f };
        mem.valid = true;
        processorRef.beginUndoTransaction ("Channel Comp Off");
        processorRef.setParamFromUi (idxOf (VoiceParam::CompThresh), chanui::kCompOffThreshDb);
        processorRef.setParamFromUi (idxOf (VoiceParam::CompMakeup), chanui::kCompNeutralMakeupDb);
        processorRef.commitUndoTransaction();
    }
    else if (mem.valid)
    {
        processorRef.beginUndoTransaction ("Channel Comp On");
        processorRef.setParamFromUi (idxOf (VoiceParam::CompThresh), mem.values[0]);
        processorRef.setParamFromUi (idxOf (VoiceParam::CompRatio),  mem.values[1]);
        processorRef.setParamFromUi (idxOf (VoiceParam::CompMakeup), mem.values[2]);
        processorRef.setParamFromUi (idxOf (VoiceParam::CompMode),   mem.values[3]);
        processorRef.commitUndoTransaction();
        mem.valid = false;
    }
    if (onStateChanged)
        onStateChanged();
}

void ChannelStripPanel::setCompMode (bool fast)
{
    processorRef.setParamFromUi (voiceParamIndex (voiceIndex, VoiceParam::CompMode), fast ? 1.0f : 0.0f);
    if (onStateChanged)
        onStateChanged();
}

void ChannelStripPanel::syncState (int selectedVoice,
                                   const std::array<float, kNumVoices>& voicePeaks,
                                   const std::array<float, kNumVoices>& voiceGainReductionDb)
{
    setVoiceIndex (selectedVoice);

    const auto& bank = processorRef.getParamBank();
    currentModel = bank.getVoiceModel (voiceIndex);
    isMuted = bank.getVoice (voiceIndex, VoiceParam::Mute) > 0.5f;
    isSoloed = bank.getVoice (voiceIndex, VoiceParam::Solo) > 0.5f;

    bool anySolo = false;
    for (int v = 0; v < kNumVoices; ++v)
        if (bank.getVoice (v, VoiceParam::Solo) > 0.5f)
            anySolo = true;
    isDimmed = isMuted || (anySolo && ! isSoloed);

    if (muteBtn.getToggleState() != isMuted)
        muteBtn.setToggleState (isMuted, juce::dontSendNotification);
    if (soloBtn.getToggleState() != isSoloed)
        soloBtn.setToggleState (isSoloed, juce::dontSendNotification);

    const int activeDrag = (activeDragParamPtr != nullptr) ? *activeDragParamPtr : -1;

    auto syncKnob = [&] (RotaryKnob& knob, VoiceParam param)
    {
        const int idx = voiceParamIndex (voiceIndex, param);
        if (idx != activeDrag)
            knob.setValue (bank.get (idx), false);
    };
    syncKnob (*filterKnob,     VoiceParam::Filter);
    syncKnob (*panKnob,        VoiceParam::Pan);
    syncKnob (*levelKnob,      VoiceParam::Volume);
    syncKnob (*roomSendKnob,   VoiceParam::RoomSend);
    syncKnob (*eqHpfKnob,      VoiceParam::EqHpf);
    syncKnob (*eqLowKnob,      VoiceParam::EqLow);
    syncKnob (*eqMidKnob,      VoiceParam::EqMid);
    syncKnob (*eqMidFreqKnob,  VoiceParam::EqMidFreq);
    syncKnob (*eqHighKnob,     VoiceParam::EqHigh);
    syncKnob (*compThreshKnob, VoiceParam::CompThresh);
    syncKnob (*compRatioKnob,  VoiceParam::CompRatio);
    syncKnob (*compMakeupKnob, VoiceParam::CompMakeup);

    // Insert blocks: state comes from the real parameters
    reza::dsp::ChannelEqSettings eqs;
    eqs.hpfHz     = bank.getVoice (voiceIndex, VoiceParam::EqHpf);
    eqs.lowDb     = bank.getVoice (voiceIndex, VoiceParam::EqLow);
    eqs.midDb     = bank.getVoice (voiceIndex, VoiceParam::EqMid);
    eqs.midFreqHz = bank.getVoice (voiceIndex, VoiceParam::EqMidFreq);
    eqs.highDb    = bank.getVoice (voiceIndex, VoiceParam::EqHigh);
    eqIsOn = chanui::eqActive (eqs.hpfHz, eqs.lowDb, eqs.midDb, eqs.highDb);
    compIsOn = chanui::compActive (bank.getVoice (voiceIndex, VoiceParam::CompThresh),
                                   bank.getVoice (voiceIndex, VoiceParam::CompMakeup));
    compFast = bank.getVoice (voiceIndex, VoiceParam::CompMode) > 0.5f;

    eqCurve.setSettings (eqs, eqIsOn, kEqAccent);
    eqPowerBtn.setOn (eqIsOn, kEqAccent);
    compPowerBtn.setOn (compIsOn, Palette::accentCoral);
    compModeSegment.setSecondSelected (compFast, Palette::accentCoral);
    grBar.setGainReductionDb (isDimmed ? 0.0f : voiceGainReductionDb[static_cast<std::size_t> (voiceIndex)]);

    const float rawPeak = isDimmed ? 0.0f : std::clamp (voicePeaks[static_cast<std::size_t> (voiceIndex)], 0.0f, 1.5f);
    hitFlash = std::max (hitFlash * 0.72f, std::min (1.0f, rawPeak * 1.4f));

    float normPeak = 0.0f;
    if (rawPeak > 0.004f)
    {
        const float db = 20.0f * std::log10 (std::max (1.0e-4f, rawPeak));
        normPeak = std::clamp ((db + 48.0f) / 51.0f, 0.0f, 1.0f);
        peakHoldDb = std::max (peakHoldDb - 0.8f, db);
    }
    else
    {
        peakHoldDb = std::max (-60.0f, peakHoldDb - 1.5f);
    }
    smoothPeak = (normPeak > smoothPeak) ? normPeak : (smoothPeak * 0.82f);
    if (smoothPeak < 0.005f)
        smoothPeak = 0.0f;

    currentOutBus = bank.getOutputBus (voiceIndex);
    dawBusActive = (currentOutBus <= 0) || processorRef.isOutputBusActiveInHost (currentOutBus);
    headerOutBtn.setTooltip (formatOutTooltip (currentOutBus, dawBusActive));

    repaint();
}

void ChannelStripPanel::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    const auto vCol = voiceColour (voiceIndex);
    const float dimAlpha = isDimmed ? 0.52f : 1.0f;

    // Outer strip chassis
    g.setColour (Palette::bgRack);
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (Palette::borderSubtle);
    g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.0f);

    // 1. Strip header
    {
        const auto hb = stripHeaderBounds.toFloat();
        g.setColour (Palette::bgModule);
        g.fillRoundedRectangle (hb, 6.0f);
        g.setColour (vCol.withAlpha (0.55f));
        g.drawRoundedRectangle (hb.reduced (0.5f), 6.0f, 1.0f);

        const float icx = hb.getX() + 22.0f;
        const float icy = hb.getCentreY();
        const float ir  = 13.0f;
        if (hitFlash > 0.05f)
        {
            g.setColour (vCol.withAlpha (hitFlash * 0.35f * dimAlpha));
            g.fillEllipse (icx - ir * 1.25f, icy - ir * 1.25f, ir * 2.5f, ir * 2.5f);
        }
        g.setColour (Palette::bgWell);
        g.fillEllipse (icx - ir, icy - ir, ir * 2.0f, ir * 2.0f);
        g.setColour (vCol.withAlpha (0.85f));
        g.drawEllipse (icx - ir, icy - ir, ir * 2.0f, ir * 2.0f, 1.2f);
        drawVoiceIcon (g, voiceIndex, { icx - 8.0f, icy - 8.0f, 16.0f, 16.0f }, vCol.brighter (0.2f), 1.45f);

        const auto& info = kVoiceInfo[static_cast<std::size_t> (voiceIndex)];
        const juce::String title = juce::String (voiceIndex + 1).paddedLeft ('0', 2)
            + juce::String::fromUTF8 (" \xc2\xb7 ") + juce::String (info.name).toUpperCase();
        const float textW = std::max (60.0f, static_cast<float> (prevVoiceBtn.getX()) - hb.getX() - 42.0f - 56.0f);
        g.setColour (Palette::textPrimary);
        g.setFont (juce::FontOptions (12.8f, juce::Font::bold));
        g.drawText (title, juce::Rectangle<float> (hb.getX() + 42.0f, hb.getY() + 4.0f, textW, 18.0f),
                    juce::Justification::centredLeft, true);

        g.setColour (Palette::textMuted);
        g.setFont (juce::FontOptions (9.4f, juce::Font::bold));
        g.drawText (juce::String::fromUTF8 ("SIGNAL FLOW: FILTER \xe2\x86\x92 CHANNEL EQ \xe2\x86\x92 CHANNEL COMP \xe2\x86\x92 OUT"),
                    juce::Rectangle<float> (hb.getX() + 42.0f, hb.getY() + 22.0f, textW, 14.0f),
                    juce::Justification::centredLeft, true);

        const auto chip = juce::Rectangle<float> (static_cast<float> (prevVoiceBtn.getX()) - 52.0f, hb.getCentreY() - 10.0f, 36.0f, 20.0f);
        drawEngineChip (g, chip, currentModel, dimAlpha, 10.6f);

        const juce::String outTxt = (currentOutBus <= 0)
            ? "MAIN (1-2)"
            : ("D" + juce::String (currentOutBus) + " (" + juce::String (currentOutBus * 2 + 1)
               + "-" + juce::String (currentOutBus * 2 + 2) + ")");
        drawOutRoutingPill (g, headerOutBtn.getBounds().toFloat(), currentOutBus, dawBusActive, outTxt, 10.6f);
    }

    // 2. Module frames
    drawModulePanel (g, eqModuleBounds,     "CHANNEL EQ",   kEqAccent);
    drawModulePanel (g, compModuleBounds,   "CHANNEL COMP", Palette::accentCoral);
    drawModulePanel (g, filterModuleBounds, "DJ FILTER",    Palette::ledAmber);
    drawModulePanel (g, roomModuleBounds,   "ROOM SEND",    Palette::ledGreen);
    drawModulePanel (g, outModuleBounds,    "OUTPUT & METER", Palette::ledAmber);

    auto badgeAt = [&] (juce::Rectangle<int> module, int rightInset, int w, const juce::String& text, juce::Colour col)
    {
        drawModuleBadge (g, { static_cast<float> (module.getRight() - rightInset - w),
                              static_cast<float> (module.getY() + 8), static_cast<float> (w), 15.0f }, text, col);
    };
    badgeAt (eqModuleBounds, 44, 112, juce::String::fromUTF8 ("TPT SVF \xc2\xb7 4 BANDS"), kEqAccent);
    badgeAt (filterModuleBounds, 10, 58, "PRE-EQ", Palette::textMuted);
    badgeAt (roomModuleBounds, 10, 76, "POST-FADER", Palette::ledGreen);
    badgeAt (outModuleBounds, 10, 86, "PK " + formatDbReadout (peakHoldDb), Palette::textMuted);

    // Comp footer: sidechain HPF and the ballistics of the current mode
    {
        const auto fb = compFooterBounds.toFloat();
        g.setColour (Palette::bgWell);
        g.fillRoundedRectangle (fb, 4.0f);
        g.setColour (Palette::textMuted);
        g.setFont (juce::FontOptions (8.8f, juce::Font::bold));
        g.drawText ("SC HPF 80 Hz", fb.reduced (8.0f, 0.0f), juce::Justification::centredLeft, false);
        const juce::String ballistics = "ATK " + juce::String (chanui::compAttackMs (compFast), compFast ? 1 : 0)
            + " ms " + juce::String::fromUTF8 ("\xc2\xb7") + " REL "
            + juce::String (static_cast<int> (chanui::compReleaseMs (compFast))) + " ms";
        g.setColour (Palette::textSecondary);
        g.drawText (ballistics, fb.reduced (8.0f, 0.0f), juce::Justification::centredRight, false);
    }

    // POST-FADER pill info: this send sits before the Master Bus
    {
        const auto pp = preBussPillBounds.toFloat();
        g.setColour (Palette::bgWell);
        g.fillRoundedRectangle (pp, 4.0f);
        g.setColour (Palette::ledGreen.withAlpha (0.55f));
        g.drawRoundedRectangle (pp.reduced (0.5f), 4.0f, 0.9f);
        g.setColour (Palette::ledGreen);
        g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
        g.drawText ("PRE-BUSS", pp, juce::Justification::centred);
    }

    // Level meter in OUTPUT & METER
    {
        const auto mb = meterBarBounds.toFloat();
        g.setColour (Palette::bgWell);
        g.fillRoundedRectangle (mb, 4.0f);
        g.setColour (Palette::borderSubtle);
        g.drawRoundedRectangle (mb, 4.0f, 0.8f);
        const auto well = mb.reduced (3.0f);
        if (smoothPeak > 0.008f)
        {
            const float mh = well.getHeight() * std::clamp (smoothPeak, 0.0f, 1.0f);
            const juce::Rectangle<float> fill (well.getX(), well.getBottom() - mh, well.getWidth(), mh);
            juce::ColourGradient grad (Palette::ledRed,   well.getX(), well.getY(),
                                       Palette::ledGreen, well.getX(), well.getBottom(), false);
            grad.addColour (0.28, Palette::ledAmber);
            g.setGradientFill (grad);
            g.setOpacity (dimAlpha);
            g.fillRoundedRectangle (fill, 3.0f);
        }
    }
}

void ChannelStripPanel::paintOverChildren (juce::Graphics& g)
{
    auto drawStepChevron = [&] (const juce::TextButton& btn, bool left)
    {
        const auto b = btn.getBounds().toFloat();
        const float cx = b.getCentreX();
        const float cy = b.getCentreY();
        juce::Path p;
        if (left)
        {
            p.startNewSubPath (cx + 2.5f, cy - 4.0f);
            p.lineTo (cx - 2.5f, cy);
            p.lineTo (cx + 2.5f, cy + 4.0f);
        }
        else
        {
            p.startNewSubPath (cx - 2.5f, cy - 4.0f);
            p.lineTo (cx + 2.5f, cy);
            p.lineTo (cx - 2.5f, cy + 4.0f);
        }
        g.setColour (btn.isMouseOver() ? Palette::textPrimary : Palette::textSecondary);
        g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    };

    drawStepChevron (prevVoiceBtn, true);
    drawStepChevron (nextVoiceBtn, false);
    drawAuditionSpeakerIcon (g, auditionBtn.getBounds().toFloat(),
                             auditionBtn.isMouseOver() ? voiceColour (voiceIndex).brighter (0.2f) : Palette::accentCoral);
    drawMuteSoloLabel (g, muteBtn, "M", 10.8f);
    drawMuteSoloLabel (g, soloBtn, "S", 10.8f);

    // SPACE shortcut button
    {
        const auto sb = openSpaceRackBtn.getBounds();
        const auto col = openSpaceRackBtn.isMouseOver() ? Palette::ledGreen.brighter (0.20f) : Palette::ledGreen;
        icons::drawSpaceRoomIcon (g, { static_cast<float> (sb.getX() + 6), static_cast<float> (sb.getY() + 5), 14.0f, 14.0f }, col);
        g.setColour (Palette::textPrimary);
        g.setFont (juce::FontOptions (9.4f, juce::Font::bold));
        g.drawText ("SPACE", sb.withTrimmedLeft (20).withTrimmedRight (2), juce::Justification::centred);
    }
}

void ChannelStripPanel::resized()
{
    auto area = getLocalBounds().reduced (10, 8);

    // 1. Header bar (42 px)
    stripHeaderBounds = area.removeFromTop (42);
    {
        auto hRight = stripHeaderBounds.reduced (8, 8);
        headerOutBtn.setBounds (hRight.removeFromRight (108));
        hRight.removeFromRight (6);
        soloBtn.setBounds (hRight.removeFromRight (26));
        hRight.removeFromRight (4);
        muteBtn.setBounds (hRight.removeFromRight (26));
        hRight.removeFromRight (6);
        auditionBtn.setBounds (hRight.removeFromRight (26));
        hRight.removeFromRight (6);
        nextVoiceBtn.setBounds (hRight.removeFromRight (24));
        hRight.removeFromRight (3);
        prevVoiceBtn.setBounds (hRight.removeFromRight (24));
    }

    area.removeFromTop (8);

    // 2. Top row (EQ | COMP) and bottom row (DJ FILTER | ROOM SEND | OUTPUT & METER)
    const int gap = 8;
    const int topH = (area.getHeight() - gap) * 56 / 100;
    auto topRow = area.removeFromTop (topH);
    area.removeFromTop (gap);
    auto botRow = area;

    const int eqW = (topRow.getWidth() - gap) * 58 / 100;
    eqModuleBounds = topRow.removeFromLeft (eqW);
    topRow.removeFromLeft (gap);
    compModuleBounds = topRow;

    // Places a knob in `cell`, capped in height and centred, so it keeps a sensible dial size
    auto placeKnob = [] (RotaryKnob& knob, juce::Rectangle<int> cell, int maxH)
    {
        const int h = std::min (cell.getHeight(), maxH);
        knob.setBounds (cell.withSizeKeepingCentre (cell.getWidth(), h));
    };

    // CHANNEL EQ
    {
        auto inner = eqModuleBounds.reduced (10, 8);
        auto titleRow = inner.removeFromTop (22);
        eqPowerBtn.setBounds (titleRow.removeFromRight (30).withSizeKeepingCentre (30, 22));
        inner.removeFromTop (4);

        const int knobH = std::clamp (inner.getHeight() * 46 / 100, 70, 96);
        auto knobRow = inner.removeFromBottom (knobH);
        inner.removeFromBottom (4);
        eqCurveBounds = inner;
        eqCurve.setBounds (eqCurveBounds);

        const int kw = knobRow.getWidth() / 5;
        for (auto* k : { eqHpfKnob.get(), eqLowKnob.get(), eqMidKnob.get(), eqMidFreqKnob.get() })
            placeKnob (*k, knobRow.removeFromLeft (kw), knobH);
        placeKnob (*eqHighKnob, knobRow, knobH);
    }

    // CHANNEL COMP
    {
        auto inner = compModuleBounds.reduced (10, 8);
        auto titleRow = inner.removeFromTop (22);
        compPowerBtn.setBounds (titleRow.removeFromRight (30).withSizeKeepingCentre (30, 22));
        titleRow.removeFromRight (6);
        compModeSegment.setBounds (titleRow.removeFromRight (112).withSizeKeepingCentre (112, 20));
        inner.removeFromTop (4);

        compFooterBounds = inner.removeFromBottom (22);
        inner.removeFromBottom (6);

        grBar.setBounds (inner.removeFromRight (34));
        inner.removeFromRight (4);

        const int kw = inner.getWidth() / 3;
        for (auto* k : { compThreshKnob.get(), compRatioKnob.get() })
            placeKnob (*k, inner.removeFromLeft (kw), 100);
        placeKnob (*compMakeupKnob, inner, 100);
    }

    // Bottom row
    const int filterW = (botRow.getWidth() - gap * 2) * 27 / 100;
    const int roomW   = (botRow.getWidth() - gap * 2) * 38 / 100;
    filterModuleBounds = botRow.removeFromLeft (filterW);
    botRow.removeFromLeft (gap);
    roomModuleBounds = botRow.removeFromLeft (roomW);
    botRow.removeFromLeft (gap);
    outModuleBounds = botRow;

    {
        auto inner = filterModuleBounds.reduced (10, 8);
        inner.removeFromTop (24);
        placeKnob (*filterKnob, inner.withSizeKeepingCentre (std::min (inner.getWidth(), 120), inner.getHeight()), 104);
    }

    {
        auto inner = roomModuleBounds.reduced (10, 8);
        inner.removeFromTop (24);
        auto left = inner.removeFromLeft (inner.getWidth() * 52 / 100);
        placeKnob (*roomSendKnob, left, 104);
        inner.removeFromLeft (6);
        auto pills = inner.withSizeKeepingCentre (inner.getWidth(), 24 + 8 + 24);
        preBussPillBounds = pills.removeFromTop (24);
        pills.removeFromTop (8);
        openSpaceRackBtn.setBounds (pills);
    }

    {
        auto inner = outModuleBounds.reduced (10, 8);
        inner.removeFromTop (24);
        meterBarBounds = inner.removeFromRight (22).withSizeKeepingCentre (22, std::min (inner.getHeight(), 100));
        inner.removeFromRight (8);
        const int kw = inner.getWidth() / 2;
        placeKnob (*panKnob, inner.removeFromLeft (kw), 104);
        placeKnob (*levelKnob, inner, 104);
    }
}

// ============================================================================
// MixerConsoleView
// ============================================================================

MixerConsoleView::MixerConsoleView (RezaAudioProcessor& processor)
    : processorRef (processor)
{
    auto setupTopBtn = [] (juce::TextButton& btn, const char* tip, bool toggle = false)
    {
        btn.setButtonText ("");
        btn.setTooltip (tip);
        btn.setClickingTogglesState (toggle);
        btn.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
        btn.setColour (juce::TextButton::buttonOnColourId, Palette::bgModuleHover);
        btn.setColour (juce::TextButton::textColourOffId, Palette::textPrimary);
        btn.setColour (juce::TextButton::textColourOnId, Palette::textPrimary);
    };

    for (auto* btn : { &gridSubViewBtn, &stripSubViewBtn })
    {
        btn->setButtonText ("");
        btn->setClickingTogglesState (false);
        btn->getProperties().set ("segmentPill", true);
        btn->setColour (juce::TextButton::buttonColourId, Palette::bgWell);
        btn->setColour (juce::TextButton::buttonOnColourId, Palette::accentCoral);
        btn->setColour (juce::TextButton::textColourOffId, Palette::textSecondary);
        btn->setColour (juce::TextButton::textColourOnId, Palette::bgDeep);
        addAndMakeVisible (*btn);
    }
    gridSubViewBtn.setTooltip ("2x8 MIX view: all 16 voices at once with faders, meters, pan, M/S and OUT routing");
    stripSubViewBtn.setTooltip ("CHANNEL STRIP view: Channel EQ and Comp with live curve and GR, DJ Filter, Room Send, Pan and Level of one voice");
    gridSubViewBtn.onClick  = [this] { setSubView (SubView::Grid2x8, true); };
    stripSubViewBtn.onClick = [this] { setSubView (SubView::ChannelStrip, true); };

    setupTopBtn (allMainBtn, "Route all 16 voices to MAIN Drum Buss (1-2)");
    allMainBtn.onClick = [this] { routeAllToMain(); };
    addAndMakeVisible (allMainBtn);

    setupTopBtn (allDirectBtn, "Route voices 1-16 to Direct Stereo Outs D1..D16 (CH 3-4 .. 33-34 pre-MasterBus)");
    allDirectBtn.onClick = [this] { routeAllDirect1To1(); };
    addAndMakeVisible (allDirectBtn);

    setupTopBtn (resetMixerBtn, "Reset all 16 channels: Volume = 0.0 dB, Pan = Center, Room Send = 0%, Mute/Solo = Off");
    resetMixerBtn.onClick = [this] { resetAllMixerChannels(); };
    addAndMakeVisible (resetMixerBtn);

    for (int v = 0; v < kNumVoices; ++v)
    {
        auto cell = std::make_unique<MixGridCell> (v, processorRef);
        cell->onSelectVoice = [this] (int idx)
        {
            lastSelectedVoice = idx;
            if (onSelectVoice)
                onSelectVoice (idx);
        };
        cell->onAuditionVoice = [this] (int idx, float vel01)
        {
            if (onAuditionVoice)
                onAuditionVoice (idx, vel01);
        };
        cell->onOpenChannelStrip = [this] (int idx)
        {
            lastSelectedVoice = idx;
            if (onSelectVoice)
                onSelectVoice (idx);
            setSubView (SubView::ChannelStrip, true);
        };
        cell->onStateChanged = [this]
        {
            if (onStateChanged)
                onStateChanged();
        };
        addAndMakeVisible (*cell);
        gridCells[static_cast<std::size_t> (v)] = std::move (cell);
    }

    voiceRail = std::make_unique<VoiceRail> (processorRef);
    voiceRail->onSelectAndAudition = [this] (int idx)
    {
        lastSelectedVoice = idx;
        if (onSelectVoice)
            onSelectVoice (idx);
        if (onAuditionVoice)
            onAuditionVoice (idx, 0.85f);
    };
    addChildComponent (*voiceRail);

    channelStripPanel = std::make_unique<ChannelStripPanel> (processorRef);
    channelStripPanel->onSelectVoice = [this] (int idx)
    {
        lastSelectedVoice = idx;
        if (onSelectVoice)
            onSelectVoice (idx);
    };
    channelStripPanel->onAuditionVoice = [this] (int idx, float vel01)
    {
        if (onAuditionVoice)
            onAuditionVoice (idx, vel01);
    };
    channelStripPanel->onStateChanged = [this]
    {
        if (onStateChanged)
            onStateChanged();
    };
    channelStripPanel->onOpenSpaceRack = [this]
    {
        if (onOpenSpaceRack)
            onOpenSpaceRack();
    };
    addChildComponent (*channelStripPanel);

    updateSubViewVisibility();
}

void MixerConsoleView::setActiveDragParamPtr (int* dragParamPtr) noexcept
{
    for (auto& c : gridCells)
        if (c != nullptr)
            c->setActiveDragParamPtr (dragParamPtr);
    if (channelStripPanel != nullptr)
        channelStripPanel->setActiveDragParamPtr (dragParamPtr);
}

void MixerConsoleView::updateSubViewVisibility()
{
    const bool isGrid = (activeSubView == SubView::Grid2x8);
    gridSubViewBtn.setToggleState (isGrid, juce::dontSendNotification);
    stripSubViewBtn.setToggleState (! isGrid, juce::dontSendNotification);

    for (auto& c : gridCells)
        if (c != nullptr)
            c->setVisible (isGrid);
    if (voiceRail != nullptr)
        voiceRail->setVisible (! isGrid);
    if (channelStripPanel != nullptr)
        channelStripPanel->setVisible (! isGrid);
}

void MixerConsoleView::setSubView (SubView view, bool notify)
{
    if (activeSubView == view)
    {
        updateSubViewVisibility();
        return;
    }

    activeSubView = view;
    updateSubViewVisibility();
    resized();
    repaint();

    if (notify && onSubViewChanged)
        onSubViewChanged (activeSubView);
}

void MixerConsoleView::syncState (int selectedVoice,
                                 const std::array<float, kNumVoices>& voicePeaks,
                                 const std::array<float, kNumVoices>& voiceGainReductionDb)
{
    lastSelectedVoice = std::clamp (selectedVoice, 0, kNumVoices - 1);
    const auto& bank = processorRef.getParamBank();
    bool anySolo = false;
    for (int v = 0; v < kNumVoices; ++v)
    {
        if (bank.getVoice (v, VoiceParam::Solo) > 0.5f)
        {
            anySolo = true;
            break;
        }
    }

    if (activeSubView == SubView::Grid2x8)
    {
        for (int v = 0; v < kNumVoices; ++v)
            if (auto& c = gridCells[static_cast<std::size_t> (v)])
                c->syncState (v == lastSelectedVoice, anySolo, voicePeaks[static_cast<std::size_t> (v)],
                              voiceGainReductionDb[static_cast<std::size_t> (v)]);
    }
    else
    {
        if (voiceRail != nullptr)
            voiceRail->syncState (lastSelectedVoice, anySolo, voicePeaks);
        if (channelStripPanel != nullptr)
            channelStripPanel->syncState (lastSelectedVoice, voicePeaks, voiceGainReductionDb);
    }
}

void MixerConsoleView::routeAllToMain()
{
    processorRef.beginUndoTransaction ("All -> MAIN");
    auto& bank = processorRef.getParamBank();
    for (int v = 0; v < kNumVoices; ++v)
        bank.setOutputBus (v, 0);
    processorRef.commitUndoTransaction();
    processorRef.notifyKitRoutingChanged();
    if (onStateChanged)
        onStateChanged();
}

void MixerConsoleView::routeAllDirect1To1()
{
    processorRef.beginUndoTransaction ("All -> Direct 1:1");
    auto& bank = processorRef.getParamBank();
    for (int v = 0; v < kNumVoices; ++v)
        bank.setOutputBus (v, v + 1);
    processorRef.commitUndoTransaction();
    processorRef.notifyKitRoutingChanged();
    if (onStateChanged)
        onStateChanged();
}

void MixerConsoleView::resetAllMixerChannels()
{
    processorRef.beginUndoTransaction ("Reset Mixer");
    for (int v = 0; v < kNumVoices; ++v)
    {
        processorRef.setParamFromUi (voiceParamIndex (v, VoiceParam::Volume), 0.0f);
        processorRef.setParamFromUi (voiceParamIndex (v, VoiceParam::Pan), 0.0f);
        processorRef.setParamFromUi (voiceParamIndex (v, VoiceParam::RoomSend), 0.0f);
        processorRef.setParamFromUi (voiceParamIndex (v, VoiceParam::Mute), 0.0f);
        processorRef.setParamFromUi (voiceParamIndex (v, VoiceParam::Solo), 0.0f);
    }
    processorRef.commitUndoTransaction();
    if (onStateChanged)
        onStateChanged();
}

void MixerConsoleView::paint (juce::Graphics& g)
{
    // Top bar
    const auto topf = topBarBounds.toFloat();
    g.setColour (Palette::bgRack);
    g.fillRoundedRectangle (topf, 8.0f);
    g.setColour (Palette::borderSubtle);
    g.drawRoundedRectangle (topf.reduced (0.5f), 8.0f, 1.0f);

    g.setColour (Palette::accentCoral);
    g.fillRoundedRectangle (topf.getX() + 8.0f, topf.getY() + 8.0f, 3.0f, 20.0f, 1.5f);

    g.setColour (Palette::textPrimary);
    g.setFont (juce::FontOptions (11.8f, juce::Font::bold));
    g.drawText ("MIXER", topBarBounds.getX() + 17, topBarBounds.getY(), 54, topBarBounds.getHeight(),
                juce::Justification::centredLeft);

    // 2x8 MIX | CHANNEL STRIP segmented pill well
    g.setColour (Palette::bgWell);
    g.fillRoundedRectangle (subViewPillBounds.toFloat(), 7.0f);
    g.setColour (Palette::borderBright);
    g.drawRoundedRectangle (subViewPillBounds.toFloat().reduced (0.5f), 7.0f, 1.0f);
}

void MixerConsoleView::paintOverChildren (juce::Graphics& g)
{
    auto drawSubViewPill = [&] (const juce::TextButton& btn, const juce::String& label, auto&& iconFn)
    {
        const auto b = btn.getBounds();
        const bool isOn = btn.getToggleState();
        const juce::Colour fg = isOn ? Palette::bgDeep : Palette::textSecondary;
        iconFn (g, { static_cast<float> (b.getX() + 7), static_cast<float> (b.getY() + 4), 14.0f, 14.0f }, fg);
        g.setColour (isOn ? Palette::bgDeep : Palette::textPrimary);
        g.setFont (juce::FontOptions (10.6f, juce::Font::bold));
        g.drawText (label, b.withTrimmedLeft (22).withTrimmedRight (6), juce::Justification::centred);
    };

    drawSubViewPill (gridSubViewBtn,  juce::String::fromUTF8 ("2\xc3\x97" "8 MIX"), icons::drawMixerGrid2x8);
    drawSubViewPill (stripSubViewBtn, "CHANNEL STRIP", icons::drawChannelStripIcon);

    auto drawActionBtn = [&] (const juce::Button& btn, const juce::String& label,
                              juce::Colour iconCol, auto&& iconFn)
    {
        const auto b = btn.getBounds();
        iconFn (g, { static_cast<float> (b.getX() + 6), static_cast<float> (b.getY() + 5), 15.0f, 15.0f }, iconCol);
        g.setColour (Palette::textPrimary);
        g.setFont (juce::FontOptions (10.4f, juce::Font::bold));
        g.drawText (label, b.withTrimmedLeft (22).withTrimmedRight (5), juce::Justification::centred);
    };

    drawActionBtn (allMainBtn,    juce::String::fromUTF8 ("All \xe2\x86\x92 MAIN"),       Palette::accentCoral,  icons::drawAllMain);
    drawActionBtn (allDirectBtn,  juce::String::fromUTF8 ("All \xe2\x86\x92 Direct 1:1"), Palette::ledGreen,     icons::drawDirectSplit);
    drawActionBtn (resetMixerBtn, "Reset Mix",                                                 Palette::textSecondary, icons::drawResetArrow);
}

void MixerConsoleView::resized()
{
    auto area = getLocalBounds();
    topBarBounds = area.removeFromTop (36);
    area.removeFromTop (6);
    bodyBounds = area;

    // Top bar controls
    {
        auto bar = topBarBounds.reduced (8, 4);
        bar.removeFromLeft (66); // "MIXER" title

        subViewPillBounds = bar.removeFromLeft (230).withSizeKeepingCentre (230, 26);
        gridSubViewBtn.setBounds  (subViewPillBounds.getX() + 2, subViewPillBounds.getY() + 2, 102, 22);
        stripSubViewBtn.setBounds (gridSubViewBtn.getRight() + 2, subViewPillBounds.getY() + 2, 122, 22);

        resetMixerBtn.setBounds (bar.removeFromRight (100).withSizeKeepingCentre (100, 25));
        bar.removeFromRight (6);
        allDirectBtn.setBounds  (bar.removeFromRight (132).withSizeKeepingCentre (132, 25));
        bar.removeFromRight (6);
        allMainBtn.setBounds    (bar.removeFromRight (108).withSizeKeepingCentre (108, 25));
    }

    if (activeSubView == SubView::Grid2x8)
    {
        selectorPaneBounds = {};
        stripPaneBounds = {};

        constexpr int kCols = 8;
        constexpr int kRows = 2;
        constexpr int kGapX = 6;
        constexpr int kGapY = 8;

        const int totalW = bodyBounds.getWidth();
        const int totalH = bodyBounds.getHeight();
        const int baseCellW = (totalW - (kCols - 1) * kGapX) / kCols;
        const int remW      = totalW - (kCols - 1) * kGapX - baseCellW * kCols;
        const int cellH     = (totalH - kGapY) / kRows;

        for (int row = 0; row < kRows; ++row)
        {
            int x = bodyBounds.getX();
            const int y = bodyBounds.getY() + row * (cellH + kGapY);
            const int h = (row == kRows - 1) ? (bodyBounds.getBottom() - y) : cellH;

            for (int col = 0; col < kCols; ++col)
            {
                const int v = row * kCols + col;
                const int w = baseCellW + (col < remW ? 1 : 0);
                if (auto* c = gridCells[static_cast<std::size_t> (v)].get())
                    c->setBounds (x, y, w, h);
                x += w + kGapX;
            }
        }
    }
    else
    {
        auto b = bodyBounds;
        const int selW = std::clamp ((b.getWidth() * 22) / 100, 196, 260);
        selectorPaneBounds = b.removeFromLeft (selW);
        b.removeFromLeft (10);
        stripPaneBounds = b;

        if (voiceRail != nullptr)
            voiceRail->setBounds (selectorPaneBounds);

        if (channelStripPanel != nullptr)
            channelStripPanel->setBounds (stripPaneBounds);
    }
}

} // namespace reza::ui
