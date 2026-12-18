#pragma once

#include <JuceHeader.h>
#include "RezaTheme.h"
#include "RezaWidgets.h"
#include "../RezaParams.h"
#include "../dsp/ChannelEq.h"

#include <array>
#include <functional>
#include <memory>

class RezaAudioProcessor;

namespace reza::ui
{

/**
 * Compact bipolar horizontal PAN slider tailored to 2x8 MIX cells.
 */
class StripPanDial final : public juce::Component,
                           public juce::SettableTooltipClient
{
public:
    StripPanDial();

    void setValue (float newPanPct, bool notify = false);
    float getValue() const noexcept { return value; }
    void setAccentColour (juce::Colour c);
    void setDimmed (bool shouldDim);

    std::function<void (float)> onValueChange;
    std::function<void()> onDragStart;
    std::function<void()> onDragEnd;

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override;
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override  { hovered = false; repaint(); }

private:
    float value = 0.0f;
    bool dimmed = false;
    bool hovered = false;
    bool dragging = false;
    float dragStartVal = 0.0f;
    float dragStartX = 0.0f;
    juce::Colour accentColour = Palette::accentCoral;
};

/**
 * Vertical volume fader (-60..+6 dB with perceptual taper) and integrated peak meter.
 */
class StripVolFader final : public juce::Component,
                            public juce::SettableTooltipClient
{
public:
    StripVolFader();

    void setValueDb (float db, bool notify = false);
    float getValueDb() const noexcept { return valueDb; }
    void setPeakLevel (float peakLinear);
    /** ChannelComp gain reduction (dB, >= 0), drawn as a thin bar hanging from the top beside the meter. */
    void setGainReductionDb (float grDb);
    void setAccentColour (juce::Colour c);
    void setSelected (bool isSelected);
    void setDimmed (bool shouldDim);

    std::function<void (float)> onValueChange;
    std::function<void()> onDragStart;
    std::function<void()> onDragEnd;

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override;
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override  { hovered = false; repaint(); }

private:
    static float dbToNorm (float db) noexcept;
    static float normToDb (float norm) noexcept;
    void getTrackGeometry (float& trackTop, float& trackBot, float& trackCx) const noexcept;

    float valueDb = 0.0f;
    float smoothPeak = 0.0f;
    float smoothGrDb = 0.0f;
    bool selected = false;
    bool dimmed = false;
    bool hovered = false;
    bool dragging = false;
    float dragStartNorm = 0.0f;
    float dragStartY = 0.0f;
    juce::Colour accentColour = Palette::accentCoral;
};

/**
 * Live Channel EQ curve (TPT SVF response, log 20 Hz..20 kHz, +-15 dB) with the four band handles.
 */
class EqCurveView final : public juce::Component
{
public:
    void setSettings (const reza::dsp::ChannelEqSettings& newSettings, bool isActive, juce::Colour accent);
    void paint (juce::Graphics& g) override;

private:
    float hzToX (float hz, juce::Rectangle<float> area) const noexcept;
    float dbToY (float db, juce::Rectangle<float> area) const noexcept;

    reza::dsp::ChannelEqSettings settings;
    bool active = false;
    juce::Colour accentColour { 0xff5ab4ff };
};

/**
 * Thin vertical gain-reduction bar (0..12 dB hanging from the top) with its dB readout underneath.
 */
class GrMeterBar final : public juce::Component,
                         public juce::SettableTooltipClient
{
public:
    void setGainReductionDb (float grDb);
    void paint (juce::Graphics& g) override;

private:
    float smoothGrDb = 0.0f;
    float holdGrDb = 0.0f;
};

/**
 * Round power button of an insert block. It is not a parameter: the owner decides what on/off does.
 */
class BlockPowerButton final : public juce::Component,
                               public juce::SettableTooltipClient
{
public:
    void setOn (bool shouldBeOn, juce::Colour accent);
    std::function<void()> onClick;

    void paint (juce::Graphics& g) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override  { hovered = false; repaint(); }

private:
    bool on = false;
    bool hovered = false;
    juce::Colour accentColour = Palette::accentCoral;
};

/**
 * Two-way text segment (PUNCH | FAST) bound to the Comp mode choice.
 */
class TwoWaySegment final : public juce::Component,
                            public juce::SettableTooltipClient
{
public:
    TwoWaySegment (juce::String leftText, juce::String rightText);
    void setSecondSelected (bool second, juce::Colour accent);
    std::function<void (bool second)> onChange;

    void paint (juce::Graphics& g) override;
    void mouseUp (const juce::MouseEvent& e) override;

private:
    juce::String left, right;
    bool secondOn = false;
    juce::Colour accentColour = Palette::accentCoral;
};

/**
 * One of the 16 cells in the 2x8 MIX overview grid (~114x205 px at 980x640).
 */
class MixGridCell final : public juce::Component
{
public:
    MixGridCell (int voiceIdx, RezaAudioProcessor& processor);

