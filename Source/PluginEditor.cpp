#include "PluginEditor.h"
#include "RezaChannelStripUi.h"
#include "RezaSculptUi.h"
#include "RezaSynUi.h"
#include "dsp/GearVisibility.h"
#include "dsp/OfflineHitRenderer.h"
#include "ui/UserPresets.h"
#include "ValongoJucePaths.h"

#include <algorithm>
#include <cmath>

using namespace reza;
using namespace reza::ui;

namespace
{
void drawGearIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    const float outerR = std::min (r.getWidth(), r.getHeight()) * 0.36f;
    const float innerR = outerR * 0.45f;

    g.setColour (col);
    g.drawEllipse (cx - outerR * 0.72f, cy - outerR * 0.72f, outerR * 1.44f, outerR * 1.44f, 1.7f);
    g.fillEllipse (cx - innerR * 0.55f, cy - innerR * 0.55f, innerR * 1.1f, innerR * 1.1f);

    for (int i = 0; i < 8; ++i)
    {
        const float a = static_cast<float> (i) * juce::MathConstants<float>::pi * 0.25f;
        const float x0 = cx + std::cos (a) * (outerR * 0.68f);
        const float y0 = cy + std::sin (a) * (outerR * 0.68f);
        const float x1 = cx + std::cos (a) * (outerR * 1.05f);
        const float y1 = cy + std::sin (a) * (outerR * 1.05f);
        g.drawLine (x0, y0, x1, y1, 2.0f);
    }
}

void drawDiceIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col)
{
    const float side = std::min (r.getWidth(), r.getHeight()) * 0.56f;
    const juce::Rectangle<float> box (r.getCentreX() - side * 0.5f,
                                      r.getCentreY() - side * 0.5f,
                                      side, side);
    g.setColour (col);
    g.drawRoundedRectangle (box, side * 0.22f, 1.6f);

    const float pipR = std::max (1.25f, side * 0.095f);
    const float off  = side * 0.25f;
    const float cx   = box.getCentreX();
    const float cy   = box.getCentreY();
    const float coords[5][2] = {
        { cx - off, cy - off },
        { cx + off, cy - off },
        { cx,       cy       },
        { cx - off, cy + off },
        { cx + off, cy + off }
    };
    for (const auto& p : coords)
        g.fillEllipse (p[0] - pipR, p[1] - pipR, pipR * 2.0f, pipR * 2.0f);
}

void drawLockIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col, bool locked)
{
    const float s = std::min (r.getWidth(), r.getHeight()) * 0.54f;
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();

    const float bodyW = s * 0.84f;
    const float bodyH = s * 0.56f;
    const juce::Rectangle<float> body (cx - bodyW * 0.5f, cy - bodyH * 0.12f, bodyW, bodyH);

    // Shackle
    const float shW = bodyW * 0.56f;
    const float shH = s * 0.46f;
    juce::Path shackle;
    const float shLeft  = cx - shW * 0.5f;
    const float shRight = cx + shW * 0.5f;
    const float shTop   = body.getY() - shH * 0.72f;
    shackle.startNewSubPath (shLeft, body.getY() + 0.5f);
    shackle.lineTo (shLeft, shTop + shW * 0.48f);
    shackle.addCentredArc (cx, shTop + shW * 0.48f, shW * 0.5f, shW * 0.5f, 0.0f,
                           -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, false);
    if (locked)
        shackle.lineTo (shRight, body.getY() + 0.5f);
    else
        shackle.lineTo (shRight, body.getY() - shH * 0.28f);

    g.setColour (col);
    g.strokePath (shackle, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    if (locked)
        g.fillRoundedRectangle (body, 2.2f);
    else
        g.drawRoundedRectangle (body, 2.2f, 1.5f);
}

void drawChevronIcon (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col, bool right)
{
    const float cx = r.getCentreX();
    const float cy = r.getCentreY();
    const float w  = 3.4f;
    const float h  = 4.8f;
    const float dir = right ? 1.0f : -1.0f;

    juce::Path p;
    p.startNewSubPath (cx - dir * w * 0.5f, cy - h);
    p.lineTo          (cx + dir * w * 0.5f, cy);
    p.lineTo          (cx - dir * w * 0.5f, cy + h);
    g.setColour (col);
    g.strokePath (p, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void drawRackScrew (juce::Graphics& g, float cx, float cy)
{
    g.setColour (Palette::bgWell);
    g.fillEllipse (cx - 3.5f, cy - 3.5f, 7.0f, 7.0f);
    g.setColour (Palette::borderBright);
    g.drawEllipse (cx - 3.5f, cy - 3.5f, 7.0f, 7.0f, 0.9f);
    g.drawLine (cx - 2.0f, cy - 1.5f, cx + 2.0f, cy + 1.5f, 0.9f);
}

bool isSupportedSampleFile (const juce::File& f)
{
    const auto ext = f.getFileExtension().toLowerCase();
    return ext == ".wav" || ext == ".aif" || ext == ".aiff";
}

} // namespace

RezaAudioProcessorEditor::RezaAudioProcessorEditor (RezaAudioProcessor& p)
    : AudioProcessorEditor (&p), processorRef (p)
{
    setLookAndFeel (&lookAndFeel);
    addAndMakeVisible (contentView);

    // ---- Header controls ----
    for (auto* btn : { &kitViewBtn, &mixerViewBtn })
    {
        btn->setButtonText ("");
        btn->setClickingTogglesState (false);
        btn->getProperties().set ("segmentPill", true);
        btn->setColour (juce::TextButton::buttonColourId, Palette::bgWell);
        btn->setColour (juce::TextButton::buttonOnColourId, Palette::accentCoral);
        btn->setColour (juce::TextButton::textColourOffId, Palette::textSecondary);
        btn->setColour (juce::TextButton::textColourOnId, Palette::bgDeep);
        contentView.addAndMakeVisible (*btn);
    }
    kitViewBtn.setTooltip ("KIT view: 4x2 drum pads & active voice synthesis editor");
    mixerViewBtn.setTooltip ("MIXER view: 2x8 MIX overview & CHANNEL STRIP console");
    kitViewBtn.setToggleState (true, juce::dontSendNotification);
    kitViewBtn.onClick   = [this] { setViewMode (ViewMode::Kit); };
    mixerViewBtn.onClick = [this] { setViewMode (ViewMode::Mixer); };

    fileMenuBtn.setTooltip ("Kit menu: New, Open, Save, Save as");
    fileMenuBtn.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
    fileMenuBtn.getProperties().set ("bare", true); // three lines, no box, as in Trado and Casal
    fileMenuBtn.onClick = [this] { showFileMenu(); };
    contentView.addAndMakeVisible (fileMenuBtn);

    prevKitBtn.setButtonText ("");
    prevKitBtn.setTooltip ("Previous factory kit");
    nextKitBtn.setButtonText ("");
    nextKitBtn.setTooltip ("Next factory kit");
    prevKitBtn.onClick = [this] { stepFactoryKit (-1); };
    nextKitBtn.onClick = [this] { stepFactoryKit (+1); };
    kitMenuBtn.onClick = [this] { showKitMenu(); };
    contentView.addAndMakeVisible (prevKitBtn);
    contentView.addAndMakeVisible (kitMenuBtn);
    contentView.addAndMakeVisible (nextKitBtn);

    kitDiceBtn.setButtonText ("");
    kitDiceBtn.setTooltip ("Smart Randomize all unlocked voices in the kit (bounded musical ranges)");
    kitDiceBtn.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
    kitDiceBtn.setColour (juce::TextButton::textColourOffId, Palette::accentCoral);
    kitDiceBtn.onClick = [this] { randomizeWholeKit(); };
    contentView.addAndMakeVisible (kitDiceBtn);

    undoBtn.setButtonText ("");
    undoBtn.setTooltip ("Nothing to undo");
    undoBtn.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
    undoBtn.setColour (juce::TextButton::textColourOffId, Palette::textSecondary);
    undoBtn.setEnabled (false);
    undoBtn.setAlpha (0.40f);
    undoBtn.onClick = [this] { performUndo(); };
    contentView.addAndMakeVisible (undoBtn);

    redoBtn.setButtonText ("");
    redoBtn.setTooltip ("Nothing to redo");
    redoBtn.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
    redoBtn.setColour (juce::TextButton::textColourOffId, Palette::textSecondary);
    redoBtn.setEnabled (false);
    redoBtn.setAlpha (0.40f);
    redoBtn.onClick = [this] { performRedo(); };
    contentView.addAndMakeVisible (redoBtn);

    for (auto* btn : { &abSlotABtn, &abSlotBBtn })
    {
        btn->setClickingTogglesState (false);
        btn->getProperties().set ("segmentPill", true);
        btn->setColour (juce::TextButton::buttonColourId, Palette::bgWell);
        btn->setColour (juce::TextButton::buttonOnColourId, Palette::accentCoral);
        btn->setColour (juce::TextButton::textColourOffId, Palette::textSecondary);
        btn->setColour (juce::TextButton::textColourOnId, Palette::bgDeep);
        contentView.addAndMakeVisible (*btn);
    }
    abSlotABtn.setTooltip ("Compare Slot A (switches between A and B while keeping edits in each slot)");
    abSlotBBtn.setTooltip ("Compare Slot B (switches between A and B while keeping edits in each slot)");
    abSlotABtn.onClick = [this] { switchAbSlot (AbSlot::A); };
    abSlotBBtn.onClick = [this] { switchAbSlot (AbSlot::B); };

    abCopyBtn.setButtonText ("");
    abCopyBtn.setTooltip ("Copy Slot A state -> Slot B");
    abCopyBtn.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
    abCopyBtn.setColour (juce::TextButton::textColourOffId, Palette::textSecondary);
    abCopyBtn.onClick = [this] { copyActiveAbToOther(); };
    contentView.addAndMakeVisible (abCopyBtn);

    // Global engine pill `KIT ●●●● MIXED ▾`: the click opens the engine menu that sets all 16 voices
    globalEngineBtn.setButtonText ("");
    globalEngineBtn.setTooltip ("Global Engine: apply one synthesis engine to all 16 voices (one Undo step)");
    globalEngineBtn.setColour (juce::TextButton::buttonColourId, Palette::bgWell);
    if constexpr (kHasModelParam)
        globalEngineBtn.onClick = [this] { showGlobalEngineMenu(); };
    contentView.addAndMakeVisible (globalEngineBtn);

    scaleBtn.setButtonText ("");
    scaleBtn.setTooltip ("UI Scale: 100% (click to choose 85%, 100%, 125%, or 150%)");
    scaleBtn.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
    scaleBtn.setColour (juce::TextButton::textColourOffId, Palette::textPrimary);
    scaleBtn.onClick = [this] { showUiScaleMenu(); };
    contentView.addAndMakeVisible (scaleBtn);

    settingsBtn.setButtonText ("");
    settingsBtn.setTooltip ("MIDI Note Map, Channel, Choke Groups & UI Scale");
    settingsBtn.onClick = [this]
    {
        if (settingsOverlay != nullptr)
        {
            if (presetBrowserOverlay != nullptr)
                presetBrowserOverlay->setVisible (false);
            settingsOverlay->refreshFromBank();
            settingsOverlay->setCurrentUiScale (uiScale);
            settingsOverlay->setVisible (! settingsOverlay->isVisible());
            if (settingsOverlay->isVisible())
                settingsOverlay->toFront (true);
        }
    };
    contentView.addAndMakeVisible (settingsBtn);

    // ---- Left: Bank Switcher + 4x2 Voice Pad Cards ----
    for (auto* btn : { &bankABtn, &bankBBtn })
    {
        btn->setButtonText ("");
        btn->setClickingTogglesState (false);
        btn->setColour (juce::TextButton::buttonColourId, Palette::bgRack);
        btn->setColour (juce::TextButton::buttonOnColourId, Palette::accentCoral);
        btn->setColour (juce::TextButton::textColourOffId, Palette::textSecondary);
        btn->setColour (juce::TextButton::textColourOnId, Palette::bgDeep);
        contentView.addAndMakeVisible (*btn);
    }
    bankABtn.setTooltip ("Show Bank A (Voices 1-8)");
    bankBBtn.setTooltip ("Show Bank B (Voices 9-16)");
    bankABtn.setToggleState (true, juce::dontSendNotification);
    bankABtn.onClick = [this] { selectBank (0); };
    bankBBtn.onClick = [this] { selectBank (1); };

    masterHumanizePill = std::make_unique<InlinePercentPill> ("HUMANIZE", 20.0f);
    masterHumanizePill->setTooltip ("Global kit analog life / micro-variation (drag horizontally, double-click = 20%)");
    masterHumanizePill->onDragStart = [this]
    {
        const int idx = masterParamIndex (MasterParam::Humanize);
        activeDragParamIndex = idx;
        processorRef.beginUndoTransaction ("Master Humanize");
        if (auto* param = processorRef.getHostParam (idx))
            param->beginChangeGesture();
    };
    masterHumanizePill->onValueChange = [this] (float v)
    {
        const int idx = masterParamIndex (MasterParam::Humanize);
        processorRef.getParamBank().set (idx, v);
        if (auto* param = processorRef.getHostParam (idx))
            param->setValueNotifyingHost (param->convertTo0to1 (v));
    };
    masterHumanizePill->onDragEnd = [this]
    {
        const int idx = masterParamIndex (MasterParam::Humanize);
        if (auto* param = processorRef.getHostParam (idx))
            param->endChangeGesture();
        activeDragParamIndex = -1;
        processorRef.commitUndoTransaction();
        refreshUndoRedoAndAbUi();
    };
    contentView.addAndMakeVisible (*masterHumanizePill);

    for (int v = 0; v < kVoicesPerBank; ++v)
    {
        auto card = std::make_unique<VoicePadCard> (v);
        card->onPadTrigger = [this] (int idx, float vel01)
        {
            selectVoice (idx);
            processorRef.triggerAudition (idx, vel01);
        };
        card->onSelectOnly = [this] (int idx) { selectVoice (idx); };
        card->onMuteToggle = [this] (int idx, bool muted)
        {
            processorRef.setParamFromUi (voiceParamIndex (idx, VoiceParam::Mute), muted ? 1.0f : 0.0f);
            syncFromProcessor();
        };
        card->onSoloToggle = [this] (int idx, bool soloed)
        {
            processorRef.setParamFromUi (voiceParamIndex (idx, VoiceParam::Solo), soloed ? 1.0f : 0.0f);
            syncFromProcessor();
        };
        card->onContextMenu = [this] (int idx) { showPadContextMenu (idx); };
        card->onDragExport = [this, rawCard = card.get()] (int idx)
        {
            startVoiceWavDragExport (idx, rawCard);
        };
        card->onSculptLedClick = [this] (int idx) { openSculptForVoice (idx); };
        card->onSampleLedClick = [this] (int idx) { openSampleForVoice (idx); };
        card->onFxLedClick = [this] (int idx) { openChannelStripForVoice (idx); };
        contentView.addAndMakeVisible (*card);
        padCards[static_cast<std::size_t> (v)] = std::move (card);
    }

    // ---- Right: Active Voice Editor ----
    // Linked to the voice's `model` parameter only with more than one engine.
    if constexpr (kHasModelParam)
    {
        voiceEngineSel.onSelect = [this] (Model m)
        {
            processorRef.setParamFromUi (voiceParamIndex (selectedVoice, VoiceParam::Model),
                                         static_cast<float> (static_cast<int> (m)));
            syncFromProcessor();
        };
    }
    contentView.addAndMakeVisible (voiceEngineSel);

    for (auto* tab : { &engineTabBtn, &sculptTabBtn, &sampleTabBtn })
    {
        tab->setClickingTogglesState (false);
        tab->setColour (juce::TextButton::buttonColourId, Palette::bgControl);
        tab->setColour (juce::TextButton::buttonOnColourId, Palette::accentCoral);
        tab->setColour (juce::TextButton::textColourOffId, Palette::textSecondary);
        tab->setColour (juce::TextButton::textColourOnId, Palette::bgDeep);
        contentView.addAndMakeVisible (*tab);
    }
    engineTabBtn.setTooltip ("ENGINE: oscilloscope and the 6 synthesis knobs of the voice");
    sculptTabBtn.setTooltip ("SCULPT: design layer after the engine (COLOR, FILTER ENV, SNAP, EXCITE). The dot lights when it acts");
    sampleTabBtn.setTooltip ("SAMPLE: Sample Layer of the voice. The dot lights when a sample plays (Mix > 0)");
    engineTabBtn.setToggleState (true, juce::dontSendNotification);
    engineTabBtn.onClick = [this] { setEditorLayerTab (EditorLayerTab::Engine); };
    sculptTabBtn.onClick = [this] { setEditorLayerTab (EditorLayerTab::Sculpt); };
    sampleTabBtn.onClick = [this] { setEditorLayerTab (EditorLayerTab::Sample); };

    scopeToggleBtn.setButtonText ("");
    scopeToggleBtn.setClickingTogglesState (false);
    scopeToggleBtn.setToggleState (true, juce::dontSendNotification);
    scopeToggleBtn.setTooltip ("Toggle live voice oscilloscope trace on/off");
    scopeToggleBtn.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
    scopeToggleBtn.setColour (juce::TextButton::buttonOnColourId, Palette::accentCoral);
    scopeToggleBtn.onClick = [this]
    {
        const bool next = ! scopeToggleBtn.getToggleState();
        enginePanel->getScope().setScopeEnabled (next);
        samplePanel->getPreview().setScopeEnabled (next);
        sculptPanel->setScopeEnabled (next);
        scopeToggleBtn.setToggleState (next, juce::dontSendNotification);
        contentView.repaint (scopeToggleBtn.getBounds());
    };
    contentView.addAndMakeVisible (scopeToggleBtn);

    expandBtn.setButtonText ("");
    expandBtn.setClickingTogglesState (false);
    expandBtn.setTooltip ("Expand the KIT view: 16-voice rail with ENGINE | SAMPLE and SCULPT side by side (Esc or PADS to go back)");
    expandBtn.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
    expandBtn.setColour (juce::TextButton::buttonOnColourId, Palette::accentCoral);
    expandBtn.onClick = [this] { setKitExpanded (! kitExpanded); };
    contentView.addAndMakeVisible (expandBtn);

    sampleSummaryHit.setTooltip ("Sample Layer of the voice (click to show the SAMPLE panel)");
    sampleSummaryHit.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    sampleSummaryHit.onClick = [this] { setEditorLayerTab (EditorLayerTab::Sample); };
    contentView.addChildComponent (sampleSummaryHit);

    voicePresetBtn.setButtonText ("");
    voicePresetBtn.setTooltip ("Voice Presets (.rezavoice): Load or save synthesis, SCULPT, trimpots & Sample Layer for this voice without altering the kit");
    voicePresetBtn.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
    voicePresetBtn.onClick = [this] { showVoicePresetMenu (selectedVoice, &voicePresetBtn); };
    contentView.addAndMakeVisible (voicePresetBtn);

    voiceDragExportBtn.setIncludeMasterBus (exportIncludeMasterBus);
    voiceDragExportBtn.onStartDrag = [this] { startVoiceWavDragExport (selectedVoice, &voiceDragExportBtn); };
    voiceDragExportBtn.onMenuClick = [this] { showDragExportOptionsMenu (selectedVoice, &voiceDragExportBtn); };
    contentView.addAndMakeVisible (voiceDragExportBtn);

    voiceLockBtn.setButtonText ("");
    voiceLockBtn.setClickingTogglesState (false);
    voiceLockBtn.setTooltip ("Lock this voice to protect it during Kit Smart Randomize");
    voiceLockBtn.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
    voiceLockBtn.setColour (juce::TextButton::buttonOnColourId, Palette::ledAmber);
    voiceLockBtn.setColour (juce::TextButton::textColourOffId, Palette::textSecondary);
    voiceLockBtn.setColour (juce::TextButton::textColourOnId, Palette::bgDeep);
    voiceLockBtn.onClick = [this] { toggleSelectedVoiceLock(); };
    contentView.addAndMakeVisible (voiceLockBtn);

    voiceDiceBtn.setButtonText ("");
    voiceDiceBtn.setTooltip ("Smart Randomize selected voice only (musical ranges + audition)");
    voiceDiceBtn.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
    voiceDiceBtn.setColour (juce::TextButton::textColourOffId, Palette::accentCoral);
    voiceDiceBtn.onClick = [this] { randomizeSelectedVoice(); };
    contentView.addAndMakeVisible (voiceDiceBtn);

    const VoiceKnobBinder binder = [this] (RotaryKnob& knob, VoiceParam param) { bindVoiceKnob (knob, param); };

    enginePanel = std::make_unique<EnginePanel> ([this] (float st)
    {
        return formatTuneReadout (selectedVoice, processorRef.getParamBank().getVoiceModel (selectedVoice), st);
    });
    enginePanel->bindKnobs (binder);
    enginePanel->setChoiceHandler ([this] (VoiceParam param, float value)
    {
        // Synth Deck of REZA: one click = one Undo step
        processorRef.setParamFromUi (voiceParamIndex (selectedVoice, param), value);
        refreshUndoRedoAndAbUi();
        syncFromProcessor();
    });
    contentView.addAndMakeVisible (*enginePanel);

    sculptPanel = std::make_unique<SculptPanel>();
    sculptPanel->bindKnobs (binder);
    sculptPanel->onChoiceChange = [this] (VoiceParam param, float value)
    {
        processorRef.setParamFromUi (voiceParamIndex (selectedVoice, param), value);
        refreshUndoRedoAndAbUi();
        syncFromProcessor();
    };
    contentView.addChildComponent (*sculptPanel);

    samplePanel = std::make_unique<SamplePanel>();
    samplePanel->bindKnobs (binder);
    samplePanel->onBrowse = [this] { browseSampleForSelectedVoice(); };
    samplePanel->onClear = [this] { clearSampleForSelectedVoice(); };
    samplePanel->onToggle = [this] (VoiceParam flag) { toggleSelectedVoiceSampleFlag (flag); };
    samplePanel->onChromaticRange = [this] (juce::Component& anchor) { showChromaticRangeMenu (anchor); };
    contentView.addChildComponent (*samplePanel);


    volKnob      = std::make_unique<RotaryKnob> ("Vol",    -60.0f,   6.0f,  0.0f, false, true);
    panKnob      = std::make_unique<RotaryKnob> ("Pan",   -100.0f, 100.0f,  0.0f, true,  true);
    roomSendKnob = std::make_unique<RotaryKnob> ("Room",     0.0f, 100.0f,  0.0f, false, true);
    volKnob->setValueFormatter ([] (float db) { return formatDbReadout (db); });
    panKnob->setValueFormatter ([] (float pan) { return formatPanReadout (pan); });
    volKnob->setNumericUnitKind (NumericUnitKind::Decibels);
    panKnob->setNumericUnitKind (NumericUnitKind::Pan);
    roomSendKnob->setNumericUnitKind (NumericUnitKind::Percent);
    roomSendKnob->setAccentColour (Palette::ledGreen);
    volKnob->setTooltip ("Voice level (dB). Double-click = 0 dB, right-click = numeric entry");
    panKnob->setTooltip ("Voice pan");
    roomSendKnob->setTooltip ("Voice Space / Room Reverb Send (0-100% pre-MasterBus, double-click = 0%, right-click = numeric)");
    bindVoiceKnob (*volKnob,      VoiceParam::Volume);
    bindVoiceKnob (*panKnob,      VoiceParam::Pan);
    bindVoiceKnob (*roomSendKnob, VoiceParam::RoomSend);
    for (auto* k : { volKnob.get(), panKnob.get(), roomSendKnob.get() })
        contentView.addAndMakeVisible (*k);

    outputBusBtn.setButtonText (juce::String::fromUTF8 ("    OUT · MAIN  (MIXER)"));
    outputBusBtn.setTooltip ("Output routing for this voice. Click to open MIXER console & Multi-Out routing.");
    outputBusBtn.onClick = [this] { setViewMode (ViewMode::Mixer); };
    contentView.addAndMakeVisible (outputBusBtn);

    // ---- Expanded KIT view: the 16-voice rail of CHANNEL STRIP ----
    kitRail = std::make_unique<VoiceRail> (processorRef);
    kitRail->onSelectAndAudition = [this] (int idx)
    {
        selectVoice (idx);
        processorRef.triggerAudition (idx, 0.85f);
    };
    contentView.addChildComponent (*kitRail);

    // ---- Full-width MIXER Console ----
    mixerConsoleView = std::make_unique<MixerConsoleView> (processorRef);
    mixerConsoleView->setActiveDragParamPtr (&activeDragParamIndex);
    mixerConsoleView->onSelectVoice = [this] (int idx) { selectVoice (idx); };
    mixerConsoleView->onAuditionVoice = [this] (int idx, float vel01) { processorRef.triggerAudition (idx, vel01); };
    mixerConsoleView->onStateChanged = [this] { syncFromProcessor(); };
    mixerConsoleView->onSubViewChanged = [this] (MixerConsoleView::SubView) { syncFromProcessor(); };
    mixerConsoleView->onOpenSpaceRack = [this] { setMasterRackTab (MasterRackTab::Space); };
    contentView.addChildComponent (*mixerConsoleView);

    // ---- Bottom: Master Rack (DRUM BUSS | SPACE | MACRO) ----
    for (auto* tab : { &masterBussTabBtn, &masterSpaceTabBtn, &masterMacroTabBtn })
    {
        tab->setButtonText ("");
        tab->setClickingTogglesState (false);
        tab->getProperties().set ("segmentPill", true);
        tab->setColour (juce::TextButton::buttonColourId, Palette::bgWell);
        tab->setColour (juce::TextButton::textColourOffId, Palette::textSecondary);
        tab->setColour (juce::TextButton::textColourOnId, Palette::bgDeep);
        contentView.addAndMakeVisible (*tab);
    }
    masterBussTabBtn.setColour (juce::TextButton::buttonOnColourId, Palette::accentCoral);
    masterSpaceTabBtn.setColour (juce::TextButton::buttonOnColourId, Palette::ledGreen);
    masterMacroTabBtn.setColour (juce::TextButton::buttonOnColourId, Palette::ledAmber);
    masterBussTabBtn.setTooltip ("DRUM BUSS: Master Glue, Drive (Soft/Crunch/Hard), Transients, Boom, Tilt & Mix");
    masterSpaceTabBtn.setTooltip ("SPACE / ROOM: Short drum reverb (Size, Damp, HPF, Return) & Snare Sympathetic Buzz");
    masterMacroTabBtn.setTooltip ("KIT MACROS: Global Decay, Tone, Punch & Global Tune / Kit Key (TONAL vs ALL)");
    masterBussTabBtn.setToggleState (true, juce::dontSendNotification);
    masterBussTabBtn.onClick  = [this] { setMasterRackTab (MasterRackTab::DrumBuss); };
    masterSpaceTabBtn.onClick = [this] { setMasterRackTab (MasterRackTab::Space); };
    masterMacroTabBtn.onClick = [this] { setMasterRackTab (MasterRackTab::Macros); };

    masterGlueKnob       = std::make_unique<RotaryKnob> ("Glue",         0.0f,  100.0f,  15.0f, false, true);
    masterDriveKnob      = std::make_unique<RotaryKnob> ("Drive",        0.0f,  100.0f,  12.0f, false, true);
    masterTransientsKnob = std::make_unique<RotaryKnob> ("Trans",     -100.0f,  100.0f,   0.0f, true,  true);
    masterBoomKnob       = std::make_unique<RotaryKnob> ("Boom",         0.0f,  100.0f,   0.0f, false, true);
    masterTiltKnob       = std::make_unique<RotaryKnob> ("Tilt",      -100.0f,  100.0f,   0.0f, true,  true);
    masterMixKnob        = std::make_unique<RotaryKnob> ("Mix",          0.0f,  100.0f, 100.0f, false, true);
    masterRoomSizeKnob   = std::make_unique<RotaryKnob> ("Size",         0.0f,  100.0f,  38.0f, false, true);
    masterRoomDampKnob   = std::make_unique<RotaryKnob> ("Damp",         0.0f,  100.0f,  45.0f, false, true);
    masterRoomHpfKnob    = std::make_unique<RotaryKnob> ("HPF",         60.0f, 1200.0f, 180.0f, false, true);
    masterRoomReturnKnob = std::make_unique<RotaryKnob> ("Return",       0.0f,  100.0f,  35.0f, false, true);
    masterRoomDuckKnob   = std::make_unique<RotaryKnob> ("Duck",         0.0f,  100.0f,   0.0f, false, true);
    masterSnareBuzzKnob  = std::make_unique<RotaryKnob> ("Snare Buzz",   0.0f,  100.0f,   0.0f, false, true);
    masterMacroDecayKnob = std::make_unique<RotaryKnob> ("Decay",     -100.0f,  100.0f,   0.0f, true,  true);
    masterMacroToneKnob  = std::make_unique<RotaryKnob> ("Tone",      -100.0f,  100.0f,   0.0f, true,  true);
    masterMacroPunchKnob = std::make_unique<RotaryKnob> ("Punch",     -100.0f,  100.0f,   0.0f, true,  true);
    masterMacroTuneKnob  = std::make_unique<RotaryKnob> ("Kit Tune",   -12.0f,   12.0f,   0.0f, true,  true);
    masterOutputKnob     = std::make_unique<RotaryKnob> ("Output",     -60.0f,    6.0f,   0.0f, false, true);

    masterTransientsKnob->setValueFormatter ([] (float t)
    {
        const int r = static_cast<int> (std::lround (t));
        if (std::abs (r) < 2) return juce::String ("0%");
        return (r > 0 ? "+" : "") + juce::String (r) + "%";
    });
    masterTiltKnob->setValueFormatter ([] (float t) { return formatTiltReadout (t); });
    masterRoomHpfKnob->setValueFormatter ([] (float hz) { return formatFreqHzReadout (hz); });
    masterRoomHpfKnob->setNumericUnitKind (NumericUnitKind::Hertz);
    const auto signedPctFmt = [] (float v)
    {
        const int r = static_cast<int> (std::lround (v));
        if (r == 0) return juce::String ("0%");
        return (r > 0 ? "+" : "") + juce::String (r) + "%";
    };
    masterMacroDecayKnob->setValueFormatter (signedPctFmt);
    masterMacroToneKnob->setValueFormatter (signedPctFmt);
    masterMacroPunchKnob->setValueFormatter (signedPctFmt);
    masterMacroTuneKnob->setValueFormatter ([this] (float st)
    {
        const auto& bank = processorRef.getParamBank();
        return formatKitKeyReadout (bank.getVoiceModel (0), bank.getVoice (0, VoiceParam::Tune), st);
    });
    masterMacroTuneKnob->setNumericUnitKind (NumericUnitKind::Semitones);
    masterOutputKnob->setValueFormatter ([] (float db) { return formatDbReadout (db); });
    masterOutputKnob->setNumericUnitKind (NumericUnitKind::Decibels);

    masterGlueKnob->setTooltip ("VCA Bus Glue compressor (0-100%, auto-makeup)");
    masterDriveKnob->setTooltip ("Drum Buss saturation drive (Soft / Crunch / Hard)");
    masterTransientsKnob->setTooltip ("Bipolar Transient Shaper (left = tighten/dry tails, right = boost attack punch)");
    masterBoomKnob->setTooltip ("Controlled 55 Hz resonant sub-bass boom enhancer");
    masterTiltKnob->setTooltip ("Expressive +/-6.5 dB Tilt EQ around 950 Hz");
    masterMixKnob->setTooltip ("Parallel Dry/Wet blend of the Drum Buss processing chain");
    masterRoomSizeKnob->setTooltip ("Space / Room reverb size & decay (0% = tight studio booth, 100% = medium drum plate)");
    masterRoomDampKnob->setTooltip ("High-frequency damping in the reverb tail (0% = bright plate, 100% = dark wood room)");
    masterRoomHpfKnob->setTooltip ("Input High-Pass Filter on the Space / Room send bus (60 Hz - 1.2 kHz, keeps sub clean)");
    masterRoomReturnKnob->setTooltip ("Space / Room stereo wet return feeding Main pre-MasterBus (0% = exact bypass)");
    masterRoomDuckKnob->setTooltip ("Room Duck: Kick A/B duck the Space / Room return, deeper for louder kicks (up to -15 dB at 100%, 0% = exact bypass)");
    masterSnareBuzzKnob->setTooltip ("Snare Sympathetic Buzz: Kick & Tom hits subtly excite Snare A wires (0% = exact bypass)");
    masterMacroDecayKnob->setTooltip ("Global Decay Macro: relative decay offset across all 16 voices & Sample Layer (-100..+100%, right-click = numeric)");
    masterMacroToneKnob->setTooltip ("Global Tone Macro: relative tone/brightness offset across all 16 voices (-100..+100%, right-click = numeric)");
    masterMacroPunchKnob->setTooltip ("Global Punch Macro: relative transient/punch offset across all 16 voices (-100..+100%, right-click = numeric)");
    masterMacroTuneKnob->setTooltip ("Global Tune / Kit Key: zero-latency pitch offset (+/-12 st, note readout referenced to Kick A)");
    masterOutputKnob->setTooltip ("Master Bus final output gain (-60 to +6 dB)");

    bindMasterKnob (*masterGlueKnob,       MasterParam::Glue);
    bindMasterKnob (*masterDriveKnob,      MasterParam::Drive);
    bindMasterKnob (*masterTransientsKnob, MasterParam::Transients);
    bindMasterKnob (*masterBoomKnob,       MasterParam::Boom);
    bindMasterKnob (*masterTiltKnob,       MasterParam::Tilt);
    bindMasterKnob (*masterMixKnob,        MasterParam::Mix);
    bindMasterKnob (*masterRoomSizeKnob,   MasterParam::RoomSize);
    bindMasterKnob (*masterRoomDampKnob,   MasterParam::RoomDamp);
    bindMasterKnob (*masterRoomHpfKnob,    MasterParam::RoomHpf);
    bindMasterKnob (*masterRoomReturnKnob, MasterParam::RoomReturn);
    bindMasterKnob (*masterRoomDuckKnob,   MasterParam::RoomDuck);
    bindMasterKnob (*masterSnareBuzzKnob,  MasterParam::SnareBuzz);
    bindMasterKnob (*masterMacroDecayKnob, MasterParam::MacroDecay);
    bindMasterKnob (*masterMacroToneKnob,  MasterParam::MacroTone);
    bindMasterKnob (*masterMacroPunchKnob, MasterParam::MacroPunch);
    bindMasterKnob (*masterMacroTuneKnob,  MasterParam::MacroTune);
    bindMasterKnob (*masterOutputKnob,     MasterParam::Output);

    for (auto* k : { masterGlueKnob.get(), masterDriveKnob.get(), masterTransientsKnob.get(),
                     masterBoomKnob.get(), masterTiltKnob.get(), masterMixKnob.get(), masterOutputKnob.get() })
    {
        k->setAccentColour (Palette::accentCoral);
        contentView.addAndMakeVisible (*k);
    }

    for (auto* k : { masterRoomSizeKnob.get(), masterRoomDampKnob.get(),
                     masterRoomHpfKnob.get(), masterRoomReturnKnob.get(), masterRoomDuckKnob.get() })
    {
        k->setAccentColour (Palette::ledGreen);
        contentView.addChildComponent (*k);
    }
    masterSnareBuzzKnob->setAccentColour (Palette::ledAmber);
    contentView.addChildComponent (*masterSnareBuzzKnob);

    for (auto* k : { masterMacroDecayKnob.get(), masterMacroToneKnob.get(),
                     masterMacroPunchKnob.get(), masterMacroTuneKnob.get() })
    {
        k->setAccentColour (Palette::ledAmber);
        contentView.addChildComponent (*k);
    }

    masterKeySelectBtn.setButtonText ("");
    masterKeySelectBtn.setTooltip ("Choose Kit Key (C-B): automatically tunes Global Tune so Kick A lands on the selected musical note");
    masterKeySelectBtn.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
    masterKeySelectBtn.setColour (juce::TextButton::textColourOffId, Palette::textPrimary);
    masterKeySelectBtn.onClick = [this] { showKitKeyMenu(); };
    contentView.addChildComponent (masterKeySelectBtn);

    for (auto* btn : { &masterTuneScopeTonalBtn, &masterTuneScopeAllBtn })
    {
        btn->setClickingTogglesState (false);
        btn->setColour (juce::TextButton::buttonColourId, Palette::bgWell);
        btn->setColour (juce::TextButton::buttonOnColourId, Palette::ledAmber);
        btn->setColour (juce::TextButton::textColourOffId, Palette::textMuted);
        btn->setColour (juce::TextButton::textColourOnId, Palette::bgDeep);
        contentView.addChildComponent (*btn);
    }
    masterTuneScopeTonalBtn.setTooltip ("TONAL: Global Tune affects Kick, Snare, Tom, Conga, Cowbell & Rimshot (keeps Hats/Clap/Crash/Ride/Shaker untouched)");
    masterTuneScopeAllBtn.setTooltip ("ALL: Global Tune affects all 16 voices (ideal for buildups & tape slowdown transitions)");
    masterTuneScopeTonalBtn.onClick = [this]
    {
        processorRef.setParamFromUi (masterParamIndex (MasterParam::MacroTuneScope),
                                     static_cast<float> (static_cast<int> (GlobalTuneScope::Tonal)));
        syncFromProcessor();
    };
    masterTuneScopeAllBtn.onClick = [this]
    {
        processorRef.setParamFromUi (masterParamIndex (MasterParam::MacroTuneScope),
                                     static_cast<float> (static_cast<int> (GlobalTuneScope::All)));
        syncFromProcessor();
    };

    masterMacroResetBtn.setButtonText ("");
    masterMacroResetBtn.setTooltip ("Reset all 4 Global Macros (Decay, Tone, Punch, Kit Tune) to 0");
    masterMacroResetBtn.setColour (juce::TextButton::buttonColourId, Palette::bgControl);
    masterMacroResetBtn.onClick = [this] { resetAllMacros(); };
    contentView.addChildComponent (masterMacroResetBtn);

    const char* modeLabels[kNumMasterDriveModes]   = { "SOFT", "CRUNCH", "HARD" };
    const char* modeTooltips[kNumMasterDriveModes] = {
        "SOFT: Warm analog tape & transformer saturation",
        "CRUNCH: Mid-high (260 Hz - 7 kHz) grit keeping sub-bass clean",
        "HARD: Aggressive full-band club overdrive"
    };
    for (int m = 0; m < kNumMasterDriveModes; ++m)
    {
        auto& btn = masterDriveModeBtns[static_cast<std::size_t> (m)];
        btn.setButtonText (modeLabels[m]);
        btn.setTooltip (modeTooltips[m]);
        btn.setClickingTogglesState (false);
        btn.setColour (juce::TextButton::buttonColourId, Palette::bgWell);
        btn.setColour (juce::TextButton::buttonOnColourId, Palette::accentCoral);
        btn.setColour (juce::TextButton::textColourOffId, Palette::textMuted);
        btn.setColour (juce::TextButton::textColourOnId, Palette::bgDeep);
        btn.onClick = [this, m]
        {
            processorRef.setParamFromUi (masterParamIndex (MasterParam::DriveMode), static_cast<float> (m));
            syncFromProcessor();
        };
        contentView.addAndMakeVisible (btn);
    }

    masterClipBtn.setClickingTogglesState (true);
    masterClipBtn.setTooltip ("Master Soft Clipper: +1.6 dB punchy push into strict -0.5 dBFS ceiling");
    masterClipBtn.setColour (juce::TextButton::buttonOnColourId, Palette::accentCoral);
    masterClipBtn.setColour (juce::TextButton::textColourOnId, Palette::bgDeep);
    masterClipBtn.onClick = [this]
    {
        processorRef.setParamFromUi (masterParamIndex (MasterParam::SoftClip),
                                     masterClipBtn.getToggleState() ? 1.0f : 0.0f);
        refreshUndoRedoAndAbUi();
    };
    contentView.addAndMakeVisible (masterClipBtn);
    contentView.addAndMakeVisible (masterMeter);

    // ---- Preset Browser Overlay ----
    PresetBrowserOverlay::Callbacks pbCb;
    pbCb.onPreviewFactoryKit = [this] (int idx)
    {
        if (idx < 0 || idx >= processorRef.getNumPrograms())
            return;
        const auto& fk = reza::factory_kits::all()[static_cast<std::size_t> (idx)];
        processorRef.applyKitSnapshot (fk.build(), fk.name);
        browserBackup.previewed = true;
        syncFromProcessor();
    };
    pbCb.onPreviewUserKit = [this] (const juce::File& file, const juce::String& fallbackName)
    {
        KitSnapshot snap;
        std::string loadedName;
        if (! loadUserKitFile (file, snap, loadedName))
            return;
        processorRef.applyKitSnapshot (snap, loadedName.empty() ? fallbackName.toStdString() : loadedName);
        browserBackup.previewed = true;
        syncFromProcessor();
    };
    pbCb.onCommitFactoryKit = [this] (int idx)
    {
        const bool hadPreview = browserBackup.previewed;
        const auto prevName = browserBackup.kitName;
        const auto targetName = processorRef.getProgramName (idx);
        if (hadPreview)
            processorRef.applyKitSnapshot (browserBackup.snapshot, browserBackup.kitName);
        browserBackup.active = false;
        browserBackup.previewed = false;
        if (presetBrowserOverlay != nullptr)
            presetBrowserOverlay->setVisible (false);

        if (! hadPreview && prevName == targetName.toStdString())
        {
            syncFromProcessor();
            return;
        }
        requestKitChange (targetName, [this, idx]
        {
            processorRef.beginUndoTransaction ("Load Factory Kit");
            processorRef.setCurrentProgram (idx);
            processorRef.commitUndoTransaction();
            syncFromProcessor();
        });
    };
    pbCb.onCommitUserKit = [this] (const juce::File& file, const juce::String& fallbackName)
    {
        const bool hadPreview = browserBackup.previewed;
        const auto prevName = browserBackup.kitName;
        if (hadPreview)
            processorRef.applyKitSnapshot (browserBackup.snapshot, browserBackup.kitName);
        browserBackup.active = false;
        browserBackup.previewed = false;
        if (presetBrowserOverlay != nullptr)
            presetBrowserOverlay->setVisible (false);

        if (! hadPreview && prevName == fallbackName.toStdString())
        {
            syncFromProcessor();
            return;
        }
        requestKitChange (fallbackName, [this, file, fallbackName]
        {
            KitSnapshot snap;
            std::string loadedName;
            if (! loadUserKitFile (file, snap, loadedName))
                return;
            processorRef.beginUndoTransaction ("Load User Kit");
            processorRef.loadKit (snap, loadedName.empty() ? fallbackName.toStdString() : loadedName, file);
            processorRef.commitUndoTransaction();
            syncFromProcessor();
        });
    };
    pbCb.onCancel         = [this] { cancelPresetBrowser(); };
    pbCb.onSaveKitAs      = [this]
    {
        saveCurrentKitAsUserPreset ([this]
        {
            browserBackup.previewed = false;
            browserBackup.snapshot = processorRef.captureKit();
            browserBackup.kitName = processorRef.getCurrentKitName();
        });
    };
    pbCb.onOpenKitsFolder = [this] { openKitsFolderInFinder(); };
    pbCb.getActiveKitName = [this] { return processorRef.getCurrentKitName(); };

    presetBrowserOverlay = std::make_unique<PresetBrowserOverlay> (std::move (pbCb));
    contentView.addChildComponent (*presetBrowserOverlay);

    // ---- Settings Overlay ----
    settingsOverlay = std::make_unique<SettingsOverlay> (
        processorRef.getParamBank(),
        [this]
        {
            settingsOverlay->setVisible (false);
            syncFromProcessor();
        },
        [this] (float scale)
        {
            setUiScale (scale, true);
        },
        [this] (const std::string& label)
        {
            processorRef.beginUndoTransaction (label);
        },
        [this]
        {
            processorRef.commitUndoTransaction();
            refreshUndoRedoAndAbUi();
        });
    {
        SettingsOverlay::CcHooks hooks;
        hooks.map = &processorRef.getCcMap();
        hooks.lastCc = [this] { return processorRef.getLastCc(); };
        hooks.onTradoLink = [this] { processorRef.applyTradoLinkPreset(); updateCcKnobs(); };
        hooks.onClearAll = [this] { processorRef.clearAllCc(); updateCcKnobs(); };
        hooks.onRemove = [this] (int cc) { processorRef.removeCc (cc); updateCcKnobs(); };
        settingsOverlay->setCcHooks (std::move (hooks));
    }
    contentView.addChildComponent (*settingsOverlay);

    selectVoice (processorRef.getCcVoice()); // adopt the voice the CC map points at
    setResizable (true, true);
    const auto prefs = loadRezaUserPreferences();
    contentView.setSize (980, 640);
    setUiScale (prefs.uiScale, false);
    syncFromProcessor();
    contentView.addMouseListener (this, true); // any click cancels a CC learn
    startTimerHz (30);

    if (const auto missing = processorRef.takeMissingSamples(); ! missing.isEmpty())
        juce::MessageManager::callAsync ([self = juce::Component::SafePointer<RezaAudioProcessorEditor> (this), missing]
        {
            if (self != nullptr)
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Samples not found",
                                                        "This project uses samples that are no longer there:\n" + missing.joinIntoString ("\n"),
                                                        {}, self.getComponent());
        });
}

RezaAudioProcessorEditor::~RezaAudioProcessorEditor()
{
    if (browserBackup.active && browserBackup.previewed)
    {
        processorRef.applyKitSnapshot (browserBackup.snapshot, browserBackup.kitName);
        browserBackup.active = false;
        browserBackup.previewed = false;
    }
    unsavedKitWindow.deleteAndZero(); // an open prompt must not outlive its editor
    processorRef.cancelUndoTransaction();
    stopTimer();
    setLookAndFeel (nullptr);
}

void RezaAudioProcessorEditor::bindVoiceKnob (RotaryKnob& knob, VoiceParam param)
{
    registerCcKnob (knob, reza::dsp::CcKind::Voice, static_cast<int> (param));
    knob.onDragStart = [this, param]
    {
        const int idx = voiceParamIndex (selectedVoice, param);
        activeDragParamIndex = idx;
        processorRef.beginUndoTransaction (std::string ("Edit ") + paramDescAt (idx).label);
        if (auto* hp = processorRef.getHostParam (idx))
            hp->beginChangeGesture();
    };
    knob.onValueChange = [this, param] (float plainVal)
    {
        const int idx = voiceParamIndex (selectedVoice, param);
        processorRef.getParamBank().set (idx, plainVal);
        if (auto* hp = processorRef.getHostParam (idx))
            hp->setValueNotifyingHost (hp->convertTo0to1 (plainVal));
    };
    knob.onDragEnd = [this, param]
    {
        const int idx = voiceParamIndex (selectedVoice, param);
        if (auto* hp = processorRef.getHostParam (idx))
            hp->endChangeGesture();
        activeDragParamIndex = -1;
        processorRef.commitUndoTransaction();
        refreshUndoRedoAndAbUi();
    };
}

void RezaAudioProcessorEditor::bindMasterKnob (RotaryKnob& knob, MasterParam param)
{
    registerCcKnob (knob, reza::dsp::CcKind::Master, static_cast<int> (param));
    const int idx = masterParamIndex (param);
    knob.onDragStart = [this, idx]
    {
        activeDragParamIndex = idx;
        processorRef.beginUndoTransaction (std::string ("Edit Master ") + paramDescAt (idx).label);
        if (auto* hp = processorRef.getHostParam (idx))
            hp->beginChangeGesture();
    };
    knob.onValueChange = [this, idx] (float plainVal)
    {
        processorRef.getParamBank().set (idx, plainVal);
        if (auto* hp = processorRef.getHostParam (idx))
            hp->setValueNotifyingHost (hp->convertTo0to1 (plainVal));
    };
    knob.onDragEnd = [this, idx]
    {
        if (auto* hp = processorRef.getHostParam (idx))
            hp->endChangeGesture();
        activeDragParamIndex = -1;
        processorRef.commitUndoTransaction();
        refreshUndoRedoAndAbUi();
    };
}

void RezaAudioProcessorEditor::registerCcKnob (RotaryKnob& knob, reza::dsp::CcKind kind, int param)
{
    if (! reza::dsp::CcMap::isAssignableParam (kind, param))
        return;

    CcKnob entry;
    entry.knob = &knob;
    entry.kind = kind;
    entry.param = param;
    ccKnobs.push_back (entry);
    knob.setCcAssignable (true);

    knob.onContextMenu = [this, kp = &knob, kind, param] { showCcKnobMenu (*kp, kind, param); };
    knob.onLearnCancel = [this] { processorRef.cancelCcLearn(); updateCcKnobs(); };
}

void RezaAudioProcessorEditor::showCcKnobMenu (RotaryKnob& knob, reza::dsp::CcKind kind, int param)
{
    const int cc = processorRef.getCcMap().ccForParam (kind, param);
    reza::dsp::CcKind lk = reza::dsp::CcKind::Voice;
    int lp = 0;
    const bool learningThis = processorRef.getCcLearnTarget (lk, lp) && lk == kind && lp == param;

    juce::PopupMenu menu;
    menu.addItem (1, "Enter value...");
    menu.addItem (2, learningThis ? "Cancel MIDI Learn" : juce::String ("MIDI Learn") + juce::String::fromUTF8 ("\xe2\x80\xa6"));
    juce::PopupMenu::Item clearItem ("Clear MIDI Learn");
    clearItem.itemID = 3;
    clearItem.isEnabled = cc >= 0;
    if (cc >= 0)
        clearItem.shortcutKeyDescription = "CC" + juce::String (cc);
    menu.addItem (clearItem);

    juce::Component::SafePointer<RotaryKnob> safeKnob (&knob);
    reza::ui::menus::show (menu, *this, juce::PopupMenu::Options().withTargetComponent (&knob).withDeletionCheck (*this),
                                        [this, safeKnob, kind, param, learningThis] (int result)
    {
        if (result == 1)
        {
            if (safeKnob != nullptr)
                safeKnob->showNumericEntry();
        }
        else if (result == 2)
        {
            if (learningThis)
                processorRef.cancelCcLearn();
            else
                processorRef.startCcLearn (kind, param); // also drops a pad's note learn
        }
        else if (result == 3)
        {
            processorRef.clearCcFor (kind, param);
        }
        updateCcKnobs();
        syncFromProcessor();
    });
}

int RezaAudioProcessorEditor::ccBankIndex (const CcKnob& k) const noexcept
{
    return k.kind == reza::dsp::CcKind::Voice
        ? voiceParamIndex (selectedVoice, static_cast<VoiceParam> (k.param))
        : masterParamIndex (static_cast<MasterParam> (k.param));
}

void RezaAudioProcessorEditor::updateCcKnobs()
{
    // The editor timer is the only writer of the map for a learn: the audio thread just noted the CC.
    processorRef.applyCcLearnCapture();

    const auto& map = processorRef.getCcMap();
    const auto& ccOv = processorRef.getCcOverride();
    reza::dsp::CcKind learnKind = reza::dsp::CcKind::Voice;
    int learnParam = 0;
    const bool learning = processorRef.getCcLearnTarget (learnKind, learnParam);
    const auto now = juce::Time::getMillisecondCounter();

    for (auto& e : ccKnobs)
    {
        const int idx = ccBankIndex (e);
        const std::uint32_t hits = ccOv.hitCount (idx);
        if (idx != e.lastIndex)
        {
            e.lastIndex = idx;   // another voice: its counter is not a new CC
            e.lastHits = hits;
        }
        else if (hits != e.lastHits)
        {
            e.lastHits = hits;
            e.flashUntilMs = now + 150u;
        }

        CcKnobState st;
        st.cc = map.ccForParam (e.kind, e.param);
        st.learning = learning && learnKind == e.kind && learnParam == e.param;
        st.flash = st.cc >= 0 && static_cast<std::int32_t> (e.flashUntilMs - now) > 0;
        st.live = st.cc >= 0 && ccOv.isActive (idx);
        if (st.live)
        {
            st.liveValue = ccOv.valueOf (idx);
            // The readout and the dim arc keep the host value; the bank holds the CC value meanwhile.
            if (idx != activeDragParamIndex)
                if (auto* hp = processorRef.getHostParam (idx))
                    e.knob->setValue (hp->convertFrom0to1 (hp->getValue()), false);
        }
        e.knob->setCcState (st);
    }

    if (settingsOverlay != nullptr && settingsOverlay->isVisible() && settingsOverlay->isCcPageShown())
        settingsOverlay->refreshCc(); // map table and the Last CC line
}

void RezaAudioProcessorEditor::mouseDown (const juce::MouseEvent&)
{
    reza::dsp::CcKind k = reza::dsp::CcKind::Voice;
    int p = 0;
    if (processorRef.getCcLearnTarget (k, p))
    {
        processorRef.cancelCcLearn();
        updateCcKnobs();
    }
}

void RezaAudioProcessorEditor::selectVoice (int voiceIndex)
{
    selectedVoice = std::clamp (voiceIndex, 0, kNumVoices - 1);
    processorRef.setCcVoice (selectedVoice); // CC entries follow the selected voice
    processorRef.getEngine().setScopeVoice (selectedVoice);
    const int neededBank = selectedVoice / kVoicesPerBank;
    if (neededBank != activeBank)
    {
        activeBank = neededBank;
        bankABtn.setToggleState (activeBank == 0, juce::dontSendNotification);
        bankBBtn.setToggleState (activeBank == 1, juce::dontSendNotification);
    }

    const auto col = voiceColour (selectedVoice);
    const int bankBase = activeBank * kVoicesPerBank;
    for (int slot = 0; slot < kVoicesPerBank; ++slot)
    {
        const int v = bankBase + slot;
        padCards[static_cast<std::size_t> (slot)]->setVoiceIndex (v);
        padCards[static_cast<std::size_t> (slot)]->setSelected (v == selectedVoice);
    }

    enginePanel->setAccent (col);
    samplePanel->setAccent (col);
    volKnob->setAccentColour (col);
    panKnob->setAccentColour (col);

    syncFromProcessor();
    repaint();
}

void RezaAudioProcessorEditor::setEditorLayerTab (EditorLayerTab tab)
{
    // Expanded: SCULPT is always on screen; the tabs only choose ENGINE or SAMPLE for the left column
    if (kitExpanded && tab == EditorLayerTab::Sculpt)
        tab = EditorLayerTab::Engine;

    activeLayerTab = tab;
    engineTabBtn.setToggleState (tab == EditorLayerTab::Engine, juce::dontSendNotification);
    sculptTabBtn.setToggleState (tab == EditorLayerTab::Sculpt, juce::dontSendNotification);
    sampleTabBtn.setToggleState (tab == EditorLayerTab::Sample, juce::dontSendNotification);

    const bool isKit = (activeViewMode == ViewMode::Kit);
    enginePanel->setVisible (isKit && tab == EditorLayerTab::Engine);
    sculptPanel->setVisible (isKit && (kitExpanded || tab == EditorLayerTab::Sculpt));
    samplePanel->setVisible (isKit && tab == EditorLayerTab::Sample);

    syncFromProcessor();
    repaint();
}

void RezaAudioProcessorEditor::toggleSelectedVoiceSampleFlag (VoiceParam flag)
{
    const int idx = voiceParamIndex (selectedVoice, flag);
    const bool next = processorRef.getParamBank().get (idx) < 0.5f;
    processorRef.setParamFromUi (idx, next ? 1.0f : 0.0f);
    refreshUndoRedoAndAbUi();
    syncFromProcessor();
}

void RezaAudioProcessorEditor::openSculptForVoice (int voiceIndex)
{
    selectVoice (voiceIndex);
    setEditorLayerTab (EditorLayerTab::Sculpt);
}

void RezaAudioProcessorEditor::openSampleForVoice (int voiceIndex)
{
    selectVoice (voiceIndex);
    setEditorLayerTab (EditorLayerTab::Sample);
}

void RezaAudioProcessorEditor::openChannelStripForVoice (int voiceIndex)
{
    selectVoice (voiceIndex);
    setViewMode (ViewMode::Mixer);
    setMixerSubView (MixerConsoleView::SubView::ChannelStrip);
}

void RezaAudioProcessorEditor::browseSampleForSelectedVoice()
{
    fileChooser = std::make_unique<juce::FileChooser> (
        "Load Drum Sample (WAV / AIFF)",
        juce::File::getSpecialLocation (juce::File::userHomeDirectory),
        "*.wav;*.aif;*.aiff");
    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc)
    {
        const auto f = fc.getResult();
        if (f.existsAsFile())
            loadSampleFileForSelectedVoice (f);
    });
}

