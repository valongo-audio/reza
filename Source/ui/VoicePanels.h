#pragma once

// The three panels of the KIT voice editor (Neo-Analog v2): ENGINE, SCULPT and SAMPLE.
// Each one owns its knobs and draws itself; the editor only places them (tabs in the normal view, side by side in
// the expanded view), binds the knobs to the selected voice and feeds them from the ParamBank.

#include <JuceHeader.h>
#include "RezaWidgets.h"
#include "../RezaParams.h"
#include "../dsp/VoiceChain.h"

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace reza::ui
{

/** Attaches a knob to a parameter of the selected voice (host gesture, one Undo step); supplied by the editor. */
using VoiceKnobBinder = std::function<void (RotaryKnob&, reza::VoiceParam)>;

/** Visits every knob with the voice parameter it shows (the editor decorates them with their MIDI CC state). */
using VoiceKnobVisitor = std::function<void (RotaryKnob&, reza::VoiceParam)>;

/** Knobs of a panel and the voice parameter each one shows. */
class VoiceKnobSet
{
public:
    RotaryKnob& add (juce::Component& parent, std::unique_ptr<RotaryKnob> knob, reza::VoiceParam param);
    void bind (const VoiceKnobBinder& binder);
    void forEach (const VoiceKnobVisitor& fn);
    void sync (const reza::ParamBank& bank, int voice, int activeDragParamIndex);
    void setAccent (juce::Colour c);

private:
    struct Entry
    {
        std::unique_ptr<RotaryKnob> knob;
        reza::VoiceParam param;
    };
    std::vector<Entry> entries;
};

// ---------------------------------------------------------------------------------------------------------------
/**
 * Synth Deck of REZA (SYN engine): the 94 px header of ENGINE that replaces the oscilloscope. Normal view:
 * BODY card (SIN|TRI|SAW, DROP|RISE|SINE|RND, live m(t) curve, TIME/RATE mini dial), the vertical BODY <-> NOISE
 * fader, and NOISE card (LP|BP|HP, GATE, envelope badge, live SVF curve, RESO mini dial). In the 270 px column of the
 * expanded view it stacks into two compact rows plus a horizontal fader bar. Rules and curves are in RezaSynUi.h.
 */
class SynDeck final : public juce::Component
{
public:
    SynDeck();
    ~SynDeck() override;

    /** Choice parameters (SynWave, SynMod, SynNoiseFilter, SynNoiseGate) are written through this: one Undo step per click. */
    std::function<void (reza::VoiceParam, float)> onChoiceChange;

    void bindKnobs (const VoiceKnobBinder& binder) { knobs.bind (binder); }
    void forEachKnob (const VoiceKnobVisitor& fn) { knobs.forEach (fn); }
    void syncFromBank (const reza::ParamBank& bank, int voice, int activeDragParamIndex);

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    class PitchCurve;
    class FilterCurve;

    void applyCompact (bool shouldBeCompact);
    void layoutNormal (juce::Rectangle<int> r);
    void layoutCompact (juce::Rectangle<int> r);
    void refreshTimeTexts();

    VoiceKnobSet knobs;
    RotaryKnob* timeDial = nullptr;
    RotaryKnob* resoDial = nullptr;
    RotaryKnob* timePill = nullptr;
    RotaryKnob* resoPill = nullptr;
    RotaryKnob* faderV = nullptr;
    RotaryKnob* faderH = nullptr;

    ChoiceSegments waveSeg, modSeg, filterSeg, gateBtn;
    std::unique_ptr<PitchCurve> pitchCurve;
    std::unique_ptr<FilterCurve> filterCurve;

    bool compact = false;
    int voice = 0;
    int badgeVoice = -1;
    int modIdx = 0;
    bool gateOn = false;
    float pitchTimePct = 100.0f;
    juce::Rectangle<float> bodyBox, noiseBox, mixBox, bodyRow, noiseRow, fadeRow;
    juce::Rectangle<float> envBadge;
};

// ---------------------------------------------------------------------------------------------------------------
/**
 * ENGINE tab: the voice oscilloscope (on REZA, the Synth Deck instead), the 6 synthesis knobs (Tune with its note, Decay, Tone, Punch, Drive, Filter) and,
 * at the foot, the 25 px inline micro-bar of the trimpots (replaces the Trimpots drawer): P.DEP, P.TIME, B/N, VEL
 * and HUM pills, only those that act on this engine and voice (sculptui::microPillShown).
 */
class EnginePanel final : public juce::Component
{
public:
    explicit EnginePanel (std::function<juce::String (float)> tuneFormatter);

    void bindKnobs (const VoiceKnobBinder& binder) { knobs.bind (binder); pills.bind (binder); deck.bindKnobs (binder); }
    void forEachKnob (const VoiceKnobVisitor& fn) { knobs.forEach (fn); pills.forEach (fn); deck.forEachKnob (fn); }
    /** Choice parameters of the Synth Deck (REZA): the editor writes them with one Undo step. */
    void setChoiceHandler (std::function<void (reza::VoiceParam, float)> fn) { deck.onChoiceChange = std::move (fn); }
    void setAccent (juce::Colour c); // the pills keep the engine accent
    void syncFromBank (const reza::ParamBank& bank, int voice, int activeDragParamIndex);
    EnvelopePreview& getScope() noexcept { return scope; }

    /** Height of the inline micro-bar. */
    static constexpr int kMicroBarH = 25;
    /** True when the pill of `param` is shown for the current engine and voice. */
    bool isPillShown (reza::VoiceParam param) const;

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void layoutPills (juce::Rectangle<int> bar);
    void applyKnobStyle();

    EnvelopePreview scope;
    SynDeck deck;
    VoiceKnobSet knobs;
    VoiceKnobSet pills;
    std::array<RotaryKnob*, 6> grid {};
    std::array<RotaryKnob*, 5> pillKnobs {};   // P.DEP, P.TIME, B/N, VEL, HUM
    std::array<reza::VoiceParam, 5> pillParams {};
    reza::Model model = reza::Model::Count;
    int voice = -1;
    juce::Colour voiceAccent = Palette::accentCoral;
    juce::Rectangle<int> microBarBounds;
};

// ---------------------------------------------------------------------------------------------------------------
/** SAMPLE tab: the Sample Layer (waveform, file bar, REV / PHASE / CHROM, range and 5 knobs). */
class SamplePanel final : public juce::Component
{
public:
    SamplePanel();

    std::function<void()> onBrowse;
    std::function<void()> onClear;
    std::function<void (reza::VoiceParam)> onToggle;  // SampleReverse, SamplePhaseInvert, SampleChromatic
    std::function<void (juce::Component&)> onChromaticRange;

    void bindKnobs (const VoiceKnobBinder& binder) { knobs.bind (binder); }
    void forEachKnob (const VoiceKnobVisitor& fn) { knobs.forEach (fn); }
    void setAccent (juce::Colour c) { knobs.setAccent (c); }
    void syncFromBank (const reza::ParamBank& bank, int voice, int activeDragParamIndex,
                       bool hasSample, const std::string& samplePath);
    EnvelopePreview& getPreview() noexcept { return preview; }

    void resized() override;
    void paintOverChildren (juce::Graphics& g) override;

private:
    EnvelopePreview preview;
    VoiceKnobSet knobs;
    RotaryKnob* mixKnob = nullptr;
    RotaryKnob* pitchKnob = nullptr;
    RotaryKnob* filterKnob = nullptr;
    RotaryKnob* startKnob = nullptr;
    RotaryKnob* decayKnob = nullptr;

    juce::TextButton browseBtn { "Load WAV / AIFF..." };
    juce::TextButton clearBtn { "CLR" };
    juce::TextButton reverseBtn;
    juce::TextButton phaseBtn;
    juce::TextButton chromaticBtn;
    juce::TextButton chromRangeBtn;
};

// ---------------------------------------------------------------------------------------------------------------
/**
 * SCULPT tab: a mini oscilloscope with the chain COLOR -> FILTER ENV -> SNAP -> EXCITE and a 2x2 grid of the
 * four blocks, each with its colour and activity LED. COLOR carries a live mini-graph of its mode.
 */
class SculptPanel final : public juce::Component
{
public:
    SculptPanel();
    ~SculptPanel() override;

    /** Choice parameters (COLOR Mode, FILTER Mode) are set through this: the editor writes them with one Undo step. */
    std::function<void (reza::VoiceParam, float)> onChoiceChange;

    void bindKnobs (const VoiceKnobBinder& binder) { knobs.bind (binder); }
    void forEachKnob (const VoiceKnobVisitor& fn) { knobs.forEach (fn); }
    void syncFromBank (const reza::ParamBank& bank, int voice, int activeDragParamIndex);
    void updateScopeSamples (const float* samples, std::size_t count);
    void setScopeEnabled (bool shouldEnable);

    void paint (juce::Graphics& g) override;
    void resized() override;

    static juce::Colour blockColour (int block) noexcept;

private:
    class ScopeView;
    class ColorCurveView;

    std::unique_ptr<ScopeView> scopeView;
    std::unique_ptr<ColorCurveView> curveView;
    VoiceKnobSet knobs;
    RotaryKnob* amountKnob = nullptr;
    RotaryKnob* cutoffKnob = nullptr;
    RotaryKnob* envKnob = nullptr;
    RotaryKnob* resoKnob = nullptr;
    RotaryKnob* snapKnob = nullptr;
    RotaryKnob* snapFreqKnob = nullptr;
    RotaryKnob* exciterKnob = nullptr;
    RotaryKnob* focusKnob = nullptr;

    std::array<juce::TextButton, reza::dsp::kSculptColorModes> colorModeBtns;
    std::array<juce::TextButton, 3> filterModeBtns;

    std::array<juce::Rectangle<int>, 4> blockRects;
    std::array<bool, 4> blockOn {};
};

} // namespace reza::ui