    void setActiveDragParamPtr (int* dragParamPtr) noexcept { activeDragParamPtr = dragParamPtr; }
    void syncState (bool isSelected, bool anySoloActive, float peakLevel, float gainReductionDb);

    std::function<void (int voiceIndex)> onSelectVoice;
    std::function<void (int voiceIndex, float vel01)> onAuditionVoice;
    std::function<void (int voiceIndex)> onOpenChannelStrip;
    std::function<void()> onStateChanged;

    void paint (juce::Graphics& g) override;
    void paintOverChildren (juce::Graphics& g) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override  { hovered = false; repaint(); }

private:
    int voiceIndex = 0;
    RezaAudioProcessor& processorRef;
    int* activeDragParamPtr = nullptr;

    bool selected = false;
    bool hovered = false;
    bool isMuted = false;
    bool isSoloed = false;
    bool isDimmed = false;
    float currentPeak = 0.0f;
    float hitFlash = 0.0f;
    float currentVolDb = 0.0f;
    float currentRoomSendPct = 0.0f;
    bool eqOn = false;
    bool compOn = false;
    reza::Model currentModel = reza::Model::MClub;
    int currentOutBus = 0;
    bool dawBusActive = true;

    juce::TextButton openStripBtn;
    StripVolFader volFader;
    StripPanDial panDial;
    juce::TextButton eqIndBtn;
    juce::TextButton cmpIndBtn;
    juce::TextButton roomIndBtn;
    juce::TextButton muteBtn { "M" };
    juce::TextButton soloBtn { "S" };
    juce::TextButton outBtn;

    juce::Rectangle<int> headerArea;
    juce::Rectangle<int> chipArea;
    juce::Rectangle<int> dbPillArea;
};

/**
 * Compact voice selector card of the 16-voice rail (CHANNEL STRIP): name, engine plate, hit flash.
 * M/S live in the strip header; the card only selects and auditions.
 */
class VoiceSelectorCard final : public juce::Component
{
public:
    VoiceSelectorCard (int voiceIdx, RezaAudioProcessor& processor);

    void syncState (bool isSelected, bool anySoloActive, float peakLevel);

    std::function<void (int voiceIndex)> onSelectAndAudition;

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override  { hovered = false; repaint(); }

private:
    int voiceIndex = 0;
    RezaAudioProcessor& processorRef;

    bool selected = false;
    bool hovered = false;
    bool isDimmed = false;
    float hitFlash = 0.0f;
    reza::Model currentModel = reza::Model::MClub;
};

/**
 * The 16-voice rail: BANK A (1-8) and BANK B (9-16) columns of VoiceSelectorCards on a backdrop. Shared by the
 * CHANNEL STRIP view and the expanded KIT view; it owns no controls, only selects and auditions.
 */
class VoiceRail final : public juce::Component
{
public:
    explicit VoiceRail (RezaAudioProcessor& processor);

    /** Selects the voice and auditions it (mouse down on a card). */
    std::function<void (int voiceIndex)> onSelectAndAudition;

    void syncState (int selectedVoice, bool anySoloActive, const std::array<float, kNumVoices>& voicePeaks);

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    std::array<std::unique_ptr<VoiceSelectorCard>, kNumVoices> cards;
    juce::Rectangle<int> headerBounds;
};

/**
 * Channel strip of the selected voice. Top: CHANNEL EQ (live curve + 5 knobs) and CHANNEL COMP
 * (PUNCH | FAST, 3 knobs, GR bar), each with a power button that is not a parameter. Bottom: DJ FILTER (pre-EQ),
 * ROOM SEND (post-fader) and OUTPUT & METER. Signal order: Filter -> EQ -> Comp -> Volume -> Pan -> Room Send / Out.
 */
class ChannelStripPanel final : public juce::Component
{
public:
    explicit ChannelStripPanel (RezaAudioProcessor& processor);

    void setActiveDragParamPtr (int* dragParamPtr) noexcept { activeDragParamPtr = dragParamPtr; }
    void setVoiceIndex (int voiceIdx);
    int getVoiceIndex() const noexcept { return voiceIndex; }
    void syncState (int selectedVoice,
                    const std::array<float, kNumVoices>& voicePeaks,
                    const std::array<float, kNumVoices>& voiceGainReductionDb);

    std::function<void (int voiceIndex)> onSelectVoice;
    std::function<void (int voiceIndex, float vel01)> onAuditionVoice;
    std::function<void()> onStateChanged;
    std::function<void()> onOpenSpaceRack;

    void paint (juce::Graphics& g) override;
    void paintOverChildren (juce::Graphics& g) override;
    void resized() override;

private:
    /** Values a power button took away, kept while the editor is open so turning it on restores them. */
    struct BlockMemory
    {
        bool valid = false;
        std::array<float, 5> values {};
    };

    void bindKnobToVoiceParam (RotaryKnob& knob, VoiceParam param, const char* undoLabel);
    void refreshKnobAccentAndFormatters();
    void toggleEqPower();
    void toggleCompPower();
    void setCompMode (bool fast);

    RezaAudioProcessor& processorRef;
    int* activeDragParamPtr = nullptr;
    int voiceIndex = 0;

