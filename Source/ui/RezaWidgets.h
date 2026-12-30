#pragma once

#include <JuceHeader.h>
#include "RezaTheme.h"
#include "../RezaNumericParser.h"
#include "../dsp/SampleLayer.h"

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace reza::ui
{

/**
 * Opens a lightweight inline numeric entry popover anchored near `anchor` inside the editor surface.
 * Supports Enter to apply, Esc / click-outside to cancel, unit parsing, clamping, and Undo/Redo integration.
 */
void showNumericEntryPopup (juce::Component& anchor,
                            const reza::NumericParamSpec& spec,
                            float currentValue,
                            juce::Colour accentColour,
                            std::function<void (float)> onCommit);

/** What a knob shows about its MIDI CC: learn state, badge, flash and the live CC arc. */
struct CcKnobState
{
    int cc = -1;            // >= 0: assigned, shows the CCnn badge under the label
    bool learning = false;  // LEARN... replaces the readout, pulsing border
    bool flash = false;     // the badge lights up (~150 ms after each CC)
    bool live = false;      // a CC override holds the value: thin coral arc with `liveValue`
    float liveValue = 0.0f; // in the knob's own units

    bool operator== (const CcKnobState& o) const noexcept
    {
        return cc == o.cc && learning == o.learning && flash == o.flash && live == o.live
            && (! live || liveValue == o.liveValue);
    }
};

/**
 * Hardware-style rotary knob with luminous arc (unipolar or bipolar),
 * double-click reset, Shift fine-adjustment, mouse wheel, and host gesture callbacks.
 */
class RotaryKnob final : public juce::Component,
                         public juce::SettableTooltipClient
{
public:
    RotaryKnob (juce::String labelText,
                float minVal,
                float maxVal,
                float defaultVal,
                bool isBipolar = false,
                bool isCompact = false);

    void setValue (float newValue, bool notify = false);
    float getValue() const noexcept { return value; }
    float getDefaultValue() const noexcept { return defaultValue; }

    void setAccentColour (juce::Colour c);
    void setValueFormatter (std::function<juce::String (float)> fn);
    void setLabel (const juce::String& newLabel);
    void setNumericUnitKind (reza::NumericUnitKind kind) noexcept { unitKind = kind; }
    /** Exponential travel (for Hz ranges, minVal > 0): equal turns are equal frequency ratios. */
    void setLogTaper (bool shouldUseLog) noexcept { logTaper = shouldUseLog && minValue > 0.0f; }
    /**
     * Inline micro-bar pill: the same control drawn as a 25 px pill (short name left, value right, thin progress
     * bar along the bottom edge, accent when off its default) that drags horizontally. Drag, double click, wheel,
     * numeric entry and MIDI Learn are the knob's own.
     */
    void setPillMode (bool shouldBePill) { pill = shouldBePill; repaint(); }
    void setPillText (const juce::String& shortName) { if (pillText != shortName) { pillText = shortName; repaint(); } }
    /**
     * Mini dial of the Synth Deck: the dial cap has a fixed radius (13-14 px) and the CC badge strip is left
     * out (an assigned CC tints the label instead), so the knob fits a 40 px high cell between label and read-out.
     */
    void setMiniCap (float capRadius) { miniCap = capRadius; repaint(); }
    /** Colour dots (BODY violet, NOISE cyan) drawn before the label; transparent = none. */
    void setLabelDots (juce::Colour first, juce::Colour second = juce::Colours::transparentBlack)
    {
        dotA = first;
        dotB = second;
        repaint();
    }
    /**
     * BODY <-> NOISE fader: the same control drawn as a vertical fader (0 = body at the top, normal view)
     * or a thin horizontal bar (body left, expanded view). Drag follows the pointer; double click, wheel, numeric entry
     * and MIDI Learn are the knob's own.
     */
    enum class FaderStyle { None, Vertical, Horizontal };
    void setFaderStyle (FaderStyle style) { fader = style; repaint(); }

    std::function<void (float)> onValueChange;
    std::function<void()> onDragStart;
    std::function<void()> onDragEnd;
    std::function<void (bool)> onHoverChange;

    /** Set by assignable knobs: the right click opens this menu (the editor builds it) instead of the numeric entry. */
    std::function<void()> onContextMenu;
    /** Esc while this knob waits for a CC. */
    std::function<void()> onLearnCancel;

    /** An assignable knob always keeps the strip of the CCnn pill under its label, so the dial never jumps. */
    void setCcAssignable (bool shouldBeAssignable) { ccAssignable = shouldBeAssignable; repaint(); }
    /** Draws the CCnn pill beside the dial instead of reserving a strip under the label, so the dial gets that height. */
    void setCcBadgeAside (bool shouldBeAside) { ccBadgeAside = shouldBeAside; repaint(); }

    /** Message thread. Repaints only when something changed (always while learning, for the pulse). */
    void setCcState (const CcKnobState& s);
    const CcKnobState& getCcState() const noexcept { return ccState; }
    /** The numeric entry popup (right-click menu item "Enter value..."). */
    void showNumericEntry() { openNumericEntry(); }

    void paint (juce::Graphics& g) override;
    bool keyPressed (const juce::KeyPress& key) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override;
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

private:
    void openNumericEntry();
    void paintPill (juce::Graphics& g);
    void paintFader (juce::Graphics& g);
    float valueToNorm (float v) const noexcept;
    float normToValue (float n) const noexcept;

    juce::String label;
    float minValue = 0.0f;
    float maxValue = 100.0f;
    float defaultValue = 50.0f;
    float value = 50.0f;
    bool bipolar = false;
    bool compact = false;
    bool logTaper = false;
    bool pill = false;
    float miniCap = 0.0f;
    juce::Colour dotA = juce::Colours::transparentBlack;
    juce::Colour dotB = juce::Colours::transparentBlack;
    FaderStyle fader = FaderStyle::None;
    juce::String pillText;
    reza::NumericUnitKind unitKind = reza::NumericUnitKind::Percent;
    CcKnobState ccState;
    bool ccAssignable = false;
    bool ccBadgeAside = false;

    juce::Colour accentColour = Palette::accentCoral;
    std::function<juce::String (float)> formatter;

    bool dragging = false;
    bool hovered = false;
    float dragStartNorm = 0.0f;
    float dragStartY = 0.0f;
    float dragStartX = 0.0f;
};

/**
 * Recessed oscilloscope-style envelope & hit contour display for the active voice.
 */
class EnvelopePreview final : public juce::Component
{
public:
    void updateParameters (int voiceIdx,
                           reza::Model m,
                           float tuneSt,
                           float decayPct,
                           float tonePct,
                           float punchPct,
                           float drivePct,
                           float filterPct,
                           float activityLevel);

    void updateSampleLayer (std::shared_ptr<const reza::dsp::SampleBuffer> buf,
                            float mixPct,
                            float startPct,
                            float decayPct,
                            bool sampleMode,
                            bool dragHover = false,
                            bool reverse = false,
                            bool phaseInvert = false,
                            bool chromatic = false,
                            int chromaticRangeSt = 12);

    void setScopeEnabled (bool shouldEnable);
    bool isScopeEnabled() const noexcept { return scopeEnabled; }
    void updateScopeSamples (const float* samples, std::size_t count);

    void paint (juce::Graphics& g) override;

private:
    void rebuildWaveformCache();

    int voiceIndex = 0;
    reza::Model model = reza::Model::MClub;
    float tune = 0.0f;
    float decay = 50.0f;
    float tone = 50.0f;
    float punch = 50.0f;
    float drive = 0.0f;
    float filter = 0.0f;
    float activity = 0.0f;

    std::shared_ptr<const reza::dsp::SampleBuffer> sampleBuf;
    std::vector<float> waveMin;
    std::vector<float> waveMax;
    float sampleMix = 0.0f;
    float sampleStart = 0.0f;
    float sampleDecay = 80.0f;
    bool inSampleMode = false;
    bool isDragHover = false;
    bool sampleReverse = false;
    bool samplePhaseInvert = false;
    bool sampleChromatic = false;
    int sampleChromaticRange = 12;

    static constexpr std::size_t kScopeBufferSamples = 1024;
    static constexpr std::size_t kScopeDisplaySamples = 512;
    std::array<float, kScopeBufferSamples> scopeSamples {};
    bool scopeEnabled = true;
    float scopeAlpha = 0.0f;
    float scopePeak = 0.0f;
};

/**
 * Stereo L/R peak meter + Gain Reduction readout bar for the Master Bus Rack.
 */
class MasterMeterWidget final : public juce::Component
{
public:
    void setLevels (float peakL, float peakR, float gainReductionDb);
    void paint (juce::Graphics& g) override;

private:
    float smoothL = 0.0f;
    float smoothR = 0.0f;
    float smoothGrDb = 0.0f;
};

/**
 * Tactile 4x2 hardware pad module representing one of the 8 visible drum voices
 * (parameterized by voiceIndex so Bank A/B switching reuses the same 4x2 grid).
 */
class VoicePadCard final : public juce::Component,
                           public juce::SettableTooltipClient
{
public:
    explicit VoicePadCard (int voiceIdx);

    void setVoiceIndex (int newVoiceIdx)
    {
        const int clamped = std::clamp (newVoiceIdx, 0, kNumVoices - 1);
        if (voiceIndex != clamped)
        {
            voiceIndex = clamped;
            repaint();
        }
    }
    int getVoiceIndex() const noexcept { return voiceIndex; }

    void setSelected (bool shouldBeSelected);
    /** SL.3: highlights the pad while a sample file is dragged over it. */
    void setDropTarget (bool isTarget)
    {
        if (dropTarget != isTarget)
        {
            dropTarget = isTarget;
            repaint();
        }
    }
    void updateState (reza::Model model,
                      int midiNote,
                      float volDb,
                      bool muted,
                      bool soloed,
                      bool dimmedByOtherSolo,
                      float peakLevel,
                      int outputBus = 0,
                      bool locked = false,
                      bool midiLearning = false);

    /** SC (SCULPT acts), SM (Sample Layer plays) and FX (Channel EQ or Comp acts) micro-LEDs. */
    void setLayerLeds (bool sculpt, bool sample, bool fx);

    std::function<void (int voiceIndex, float velocity01)> onPadTrigger;
    std::function<void (int voiceIndex)> onSelectOnly;
    std::function<void (int voiceIndex, bool muted)> onMuteToggle;
    std::function<void (int voiceIndex, bool soloed)> onSoloToggle;
    std::function<void (int voiceIndex)> onContextMenu;
    std::function<void (int voiceIndex)> onDragExport;
    std::function<void (int voiceIndex)> onSculptLedClick; // SC -> SCULPT tab of the voice
    std::function<void (int voiceIndex)> onSampleLedClick; // SM -> SAMPLE tab of the voice
    std::function<void (int voiceIndex)> onFxLedClick;     // FX -> CHANNEL STRIP of the voice

    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override  { hovered = false; dragHover = false; repaint(); }

private:
    int voiceIndex = 0;
    bool selected = false;
    bool hovered = false;
    bool dragHover = false;
    bool dropTarget = false;
    bool dragExportArmed = false;
    bool dragExportTriggered = false;

    reza::Model currentModel = reza::Model::MClub;
    int currentMidiNote = 36;
    int currentOutputBus = 0;
    float currentVolDb = 0.0f;
    bool isMuted = false;
    bool isSoloed = false;
    bool isDimmed = false;
    bool isLocked = false;
    bool isMidiLearning = false;
    float displayPeak = 0.0f;
    float hitFlash = 0.0f;
    bool ledSculpt = false;
    bool ledSample = false;
    bool ledFx = false;

    juce::Rectangle<int> muteRect;
    juce::Rectangle<int> scLedRect;
    juce::Rectangle<int> smLedRect;
    juce::Rectangle<int> fxLedRect;
    juce::Rectangle<int> soloRect;
    juce::Rectangle<int> dragExportRect;
};

/**
 * Draggable button in the active voice editor for offline 24-bit WAV rendering & external drag-and-drop to DAW.
 */
class VoiceDragExportButton final : public juce::Component,
                                    public juce::SettableTooltipClient
{
public:
    VoiceDragExportButton();

    void setIncludeMasterBus (bool shouldInclude);
    bool getIncludeMasterBus() const noexcept { return includeMasterBus; }

    std::function<void()> onStartDrag;
    std::function<void()> onMenuClick;

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override  { hovered = false; repaint(); }

private:
    bool includeMasterBus = true;
    bool hovered = false;
    bool pressed = false;
    bool dragTriggered = false;
};

/**
 * Row of mutually exclusive text segments (Synth Deck: SIN|TRI|SAW, DROP|RISE|SINE|RND, LP|BP|HP) or, with a single
 * label in toggle mode, a pill button (GATE). A click calls `onSelect(index)`; the owner writes the parameter (one Undo
 * step per click) and sets the index back from the bank.
 */
class ChoiceSegments final : public juce::Component,
                             public juce::SettableTooltipClient
{
public:
    ChoiceSegments (std::initializer_list<const char*> segmentLabels, juce::Colour accentColour, bool toggleMode = false);

    /** Swaps the labels (the compact deck uses DRP|RIS|SIN|RND). Same count. */
    void setLabels (std::initializer_list<const char*> segmentLabels);
    void setIndex (int newIndex);
    int getIndex() const noexcept { return index; }
    void setFontSize (float px) { if (fontSize != px) { fontSize = px; repaint(); } }

    std::function<void (int)> onSelect;

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent&) override { if (hover != -1) { hover = -1; repaint(); } }

private:
    int segmentAt (juce::Point<int> p) const noexcept;

    std::vector<juce::String> labels;
    juce::Colour accent;
    bool toggle = false;
    int index = 0;
    int hover = -1;
    float fontSize = 7.8f;
};