void RezaAudioProcessorEditor::clearSampleForSelectedVoice()
{
    processorRef.beginUndoTransaction ("Clear Sample");
    processorRef.loadVoiceSample (selectedVoice, {});
    processorRef.setParamFromUi (voiceParamIndex (selectedVoice, VoiceParam::SampleMix), 0.0f);
    processorRef.commitUndoTransaction();
    syncFromProcessor();
}

void RezaAudioProcessorEditor::loadSampleFileForSelectedVoice (const juce::File& file)
{
    loadSampleFileForVoice (file, selectedVoice);
}

void RezaAudioProcessorEditor::loadSampleFileForVoice (const juce::File& file, int voice)
{
    if (! file.existsAsFile() || ! isSupportedSampleFile (file) || voice < 0 || voice >= kNumVoices)
        return;

    processorRef.beginUndoTransaction ("Load Sample");
    if (processorRef.replaceVoiceSample (voice, file.getFullPathName().toStdString()))
    {
        if (processorRef.getParamBank().getVoice (voice, VoiceParam::SampleMix) < 1.0f)
            processorRef.setParamFromUi (voiceParamIndex (voice, VoiceParam::SampleMix), 50.0f);
        processorRef.commitUndoTransaction();
        setEditorLayerTab (EditorLayerTab::Sample);
    }
    else
    {
        processorRef.cancelUndoTransaction();
    }
}

bool RezaAudioProcessorEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& path : files)
    {
        if (isSupportedSampleFile (juce::File (path)))
            return true;
    }
    return false;
}

int RezaAudioProcessorEditor::padVoiceAtEditorPoint (int x, int y) const
{
    const auto p = contentView.getLocalPoint (this, juce::Point<int> (x, y));
    std::array<sample_drop::PadRect, kVoicesPerBank> rects {};
    std::array<bool, kVoicesPerBank> visible {};
    for (std::size_t i = 0; i < padCards.size(); ++i)
    {
        if (padCards[i] == nullptr)
            continue;
        const auto b = padCards[i]->getBounds();
        rects[i] = { b.getX(), b.getY(), b.getWidth(), b.getHeight() };
        visible[i] = padCards[i]->isVisible();
    }
    const int slot = sample_drop::padSlotAt (rects.data(), visible.data(), kVoicesPerBank, p.x, p.y);
    return slot < 0 ? -1 : padCards[static_cast<std::size_t> (slot)]->getVoiceIndex();
}

void RezaAudioProcessorEditor::setDropTargetPad (int voice)
{
    dropTargetVoice = voice;
    for (auto& card : padCards)
        if (card != nullptr)
            card->setDropTarget (voice >= 0 && card->getVoiceIndex() == voice);
}

void RezaAudioProcessorEditor::fileDragEnter (const juce::StringArray&, int x, int y)
{
    dragHoveringSample = true;
    setDropTargetPad (padVoiceAtEditorPoint (x, y));
    syncFromProcessor();
}

void RezaAudioProcessorEditor::fileDragMove (const juce::StringArray&, int x, int y)
{
    const int v = padVoiceAtEditorPoint (x, y);
    if (v != dropTargetVoice)
        setDropTargetPad (v);
}

void RezaAudioProcessorEditor::fileDragExit (const juce::StringArray&)
{
    dragHoveringSample = false;
    setDropTargetPad (-1);
    syncFromProcessor();
}

void RezaAudioProcessorEditor::filesDropped (const juce::StringArray& files, int x, int y)
{
    dragHoveringSample = false;
    const int padVoice = padVoiceAtEditorPoint (x, y);
    setDropTargetPad (-1);
    for (const auto& path : files)
    {
        const juce::File f (path);
        if (isSupportedSampleFile (f))
        {
            if (padVoice >= 0)
            {
                selectVoice (padVoice);
                loadSampleFileForVoice (f, padVoice);
            }
            else
                loadSampleFileForSelectedVoice (f);
            break;
        }
    }
    syncFromProcessor();
}

void RezaAudioProcessorEditor::selectBank (int bankIndex)
{
    const int clamped = std::clamp (bankIndex, 0, kNumBanks - 1);
    if (activeBank == clamped)
        return;

    activeBank = clamped;
    bankABtn.setToggleState (activeBank == 0, juce::dontSendNotification);
    bankBBtn.setToggleState (activeBank == 1, juce::dontSendNotification);

    const int bankBase = activeBank * kVoicesPerBank;
    for (int slot = 0; slot < kVoicesPerBank; ++slot)
        padCards[static_cast<std::size_t> (slot)]->setVoiceIndex (bankBase + slot);

    if ((selectedVoice / kVoicesPerBank) != activeBank)
        selectVoice (bankBase + (selectedVoice % kVoicesPerBank));
    else
        syncFromProcessor();
}

void RezaAudioProcessorEditor::stepFactoryKit (int delta)
{
    const int count = processorRef.getNumPrograms();
    if (count <= 0)
        return;
    const int next = (processorRef.getCurrentProgram() + delta + count) % count;
    requestKitChange (processorRef.getProgramName (next), [this, next]
    {
        processorRef.beginUndoTransaction ("Switch Kit");
        processorRef.setCurrentProgram (next);
        processorRef.commitUndoTransaction();
        syncFromProcessor();
    });
}

void RezaAudioProcessorEditor::cancelPresetBrowser()
{
    if (browserBackup.active && browserBackup.previewed)
        processorRef.applyKitSnapshot (browserBackup.snapshot, browserBackup.kitName);
    browserBackup.active = false;
    browserBackup.previewed = false;
    if (presetBrowserOverlay != nullptr)
        presetBrowserOverlay->setVisible (false);
    syncFromProcessor();
    repaint();
}