    bool isMuted = false;
    bool isSoloed = false;
    bool isDimmed = false;
    bool eqIsOn = false;
    bool compIsOn = false;
    bool compFast = false;
    reza::Model currentModel = reza::Model::MClub;
    float smoothPeak = 0.0f;
    float peakHoldDb = -60.0f;
    float hitFlash = 0.0f;
    int currentOutBus = 0;
    bool dawBusActive = true;

    juce::TextButton prevVoiceBtn;
    juce::TextButton nextVoiceBtn;
    juce::TextButton auditionBtn;
    juce::TextButton muteBtn { "M" };
    juce::TextButton soloBtn { "S" };
    juce::TextButton headerOutBtn;

    std::unique_ptr<RotaryKnob> filterKnob;
    std::unique_ptr<RotaryKnob> panKnob;
    std::unique_ptr<RotaryKnob> levelKnob;
    std::unique_ptr<RotaryKnob> roomSendKnob;
    juce::TextButton openSpaceRackBtn;

    std::unique_ptr<RotaryKnob> eqHpfKnob;
    std::unique_ptr<RotaryKnob> eqLowKnob;
    std::unique_ptr<RotaryKnob> eqMidKnob;
    std::unique_ptr<RotaryKnob> eqMidFreqKnob;
    std::unique_ptr<RotaryKnob> eqHighKnob;
    std::unique_ptr<RotaryKnob> compThreshKnob;
    std::unique_ptr<RotaryKnob> compRatioKnob;
    std::unique_ptr<RotaryKnob> compMakeupKnob;

    EqCurveView eqCurve;
    GrMeterBar grBar;
    BlockPowerButton eqPowerBtn;
    BlockPowerButton compPowerBtn;
    TwoWaySegment compModeSegment { "PUNCH", "FAST" };

    // Per voice, tied to the kit they were taken from (a different kit drops them).
    std::array<BlockMemory, kNumVoices> eqMemory {};
    std::array<BlockMemory, kNumVoices> compMemory {};
    juce::String memoryKitName;

    juce::Rectangle<int> stripHeaderBounds;
    juce::Rectangle<int> eqModuleBounds;
    juce::Rectangle<int> compModuleBounds;
    juce::Rectangle<int> eqCurveBounds;
    juce::Rectangle<int> compFooterBounds;
    juce::Rectangle<int> filterModuleBounds;
    juce::Rectangle<int> roomModuleBounds;
    juce::Rectangle<int> outModuleBounds;
    juce::Rectangle<int> meterBarBounds;
    juce::Rectangle<int> preBussPillBounds;
};

/**
 * Full-width MIXER console with two switchable sub-views:
 *   1. 2x8 MIX (default): all 16 voices at once in 2 rows x 8 wide cells
 *   2. CHANNEL STRIP: 16-voice selector on the left + large modular strip on the right
 * Keeps the header bar and bottom DRUM BUSS fixed at 980x640 while scaling cleanly on resize/HiDPI.
 */
class MixerConsoleView final : public juce::Component
{
public:
    enum class SubView
    {
        Grid2x8 = 0,
        ChannelStrip = 1
    };

    explicit MixerConsoleView (RezaAudioProcessor& processor);

    void setActiveDragParamPtr (int* dragParamPtr) noexcept;
    void setSubView (SubView view, bool notify = false);
    SubView getSubView() const noexcept { return activeSubView; }
    void syncState (int selectedVoice,
                    const std::array<float, kNumVoices>& voicePeaks,
                    const std::array<float, kNumVoices>& voiceGainReductionDb);

    std::function<void (int voiceIndex)> onSelectVoice;
    std::function<void (int voiceIndex, float vel01)> onAuditionVoice;
    std::function<void()> onStateChanged;
    std::function<void()> onOpenSpaceRack;
    std::function<void (SubView)> onSubViewChanged;

    void paint (juce::Graphics& g) override;
    void paintOverChildren (juce::Graphics& g) override;
    void resized() override;

private:
    void updateSubViewVisibility();
    void routeAllToMain();
    void routeAllDirect1To1();
    void resetAllMixerChannels();

    RezaAudioProcessor& processorRef;
    SubView activeSubView = SubView::Grid2x8;
    int lastSelectedVoice = 0;

    juce::TextButton gridSubViewBtn;
    juce::TextButton stripSubViewBtn;
    juce::TextButton allMainBtn;
    juce::TextButton allDirectBtn;
    juce::TextButton resetMixerBtn;

    std::array<std::unique_ptr<MixGridCell>, kNumVoices> gridCells;
    std::unique_ptr<VoiceRail> voiceRail;
    std::unique_ptr<ChannelStripPanel> channelStripPanel;

    juce::Rectangle<int> topBarBounds;
    juce::Rectangle<int> subViewPillBounds;
    juce::Rectangle<int> bodyBounds;
    juce::Rectangle<int> selectorPaneBounds;
    juce::Rectangle<int> stripPaneBounds;
};

} // namespace reza::ui