/**
 * One-click engine selector `[CLUB] [WARM] [PCM] [SNAP] | [REZA]` of the voice editor header (214 px).
 * Each segment wears the accent colour of its engine; a click on another segment calls `onSelect`.
 */
class EngineSelector final : public juce::Component,
                             public juce::SettableTooltipClient
{
public:
    EngineSelector();

    void setModel (reza::Model m);
    reza::Model getModel() const noexcept { return current; }

    std::function<void (reza::Model)> onSelect;

    /** Segment under a point (local coordinates) or -1. */
    int segmentAt (juce::Point<int> p) const noexcept;

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent&) override { hoverSegment = -1; repaint(); }

private:
    reza::Model current = reza::Model::MClub;
    int hoverSegment = -1;
};

/**
 * Compact horizontal Neo-Analog pill slider (used for global Humanize in the Bank bar).
 * Supports horizontal drag, Shift fine adjustment, mouse wheel, and double-click reset.
 */
class InlinePercentPill final : public juce::Component,
                                public juce::SettableTooltipClient
{
public:
    InlinePercentPill (juce::String labelText, float defaultPct = 20.0f);

    void setValue (float newValue, bool notify = false);
    float getValue() const noexcept { return value; }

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
    juce::String label;
    float defaultValue = 20.0f;
    float value = 20.0f;
    bool dragging = false;
    bool hovered = false;
    float dragStartValue = 20.0f;
    float dragStartX = 0.0f;
};

} // namespace reza::ui