void RezaAudioProcessorEditor::setPresetBrowserVisible (bool shouldBeVisible)
{
    if (presetBrowserOverlay == nullptr)
        return;

    if (shouldBeVisible)
    {
        if (settingsOverlay != nullptr)
            settingsOverlay->setVisible (false);
        browserBackup.active = true;
        browserBackup.previewed = false;
        browserBackup.snapshot = processorRef.captureKit();
        browserBackup.kitName = processorRef.getCurrentKitName();
        presetBrowserOverlay->openOverlay();
    }
    else
    {
        cancelPresetBrowser();
        return;
    }
    repaint();
}

#ifdef REZA_UI_SNAPSHOT
void RezaAudioProcessorEditor::setPresetBrowserEngineFilter (int chip)
{
    if (presetBrowserOverlay != nullptr)
        presetBrowserOverlay->setEngineFilter (chip);
}

void RezaAudioProcessorEditor::setSettingsCcPage (bool showCc)
{
    if (settingsOverlay != nullptr)
        settingsOverlay->showCcPage (showCc);
}

void RezaAudioProcessorEditor::pressSettingsTradoLink()
{
    if (settingsOverlay != nullptr)
        settingsOverlay->pressTradoLink();
}

void RezaAudioProcessorEditor::pressSettingsClearAll()
{
    if (settingsOverlay != nullptr)
        settingsOverlay->pressClearAll();
}

juce::String RezaAudioProcessorEditor::getSettingsLastCcText() const
{
    return settingsOverlay != nullptr ? settingsOverlay->getLastCcText() : juce::String();
}

void RezaAudioProcessorEditor::setSettingsVisible (bool shouldBeVisible)
{
    if (settingsOverlay == nullptr)
        return;

    if (shouldBeVisible)
    {
        if (presetBrowserOverlay != nullptr)
            presetBrowserOverlay->setVisible (false);
        settingsOverlay->refreshFromBank();
        settingsOverlay->setCurrentUiScale (uiScale);
        settingsOverlay->setVisible (true);
        settingsOverlay->toFront (true);
    }
    else
    {
        settingsOverlay->setVisible (false);
    }
    repaint();
}
#endif

void RezaAudioProcessorEditor::showKitMenu()
{
    const bool currentlyOpen = (presetBrowserOverlay != nullptr && presetBrowserOverlay->isVisible());
    setPresetBrowserVisible (! currentlyOpen);
}

void RezaAudioProcessorEditor::openKitsFolderInFinder()
{
    auto dir = getUserKitsDirectory();
    if (! dir.exists())
        dir.createDirectory();
    dir.revealToUser();
}

void RezaAudioProcessorEditor::openVoicesFolderInFinder()
{
    auto dir = getUserVoicesDirectory();
    if (! dir.exists())
        dir.createDirectory();
    (void) installFactoryVoices(); // Voices/Factory/<type>/*.rezavoice, refreshed only inside Factory/
    dir.revealToUser();
}

void RezaAudioProcessorEditor::randomizeWholeKit()
{
    auto snap = processorRef.captureKit();
    const std::string curName = processorRef.getCurrentKitName();
    if (randomizer.randomizeKit (snap, curName, randomizer.nextAutoSeed(), true))
    {
        std::string nextName = curName;
        if (nextName.find (" (Rnd)") == std::string::npos)
            nextName += " (Rnd)";
        processorRef.beginUndoTransaction ("Kit Dice");
        processorRef.applyKitSnapshot (snap, nextName);
        processorRef.commitUndoTransaction();
        syncFromProcessor();
    }
}

void RezaAudioProcessorEditor::randomizeSelectedVoice()
{
    auto snap = processorRef.captureKit();
    const std::string curName = processorRef.getCurrentKitName();
    if (randomizer.randomizeVoice (snap, curName, selectedVoice, randomizer.nextAutoSeed(), true))
    {
        processorRef.beginUndoTransaction ("Voice Dice");
        processorRef.applyKitSnapshot (snap, curName);
        processorRef.commitUndoTransaction();
        processorRef.triggerAudition (selectedVoice, 0.85f);
        syncFromProcessor();
    }
}

void RezaAudioProcessorEditor::performUndo()
{
    if (processorRef.performUndo())
        syncFromProcessor();
}

void RezaAudioProcessorEditor::performRedo()
{
    if (processorRef.performRedo())
        syncFromProcessor();
}

void RezaAudioProcessorEditor::switchAbSlot (AbSlot targetSlot)
{
    if (processorRef.switchAbSlot (targetSlot))
        syncFromProcessor();
}

void RezaAudioProcessorEditor::copyActiveAbToOther()
{
    processorRef.copyActiveAbToOther();
    refreshUndoRedoAndAbUi();
    contentView.repaint (abPillBounds);
}

void RezaAudioProcessorEditor::showUiScaleMenu()
{
    juce::PopupMenu menu;
    menu.addSectionHeader ("UI SCALE (HiDPI)");
    for (std::size_t i = 0; i < kAllowedUiScales.size(); ++i)
    {
        const float s = kAllowedUiScales[i];
        const bool isCurrent = (std::fabs (s - uiScale) < 0.01f);
        const int pct = uiScalePercent (s);
        juce::String label = juce::String (pct) + "%";
        if (pct == 100)
            label += " (Default)";
        menu.addItem (static_cast<int> (i) + 1, label, true, isCurrent);
    }

    reza::ui::menus::show (menu, *this, juce::PopupMenu::Options().withTargetComponent (&scaleBtn).withDeletionCheck (*this),
                                        [this] (int chosen)
    {
        if (chosen >= 1 && chosen <= static_cast<int> (kAllowedUiScales.size()))
            setUiScale (kAllowedUiScales[static_cast<std::size_t> (chosen - 1)], true);
    });
}

void RezaAudioProcessorEditor::setUiScale (float rawScale, bool persist)
{
    const float nextScale = normalizeUiScale (rawScale);
    const int curLogicalW = std::clamp (contentView.getWidth() > 0 ? contentView.getWidth() : 980, 980, 1800);
    const int curLogicalH = std::clamp (contentView.getHeight() > 0 ? contentView.getHeight() : 640, 640, 1100);

    uiScale = nextScale;
    const float visualScale = uiVisualScale (uiScale);

    if (persist)
    {
        UserPreferences prefs;
        prefs.uiScale = uiScale;
        saveRezaUserPreferences (prefs);
    }

    if (settingsOverlay != nullptr)
        settingsOverlay->setCurrentUiScale (uiScale);

    scaleBtn.setTooltip ("UI Scale: " + juce::String (uiScalePercent (uiScale))
                         + "% (click to select 85%, 100%, 125%, or 150%)");

    const int minPhysW = static_cast<int> (std::lround (980.0 * visualScale));
    const int minPhysH = static_cast<int> (std::lround (640.0 * visualScale));
    const int maxPhysW = static_cast<int> (std::lround (1800.0 * visualScale));
    const int maxPhysH = static_cast<int> (std::lround (1100.0 * visualScale));

    setResizeLimits (minPhysW, minPhysH, maxPhysW, maxPhysH);

    const int targetPhysW = std::clamp (static_cast<int> (std::lround (static_cast<double> (curLogicalW) * visualScale)), minPhysW, maxPhysW);
    const int targetPhysH = std::clamp (static_cast<int> (std::lround (static_cast<double> (curLogicalH) * visualScale)), minPhysH, maxPhysH);

    applyingScaleResize = true;
    contentView.setTransform (juce::AffineTransform::scale (visualScale));
    contentView.setBounds (0, 0, curLogicalW, curLogicalH);
    setSize (targetPhysW, targetPhysH);
    applyingScaleResize = false;

    contentView.repaint();
}

void RezaAudioProcessorEditor::toggleSelectedVoiceLock()
{
    randomizer.toggleVoiceLock (selectedVoice);
    syncFromProcessor();
}

namespace
{
bool isFactoryKitName (const std::string& name)
{
    for (const auto& kit : reza::factory_kits::all())
        if (name == kit.name)
            return true;
    return false;
}
} // namespace

void RezaAudioProcessorEditor::saveCurrentKitAsUserPreset (std::function<void()> onSaved)
{
    auto start = processorRef.getCurrentKitFile();
    if (! start.existsAsFile())
    {
        const auto dir = getUserKitsDirectory();
        if (! dir.exists())
            dir.createDirectory();
        const auto name = processorRef.getCurrentKitName();
        start = getUserKitFile (juce::String (name) + (isFactoryKitName (name) ? " copy" : ""));
    }

    fileChooser = std::make_unique<juce::FileChooser> ("Save kit as", start, "*.rezakit");
    fileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this, onSaved = std::move (onSaved)] (const juce::FileChooser& fc)
    {
        auto target = fc.getResult();
        if (target == juce::File())
            return;
        if (! target.hasFileExtension (".rezakit"))
            target = target.withFileExtension (".rezakit");

        const auto snap = processorRef.captureKit();
        const std::string kitName = target.getFileNameWithoutExtension().toStdString();
        if (saveUserKitFile (target, snap, kitName))
        {
            processorRef.loadKit (snap, kitName, target);
            refreshKitDisplay();
            if (presetBrowserOverlay != nullptr && presetBrowserOverlay->isVisible())
                presetBrowserOverlay->refreshCatalogue();
            if (onSaved)
                onSaved();
        }
        else
        {
            showKitSaveError (target);
        }
    });
}

void RezaAudioProcessorEditor::saveCurrentKit (std::function<void()> onSaved)
{
    // Save writes the kit's own file. A new, diced or factory kit, one from Pazo, or one whose file is gone asks where.
    const auto file = processorRef.getCurrentKitFile();
    if (! file.existsAsFile() || processorRef.isKitUnfiled())
    {
        saveCurrentKitAsUserPreset (std::move (onSaved));
        return;
    }

    const std::string name = processorRef.getCurrentKitName();
    const auto snap = processorRef.captureKit();
    if (! saveUserKitFile (file, snap, name))
    {
        showKitSaveError (file);
        return;
    }

    processorRef.loadKit (snap, name, file);
    refreshKitDisplay();
    if (onSaved)
        onSaved();
}

void RezaAudioProcessorEditor::newKit()
{
    for (int i = 0; i < processorRef.getNumPrograms(); ++i)
    {
        if (processorRef.getProgramName (i) != "Init Club")
            continue;

        requestKitChange ("Init Club", [this, i]
        {
            processorRef.beginUndoTransaction ("New Kit");
            processorRef.setCurrentProgram (i);
            processorRef.commitUndoTransaction();
            syncFromProcessor();
        });
        return;
    }
}

void RezaAudioProcessorEditor::openKitDialog()
{
    const auto current = processorRef.getCurrentKitFile();
    fileChooser = std::make_unique<juce::FileChooser> ("Open kit", current.existsAsFile() ? current : getUserKitsDirectory(), "*.rezakit");
    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (file == juce::File())
            return;

        const auto fail = [this, file]
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Open kit",
                                                    "This is not a Reza kit that can be read:\n" + file.getFullPathName(), {}, this);
        };
        KitSnapshot probe;
        std::string probeName;
        if (! loadUserKitFile (file, probe, probeName))
            return fail();

        requestKitChange (file.getFileNameWithoutExtension(), [this, file, fail]
        {
            KitSnapshot snap;
            std::string loadedName;
            if (! loadUserKitFile (file, snap, loadedName))
                return fail();
            processorRef.beginUndoTransaction ("Open Kit");
            processorRef.loadKit (snap, file.getFileNameWithoutExtension().toStdString(), file);
            processorRef.commitUndoTransaction();
            syncFromProcessor();
        });
    });
}

void RezaAudioProcessorEditor::showFileMenu()
{
    const auto name = processorRef.getCurrentKitName();
    juce::PopupMenu menu;
    menu.addItem (100, "Kit: " + juce::String (name)
                           + (processorRef.getCurrentKitFile() == juce::File() && isFactoryKitName (name) ? " (factory)" : ""), false);
    menu.addSeparator();
    menu.addItem (1, "New kit");
    menu.addItem (2, "Open...");
    menu.addSeparator();
    menu.addItem (3, "Save");
    menu.addItem (4, "Save as...");
    menu.addSeparator();
    menu.addItem (5, "Open folder");

    reza::ui::menus::show (menu, *this, juce::PopupMenu::Options().withTargetComponent (&fileMenuBtn).withDeletionCheck (*this),
                                        [this] (int chosen)
    {
        if (chosen == 1)
            newKit();
        else if (chosen == 2)
            openKitDialog();
        else if (chosen == 3)
            saveCurrentKit ({});
        else if (chosen == 4)
            saveCurrentKitAsUserPreset();
        else if (chosen == 5)
            openKitsFolderInFinder();
    });
}

void RezaAudioProcessorEditor::showKitSaveError (const juce::File& file)
{
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Save kit",
                                            "The kit could not be written:\n" + file.getFullPathName(), {}, this);
}

std::unique_ptr<juce::AlertWindow> RezaAudioProcessorEditor::createUnsavedKitWindow (const juce::String& targetName)
{
    auto alert = std::make_unique<juce::AlertWindow> ("Load kit \"" + targetName + "\"",
                                                      "The kit \"" + juce::String (processorRef.getCurrentKitName())
                                                          + "\" has changes that are not saved.",
                                                      juce::MessageBoxIconType::QuestionIcon, this);
    alert->addButton ("Save, then load", 1, juce::KeyPress (juce::KeyPress::returnKey));
    alert->addButton ("Discard changes", 2);
    alert->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    return alert;
}

void RezaAudioProcessorEditor::requestKitChange (const juce::String& targetName, std::function<void()> load)
{
    if (unsavedKitWindow != nullptr) // already asking (a double click sends two requests)
        return;

    if (! processorRef.isKitModified())
    {
        load();
        return;
    }

    auto* alert = createUnsavedKitWindow (targetName).release();
    unsavedKitWindow = alert;
    const juce::Component::SafePointer<RezaAudioProcessorEditor> self (this);
    alert->enterModalState (true, juce::ModalCallbackFunction::create ([self, load = std::move (load)] (int result)
    {
        if (self == nullptr)
            return;

        self->unsavedKitWindow = nullptr; // the window is deleted after this callback
        const auto loadAndRepaint = [self, load]
        {
            if (self == nullptr)
                return;
            load();
            self->repaint();
        };

        if (result == 1)
            self->saveCurrentKit (loadAndRepaint);
        else if (result == 2)
            loadAndRepaint();
    }), true);
}

void RezaAudioProcessorEditor::saveVoiceAsUserPreset (int voiceIndex)
{
    if (voiceIndex < 0 || voiceIndex >= kNumVoices)
        return;

    auto dir = getUserVoicesDirectory();
    if (! dir.exists())
        dir.createDirectory();

    const auto& info = kVoiceInfo[static_cast<std::size_t> (voiceIndex)];
    const Model m = processorRef.getParamBank().getVoiceModel (voiceIndex);
    const juce::String defaultBase = juce::String (info.name) + " " + juce::String (modelName (m));
    const juce::String defaultFile = juce::File::createLegalFileName (defaultBase) + ".rezavoice";

    fileChooser = std::make_unique<juce::FileChooser> ("Save Reza Voice Preset", dir.getChildFile (defaultFile), "*.rezavoice");
    fileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                              [this, voiceIndex] (const juce::FileChooser& fc)
    {
        auto target = fc.getResult();
        if (target == juce::File())
            return;
        if (! target.hasFileExtension (".rezavoice"))
            target = target.withFileExtension (".rezavoice");

        const auto vs = VoiceSnapshot::fromParamBank (processorRef.getParamBank(), voiceIndex);
        const std::string presetName = target.getFileNameWithoutExtension().toStdString();
        saveUserVoiceFile (target, vs, presetName, voiceIndex);
    });
}

namespace
{
constexpr int kFactoryVoiceBaseId = 3000; // menu ids kFactoryVoiceBaseId + index into factory_voices::all()

juce::String factoryVoiceTypeLabel (const juce::String& type)
{
    if (type == "closed-hat") return "Closed Hat";
    if (type == "open-hat")   return "Open Hat";
    return type.substring (0, 1).toUpperCase() + type.substring (1);
}

/** "Factory" submenu (mock-up B): one submenu per type, the type of the current voice first, engine on the right. */
void addFactoryVoiceMenu (juce::PopupMenu& menu, int voiceIndex)
{
    const auto& all = reza::factory_voices::all();
    std::vector<juce::String> types;
    const juce::String own (reza::factory_voices::typeForSlot (voiceIndex));
    for (const auto& v : all)
    {
        const juce::String ty (v.type);
        if (std::find (types.begin(), types.end(), ty) == types.end())
            types.push_back (ty);
    }
    std::stable_partition (types.begin(), types.end(), [&] (const juce::String& ty) { return ty == own; });

    juce::PopupMenu factory;
    for (const auto& ty : types)
    {
        juce::PopupMenu sub;
        int count = 0;
        for (std::size_t i = 0; i < all.size(); ++i)
        {
            if (juce::String (all[i].type) != ty)
                continue;
            juce::PopupMenu::Item item (juce::String::fromUTF8 (all[i].name));
            item.itemID = kFactoryVoiceBaseId + static_cast<int> (i);
            item.shortcutKeyDescription = juce::String (all[i].engine).toUpperCase();
            sub.addItem (item);
            ++count;
        }
        factory.addSubMenu (factoryVoiceTypeLabel (ty) + juce::String::fromUTF8 (" \xc2\xb7 ") + juce::String (count), sub);
    }
    menu.addSubMenu ("Factory (" + juce::String (static_cast<int> (all.size())) + ")", factory);
}

/** Resolves a menu id to its factory voice; returns false if the id is not a factory voice. */
bool factoryVoiceFromMenuId (int result, reza::VoiceSnapshot& out)
{
    const auto& all = reza::factory_voices::all();
    if (result < kFactoryVoiceBaseId || result >= kFactoryVoiceBaseId + static_cast<int> (all.size()))
        return false;
    out = all[static_cast<std::size_t> (result - kFactoryVoiceBaseId)].build();
    return true;
}
} // namespace

void RezaAudioProcessorEditor::showVoicePresetMenu (int voiceIndex, juce::Component* anchor)
{
    if (voiceIndex < 0 || voiceIndex >= kNumVoices)
        return;

    const auto& info = kVoiceInfo[static_cast<std::size_t> (voiceIndex)];
    const auto userVoices = listUserVoices();

    juce::PopupMenu menu;
    menu.addSectionHeader (juce::String::fromUTF8 ("VOICE PRESET \xc2\xb7 ") + juce::String (info.name).toUpperCase());
    menu.addItem (-2, "Keeps mix, EQ/Comp & MIDI/Out routing", false, false);
    menu.addSeparator();
    addFactoryVoiceMenu (menu, voiceIndex);

    constexpr int kLoadBaseId   = 1000;
    constexpr int kDeleteBaseId = 2000;

    menu.addSectionHeader ("YOURS");
    if (userVoices.empty())
    {
        menu.addItem (-1, "No saved voices yet", false, false);
    }
    else
    {
        for (int i = 0; i < static_cast<int> (userVoices.size()); ++i)
            menu.addItem (kLoadBaseId + i, userVoices[static_cast<std::size_t> (i)].name);

        juce::PopupMenu deleteMenu;
        for (int i = 0; i < static_cast<int> (userVoices.size()); ++i)
            deleteMenu.addItem (kDeleteBaseId + i, userVoices[static_cast<std::size_t> (i)].name);
        menu.addSubMenu ("Delete Voice Preset", deleteMenu);
    }

    menu.addSeparator();
    menu.addItem (1, juce::String::fromUTF8 ("Save Voice Preset\xe2\x80\xa6"));
    menu.addItem (2, juce::String::fromUTF8 ("Open Voices Folder\xe2\x80\xa6"));
    menu.addSeparator();
    menu.addItem (3, "Copy Voice");
    menu.addItem (4, "Paste Voice", processorRef.canPasteVoiceFromClipboard());
    menu.addItem (5, "Init Voice");

    auto opts = juce::PopupMenu::Options().withDeletionCheck (*this);
    if (anchor != nullptr)
        opts = opts.withTargetComponent (anchor);

    reza::ui::menus::show (menu, *this, opts, [this, voiceIndex, userVoices] (int result)
    {
        if (result == 1)
        {
            saveVoiceAsUserPreset (voiceIndex);
        }
        else if (result == 2)
        {
            openVoicesFolderInFinder();
        }
        else if (result == 3)
        {
            processorRef.copyVoiceToClipboard (voiceIndex);
        }
        else if (result == 4)
        {
            if (processorRef.pasteVoiceFromClipboard (voiceIndex))
            {
                processorRef.triggerAudition (voiceIndex, 0.85f);
                syncFromProcessor();
            }
        }
        else if (result == 5)
        {
            processorRef.initVoice (voiceIndex);
            processorRef.triggerAudition (voiceIndex, 0.85f);
            syncFromProcessor();
        }
        else if (VoiceSnapshot factoryVoice; factoryVoiceFromMenuId (result, factoryVoice))
        {
            processorRef.applyVoiceSnapshot (voiceIndex, factoryVoice);
            processorRef.triggerAudition (voiceIndex, 0.85f);
            syncFromProcessor();
        }
        else if (result >= kLoadBaseId && result < kLoadBaseId + static_cast<int> (userVoices.size()))
        {
            const auto& entry = userVoices[static_cast<std::size_t> (result - kLoadBaseId)];
            VoiceSnapshot vs;
            std::string loadedName;
            if (loadUserVoiceFile (entry.file, vs, loadedName))
            {
                processorRef.applyVoiceSnapshot (voiceIndex, vs);
                processorRef.triggerAudition (voiceIndex, 0.85f);
                syncFromProcessor();
            }
        }
        else if (result >= kDeleteBaseId && result < kDeleteBaseId + static_cast<int> (userVoices.size()))
        {
            const auto& entry = userVoices[static_cast<std::size_t> (result - kDeleteBaseId)];
            deleteUserVoiceFile (entry.file);
        }
    });
}

void RezaAudioProcessorEditor::showPadContextMenu (int voiceIndex)
{
    if (voiceIndex < 0 || voiceIndex >= kNumVoices)
        return;

    const auto& info = kVoiceInfo[static_cast<std::size_t> (voiceIndex)];
    const int midiNote = processorRef.getParamBank().getMidiNote (voiceIndex);
    const bool isLocked = randomizer.isVoiceLocked (voiceIndex);
    const bool isLearningThis = (processorRef.getMidiLearnVoice() == voiceIndex);
    const auto userVoices = listUserVoices();

    juce::PopupMenu menu;
    menu.addSectionHeader (juce::String (info.name).toUpperCase() + "  (" + midiNoteToName (midiNote) + ")");
    menu.addItem (1, "Copy Voice");
    menu.addItem (2, "Paste Voice", processorRef.canPasteVoiceFromClipboard());

    juce::PopupMenu swapMenu;
    swapMenu.addSectionHeader ("BANK A");
    for (int v = 0; v < kVoicesPerBank; ++v)
    {
        if (v != voiceIndex)
            swapMenu.addItem (100 + v, juce::String (v + 1) + " · " + juce::String (kVoiceInfo[static_cast<std::size_t> (v)].name));
    }
    swapMenu.addSeparator();
    swapMenu.addSectionHeader ("BANK B");
    for (int v = kVoicesPerBank; v < kNumVoices; ++v)
    {
        if (v != voiceIndex)
            swapMenu.addItem (100 + v, juce::String (v + 1) + " · " + juce::String (kVoiceInfo[static_cast<std::size_t> (v)].name));
    }
    menu.addSubMenu ("Swap with...", swapMenu);

    menu.addItem (3, "Init Voice");
    menu.addSeparator();
    menu.addItem (4, "Lock (Randomize)", true, isLocked);
    menu.addItem (5, isLearningThis ? "Cancel MIDI Learn (Listening...)" : "MIDI Learn (Next NoteOn)", true, isLearningThis);
    menu.addSeparator();

    constexpr int kLoadPresetBase = 1000;
    juce::PopupMenu loadVoiceMenu;
    addFactoryVoiceMenu (loadVoiceMenu, voiceIndex);
    loadVoiceMenu.addSectionHeader ("YOURS");
    if (userVoices.empty())
    {
        loadVoiceMenu.addItem (-1, "No saved voices yet", false, false);
    }
    else
    {
        for (int i = 0; i < static_cast<int> (userVoices.size()); ++i)
            loadVoiceMenu.addItem (kLoadPresetBase + i, userVoices[static_cast<std::size_t> (i)].name);
    }
    menu.addSubMenu ("Load Voice Preset", loadVoiceMenu);
    menu.addItem (6, "Save Voice Preset...");
    menu.addSeparator();
    menu.addItem (7, "Export WAV (24-bit)...");
    menu.addItem (8, "Include Master Drum Buss in WAV Export", true, exportIncludeMasterBus);

    reza::ui::menus::show (menu, *this, juce::PopupMenu::Options().withDeletionCheck (*this),
                                        [this, voiceIndex, isLearningThis, userVoices] (int result)
    {
        if (result == 1)
        {
            processorRef.copyVoiceToClipboard (voiceIndex);
        }
        else if (result == 2)
        {
            if (processorRef.pasteVoiceFromClipboard (voiceIndex))
            {
                processorRef.triggerAudition (voiceIndex, 0.85f);
                syncFromProcessor();
            }
        }
        else if (result >= 100 && result < 100 + kNumVoices)
        {
            const int targetIdx = result - 100;
            if (processorRef.swapVoices (voiceIndex, targetIdx))
            {
                processorRef.triggerAudition (voiceIndex, 0.85f);
                syncFromProcessor();
            }
        }
        else if (result == 3)
        {
            processorRef.initVoice (voiceIndex);
            processorRef.triggerAudition (voiceIndex, 0.85f);
            syncFromProcessor();
        }
        else if (result == 4)
        {
            randomizer.toggleVoiceLock (voiceIndex);
            syncFromProcessor();
        }
        else if (result == 5)
        {
            if (isLearningThis)
                processorRef.cancelMidiLearn();
            else
                processorRef.startMidiLearn (voiceIndex);
            syncFromProcessor();
        }
        else if (result == 6)
        {
            saveVoiceAsUserPreset (voiceIndex);
        }
        else if (result == 7)
        {
            exportVoiceWavWithDialog (voiceIndex);
        }
        else if (result == 8)
        {
            exportIncludeMasterBus = ! exportIncludeMasterBus;
            voiceDragExportBtn.setIncludeMasterBus (exportIncludeMasterBus);
        }
        else if (VoiceSnapshot factoryVoice; factoryVoiceFromMenuId (result, factoryVoice))
        {
            processorRef.applyVoiceSnapshot (voiceIndex, factoryVoice);
            processorRef.triggerAudition (voiceIndex, 0.85f);
            syncFromProcessor();
        }
        else if (result >= kLoadPresetBase && result < kLoadPresetBase + static_cast<int> (userVoices.size()))
        {
            const auto& entry = userVoices[static_cast<std::size_t> (result - kLoadPresetBase)];
            VoiceSnapshot vs;
            std::string loadedName;
            if (loadUserVoiceFile (entry.file, vs, loadedName))
            {
                processorRef.applyVoiceSnapshot (voiceIndex, vs);
                processorRef.triggerAudition (voiceIndex, 0.85f);
                syncFromProcessor();
            }
        }
    });
}

juce::File RezaAudioProcessorEditor::renderVoiceHitToTempWav24 (int voiceIndex)
{
    if (voiceIndex < 0 || voiceIndex >= kNumVoices)
        return {};

    auto baseDir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Reza_AudioDrag");
    if (! baseDir.exists() && ! baseDir.createDirectory())
        return {};

    // Clean up stale drag temp folders/WAVs older than 1 hour so temp directory stays tidy
    // while never deleting a just-dropped WAV before the host finishes reading it.
    const auto cutoff = juce::Time::getCurrentTime() - juce::RelativeTime::hours (1.0);
    for (const auto& oldEntry : juce::RangedDirectoryIterator (baseDir, false, "*", juce::File::findFilesAndDirectories))
    {
        if (oldEntry.getFile().getLastModificationTime() < cutoff)
            oldEntry.getFile().deleteRecursively();
    }

    const auto tempDir = baseDir.getChildFile (juce::Uuid().toString());
    if (! tempDir.createDirectory())
        return {};

    const auto snap = processorRef.captureKit();
    const double sr = processorRef.getSampleRate() > 1000.0 ? processorRef.getSampleRate() : 48000.0;
    const auto sampleBuf = processorRef.getEngine().getVoiceSampleNonRealtime (voiceIndex);
    const auto hit = reza::dsp::renderVoiceHitOffline (
        snap, voiceIndex, sr, 0.95f, exportIncludeMasterBus, sampleBuf, 3.5);
    if (! hit.isValid())
        return {};

    const auto& info = kVoiceInfo[static_cast<std::size_t> (voiceIndex)];
    const Model m = processorRef.getParamBank().getVoiceModel (voiceIndex);
    const juce::String rawBase = "Reza_" + juce::String (info.name) + "_" + juce::String (modelName (m))
        + "_" + juce::String (++exportDragCounter);
    const juce::String fileName = juce::File::createLegalFileName (rawBase).replaceCharacter (' ', '_') + ".wav";
    const juce::File outFile = tempDir.getChildFile (fileName);

    if (! reza::dsp::writeWavStereo24 (valongo::toStdPath (outFile), hit))
        return {};

    return outFile;
}

void RezaAudioProcessorEditor::startVoiceWavDragExport (int voiceIndex, juce::Component* sourceComp)
{
    const juce::File wavFile = renderVoiceHitToTempWav24 (voiceIndex);
    if (! wavFile.existsAsFile())
        return;

    juce::StringArray files;
    files.add (valongo::externalDragFileEntry (wavFile));
    juce::DragAndDropContainer::performExternalDragDropOfFiles (files, false, sourceComp != nullptr ? sourceComp : this);
}

void RezaAudioProcessorEditor::exportVoiceWavWithDialog (int voiceIndex)
{
    if (voiceIndex < 0 || voiceIndex >= kNumVoices)
        return;

    const auto& info = kVoiceInfo[static_cast<std::size_t> (voiceIndex)];
    const Model m = processorRef.getParamBank().getVoiceModel (voiceIndex);
    const juce::String defaultName = juce::File::createLegalFileName (
        "Reza_" + juce::String (info.name) + "_" + juce::String (modelName (m))) + ".wav";

    fileChooser = std::make_unique<juce::FileChooser> (
        "Export Voice Hit as 24-bit WAV",
        juce::File::getSpecialLocation (juce::File::userDesktopDirectory).getChildFile (defaultName),
        "*.wav");
    fileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                              [this, voiceIndex] (const juce::FileChooser& fc)
    {
        auto target = fc.getResult();
        if (target == juce::File())
            return;
        if (! target.hasFileExtension (".wav"))
            target = target.withFileExtension (".wav");

        const auto snap = processorRef.captureKit();
        const double sr = processorRef.getSampleRate() > 1000.0 ? processorRef.getSampleRate() : 48000.0;
        const auto sampleBuf = processorRef.getEngine().getVoiceSampleNonRealtime (voiceIndex);
        const auto hit = reza::dsp::renderVoiceHitOffline (
            snap, voiceIndex, sr, 0.95f, exportIncludeMasterBus, sampleBuf, 3.5);
        if (hit.isValid())
            (void) reza::dsp::writeWavStereo24 (valongo::toStdPath (target), hit);
    });
}

void RezaAudioProcessorEditor::showDragExportOptionsMenu (int voiceIndex, juce::Component* anchor)
{
    if (voiceIndex < 0 || voiceIndex >= kNumVoices)
        return;

    const auto& info = kVoiceInfo[static_cast<std::size_t> (voiceIndex)];
    juce::PopupMenu menu;
    menu.addSectionHeader ("WAV EXPORT (24-BIT) · " + juce::String (info.name).toUpperCase());
    menu.addItem (1, "Include Master Drum Buss", true, exportIncludeMasterBus);
    menu.addItem (2, "Save 24-bit WAV As...");
    menu.addSeparator();
    menu.addItem (-1, "Tip: Drag this button or pad corner into DAW", false, false);

    auto opts = juce::PopupMenu::Options().withDeletionCheck (*this);
    if (anchor != nullptr)
        opts = opts.withTargetComponent (anchor);

    reza::ui::menus::show (menu, *this, opts, [this, voiceIndex] (int result)
    {
        if (result == 1)
        {
            exportIncludeMasterBus = ! exportIncludeMasterBus;
            voiceDragExportBtn.setIncludeMasterBus (exportIncludeMasterBus);
        }
        else if (result == 2)
        {
            exportVoiceWavWithDialog (voiceIndex);
        }
    });
}

void RezaAudioProcessorEditor::setViewMode (ViewMode mode)
{
    activeViewMode = mode;
    const bool isKit = (activeViewMode == ViewMode::Kit);

    kitViewBtn.setToggleState (isKit, juce::dontSendNotification);
    mixerViewBtn.setToggleState (! isKit, juce::dontSendNotification);

    // Normal KIT: pads and bank bar; expanded KIT: the 16-voice rail and the sample summary instead
    const bool showPads = isKit && ! kitExpanded;
    bankABtn.setVisible (showPads);
    bankBBtn.setVisible (showPads);
    if (masterHumanizePill != nullptr)
        masterHumanizePill->setVisible (showPads);
    for (auto& card : padCards)
        if (card != nullptr)
            card->setVisible (showPads);
    if (kitRail != nullptr)
        kitRail->setVisible (isKit && kitExpanded);
    sampleSummaryHit.setVisible (isKit && kitExpanded);
    expandBtn.setVisible (isKit);
    expandBtn.setToggleState (kitExpanded, juce::dontSendNotification);

    voiceEngineSel.setVisible (isKit);
    engineTabBtn.setVisible (isKit);
    sculptTabBtn.setVisible (showPads);
    sampleTabBtn.setVisible (isKit);
    scopeToggleBtn.setVisible (isKit && synui::showsScopeToggle (processorRef.getParamBank().getVoiceModel (selectedVoice)));
    voicePresetBtn.setVisible (isKit);
    voiceDragExportBtn.setVisible (isKit);
    voiceLockBtn.setVisible (isKit);
    voiceDiceBtn.setVisible (isKit);
    volKnob->setVisible (isKit);
    panKnob->setVisible (isKit);
    roomSendKnob->setVisible (isKit);
    outputBusBtn.setVisible (isKit);

    setEditorLayerTab (activeLayerTab); // hides every panel outside KIT

    if (mixerConsoleView != nullptr)
        mixerConsoleView->setVisible (! isKit);

    syncFromProcessor();
    repaint();
}

void RezaAudioProcessorEditor::setKitExpanded (bool shouldExpand)
{
    if (kitExpanded == shouldExpand)
        return;

    kitExpanded = shouldExpand;
    setViewMode (activeViewMode); // visibility of pads, rail and panels 
    layoutContent();
    contentView.repaint();
}

bool RezaAudioProcessorEditor::keyPressed (const juce::KeyPress& key)
{
    // Only arrives when the host gives the editor the keyboard focus (EDITOR_WANTS_KEYBOARD_FOCUS FALSE)
    const bool modalOpen = (settingsOverlay != nullptr && settingsOverlay->isVisible())
                        || (presetBrowserOverlay != nullptr && presetBrowserOverlay->isVisible());
    reza::dsp::CcKind learnKind = reza::dsp::CcKind::Voice;
    int learnParam = 0;
    if (key == juce::KeyPress::escapeKey && processorRef.getCcLearnTarget (learnKind, learnParam))
    {
        processorRef.cancelCcLearn();
        updateCcKnobs();
        return true;
    }
    if (key == juce::KeyPress::escapeKey && kitExpanded && activeViewMode == ViewMode::Kit && ! modalOpen)
    {
        setKitExpanded (false);
        return true;
    }
    return false;
}

void RezaAudioProcessorEditor::setMixerSubView (reza::ui::MixerConsoleView::SubView subView)
{
    if (mixerConsoleView != nullptr)
        mixerConsoleView->setSubView (subView, false);
    syncFromProcessor();
}

void RezaAudioProcessorEditor::setMasterRackTab (MasterRackTab tab)
{
    activeMasterRackTab = tab;
    const bool isBuss  = (activeMasterRackTab == MasterRackTab::DrumBuss);
    const bool isSpace = (activeMasterRackTab == MasterRackTab::Space);
    const bool isMacro = (activeMasterRackTab == MasterRackTab::Macros);

    masterBussTabBtn.setToggleState  (isBuss,  juce::dontSendNotification);
    masterSpaceTabBtn.setToggleState (isSpace, juce::dontSendNotification);
    masterMacroTabBtn.setToggleState (isMacro, juce::dontSendNotification);

    for (auto* k : { masterGlueKnob.get(), masterDriveKnob.get(), masterTransientsKnob.get(),
                     masterBoomKnob.get(), masterTiltKnob.get(), masterMixKnob.get() })
        if (k != nullptr)
            k->setVisible (isBuss);
    for (auto& btn : masterDriveModeBtns)
        btn.setVisible (isBuss);

    for (auto* k : { masterRoomSizeKnob.get(), masterRoomDampKnob.get(),
                     masterRoomHpfKnob.get(), masterRoomReturnKnob.get(),
                     masterRoomDuckKnob.get(), masterSnareBuzzKnob.get() })
        if (k != nullptr)
            k->setVisible (isSpace);

    for (auto* k : { masterMacroDecayKnob.get(), masterMacroToneKnob.get(),
                     masterMacroPunchKnob.get(), masterMacroTuneKnob.get() })
        if (k != nullptr)
            k->setVisible (isMacro);
    masterKeySelectBtn.setVisible (isMacro);
    masterTuneScopeTonalBtn.setVisible (isMacro);
    masterTuneScopeAllBtn.setVisible (isMacro);
    masterMacroResetBtn.setVisible (isMacro);

    contentView.repaint (masterPanelBounds);
}

void RezaAudioProcessorEditor::showKitKeyMenu()
{
    static constexpr const char* kPitchClasses[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    const auto& bank = processorRef.getParamBank();
    const Model kickModel = bank.getVoiceModel (0);
    const float kickTune  = bank.getVoice (0, VoiceParam::Tune);
    const float curMacro  = bank.getMaster (MasterParam::MacroTune);
    const juce::String curNote = formatKitKeyNote (kickModel, kickTune, curMacro);

    juce::PopupMenu menu;
    menu.addSectionHeader ("KIT KEY (REFERENCED TO KICK A)");
    for (int pc = 0; pc < 12; ++pc)
    {
        const float targetSt = computeMacroTuneForKey (kickModel, kickTune, pc);
        const juce::String sign = (targetSt >= -0.04f) ? "+" : "";
        const juce::String label = juce::String (kPitchClasses[pc])
            + juce::String::fromUTF8 ("  (") + sign + juce::String (targetSt, 1) + " st)";
        const bool isCurrent = curNote.startsWith (kPitchClasses[pc])
            && (juce::String (kPitchClasses[pc]).length() == 2 || ! curNote.containsChar ('#'));
        menu.addItem (100 + pc, label, true, isCurrent);
    }
    menu.addSeparator();
    menu.addItem (1, "Reset Global Tune (0.0 st)");

    reza::ui::menus::show (menu, *this, juce::PopupMenu::Options().withTargetComponent (&masterKeySelectBtn).withDeletionCheck (*this),
                                        [this, kickModel, kickTune] (int result)
    {
        if (result == 1)
        {
            processorRef.setParamFromUi (masterParamIndex (MasterParam::MacroTune), 0.0f);
            processorRef.triggerAudition (0, 0.85f);
            syncFromProcessor();
        }
        else if (result >= 100 && result < 112)
        {
            const float targetSt = computeMacroTuneForKey (kickModel, kickTune, result - 100);
            processorRef.setParamFromUi (masterParamIndex (MasterParam::MacroTune), targetSt);
            processorRef.triggerAudition (0, 0.85f);
            syncFromProcessor();
        }
    });
}

void RezaAudioProcessorEditor::resetAllMacros()
{
    processorRef.beginUndoTransaction ("Reset Macros");
    processorRef.setParamFromUi (masterParamIndex (MasterParam::MacroDecay), 0.0f);
    processorRef.setParamFromUi (masterParamIndex (MasterParam::MacroTone),  0.0f);
    processorRef.setParamFromUi (masterParamIndex (MasterParam::MacroPunch), 0.0f);
    processorRef.setParamFromUi (masterParamIndex (MasterParam::MacroTune),  0.0f);
    processorRef.commitUndoTransaction();
    syncFromProcessor();
}

void RezaAudioProcessorEditor::showChromaticRangeMenu (juce::Component& anchor)
{
    const int curRange = static_cast<int> (std::lround (
        processorRef.getParamBank().getVoice (selectedVoice, VoiceParam::SampleChromaticRange)));
    static constexpr int kPresetRanges[] = { 3, 5, 7, 12, 18, 24 };

    juce::PopupMenu menu;
    menu.addSectionHeader ("CHROMATIC MIDI RANGE");
    for (int r : kPresetRanges)
    {
        const juce::String desc = (r == 12) ? " (1 Oct)" : (r == 24 ? " (2 Oct)" : "");
        menu.addItem (r, juce::String::fromUTF8 ("\xc2\xb1") + juce::String (r) + " st" + desc, true, curRange == r);
    }

    reza::ui::menus::show (menu, *this, juce::PopupMenu::Options().withTargetComponent (&anchor).withDeletionCheck (*this),
                                        [this] (int result)
    {
        if (result >= 1 && result <= 24)
        {
            processorRef.setParamFromUi (voiceParamIndex (selectedVoice, VoiceParam::SampleChromaticRange),
                                                         static_cast<float> (result));
            syncFromProcessor();
        }
    });
}

void RezaAudioProcessorEditor::refreshUndoRedoAndAbUi()
{
    const bool undoOk = processorRef.canUndo();
    const bool redoOk = processorRef.canRedo();

    const bool undoChanged = (undoBtn.isEnabled() != undoOk);
    undoBtn.setEnabled (undoOk);
    undoBtn.setAlpha (undoOk ? 1.0f : 0.40f);
    if (undoOk)
    {
        const std::string lbl = processorRef.getNextUndoLabel();
        undoBtn.setTooltip (lbl.empty() ? "Undo last edit" : ("Undo: " + juce::String (lbl)));
    }
    else
    {
        undoBtn.setTooltip ("Nothing to undo");
    }

    const bool redoChanged = (redoBtn.isEnabled() != redoOk);
    redoBtn.setEnabled (redoOk);
    redoBtn.setAlpha (redoOk ? 1.0f : 0.40f);
    if (redoOk)
    {
        const std::string lbl = processorRef.getNextRedoLabel();
        redoBtn.setTooltip (lbl.empty() ? "Redo edit" : ("Redo: " + juce::String (lbl)));
    }
    else
    {
        redoBtn.setTooltip ("Nothing to redo");
    }

    const bool slotAOn = (processorRef.getActiveAbSlot() == AbSlot::A);
    const bool abChanged = (abSlotABtn.getToggleState() != slotAOn) || (abSlotBBtn.getToggleState() == slotAOn);
    abSlotABtn.setToggleState (slotAOn, juce::dontSendNotification);
    abSlotBBtn.setToggleState (! slotAOn, juce::dontSendNotification);
    abCopyBtn.setTooltip (slotAOn
        ? juce::String::fromUTF8 ("Copy Slot A \xe2\x86\x92 Slot B")
        : juce::String::fromUTF8 ("Copy Slot B \xe2\x86\x92 Slot A"));

    if (undoChanged || redoChanged || abChanged)
        contentView.repaint (headerBounds);
}

void RezaAudioProcessorEditor::refreshKitDisplay()
{
    // * = unsaved changes. The name is drawn in paintOverContent next to the engine-count badge.
    kitDisplayName = juce::String (processorRef.getCurrentKitName()) + (processorRef.isKitModified() ? " *" : "");
    kitMenuBtn.setTitle (kitDisplayName);
    contentView.repaint (kitMenuBtn.getBounds());
}

void RezaAudioProcessorEditor::refreshGlobalEngineBox()
{
    const auto next = engineui::kitEngines (processorRef.getParamBank());
    if (next.used != kitEnginesNow.used || next.first != kitEnginesNow.first)
    {
        kitEnginesNow = next;
        contentView.repaint (headerBounds); // pill and kit badge
    }
}

void RezaAudioProcessorEditor::showGlobalEngineMenu()
{
    juce::PopupMenu menu;
    menu.addSectionHeader ("KIT ENGINE (all 16 voices)");
    for (int m = 0; m < kNumModels; ++m)
    {
        if (static_cast<Model> (m) == Model::MReza)
            menu.addSeparator(); // the four classic engines, then the own synth
        const bool current = ! kitEnginesNow.isMixed() && kitEnginesNow.first == static_cast<Model> (m);
        menu.addItem (m + 1, juce::String::fromUTF8 (modelDisplayLabel (static_cast<Model> (m))), true, current);
    }

    reza::ui::menus::show (menu, *this, juce::PopupMenu::Options().withTargetComponent (&globalEngineBtn).withDeletionCheck (*this),
                                        [this] (int chosen)
    {
        if (chosen >= 1 && chosen <= kNumModels)
        {
            processorRef.setAllVoicesModel (clampModel (chosen - 1));
            syncFromProcessor();
        }
    });
}

void RezaAudioProcessorEditor::syncFromProcessor()
{
    const auto& bank = processorRef.getParamBank();
    auto& engine = processorRef.getEngine();

    const std::uint32_t curLearnGen = processorRef.getMidiLearnGeneration();
    const std::uint32_t curEditRev = processorRef.getEditRev();
    if (curLearnGen != lastMidiLearnGen)
    {
        lastMidiLearnGen = curLearnGen;
        lastEditRev = curEditRev;
        processorRef.notifyKitRoutingChanged();
        if (settingsOverlay != nullptr && settingsOverlay->isVisible())
            settingsOverlay->refreshFromBank();
    }
    else if (curEditRev != lastEditRev)
    {
        lastEditRev = curEditRev;
        if (settingsOverlay != nullptr && settingsOverlay->isVisible())
            settingsOverlay->refreshFromBank();
    }
    const int learningVoice = processorRef.getMidiLearnVoice();

    refreshKitDisplay();
    refreshGlobalEngineBox();

    bool anySolo = false;
    bool nextBankAMute = false;
    bool nextBankASolo = false;
    bool nextBankBMute = false;
    bool nextBankBSolo = false;
    for (int v = 0; v < kNumVoices; ++v)
    {
        const bool m = bank.getVoice (v, VoiceParam::Mute) > 0.5f;
        const bool s = bank.getVoice (v, VoiceParam::Solo) > 0.5f;
        if (s)
            anySolo = true;
        if (v < kVoicesPerBank)
        {
            nextBankAMute = nextBankAMute || m;
            nextBankASolo = nextBankASolo || s;
        }
        else
        {
            nextBankBMute = nextBankBMute || m;
            nextBankBSolo = nextBankBSolo || s;
        }
    }

    if (kitBankAHasMute != nextBankAMute || kitBankAHasSolo != nextBankASolo
        || kitBankBHasMute != nextBankBMute || kitBankBHasSolo != nextBankBSolo)
    {
        kitBankAHasMute = nextBankAMute;
        kitBankAHasSolo = nextBankASolo;
        kitBankBHasMute = nextBankBMute;
        kitBankBHasSolo = nextBankBSolo;

        auto makeBankTip = [] (const char* base, bool hasM, bool hasS) -> juce::String
        {
            juce::String tip (base);
            if (hasM || hasS)
            {
                tip += " (active: ";
                if (hasM) tip += "Mute";
                if (hasM && hasS) tip += ", ";
                if (hasS) tip += "Solo";
                tip += ")";
            }
            return tip;
        };
        bankABtn.setTooltip (makeBankTip ("Show Bank A (Voices 1-8)", kitBankAHasMute, kitBankAHasSolo));
        bankBBtn.setTooltip (makeBankTip ("Show Bank B (Voices 9-16)", kitBankBHasMute, kitBankBHasSolo));
        contentView.repaint (bankBarBounds);
    }

    std::array<float, kNumVoices> voicePeaks {};
    for (int v = 0; v < kNumVoices; ++v)
        voicePeaks[static_cast<std::size_t> (v)] = engine.consumeVoicePeak (v);

    const float selectedPeak = voicePeaks[static_cast<std::size_t> (selectedVoice)];
    const int bankBase = activeBank * kVoicesPerBank;
    for (int v = 0; v < kNumVoices; ++v)
    {
        const float peak = voicePeaks[static_cast<std::size_t> (v)];

        if (v >= bankBase && v < bankBase + kVoicesPerBank)
        {
            const int slot = v - bankBase;
            const bool muted  = bank.getVoice (v, VoiceParam::Mute) > 0.5f;
            const bool soloed = bank.getVoice (v, VoiceParam::Solo) > 0.5f;
            const bool dimmed = anySolo && ! soloed;

            auto& card = padCards[static_cast<std::size_t> (slot)];
            card->setVoiceIndex (v);
            card->setSelected (v == selectedVoice);
            card->updateState (
                bank.getVoiceModel (v),
                bank.getMidiNote (v),
                bank.getVoice (v, VoiceParam::Volume),
                muted,
                soloed,
                dimmed,
                peak,
                bank.getOutputBus (v),
                randomizer.isVoiceLocked (v),
                learningVoice == v);

            // SC / SM / FX micro-LEDs
            const auto voiceBuf = engine.getVoiceSampleNonRealtime (v);
            const bool hasVoiceSample = (voiceBuf != nullptr && ! voiceBuf->isEmpty());
            card->setLayerLeds (
                sculptui::sculptActive (bank.getVoice (v, VoiceParam::SculptColorAmount),
                                        bank.getVoice (v, VoiceParam::SculptFilterMode),
                                        bank.getVoice (v, VoiceParam::SculptSnap),
                                        bank.getVoice (v, VoiceParam::SculptExcite)),
                sculptui::sampleActive (hasVoiceSample, bank.getVoice (v, VoiceParam::SampleMix)),
                chanui::eqActive (bank.getVoice (v, VoiceParam::EqHpf), bank.getVoice (v, VoiceParam::EqLow),
                                  bank.getVoice (v, VoiceParam::EqMid), bank.getVoice (v, VoiceParam::EqHigh))
                    || chanui::compActive (bank.getVoice (v, VoiceParam::CompThresh),
                                           bank.getVoice (v, VoiceParam::CompMakeup)));
        }
    }

    if (kitRail != nullptr && kitRail->isVisible())
        kitRail->syncState (selectedVoice, anySolo, voicePeaks);

    if (mixerConsoleView != nullptr && activeViewMode == ViewMode::Mixer)
    {
        std::array<float, kNumVoices> voiceGr {};
        for (int v = 0; v < kNumVoices; ++v)
            voiceGr[static_cast<std::size_t> (v)] = engine.consumeVoiceGainReductionDb (v);
        mixerConsoleView->syncState (selectedVoice, voicePeaks, voiceGr);
    }

    // Sync Smart Randomize Lock / Dice & Global Undo / Redo / A-B controls
    const bool selLocked = randomizer.isVoiceLocked (selectedVoice);
    if (voiceLockBtn.getToggleState() != selLocked)
        voiceLockBtn.setToggleState (selLocked, juce::dontSendNotification);
    voiceDiceBtn.setEnabled (! selLocked);
    voiceDiceBtn.setAlpha (selLocked ? 0.38f : 1.0f);

    refreshUndoRedoAndAbUi();

    // Active voice editor controls
    const Model m = bank.getVoiceModel (selectedVoice);
    voiceEngineSel.setModel (m);
    // REZA's Synth Deck replaces the oscilloscope, so its toggle goes away
    {
        const bool wantScopeBtn = activeViewMode == ViewMode::Kit && synui::showsScopeToggle (m);
        if (scopeToggleBtn.isVisible() != wantScopeBtn)
        {
            scopeToggleBtn.setVisible (wantScopeBtn);
            contentView.repaint (scopeToggleBtn.getBounds());
        }
    }

    enginePanel->syncFromBank (bank, selectedVoice, activeDragParamIndex);
    sculptPanel->syncFromBank (bank, selectedVoice, activeDragParamIndex);

    const auto syncVoiceKnob = [&] (RotaryKnob& k, VoiceParam vp)
    {
        const int idx = voiceParamIndex (selectedVoice, vp);
        if (idx != activeDragParamIndex)
            k.setValue (bank.get (idx), false);
    };
    syncVoiceKnob (*volKnob,      VoiceParam::Volume);
    syncVoiceKnob (*panKnob,      VoiceParam::Pan);
    syncVoiceKnob (*roomSendKnob, VoiceParam::RoomSend);

    const int outBus = bank.getOutputBus (selectedVoice);
    juce::String outBtnText;
    if (outBus <= 0)
    {
        outBtnText = juce::String::fromUTF8 ("     OUT · MAIN");
        outputBusBtn.setTooltip ("Routed to MAIN Drum Buss (1-2). Click to open MIXER console & Multi-Out routing.");
    }
    else
    {
        const int chStart = outBus * 2 + 1;
        const int chEnd   = outBus * 2 + 2;
        const bool hostActive = processorRef.isOutputBusActiveInHost (outBus);
        outBtnText = juce::String::fromUTF8 ("     OUT · D") + juce::String (outBus);
        outputBusBtn.setTooltip (hostActive
            ? ("Direct stereo output CH " + juce::String (chStart) + "-" + juce::String (chEnd)
               + " (bypasses Master Bus). Click to open MIXER routing.")
            : ("Assigned to CH " + juce::String (chStart) + "-" + juce::String (chEnd)
               + " (disabled in DAW; falling back to MAIN). Click to open MIXER routing."));
    }
    if (outputBusBtn.getButtonText() != outBtnText)
        outputBusBtn.setButtonText (outBtnText);

    const auto sampleBuf = engine.getVoiceSampleNonRealtime (selectedVoice);
    const bool hasSample = (sampleBuf != nullptr && ! sampleBuf->isEmpty());
    samplePanel->syncFromBank (bank, selectedVoice, activeDragParamIndex, hasSample, bank.getSamplePath (selectedVoice));

    // Sample Layer summary of the expanded view
    {
        const auto& samplePath = bank.getSamplePath (selectedVoice);
        const juce::String nextName = samplePath.empty() ? juce::String()
                                                         : juce::String (reza::formatSampleBadgeLabel (samplePath)) + (hasSample ? "" : " (missing)");
        const int nextMix = static_cast<int> (std::lround (bank.getVoice (selectedVoice, VoiceParam::SampleMix)));
        if (nextName != sampleSummaryName || nextMix != sampleSummaryMix || hasSample != sampleSummaryHas)
        {
            sampleSummaryName = nextName;
            sampleSummaryMix = nextMix;
            sampleSummaryHas = hasSample;
            contentView.repaint (sampleSummaryBounds);
        }
    }

    auto& engineScope = enginePanel->getScope();
    auto& samplePreview = samplePanel->getPreview();
    for (auto* preview : { &engineScope, &samplePreview })
        preview->updateParameters (
            selectedVoice, m,
            bank.getVoice (selectedVoice, VoiceParam::Tune),
            bank.getVoice (selectedVoice, VoiceParam::Decay),
            bank.getVoice (selectedVoice, VoiceParam::Tone),
            bank.getVoice (selectedVoice, VoiceParam::Punch),
            bank.getVoice (selectedVoice, VoiceParam::Drive),
            bank.getVoice (selectedVoice, VoiceParam::Filter),
            selectedPeak);

    const bool revOn   = bank.getVoice (selectedVoice, VoiceParam::SampleReverse) > 0.5f;
    const bool phaseOn = bank.getVoice (selectedVoice, VoiceParam::SamplePhaseInvert) > 0.5f;
    const bool chromOn = bank.getVoice (selectedVoice, VoiceParam::SampleChromatic) > 0.5f;
    const int chromSt  = std::clamp (static_cast<int> (std::lround (
        bank.getVoice (selectedVoice, VoiceParam::SampleChromaticRange))), 1, 24);
    const float sampleMix = bank.getVoice (selectedVoice, VoiceParam::SampleMix);
    const float sampleStart = bank.getVoice (selectedVoice, VoiceParam::SampleStart);
    const float sampleDecay = bank.getVoice (selectedVoice, VoiceParam::SampleDecay);
    engineScope.updateSampleLayer (sampleBuf, sampleMix, sampleStart, sampleDecay, false, false,
                                   revOn, phaseOn, chromOn, chromSt);
    samplePreview.updateSampleLayer (sampleBuf, sampleMix, sampleStart, sampleDecay, true, dragHoveringSample,
                                     revOn, phaseOn, chromOn, chromSt);

    if (engine.getScopeVoice() != selectedVoice)
        engine.setScopeVoice (selectedVoice);
    const std::size_t scopeCount = engine.readScopeSamples (scopeScratch.data(), scopeScratch.size());
    engineScope.updateScopeSamples (scopeScratch.data(), scopeCount);
    samplePreview.updateScopeSamples (scopeScratch.data(), scopeCount);
    sculptPanel->updateScopeSamples (scopeScratch.data(), scopeCount);

    // Tab LEDs
    const bool nextSculptLed = sculptui::sculptActive (bank.getVoice (selectedVoice, VoiceParam::SculptColorAmount),
                                                       bank.getVoice (selectedVoice, VoiceParam::SculptFilterMode),
                                                       bank.getVoice (selectedVoice, VoiceParam::SculptSnap),
                                                       bank.getVoice (selectedVoice, VoiceParam::SculptExcite));
    const bool nextSampleLed = sculptui::sampleActive (hasSample, sampleMix);
    if (nextSculptLed != sculptLedOn || nextSampleLed != sampleLedOn)
    {
        sculptLedOn = nextSculptLed;
        sampleLedOn = nextSampleLed;
        contentView.repaint (sculptTabBtn.getBounds().getUnion (sampleTabBtn.getBounds()));
    }

    // Master Drum Buss controls
    const auto syncMasterKnob = [&] (RotaryKnob& k, MasterParam mp)
    {
        const int idx = masterParamIndex (mp);
        if (idx != activeDragParamIndex)
            k.setValue (bank.get (idx), false);
    };

    syncMasterKnob (*masterGlueKnob,       MasterParam::Glue);
    syncMasterKnob (*masterDriveKnob,      MasterParam::Drive);
    syncMasterKnob (*masterTransientsKnob, MasterParam::Transients);
    syncMasterKnob (*masterBoomKnob,       MasterParam::Boom);
    syncMasterKnob (*masterTiltKnob,       MasterParam::Tilt);
    syncMasterKnob (*masterMixKnob,        MasterParam::Mix);
    syncMasterKnob (*masterRoomSizeKnob,   MasterParam::RoomSize);
    syncMasterKnob (*masterRoomDampKnob,   MasterParam::RoomDamp);
    syncMasterKnob (*masterRoomHpfKnob,    MasterParam::RoomHpf);
    syncMasterKnob (*masterRoomReturnKnob, MasterParam::RoomReturn);
    syncMasterKnob (*masterRoomDuckKnob,   MasterParam::RoomDuck);
    syncMasterKnob (*masterSnareBuzzKnob,  MasterParam::SnareBuzz);
    syncMasterKnob (*masterMacroDecayKnob, MasterParam::MacroDecay);
    syncMasterKnob (*masterMacroToneKnob,  MasterParam::MacroTone);
    syncMasterKnob (*masterMacroPunchKnob, MasterParam::MacroPunch);
    syncMasterKnob (*masterMacroTuneKnob,  MasterParam::MacroTune);
    syncMasterKnob (*masterOutputKnob,     MasterParam::Output);

    const bool isTonalScope = (bank.getGlobalTuneScope() == GlobalTuneScope::Tonal);
    if (masterTuneScopeTonalBtn.getToggleState() != isTonalScope)
        masterTuneScopeTonalBtn.setToggleState (isTonalScope, juce::dontSendNotification);
    if (masterTuneScopeAllBtn.getToggleState() == isTonalScope)
        masterTuneScopeAllBtn.setToggleState (! isTonalScope, juce::dontSendNotification);

    const bool nextMacrosActive = std::fabs (bank.getMaster (MasterParam::MacroDecay)) >= 0.5f
                               || std::fabs (bank.getMaster (MasterParam::MacroTone))  >= 0.5f
                               || std::fabs (bank.getMaster (MasterParam::MacroPunch)) >= 0.5f
                               || std::fabs (bank.getMaster (MasterParam::MacroTune))  >= 0.05f;
    if (macrosHaveOffset != nextMacrosActive)
    {
        macrosHaveOffset = nextMacrosActive;
        contentView.repaint (masterTabWellBounds);
    }
    masterMacroResetBtn.setAlpha (nextMacrosActive ? 1.0f : 0.42f);
    if (activeMasterRackTab == MasterRackTab::Macros)
        contentView.repaint (masterKeySelectBtn.getBounds());

    bool anyRoomSend = false;
    for (int v = 0; v < kNumVoices; ++v)
    {
        if (bank.getVoice (v, VoiceParam::RoomSend) >= 1.0f)
        {
            anyRoomSend = true;
            break;
        }
    }
    const bool nextRoomActive = (bank.getMaster (MasterParam::RoomReturn) >= 1.0f && anyRoomSend)
                             || (bank.getMaster (MasterParam::SnareBuzz) >= 1.0f);
    if (roomBusHasActiveSend != nextRoomActive)
    {
        roomBusHasActiveSend = nextRoomActive;
        contentView.repaint (masterTabWellBounds);
    }

    if (masterHumanizePill != nullptr)
    {
        const int humIdx = masterParamIndex (MasterParam::Humanize);
        if (humIdx != activeDragParamIndex)
            masterHumanizePill->setValue (bank.get (humIdx), false);
    }

    const int driveModeIdx = static_cast<int> (bank.getMasterDriveMode());
    for (int dm = 0; dm < kNumMasterDriveModes; ++dm)
    {
        auto& btn = masterDriveModeBtns[static_cast<std::size_t> (dm)];
        const bool isActive = (dm == driveModeIdx);
        if (btn.getToggleState() != isActive)
            btn.setToggleState (isActive, juce::dontSendNotification);
    }

    const bool clipOn = bank.getMaster (MasterParam::SoftClip) > 0.5f;
    if (masterClipBtn.getToggleState() != clipOn)
        masterClipBtn.setToggleState (clipOn, juce::dontSendNotification);

    masterMeter.setLevels (engine.consumeMasterPeakL(),
                           engine.consumeMasterPeakR(),
                           engine.consumeMasterGainReductionDb());

    updateCcKnobs(); // after the knobs took the bank: assigned/learning/flash state and the live CC arc
}

void RezaAudioProcessorEditor::timerCallback()
{
    syncFromProcessor();
}

void RezaAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (Palette::bgDeep);
}

void RezaAudioProcessorEditor::paintOverChildren (juce::Graphics&)
{
}

void RezaAudioProcessorEditor::resized()
{
    if (applyingScaleResize)
        return;

    const float visualScale = uiVisualScale (uiScale);
    const int logicalW = std::clamp (static_cast<int> (std::ceil ((static_cast<double> (getWidth()) - 0.01) / visualScale)), 980, 1800);
    const int logicalH = std::clamp (static_cast<int> (std::ceil ((static_cast<double> (getHeight()) - 0.01) / visualScale)), 640, 1100);
    contentView.setTransform (juce::AffineTransform::scale (visualScale));
    contentView.setBounds (0, 0, logicalW, logicalH);
}

void RezaAudioProcessorEditor::paintContent (juce::Graphics& g)
{
    // Deep Neo-Analog chassis background
    g.fillAll (Palette::bgDeep);

    // ---- Header bar surface ----
    g.setColour (Palette::bgRack);
    g.fillRect (headerBounds);
    g.setColour (Palette::borderSubtle);
    g.drawHorizontalLine (headerBounds.getBottom() - 1, 0.0f, static_cast<float> (contentView.getWidth()));

    // Silkscreen REZA brand mark
    auto brandArea = headerBounds.withTrimmedLeft (46).withWidth (122); // after the File menu
    g.setColour (Palette::accentCoral);
    g.fillEllipse (static_cast<float> (brandArea.getX()),
                   static_cast<float> (brandArea.getCentreY() - 4), 8.0f, 8.0f);

    g.setColour (Palette::textPrimary);
    g.setFont (juce::FontOptions (17.0f, juce::Font::bold));
    g.drawText ("REZA", brandArea.withTrimmedLeft (13).withWidth (48), juce::Justification::centredLeft);

    g.setColour (Palette::textMuted);
    g.setFont (juce::FontOptions (8.5f, juce::Font::bold));
    g.drawText ("DRUM SYNTH", brandArea.withTrimmedLeft (62), juce::Justification::centredLeft, false);

    // Header KIT | MIXER segmented well
    g.setColour (Palette::bgWell);
    g.fillRoundedRectangle (modePillBounds.toFloat(), 7.0f);
    g.setColour (Palette::borderBright);
    g.drawRoundedRectangle (modePillBounds.toFloat().reduced (0.5f), 7.0f, 1.0f);

    // Header A | B | Copy compare well
    g.setColour (Palette::bgWell);
    g.fillRoundedRectangle (abPillBounds.toFloat(), 7.0f);
    g.setColour (Palette::borderBright);
    g.drawRoundedRectangle (abPillBounds.toFloat().reduced (0.5f), 7.0f, 1.0f);

    if (activeViewMode == ViewMode::Kit)
    {
        // Left bank bar hint (centered between Bank B button and Humanize pill); left out when it does not fit
        if (! kitExpanded)
        {
            const juce::String hint = juce::String::fromUTF8 ("CLICK = PLAY · R-CLICK = EDIT");
            const juce::Font hintFont (juce::FontOptions (9.2f, juce::Font::bold));
            const int hintW = std::max (0, (masterHumanizePill != nullptr ? masterHumanizePill->getX() : bankBarBounds.getRight())
                                               - bankBBtn.getRight() - 16);
            if (static_cast<float> (hintW) >= juce::GlyphArrangement::getStringWidth (hintFont, hint))
            {
                g.setColour (Palette::textMuted);
                g.setFont (hintFont);
                g.drawText (hint, bankBBtn.getRight() + 8, bankBarBounds.getY(), hintW,
                            bankBarBounds.getHeight(), juce::Justification::centred);
            }
        }

        // ---- Right: Active Voice Editor Panel ----
        const auto vCol = voiceColour (selectedVoice);
        g.setColour (Palette::bgRack);
        g.fillRoundedRectangle (editorPanelBounds.toFloat(), 10.0f);
        g.setColour (Palette::borderSubtle);
        g.drawRoundedRectangle (editorPanelBounds.toFloat().reduced (0.5f), 10.0f, 1.0f);

        // Top voice accent stripe
        g.setColour (vCol.withAlpha (0.85f));
        g.fillRoundedRectangle (static_cast<float> (editorPanelBounds.getX() + 14),
                                static_cast<float> (editorPanelBounds.getY() + 1),
                                static_cast<float> (editorPanelBounds.getWidth() - 28),
                                2.5f, 1.2f);

        // Voice header icon + title + MIDI/Choke metadata
        const auto& vInfo = kVoiceInfo[static_cast<std::size_t> (selectedVoice)];
        const auto& bank = processorRef.getParamBank();
        const juce::Rectangle<float> iconBadge (static_cast<float> (voiceHeaderBounds.getX()),
                                                static_cast<float> (voiceHeaderBounds.getY() + 2),
                                                34.0f, 34.0f);
        g.setColour (Palette::bgWell);
        g.fillRoundedRectangle (iconBadge, 8.0f);
        g.setColour (vCol.withAlpha (0.7f));
        g.drawRoundedRectangle (iconBadge, 8.0f, 1.2f);
        drawVoiceIcon (g, selectedVoice, iconBadge.reduced (5.0f), vCol.brighter (0.15f), 1.6f);

        const int titleX = voiceHeaderBounds.getX() + 44;
        g.setColour (Palette::textPrimary);
        g.setFont (juce::FontOptions (15.5f, juce::Font::bold));
        g.drawText (juce::String (vInfo.name).toUpperCase(),
                    titleX, voiceHeaderBounds.getY() + 1, 150, 19, juce::Justification::centredLeft);

        const int midiNote = bank.getMidiNote (selectedVoice);
        const int chokeGrp = bank.getChokeGroup (selectedVoice);
        const juce::String meta = midiNoteToName (midiNote) + " (" + juce::String (midiNote) + ")"
            + juce::String::fromUTF8 (" · ")
            + (chokeGrp > 0 ? ("CHOKE " + juce::String (chokeGrp)) : "NO CHOKE");
        g.setColour (Palette::textMuted);
        g.setFont (juce::FontOptions (10.5f));
        g.drawText (meta, titleX, voiceHeaderBounds.getY() + 20, 170, 14, juce::Justification::centredLeft);

        // Mixer footer separator
        g.setColour (Palette::borderSubtle);
        g.drawHorizontalLine (mixerFooterBounds.getY() - 4,
                              static_cast<float> (editorPanelBounds.getX() + 12),
                              static_cast<float> (editorPanelBounds.getRight() - 12));

        if (kitExpanded)
            paintSampleSummary (g);
    }

    // ---- Bottom: Master Bus Rack ----
    const auto mf = masterPanelBounds.toFloat();
    g.setColour (Palette::bgRack);
    g.fillRoundedRectangle (mf, 10.0f);
    g.setColour (Palette::borderSubtle);
    g.drawRoundedRectangle (mf.reduced (0.5f), 10.0f, 1.0f);

    // Hardware rack screws
    drawRackScrew (g, mf.getX() + 11.0f, mf.getY() + 12.0f);
    drawRackScrew (g, mf.getX() + 11.0f, mf.getBottom() - 12.0f);
    drawRackScrew (g, mf.getRight() - 11.0f, mf.getY() + 12.0f);
    drawRackScrew (g, mf.getRight() - 11.0f, mf.getBottom() - 12.0f);

    // Master Rack left tab well (DRUM BUSS | SPACE)
    {
        const auto tw = masterTabWellBounds.toFloat();
        g.setColour (Palette::bgWell);
        g.fillRoundedRectangle (tw, 7.0f);
        g.setColour (Palette::borderBright);
        g.drawRoundedRectangle (tw.reduced (0.5f), 7.0f, 1.0f);
    }

    // Subtle vertical divider in SPACE tab between Room Reverb (Size/Damp/HPF/Return) and Snare Buzz
    if (activeMasterRackTab == MasterRackTab::Space && masterSpaceDividerX > 0)
    {
        g.setColour (Palette::borderSubtle);
        g.drawVerticalLine (masterSpaceDividerX,
                            static_cast<float> (masterPanelBounds.getY() + 14),
                            static_cast<float> (masterPanelBounds.getBottom() - 14));
    }
    // Subtle vertical divider in MACRO tab between Decay/Tone/Punch and Kit Tune / Key
    if (activeMasterRackTab == MasterRackTab::Macros && masterMacroDividerX > 0)
    {
        g.setColour (Palette::borderSubtle);
        g.drawVerticalLine (masterMacroDividerX,
                            static_cast<float> (masterPanelBounds.getY() + 14),
                            static_cast<float> (masterPanelBounds.getBottom() - 14));
    }

    // Subtle separator before always-visible Output / Clip / Meter master section
    if (masterOutputKnob != nullptr)
    {
        const int outDivX = masterOutputKnob->getX() - 6;
        g.setColour (Palette::borderSubtle.withAlpha (0.85f));
        g.drawVerticalLine (outDivX,
                            static_cast<float> (masterPanelBounds.getY() + 14),
                            static_cast<float> (masterPanelBounds.getBottom() - 14));
    }
}

void RezaAudioProcessorEditor::paintSampleSummary (juce::Graphics& g)
{
    // Sample Layer summary strip of the expanded KIT view: name, MIX and source (the controls live in SAMPLE)
    const auto r = sampleSummaryBounds.toFloat();
    if (r.getWidth() < 80.0f)
        return;

    const bool samplePanelShown = (activeLayerTab == EditorLayerTab::Sample);
    g.setColour (Palette::bgWell);
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (samplePanelShown ? Palette::accentCoral.withAlpha (0.55f) : Palette::borderSubtle);
    g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.0f);

    // Waveform glyph
    {
        const float cx = r.getX() + 22.0f;
        const float cy = r.getCentreY();
        const float h[7] = { 0.25f, 0.55f, 0.9f, 0.6f, 1.0f, 0.5f, 0.25f };
        g.setColour (sampleSummaryHas ? Palette::accentCoral : Palette::textMuted.withAlpha (0.6f));
        for (int i = 0; i < 7; ++i)
        {
            const float bh = 16.0f * h[i];
            g.fillRoundedRectangle (cx - 10.0f + static_cast<float> (i) * 3.4f, cy - bh * 0.5f, 2.0f, bh, 1.0f);
        }
    }

    auto right = r.reduced (10.0f, 0.0f).withTrimmedLeft (36.0f);
    const juce::Font chipFont (juce::FontOptions (9.0f, juce::Font::bold));
    const auto drawChip = [&] (const juce::String& text, juce::Colour fill, juce::Colour fg)
    {
        const float w = juce::GlyphArrangement::getStringWidth (chipFont, text) + 16.0f;
        if (right.getWidth() < w + 90.0f)
            return;
        const auto cr = right.removeFromRight (w).withSizeKeepingCentre (w, 20.0f);
        g.setColour (fill);
        g.fillRoundedRectangle (cr, 5.0f);
        g.setColour (fg);
        g.setFont (chipFont);
        g.drawText (text, cr, juce::Justification::centred);
        right.removeFromRight (6.0f);
    };
    if (sampleSummaryHas)
    {
        drawChip ("MIX " + juce::String (sampleSummaryMix) + "%",
                  Palette::accentCoral.withAlpha (sampleSummaryMix > 0 ? 0.28f : 0.10f), Palette::accentCoral);
    }

    g.setColour (Palette::textMuted);
    g.setFont (juce::FontOptions (8.6f, juce::Font::bold));
    g.drawText ("SAMPLE LAYER", right.withY (r.getY() + 7.0f).withHeight (14.0f),
                juce::Justification::centredLeft);
    g.setColour (sampleSummaryHas ? Palette::textPrimary : Palette::textMuted);
    g.setFont (juce::FontOptions (11.4f, juce::Font::bold));
    g.drawText (sampleSummaryName.isNotEmpty() ? sampleSummaryName
                                               : juce::String::fromUTF8 ("No sample \xc2\xb7 click to open SAMPLE"),
                right.withY (r.getY() + 22.0f).withHeight (18.0f), juce::Justification::centredLeft, true);
}

void RezaAudioProcessorEditor::paintOverContent (juce::Graphics& g)
{
    const bool modalOpen = (settingsOverlay != nullptr && settingsOverlay->isVisible())
                        || (presetBrowserOverlay != nullptr && presetBrowserOverlay->isVisible());
    if (modalOpen)
        return;

    {
        const auto kb = kitViewBtn.getBounds();
        const bool kitOn = kitViewBtn.getToggleState();
        const auto kCol = kitOn ? Palette::bgDeep : Palette::textSecondary;
        icons::drawPadGrid (g, { static_cast<float> (kb.getX() + 5), static_cast<float> (kb.getY() + 6), 13.0f, 13.0f }, kCol);
        g.setColour (kCol);
        g.setFont (juce::FontOptions (10.2f, juce::Font::bold));
        g.drawText ("KIT", kb.withTrimmedLeft (16), juce::Justification::centred);

        const auto mb = mixerViewBtn.getBounds();
        const bool mixOn = mixerViewBtn.getToggleState();
        const auto mCol = mixOn ? Palette::bgDeep : Palette::textSecondary;
        icons::drawMixerFaders (g, { static_cast<float> (mb.getX() + 5), static_cast<float> (mb.getY() + 6), 13.0f, 13.0f }, mCol);
        g.setColour (mCol);
        g.setFont (juce::FontOptions (10.2f, juce::Font::bold));
        g.drawText ("MIXER", mb.withTrimmedLeft (16), juce::Justification::centred);
    }

    // Kit selector: name on the left, `N ENGINES` badge on the right
    {
        const auto kb = kitMenuBtn.getBounds();
        const auto badgeFont = juce::FontOptions (8.6f, juce::Font::bold);
        const juce::String badge = engineui::engineCountLabel (kitEnginesNow);
        const int badgeW = static_cast<int> (std::ceil (juce::GlyphArrangement::getStringWidth (juce::Font (badgeFont), badge))) + 12;
        const int nameW = static_cast<int> (std::ceil (juce::GlyphArrangement::getStringWidth (
                              juce::Font (juce::FontOptions (12.5f, juce::Font::bold)), kitDisplayName)));
        const bool badgeFits = nameW + badgeW + 22 <= kb.getWidth();
        if (badgeFits)
        {
            const juce::Rectangle<float> br (static_cast<float> (kb.getRight() - 8 - badgeW),
                                             static_cast<float> (kb.getCentreY()) - 8.0f, static_cast<float> (badgeW), 16.0f);
            g.setColour (Palette::bgDeep.withAlpha (0.55f));
            g.fillRoundedRectangle (br, 4.0f);
            g.setColour (Palette::textMuted);
            g.setFont (juce::Font (badgeFont));
            g.drawText (badge, br.toNearestInt(), juce::Justification::centred, false);
        }
        g.setColour (Palette::textPrimary);
        g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
        g.drawText (kitDisplayName, kb.withTrimmedLeft (10).withTrimmedRight (badgeFits ? badgeW + 14 : 8),
                    juce::Justification::centredLeft, true);
    }

    {
        const auto m = fileMenuBtn.getBounds().toFloat().withSizeKeepingCentre (14.0f, 10.0f);
        g.setColour (Palette::textSecondary);
        for (int line = 0; line < 3; ++line)
            g.fillRoundedRectangle (m.getX(), m.getY() + 4.25f * static_cast<float> (line), m.getWidth(), 1.5f, 0.75f);
    }
    drawChevronIcon      (g, prevKitBtn.getBounds().toFloat(), Palette::textSecondary, false);
    drawChevronIcon      (g, nextKitBtn.getBounds().toFloat(), Palette::textSecondary, true);
    drawDiceIcon         (g, kitDiceBtn.getBounds().toFloat(), Palette::accentCoral);
    icons::drawUndoArrow (g, undoBtn.getBounds().toFloat(),
                          Palette::textPrimary.withAlpha (undoBtn.isEnabled() ? 0.90f : 0.30f));
    icons::drawRedoArrow (g, redoBtn.getBounds().toFloat(),
                          Palette::textPrimary.withAlpha (redoBtn.isEnabled() ? 0.90f : 0.30f));

    {
        const bool slotAOn = (processorRef.getActiveAbSlot() == AbSlot::A);
        icons::drawAbCopy (g, abCopyBtn.getBounds().toFloat(), Palette::textSecondary, slotAOn);
    }

    {
        const auto sb = scaleBtn.getBounds();
        icons::drawUiScale (g, { static_cast<float> (sb.getX() + 4), static_cast<float> (sb.getY() + 7), 14.0f, 14.0f },
                            Palette::textSecondary);
        g.setColour (Palette::textPrimary);
        g.setFont (juce::FontOptions (9.6f, juce::Font::bold));
        g.drawText (juce::String (uiScalePercent (uiScale)) + "%",
                    sb.withTrimmedLeft (17).withTrimmedRight (2),
                    juce::Justification::centred);
    }

    // Global engine pill `KIT ●●●● MIXED ▾`: one dot per engine, lit when some voice uses it
    {
        const auto pb = globalEngineBtn.getBounds().toFloat();
        g.setColour (Palette::textMuted);
        g.setFont (juce::FontOptions (9.4f, juce::Font::bold));
        g.drawText ("KIT", pb.withTrimmedLeft (11.0f).withWidth (26.0f).toNearestInt(), juce::Justification::centredLeft, false);

        float dx = pb.getX() + 38.0f;
        for (int m = 0; m < kNumModels; ++m)
        {
            const bool used = kitEnginesNow.used[static_cast<std::size_t> (m)];
            const auto col = engineColour (static_cast<Model> (m));
            const juce::Rectangle<float> dot (dx, pb.getCentreY() - 3.5f, 7.0f, 7.0f);
            if (used)
            {
                g.setColour (col);
                g.fillEllipse (dot);
            }
            else
            {
                g.setColour (col.withAlpha (0.35f));
                g.drawEllipse (dot.reduced (0.5f), 1.0f);
            }
            dx += 11.0f;
        }

        g.setColour (kitEnginesNow.isMixed() ? Palette::textPrimary : engineColour (kitEnginesNow.first));
        g.setFont (juce::FontOptions (10.6f, juce::Font::bold));
        g.drawText (engineui::pillLabel (kitEnginesNow),
                    juce::Rectangle<float> (dx + 3.0f, pb.getY(), pb.getRight() - 20.0f - (dx + 3.0f), pb.getHeight()).toNearestInt(),
                    juce::Justification::centredLeft, false);
        icons::drawChevronDownSmall (g, pb.withLeft (pb.getRight() - 18.0f), Palette::textMuted);
    }

    drawGearIcon (g, settingsBtn.getBounds().toFloat(), Palette::textSecondary);

    if (activeViewMode == ViewMode::Kit)
    {
        if (! kitExpanded)
        {
            drawBankTabContent (g, bankABtn.getBounds(), "BANK A  1-8",
                                bankABtn.getToggleState(), false, kitBankAHasMute, kitBankAHasSolo);
            drawBankTabContent (g, bankBBtn.getBounds(), "BANK B  9-16",
                                bankBBtn.getToggleState(), false, kitBankBHasMute, kitBankBHasSolo);
        }

        // Expand / collapse button: the resize glyph, flipped when expanded, with "PADS" next to it
        {
            const auto eb = expandBtn.getBounds();
            const auto col = kitExpanded ? Palette::bgDeep : Palette::textSecondary;
            const juce::Rectangle<float> iconRect (static_cast<float> (eb.getX() + 5), static_cast<float> (eb.getY() + 4),
                                                   18.0f, static_cast<float> (eb.getHeight() - 8));
            if (kitExpanded)
            {
                juce::Graphics::ScopedSaveState state (g);
                g.addTransform (juce::AffineTransform::verticalFlip (static_cast<float> (eb.getCentreY()) * 2.0f));
                icons::drawUiScale (g, iconRect, col);
            }
            else
            {
                icons::drawUiScale (g, iconRect.withX (static_cast<float> (eb.getX()) + (eb.getWidth() - iconRect.getWidth()) * 0.5f), col);
            }
            if (kitExpanded)
            {
                g.setColour (col);
                g.setFont (juce::FontOptions (10.2f, juce::Font::bold));
                g.drawText ("PADS", eb.withTrimmedLeft (24).withTrimmedRight (4), juce::Justification::centred);
            }
        }

        if (scopeToggleBtn.isVisible())
        {
            const bool scopeOn = scopeToggleBtn.getToggleState();
            icons::drawOscilloscope (g, scopeToggleBtn.getBounds().toFloat().reduced (3.0f, 3.0f),
                                     scopeOn ? Palette::bgDeep : Palette::textSecondary);
        }

        const auto pb = voicePresetBtn.getBounds().toFloat();
        icons::drawVoicePreset (g, pb.withWidth (pb.getWidth() - 12.0f).reduced (3.0f, 3.0f), Palette::textSecondary);
        icons::drawChevronDownSmall (g, pb.withLeft (pb.getRight() - 14.0f), Palette::textMuted);

        const bool selLocked = voiceLockBtn.getToggleState();
        drawLockIcon (g, voiceLockBtn.getBounds().toFloat(),
                      selLocked ? Palette::bgDeep : Palette::textSecondary, selLocked);
        drawDiceIcon (g, voiceDiceBtn.getBounds().toFloat(),
                      Palette::accentCoral.withAlpha (voiceDiceBtn.isEnabled() ? 1.0f : 0.35f));
        const int outBus = processorRef.getParamBank().getOutputBus (selectedVoice);
        const bool outActive = (outBus <= 0) || processorRef.isOutputBusActiveInHost (outBus);
        const auto outIconCol = (outBus <= 0) ? Palette::accentCoral
                                              : (outActive ? Palette::ledGreen : Palette::ledAmber);
        icons::drawOutputRouting (g,
                                  { static_cast<float> (outputBusBtn.getX() + 10),
                                    static_cast<float> (outputBusBtn.getY() + 8),
                                    16.0f, 16.0f },
                                  outIconCol);

        // Activity LEDs of the SCULPT and SAMPLE tabs
        const auto drawTabLed = [&] (const juce::TextButton& tab, bool on, juce::Colour col)
        {
            const auto b = tab.getBounds();
            const float lx = static_cast<float> (b.getRight() - 10);
            const float ly = static_cast<float> (b.getCentreY()) - 2.4f;
            if (on)
            {
                g.setColour (tab.getToggleState() ? Palette::bgDeep.withAlpha (0.9f) : col);
                g.fillEllipse (lx, ly, 4.8f, 4.8f);
            }
            else
            {
                g.setColour (Palette::textMuted.withAlpha (0.85f));
                g.drawEllipse (lx + 0.4f, ly + 0.4f, 4.0f, 4.0f, 1.0f);
            }
        };
        if (sculptTabBtn.isVisible())
            drawTabLed (sculptTabBtn, sculptLedOn, Palette::accentCoral);
        drawTabLed (sampleTabBtn, sampleLedOn, Palette::accentCoral);
    }

    // Bottom Master Rack 3-tab labels + vector icons (BUSS | SPACE | MACRO)
    {
        const auto bb = masterBussTabBtn.getBounds();
        const bool bussOn = masterBussTabBtn.getToggleState();
        const auto bCol = bussOn ? Palette::bgDeep : Palette::textSecondary;
        icons::drawDrumBussIcon (g, { static_cast<float> (bb.getX() + 6), static_cast<float> (bb.getCentreY() - 6), 12.0f, 12.0f }, bCol);
        g.setColour (bussOn ? Palette::bgDeep : Palette::textPrimary);
        g.setFont (juce::FontOptions (9.4f, juce::Font::bold));
        g.drawText ("BUSS", bb.withTrimmedLeft (20).withTrimmedRight (4), juce::Justification::centredLeft);

        const auto sb = masterSpaceTabBtn.getBounds();
        const bool spaceOn = masterSpaceTabBtn.getToggleState();
        const auto sCol = spaceOn ? Palette::bgDeep : (roomBusHasActiveSend ? Palette::ledGreen : Palette::textSecondary);
        icons::drawSpaceRoomIcon (g, { static_cast<float> (sb.getX() + 6), static_cast<float> (sb.getCentreY() - 6), 12.0f, 12.0f }, sCol);
        g.setColour (spaceOn ? Palette::bgDeep : Palette::textPrimary);
        g.setFont (juce::FontOptions (9.4f, juce::Font::bold));
        g.drawText ("SPACE", sb.withTrimmedLeft (20).withTrimmedRight (12), juce::Justification::centredLeft);

        if (roomBusHasActiveSend)
        {
            const float lx = static_cast<float> (sb.getRight() - 9);
            const float ly = static_cast<float> (sb.getCentreY()) - 2.2f;
            g.setColour (spaceOn ? Palette::bgDeep.withAlpha (0.85f) : Palette::ledGreen);
            g.fillEllipse (lx, ly, 4.4f, 4.4f);
        }

        const auto mb = masterMacroTabBtn.getBounds();
        const bool macroOn = masterMacroTabBtn.getToggleState();
        const auto mCol = macroOn ? Palette::bgDeep : (macrosHaveOffset ? Palette::ledAmber : Palette::textSecondary);
        icons::drawMacroIcon (g, { static_cast<float> (mb.getX() + 6), static_cast<float> (mb.getCentreY() - 6), 12.0f, 12.0f }, mCol);
        g.setColour (macroOn ? Palette::bgDeep : Palette::textPrimary);
        g.setFont (juce::FontOptions (9.4f, juce::Font::bold));
        g.drawText ("MACRO", mb.withTrimmedLeft (20).withTrimmedRight (12), juce::Justification::centredLeft);

        if (macrosHaveOffset)
        {
            const float lx = static_cast<float> (mb.getRight() - 9);
            const float ly = static_cast<float> (mb.getCentreY()) - 2.2f;
            g.setColour (macroOn ? Palette::bgDeep.withAlpha (0.85f) : Palette::ledAmber);
            g.fillEllipse (lx, ly, 4.4f, 4.4f);
        }

        // MACRO page vector overlays: KEY selector + Reset button
        if (activeMasterRackTab == MasterRackTab::Macros)
        {
            const auto& bank = processorRef.getParamBank();
            const juce::String keyNote = formatKitKeyNote (
                bank.getVoiceModel (0),
                bank.getVoice (0, VoiceParam::Tune),
                bank.getMaster (MasterParam::MacroTune));

            const auto kb = masterKeySelectBtn.getBounds();
            icons::drawMusicKeyIcon (g, { static_cast<float> (kb.getX() + 6), static_cast<float> (kb.getCentreY() - 6), 12.0f, 12.0f },
                                     Palette::ledAmber);
            g.setColour (Palette::textPrimary);
            g.setFont (juce::FontOptions (10.2f, juce::Font::bold));
            g.drawText ("KEY " + keyNote, kb.withTrimmedLeft (19).withTrimmedRight (14), juce::Justification::centredLeft);
            icons::drawChevronDownSmall (g, { static_cast<float> (kb.getRight() - 15), static_cast<float> (kb.getY()), 12.0f, static_cast<float> (kb.getHeight()) },
                                         Palette::textMuted);

            icons::drawResetIcon (g, masterMacroResetBtn.getBounds().toFloat().reduced (3.0f),
                                  Palette::textSecondary.withAlpha (macrosHaveOffset ? 0.95f : 0.45f));
        }
    }
}

void RezaAudioProcessorEditor::layoutContent()
{
    auto area = contentView.getLocalBounds();

    // 1. Header bar (52 px)
    headerBounds = area.removeFromTop (52);
    {
        const int hY = headerBounds.getY() + 11;
        const int hH = 30;

        fileMenuBtn.setBounds (10, hY, 28, hH); // the menu at the left of the name, like Trado and Casal

        modePillBounds = { 180, hY, 124, hH };
        kitViewBtn.setBounds   (modePillBounds.getX() + 2,  hY + 2, 53, hH - 4);
        mixerViewBtn.setBounds (modePillBounds.getX() + 56, hY + 2, 66, hH - 4);

        const int rightMargin = 14;
        settingsBtn.setBounds (headerBounds.getRight() - rightMargin - 30, hY, 30, hH);
        scaleBtn.setBounds (settingsBtn.getX() - 6 - 52, hY, 52, hH);
        globalEngineBtn.setBounds (scaleBtn.getX() - 6 - 150, hY, 150, hH);

        const int extraW = std::max (0, headerBounds.getWidth() - 980);
        const int kitMenuW = std::min (250, 160 + extraW / 2);

        const int kitStartX = 312;
        prevKitBtn.setBounds (kitStartX, hY, 24, hH);
        kitMenuBtn.setBounds (prevKitBtn.getRight() + 3, hY, kitMenuW, hH);
        nextKitBtn.setBounds (kitMenuBtn.getRight() + 3, hY, 24, hH);

        kitDiceBtn.setBounds (nextKitBtn.getRight() + 7, hY, 28, hH);
        undoBtn.setBounds    (kitDiceBtn.getRight() + 4, hY, 28, hH);
        redoBtn.setBounds    (undoBtn.getRight() + 4,    hY, 28, hH);

        abPillBounds = { redoBtn.getRight() + 7, hY, 84, hH };
        abSlotABtn.setBounds (abPillBounds.getX() + 2,     hY + 2, 26, hH - 4);
        abSlotBBtn.setBounds (abSlotABtn.getRight() + 2,   hY + 2, 26, hH - 4);
        abCopyBtn.setBounds  (abSlotBBtn.getRight() + 2,   hY + 2, 24, hH - 4);
    }

    auto body = area.reduced (14, 12);

    // 2. Bottom Master Rack (94 px): [DRUM BUSS | SPACE] tabs + page knobs + always-visible Output / CLIP / Meter
    masterPanelBounds = body.removeFromBottom (94);
    body.removeFromBottom (10);
    {
        auto mInner = masterPanelBounds.reduced (20, 8);

        // Left vertical 3-tab selector well (88 px: BUSS | SPACE | MACRO)
        masterTabWellBounds = mInner.removeFromLeft (88).reduced (0, 2);
        {
            auto tw = masterTabWellBounds.reduced (3, 3);
            const int tabH = (tw.getHeight() - 4) / 3;
            masterBussTabBtn.setBounds  (tw.removeFromTop (tabH));
            tw.removeFromTop (2);
            masterSpaceTabBtn.setBounds (tw.removeFromTop (tabH));
            tw.removeFromTop (2);
            masterMacroTabBtn.setBounds (tw);
        }
        mInner.removeFromLeft (10);

        // Always-visible right master section: Meter + CLIP + Output
        auto meterArea = mInner.removeFromRight (160);
        masterMeter.setBounds (meterArea.reduced (2, 5));

        mInner.removeFromRight (8);
        auto clipArea = mInner.removeFromRight (52);
        masterClipBtn.setBounds (clipArea.withSizeKeepingCentre (50, 28));

        mInner.removeFromRight (6);
        masterOutputKnob->setBounds (mInner.removeFromRight (74).reduced (1, 0));
        mInner.removeFromRight (12);

        // Page 1 (DRUM BUSS): 6 knobs + 52 px Drive Mode vertical stack (SOFT / CRUNCH / HARD)
        {
            const int modeStackW = 52;
            const int knobW = std::min (86, (mInner.getWidth() - modeStackW - 4) / 6);
            const int totalKnobsW = knobW * 6 + modeStackW + 4;
            auto knobsRow = mInner.withSizeKeepingCentre (std::min (mInner.getWidth(), totalKnobsW), mInner.getHeight());

            masterGlueKnob->setBounds       (knobsRow.removeFromLeft (knobW).reduced (1, 0));
            masterDriveKnob->setBounds      (knobsRow.removeFromLeft (knobW).reduced (1, 0));

            auto modeCol = knobsRow.removeFromLeft (modeStackW).reduced (2, 8);
            const int modeBtnH = (modeCol.getHeight() - 4) / 3;
            for (int m = 0; m < kNumMasterDriveModes; ++m)
            {
                masterDriveModeBtns[static_cast<std::size_t> (m)].setBounds (
                    modeCol.getX(), modeCol.getY() + m * (modeBtnH + 2), modeCol.getWidth(), modeBtnH);
            }
            knobsRow.removeFromLeft (4);

            masterTransientsKnob->setBounds (knobsRow.removeFromLeft (knobW).reduced (1, 0));
            masterBoomKnob->setBounds       (knobsRow.removeFromLeft (knobW).reduced (1, 0));
            masterTiltKnob->setBounds       (knobsRow.removeFromLeft (knobW).reduced (1, 0));
            masterMixKnob->setBounds        (knobsRow.reduced (1, 0));
        }

        // Page 2 (SPACE): 5 Room knobs (Size, Damp, HPF, Return, Duck) | divider | Snare Buzz
        {
            const int divGap = 18;
            const int knobW = std::min (92, (mInner.getWidth() - divGap) / 6);
            const int totalW = knobW * 6 + divGap;
            auto spaceRow = mInner.withSizeKeepingCentre (std::min (mInner.getWidth(), totalW), mInner.getHeight());

            masterRoomSizeKnob->setBounds   (spaceRow.removeFromLeft (knobW).reduced (1, 0));
            masterRoomDampKnob->setBounds   (spaceRow.removeFromLeft (knobW).reduced (1, 0));
            masterRoomHpfKnob->setBounds    (spaceRow.removeFromLeft (knobW).reduced (1, 0));
            masterRoomReturnKnob->setBounds (spaceRow.removeFromLeft (knobW).reduced (1, 0));
            masterRoomDuckKnob->setBounds   (spaceRow.removeFromLeft (knobW).reduced (1, 0));

            auto divArea = spaceRow.removeFromLeft (divGap);
            masterSpaceDividerX = divArea.getCentreX();

            masterSnareBuzzKnob->setBounds  (spaceRow.reduced (1, 0));
        }

        // Page 3 (MACRO): Decay, Tone, Punch | divider | Kit Tune + [KEY C-B / TONAL|ALL] + Reset
        {
            const int divGap = 14;
            const int keyColW = 94;
            const int resetW = 28;
            const int gapsW = divGap + 8 + 6;
            const int knobW = std::min (88, (mInner.getWidth() - keyColW - resetW - gapsW) / 4);
            const int totalW = knobW * 4 + keyColW + resetW + gapsW;
            auto macroRow = mInner.withSizeKeepingCentre (std::min (mInner.getWidth(), totalW), mInner.getHeight());

            masterMacroDecayKnob->setBounds (macroRow.removeFromLeft (knobW).reduced (1, 0));
            masterMacroToneKnob->setBounds  (macroRow.removeFromLeft (knobW).reduced (1, 0));
            masterMacroPunchKnob->setBounds (macroRow.removeFromLeft (knobW).reduced (1, 0));

            auto divArea = macroRow.removeFromLeft (divGap);
            masterMacroDividerX = divArea.getCentreX();

            masterMacroTuneKnob->setBounds  (macroRow.removeFromLeft (knobW).reduced (1, 0));
            macroRow.removeFromLeft (8);

            auto keyCol = macroRow.removeFromLeft (keyColW).reduced (0, 12);
            masterKeySelectBtn.setBounds (keyCol.removeFromTop (24));
            keyCol.removeFromTop (6);
            const int halfW = (keyCol.getWidth() - 3) / 2;
            masterTuneScopeTonalBtn.setBounds (keyCol.removeFromLeft (halfW));
            keyCol.removeFromLeft (3);
            masterTuneScopeAllBtn.setBounds (keyCol);

            macroRow.removeFromLeft (6);
            masterMacroResetBtn.setBounds (macroRow.withSizeKeepingCentre (26, 26));
        }
    }

    // 3. Full-width MIXER console bounds (shares middle body)
    mixerConsoleBounds = body;
    if (mixerConsoleView != nullptr)
        mixerConsoleView->setBounds (mixerConsoleBounds);

    // 4. Split middle body for KIT mode: 52 % pads (4x2) | 48 % voice editor; expanded: 16-voice rail | editor
    if (kitExpanded)
    {
        const int railW = std::clamp ((body.getWidth() * 22) / 100, 196, 260);
        padsPanelBounds = body.removeFromLeft (railW);
        if (kitRail != nullptr)
            kitRail->setBounds (padsPanelBounds);
    }
    else
    {
        padsPanelBounds = body.removeFromLeft ((body.getWidth() * 52) / 100 - 6);
    }
    body.removeFromLeft (12);
    editorPanelBounds = body;

    // 3a. Bank A / B Switcher + Global Humanize Pill + 4x2 Pad Matrix (normal view only)
    if (! kitExpanded)
    {
        auto leftArea = padsPanelBounds;
        bankBarBounds = leftArea.removeFromTop (28);
        leftArea.removeFromTop (8);

        bankABtn.setBounds (bankBarBounds.getX(), bankBarBounds.getY(), 112, 26);
        bankBBtn.setBounds (bankABtn.getRight() + 6, bankBarBounds.getY(), 112, 26);
        if (masterHumanizePill != nullptr)
            masterHumanizePill->setBounds (bankBarBounds.getRight() - 154, bankBarBounds.getY(), 154, 26);

        const int cols = 4;
        const int rows = 2;
        const int gap = 10;
        const int cardW = (leftArea.getWidth() - gap * (cols - 1)) / cols;
        const int cardH = (leftArea.getHeight() - gap * (rows - 1)) / rows;

        for (int v = 0; v < kVoicesPerBank; ++v)
        {
            const int r = v / cols;
            const int c = v % cols;
            padCards[static_cast<std::size_t> (v)]->setBounds (
                leftArea.getX() + c * (cardW + gap),
                leftArea.getY() + r * (cardH + gap),
                cardW, cardH);
        }
    }

    // 3b. Active Voice Editor
    {
        auto ed = editorPanelBounds.reduced (14, 12);

        voiceHeaderBounds = ed.removeFromTop (38);
        auto headerRight = voiceHeaderBounds;
        expandBtn.setBounds (headerRight.removeFromRight (kitExpanded ? 78 : 28).withSizeKeepingCentre (kitExpanded ? 78 : 28, 28));
        headerRight.removeFromRight (6);
        voiceEngineSel.setBounds (headerRight.getRight() - synui::kSelectorWidth, voiceHeaderBounds.getY() + 4, synui::kSelectorWidth, 28);

        ed.removeFromTop (6);
        auto tabRow = ed.removeFromTop (24);
        engineTabBtn.setBounds (tabRow.removeFromLeft (62));
        tabRow.removeFromLeft (3);
        if (! kitExpanded) // expanded: SCULPT is always on screen, so its tab is hidden
        {
            sculptTabBtn.setBounds (tabRow.removeFromLeft (70));
            tabRow.removeFromLeft (3);
        }
        sampleTabBtn.setBounds (tabRow.removeFromLeft (70));
        tabRow.removeFromLeft (4);
        scopeToggleBtn.setBounds (tabRow.removeFromLeft (26));
        voiceDiceBtn.setBounds  (tabRow.removeFromRight (26));
        tabRow.removeFromRight (4);
        voiceLockBtn.setBounds  (tabRow.removeFromRight (26));
        tabRow.removeFromRight (4);
        voicePresetBtn.setBounds (tabRow.removeFromRight (38));
        tabRow.removeFromRight (4);
        voiceDragExportBtn.setBounds (tabRow.removeFromRight (28));
        tabRow.removeFromRight (4);

        ed.removeFromTop (6);
        mixerFooterBounds = ed.removeFromBottom (74);
        ed.removeFromBottom (6);

        // Normal: ENGINE, SCULPT and SAMPLE share the tab area. Expanded: ENGINE or SAMPLE on the left, SCULPT on the
        // right (same panels, only placed differently).
        editorContentBounds = ed;
        if (kitExpanded)
        {
            auto content = editorContentBounds;
            const int leftColW = std::max (270, (content.getWidth() * 38) / 100);
            const auto leftCol = content.removeFromLeft (leftColW);
            content.removeFromLeft (10);
            enginePanel->setBounds (leftCol);
            samplePanel->setBounds (leftCol);
            sculptPanel->setBounds (content);
        }
        else
        {
            enginePanel->setBounds (editorContentBounds);
            sculptPanel->setBounds (editorContentBounds);
            samplePanel->setBounds (editorContentBounds);
        }

        // Footer: VOL, PAN, ROOM, OUT (expanded: the Sample Layer summary on the left, the same knobs on the right)
        auto foot = mixerFooterBounds.reduced (0, 2);
        if (kitExpanded)
        {
            outputBusBtn.setBounds (foot.removeFromRight (176).withSizeKeepingCentre (176, 32));
            foot.removeFromRight (8);
            auto knobsArea = foot.removeFromRight (72 * 3);
            volKnob->setBounds      (knobsArea.removeFromLeft (72));
            panKnob->setBounds      (knobsArea.removeFromLeft (72));
            roomSendKnob->setBounds (knobsArea.removeFromLeft (72));
            foot.removeFromRight (12);
            sampleSummaryBounds = foot.withSizeKeepingCentre (foot.getWidth(), 46);
            sampleSummaryHit.setBounds (sampleSummaryBounds);
        }
        else
        {
            sampleSummaryBounds = {};
            volKnob->setBounds      (foot.removeFromLeft (72));
            panKnob->setBounds      (foot.removeFromLeft (72));
            roomSendKnob->setBounds (foot.removeFromLeft (72));
            foot.removeFromLeft (8);
            outputBusBtn.setBounds  (foot.withSizeKeepingCentre (foot.getWidth(), 32));
        }
    }

    if (presetBrowserOverlay != nullptr)
        presetBrowserOverlay->setBounds (contentView.getLocalBounds());
    if (settingsOverlay != nullptr)
        settingsOverlay->setBounds (contentView.getLocalBounds());
}
