#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"

#include "RezaFactoryKits.h"
#include "ui/RezaTheme.h"

#include <iostream>
#include <memory>
#include <vector>

namespace
{

bool savePngFile (const juce::Image& img, const juce::File& target)
{
    juce::PNGImageFormat png;
    juce::FileOutputStream stream (target);
    if (! stream.openedOk())
        return false;
    stream.setPosition (0);
    stream.truncate();
    std::cout << "Saved snapshot: " << target.getFullPathName() << '\n';
    return png.writeImageToStream (img, stream);
}

void sheetHeader (juce::Graphics& g, int w, const juce::String& title, const juce::String& sub)
{
    using namespace reza::ui;
    g.setColour (Palette::textPrimary);
    g.setFont (juce::Font (juce::FontOptions (14.0f, juce::Font::bold)));
    g.drawText (title, juce::Rectangle<float> (16, 10, (float) w - 32, 20), juce::Justification::centredLeft);
    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (11.0f)));
    g.drawText (sub, juce::Rectangle<float> (16, 30, (float) w - 32, 16), juce::Justification::centredLeft);
}

void sheetCaption (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& text)
{
    g.setColour (reza::ui::Palette::textMuted);
    g.setFont (juce::Font (juce::FontOptions (10.5f)));
    g.drawText (text, r, juce::Justification::centred, false);
}

// The real RotaryKnob in the states of the chosen mock-ups (badge A, live arc A): idle, LEARN..., assigned, just received,
// and the live CC arc (unipolar and bipolar, compact and large). Drawn by the widget itself, so what the sheet shows is what ships.
bool renderCcKnobStates (const juce::File& dir)
{
    using namespace reza::ui;

    struct Cell { juce::String caption; CcKnobState st; };
    CcKnobState idle;
    CcKnobState learn;  learn.learning = true;
    CcKnobState badge;  badge.cc = 1;
    CcKnobState flash = badge; flash.flash = true;
    const auto live = [] (float v) { CcKnobState s; s.cc = 1; s.live = true; s.liveValue = v; return s; };

    const std::vector<Cell> uni = { { "idle", idle }, { "LEARN...", learn }, { "assigned", badge }, { "just received", flash },
                                    { "CC 23", live (160.0f) }, { "CC 70", live (780.0f) }, { "CC 117", live (1460.0f) } };
    const std::vector<Cell> bi = { { "idle", idle }, { "LEARN...", learn }, { "assigned", badge }, { "just received", flash },
                                   { "CC 23", live (-60.0f) }, { "CC 64", live (0.0f) }, { "CC 117", live (82.0f) } };

    constexpr int cellW = 112, cellH = 112, pad = 14, titleH = 58, rowGap = 22;
    const int cols = static_cast<int> (uni.size());
    const int w = pad * 2 + cols * cellW;
    const int h = titleH + 4 * (cellH + rowGap) + pad;

    juce::Component sheet;
    sheet.setSize (w, h);
    std::vector<std::unique_ptr<RotaryKnob>> knobs;
    int y = titleH;
    for (int row = 0; row < 4; ++row)
    {
        const bool bipolar = (row % 2) == 1;
        const bool compact = row < 2;
        const auto& cells = bipolar ? bi : uni;
        for (int c = 0; c < cols; ++c)
        {
            auto k = std::make_unique<RotaryKnob> (bipolar ? "Filter" : "Decay",
                                                   bipolar ? -100.0f : 20.0f, bipolar ? 100.0f : 1500.0f,
                                                   bipolar ? 0.0f : 320.0f, bipolar, compact);
            k->setAccentColour (voiceColour (1));
            k->setCcAssignable (true);
            k->setValue (bipolar ? 35.0f : 320.0f);
            k->setValueFormatter ([bipolar] (float v) { return bipolar ? juce::String (juce::roundToInt (v)) + "%" : juce::String (juce::roundToInt (v)) + " ms"; });
            k->setBounds (pad + c * cellW + 8, y, cellW - 16, compact ? 90 : cellH);
            k->setCcState (cells[static_cast<std::size_t> (c)].st);
            sheet.addAndMakeVisible (*k);
            knobs.push_back (std::move (k));
        }
        y += cellH + rowGap;
    }

    juce::Image img = sheet.createComponentSnapshot (sheet.getLocalBounds(), true, 2.0f);
    juce::Image out (juce::Image::ARGB, img.getWidth(), img.getHeight(), true);
    {
        juce::Graphics g (out);
        g.fillAll (Palette::bgRack);
        g.drawImageAt (img, 0, 0);
        g.addTransform (juce::AffineTransform::scale (2.0f));
        sheetHeader (g, w, "Real RotaryKnob: badge A + live arc A",
                "rows: compact unipolar, compact bipolar, large unipolar, large bipolar; captions = idle / LEARN... / assigned / flash / live arc");
        int cy = titleH;
        for (int row = 0; row < 4; ++row)
        {
            const auto& cells = (row % 2) == 1 ? bi : uni;
            for (int c = 0; c < cols; ++c)
                sheetCaption (g, juce::Rectangle<float> (static_cast<float> (pad + c * cellW), static_cast<float> (cy + (row < 2 ? 90 : cellH) + 3), static_cast<float> (cellW), 14.0f),
                         cells[static_cast<std::size_t> (c)].caption);
            cy += cellH + rowGap;
        }
    }
    return savePngFile (out, dir.getChildFile ("reza-cc-knob-states.png"));
}

} // namespace

/** The kit-name asterisk on the real processor: no factory kit is "modified" just by loading it or reopening a project. */
static bool checkUnsavedKitTracking()
{
    RezaAudioProcessor processor;
    bool ok = ! processor.isKitModified();
    const int volIndex = reza::voiceParamIndex (0, reza::VoiceParam::Volume);

    for (int i = 0; i < processor.getNumPrograms(); ++i)
    {
        processor.setCurrentProgram (i);
        const bool cleanOnLoad = ! processor.isKitModified();

        juce::MemoryBlock state;
        processor.getStateInformation (state);
        processor.setStateInformation (state.getData(), static_cast<int> (state.getSize()));
        const bool cleanOnReopen = ! processor.isKitModified();

        const float vol = processor.getParamBank().get (volIndex);
        processor.setParamFromUi (volIndex, vol > -20.0f ? vol - 1.0f : vol + 1.0f);
        const bool changed = processor.isKitModified();
        processor.getStateInformation (state);
        processor.setStateInformation (state.getData(), static_cast<int> (state.getSize()));
        const bool stillChanged = processor.isKitModified();
        processor.setParamFromUi (volIndex, vol);
        const bool cleanAgain = ! processor.isKitModified();

        if (! (cleanOnLoad && cleanOnReopen && changed && stillChanged && cleanAgain))
        {
            std::cerr << "Unsaved-kit tracking failed on " << processor.getCurrentKitName() << ": " << cleanOnLoad << cleanOnReopen
                      << changed << stillChanged << cleanAgain << "\n";
            ok = false;
        }
    }

    if (ok)
        std::cout << "Unsaved-kit tracking OK on " << processor.getNumPrograms() << " factory kits\n";
    return ok;
}

// A menu opened by its real path (the plug-in's own button or callback), inside the editor so that it can be drawn without a screen. Only a
// menu that got the plug-in's style opens there, so this fails if a launch loses it. `keys` drive it as a keyboard would.
juce::Component* openMenuOf (juce::Component& editor)
{
    for (int i = editor.getNumChildComponents(); --i >= 0;)
        if (auto* c = editor.getChildComponent (i); c->getName() == "menu" && c->isVisible())
            return c;
    return nullptr;
}

template <typename Target>
Target* findChild (juce::Component& root, const std::function<bool (Target&)>& match)
{
    for (auto* child : root.getChildren())
    {
        if (auto* t = dynamic_cast<Target*> (child); t != nullptr && match (*t))
            return t;
        if (auto* found = findChild<Target> (*child, match))
            return found;
    }
    return nullptr;
}

bool shootMenu (juce::AudioProcessorEditor& editor, const std::function<void()>& open, std::initializer_list<int> keys, const juce::File& file)
{
    auto& look = dynamic_cast<reza::ui::RezaLookAndFeel&> (editor.getLookAndFeel());
    look.menuHost = &editor;
    open();
    const bool opened = openMenuOf (editor) != nullptr;
    for (const int key : keys)
        if (auto* menu = openMenuOf (editor))
            menu->keyPressed (juce::KeyPress (key));
    const bool saved = savePngFile (editor.createComponentSnapshot (editor.getLocalBounds(), true, 1.0f), file);
    juce::PopupMenu::dismissAllActiveMenus();
    look.menuHost = nullptr;
    if (! opened)
        std::cerr << "No styled menu for " << file.getFileName() << std::endl;
    return opened && saved;
}

bool drawMenus (RezaAudioProcessor& processor, const juce::File& dir)
{
    bool ok = true;
    const auto shot = [&] (const juce::String& name, const std::function<void (juce::AudioProcessorEditor&)>& open, std::initializer_list<int> keys)
    {
        std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
        ok = shootMenu (*editor, [&] { open (*editor); }, keys, dir.getChildFile (name)) && ok;
    };
    const auto click = [] (juce::Component& editor, const juce::String& tooltipStart)
    {
        if (auto* b = findChild<juce::Button> (editor, [&] (juce::Button& x) { return x.getTooltip().startsWith (tooltipStart); }))
            b->onClick();
    };
    using K = juce::KeyPress;
    shot ("reza-menu-kit.png", [&] (juce::AudioProcessorEditor& e) { click (e, "Kit menu"); }, { K::downKey, K::downKey });
    shot ("reza-menu-voice.png", [] (juce::AudioProcessorEditor& e)
    {
        if (auto* pad = findChild<reza::ui::VoicePadCard> (e, [] (reza::ui::VoicePadCard&) { return true; }))
            pad->onContextMenu (0);
    }, { K::downKey, K::downKey, K::rightKey });
    shot ("reza-menu-scale.png", [&] (juce::AudioProcessorEditor& e) { click (e, "UI Scale"); }, { K::downKey });
    return ok;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    if (! checkUnsavedKitTracking())
        return 1;

    const juce::String rawPath (argc > 1 ? argv[1] : "build/snapshots/reza-editor.png");
    juce::File outFile = juce::File::isAbsolutePath (rawPath)
        ? juce::File (rawPath)
        : juce::File::getCurrentWorkingDirectory().getChildFile (rawPath);

    outFile.getParentDirectory().createDirectory();

    RezaAudioProcessor processor;
    processor.prepareToPlay (48000.0, 256);

    // Load Classic Club, the first Classic kit (program 1, after Reza Signature)
    if (processor.getNumPrograms() > 1)
        processor.setCurrentProgram (1);

    // Add realistic mix / routing / Space Room variety for both KIT and MIXER snapshots
    processor.setParamFromUi (reza::voiceParamIndex (3, reza::VoiceParam::Filter), 35.0f);
    processor.setParamFromUi (reza::voiceParamIndex (5, reza::VoiceParam::Filter), -22.0f);
    processor.setParamFromUi (reza::voiceParamIndex (9, reza::VoiceParam::Mute), 1.0f);
    processor.setParamFromUi (reza::voiceParamIndex (1, reza::VoiceParam::RoomSend), 24.0f);
    processor.setParamFromUi (reza::voiceParamIndex (2, reza::VoiceParam::RoomSend), 32.0f);
    processor.setParamFromUi (reza::voiceParamIndex (5, reza::VoiceParam::RoomSend), 18.0f);
    processor.setParamFromUi (reza::voiceParamIndex (6, reza::VoiceParam::RoomSend), 22.0f);
    processor.setParamFromUi (reza::voiceParamIndex (10, reza::VoiceParam::RoomSend), 18.0f);
    processor.setParamFromUi (reza::voiceParamIndex (15, reza::VoiceParam::RoomSend), 28.0f);
    processor.setParamFromUi (reza::masterParamIndex (reza::MasterParam::SnareBuzz), 15.0f);
    processor.setParamFromUi (reza::masterParamIndex (reza::MasterParam::RoomDuck), 40.0f); // DUCK arc visible
    {
        // Channel strip: a few voices with EQ and Comp active, so the curve, pills and GR bars show up
        using reza::VoiceParam;
        const auto setV = [&] (int v, VoiceParam p, float val) { processor.setParamFromUi (reza::voiceParamIndex (v, p), val); };
        setV (1, VoiceParam::EqHpf, 110.0f);  setV (1, VoiceParam::EqLow, -1.8f);  setV (1, VoiceParam::EqMid, 3.5f);
        setV (1, VoiceParam::EqMidFreq, 1400.0f);  setV (1, VoiceParam::EqHigh, 2.8f);
        setV (1, VoiceParam::CompThresh, -18.0f);  setV (1, VoiceParam::CompRatio, 4.5f);  setV (1, VoiceParam::CompMakeup, 2.5f);
        setV (0, VoiceParam::EqLow, 2.0f);  setV (0, VoiceParam::CompThresh, -12.0f);  setV (0, VoiceParam::CompRatio, 3.0f);
        setV (2, VoiceParam::CompThresh, -14.0f);  setV (2, VoiceParam::CompMode, 1.0f);
        setV (3, VoiceParam::EqHigh, 3.0f);
        setV (5, VoiceParam::EqHpf, 60.0f);  setV (5, VoiceParam::CompThresh, -20.0f);
    }
    {
        // SCULPT: Kick A as in 09_final_kit_normal.png, plus a Snap on the Clap and a Bits on the Closed Hat,
        // so the SC LEDs show on several pads
        using reza::VoiceParam;
        const auto setV = [&] (int v, VoiceParam p, float val) { processor.setParamFromUi (reza::voiceParamIndex (v, p), val); };
        setV (0, VoiceParam::SculptColorMode, 0.0f);  setV (0, VoiceParam::SculptColorAmount, 58.0f);
        setV (0, VoiceParam::SculptFilterMode, 1.0f); setV (0, VoiceParam::SculptCutoff, 1800.0f);
        setV (0, VoiceParam::SculptEnv, 45.0f);       setV (0, VoiceParam::SculptReso, 28.0f);
        setV (0, VoiceParam::SculptSnap, 36.0f);      setV (0, VoiceParam::SculptSnapFreq, 380.0f);
        setV (0, VoiceParam::SculptExcite, 42.0f);    setV (0, VoiceParam::SculptFocus, 1200.0f);
        setV (2, VoiceParam::SculptSnap, 30.0f);
        setV (3, VoiceParam::SculptColorMode, 3.0f);  setV (3, VoiceParam::SculptColorAmount, 20.0f);
    }
    processor.getParamBank().setOutputBus (1, 2); // Show CH 5-6 Direct Out indicator
    processor.notifyKitRoutingChanged();

    auto triggerSampleHits = [&]
    {
        processor.triggerAudition (0, 0.95f); // Kick A
        processor.triggerAudition (1, 0.80f); // Snare A
        processor.triggerAudition (3, 0.72f); // Closed Hat
        processor.triggerAudition (5, 0.65f); // Low Tom
        processor.triggerAudition (10, 0.58f); // High Tom
        processor.triggerAudition (15, 0.70f); // Mid Tom

        juce::AudioBuffer<float> audioBuf (2, 512);
        juce::MidiBuffer midiBuf;
        audioBuf.clear();
        processor.processBlock (audioBuf, midiBuf);
        for (int i = 0; i < 6; ++i) // let the 5 ms smoothers land so the Comp shows its gain reduction
        {
            audioBuf.clear();
            midiBuf.clear();
            processor.processBlock (audioBuf, midiBuf);
        }
    };

    triggerSampleHits();

    auto editor = std::make_unique<RezaAudioProcessorEditor> (processor);
    editor->setUiScale (1.00f, false);
    editor->setBounds (0, 0, editor->getWidth(), editor->getHeight());
    editor->syncFromProcessor();

    // Render at 2x scale for crisp Retina inspection
    auto savePng = [&] (const juce::File& target) -> bool
    {
        juce::Image img = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
        if (! img.isValid())
        {
            std::cerr << "Failed to create component snapshot.\n";
            return false;
        }

        juce::PNGImageFormat png;
        juce::FileOutputStream stream (target);
        if (! stream.openedOk())
        {
            std::cerr << "Failed to open output file: " << target.getFullPathName() << "\n";
            return false;
        }

        stream.setPosition (0);
        stream.truncate();
        if (! png.writeImageToStream (img, stream))
        {
            std::cerr << "Failed to write PNG image.\n";
            return false;
        }

        std::cout << "Saved UI snapshot: " << target.getFullPathName()
                  << " (" << img.getWidth() << "x" << img.getHeight() << ")\n";
        return true;
    };

    if (! savePng (outFile))
        return 1;

    // The real knob states, then the real editor with Trado Link live, a master CC and one knob learning
    if (! renderCcKnobStates (outFile.getParentDirectory()))
        return 1;
    {
        using reza::dsp::CcKind;
        reza::dsp::applyTradoLink (processor.getCcMap()); // CC 1 Decay, 11 Tone, 74 Filter, 71 Drive of the selected voice
        processor.getCcMap().assign (20, CcKind::Master, static_cast<int> (reza::MasterParam::Drive));
        juce::AudioBuffer<float> ccAudio (2, 256);
        juce::MidiBuffer ccMidi;
        ccMidi.addEvent (juce::MidiMessage::controllerEvent (1, 1, 100), 0);   // Decay
        ccMidi.addEvent (juce::MidiMessage::controllerEvent (1, 74, 20), 0);   // Filter (bipolar)
        ccMidi.addEvent (juce::MidiMessage::controllerEvent (1, 20, 90), 0);   // master Drive
        ccAudio.clear();
        processor.processBlock (ccAudio, ccMidi);
        processor.startCcLearn (CcKind::Voice, static_cast<int> (reza::VoiceParam::Punch)); // Punch waits for a CC
        editor->syncFromProcessor();
        if (! savePng (outFile.getSiblingFile ("reza-kit-cc.png")))
            return 1;

        // Back to the state every other snapshot expects: no map, no learn, knobs in charge
        processor.cancelCcLearn();
        processor.getCcMap().clear();
        processor.releaseCcOverrides();
        ccMidi.clear();
        ccAudio.clear();
        processor.processBlock (ccAudio, ccMidi);
        editor->syncFromProcessor();
    }

    // Render KIT view with SPACE / ROOM Master Rack tab active
    editor->setMasterRackTab (RezaAudioProcessorEditor::MasterRackTab::Space);
    editor->selectVoice (1); // Snare A with active Room Send (24%)
    triggerSampleHits();
    editor->syncFromProcessor();
    const juce::File spaceOutFile = outFile.getSiblingFile ("reza-editor-space.png");
    if (! savePng (spaceOutFile))
        return 1;

    // Render KIT view with MACRO Master Rack tab active (Global Decay/Tone/Punch + Kit Tune / Key)
    processor.setParamFromUi (reza::masterParamIndex (reza::MasterParam::MacroDecay), 18.0f);
    processor.setParamFromUi (reza::masterParamIndex (reza::MasterParam::MacroTone), -12.0f);
    processor.setParamFromUi (reza::masterParamIndex (reza::MasterParam::MacroPunch), 24.0f);
    processor.setParamFromUi (reza::masterParamIndex (reza::MasterParam::MacroTune), 5.0f);
    processor.setParamFromUi (reza::masterParamIndex (reza::MasterParam::MacroTuneScope), 1.0f); // TONAL
    editor->setMasterRackTab (RezaAudioProcessorEditor::MasterRackTab::Macros);
    editor->selectVoice (0);
    triggerSampleHits();
    editor->syncFromProcessor();
    const juce::File macrosOutFile = outFile.getSiblingFile ("reza-editor-macros.png");
    if (! savePng (macrosOutFile))
        return 1;

    // Render KIT view with SAMPLE tab active (Reverse, Phase, Sample Filter, Chromatic Mode)
    {
        auto demoBuf = std::make_shared<reza::dsp::SampleBuffer>();
        demoBuf->sampleRate = 48000.0;
        demoBuf->filePath = "/Samples/Sub_Hit_C1.wav";
        demoBuf->samples.resize (12000);
        for (std::size_t i = 0; i < demoBuf->samples.size(); ++i)
        {
            const float t = static_cast<float> (i) / 48000.0f;
            const float env = std::exp (-t * 14.0f);
            const float freq = 55.0f + 140.0f * std::exp (-t * 45.0f);
            demoBuf->samples[i] = std::sin (6.2831853f * freq * t) * env * 0.9f;
        }
        processor.getEngine().publishVoiceSample (0, demoBuf);
        processor.getParamBank().setSamplePath (0, demoBuf->filePath);
        processor.setParamFromUi (reza::voiceParamIndex (0, reza::VoiceParam::SampleMix), 65.0f);
        processor.setParamFromUi (reza::voiceParamIndex (0, reza::VoiceParam::SamplePitch), -3.0f);
        processor.setParamFromUi (reza::voiceParamIndex (0, reza::VoiceParam::SampleFilter), 28.0f);
        processor.setParamFromUi (reza::voiceParamIndex (0, reza::VoiceParam::SampleStart), 12.0f);
        processor.setParamFromUi (reza::voiceParamIndex (0, reza::VoiceParam::SampleDecay), 74.0f);
        processor.setParamFromUi (reza::voiceParamIndex (0, reza::VoiceParam::SampleReverse), 1.0f);
        processor.setParamFromUi (reza::voiceParamIndex (0, reza::VoiceParam::SamplePhaseInvert), 1.0f);
        processor.setParamFromUi (reza::voiceParamIndex (0, reza::VoiceParam::SampleChromatic), 1.0f);
        processor.setParamFromUi (reza::voiceParamIndex (0, reza::VoiceParam::SampleChromaticRange), 12.0f);

        editor->selectVoice (0);
        editor->setEditorLayerTab (RezaAudioProcessorEditor::EditorLayerTab::Sample);
        editor->syncFromProcessor();
        const juce::File sampleOutFile = outFile.getSiblingFile ("reza-editor-sample.png");
        if (! savePng (sampleOutFile))
            return 1;

        // Restore clean state for remaining snapshots
        editor->setEditorLayerTab (RezaAudioProcessorEditor::EditorLayerTab::Engine);
        processor.getEngine().publishVoiceSample (0, nullptr);
        processor.getParamBank().setSamplePath (0, {});
        processor.setParamFromUi (reza::voiceParamIndex (0, reza::VoiceParam::SampleMix), 0.0f);
        processor.setParamFromUi (reza::voiceParamIndex (0, reza::VoiceParam::SampleReverse), 0.0f);
        processor.setParamFromUi (reza::voiceParamIndex (0, reza::VoiceParam::SamplePhaseInvert), 0.0f);
        processor.setParamFromUi (reza::voiceParamIndex (0, reza::VoiceParam::SampleChromatic), 0.0f);
    }

    processor.setParamFromUi (reza::masterParamIndex (reza::MasterParam::MacroDecay), 0.0f);
    processor.setParamFromUi (reza::masterParamIndex (reza::MasterParam::MacroTone), 0.0f);
    processor.setParamFromUi (reza::masterParamIndex (reza::MasterParam::MacroPunch), 0.0f);
    processor.setParamFromUi (reza::masterParamIndex (reza::MasterParam::MacroTune), 0.0f);
    editor->setMasterRackTab (RezaAudioProcessorEditor::MasterRackTab::DrumBuss);
    editor->selectVoice (0);

    // Inline micro-bar: Snare A with Body/Noise and Humanize off their defaults (accent pills)
    {
        using VP = reza::VoiceParam;
        editor->selectVoice (1);
        processor.setParamFromUi (reza::voiceParamIndex (1, VP::GearBodyNoise), 14.0f);
        processor.setParamFromUi (reza::voiceParamIndex (1, VP::Humanize), 0.0f);
        editor->syncFromProcessor();
        if (! savePng (outFile.getSiblingFile ("reza-microbar.png")))
            return 1;
        // The same bar on REZA (SYN): MOD RANGE / VEL CURVE / HUMANIZE in violet, in the normal and expanded views
        const int modelIdx = reza::voiceParamIndex (1, VP::Model);
        const float savedModel = processor.getParamBank().get (modelIdx);
        processor.setParamFromUi (modelIdx, static_cast<float> (reza::Model::MReza));
        processor.setParamFromUi (reza::voiceParamIndex (1, VP::GearPitchDepth), 140.0f);
        editor->syncFromProcessor();
        if (! savePng (outFile.getSiblingFile ("reza-microbar-reza.png")))
            return 1;
        editor->setKitExpanded (true);
        editor->syncFromProcessor();
        if (! savePng (outFile.getSiblingFile ("reza-microbar-reza-expanded.png")))
            return 1;
        editor->setKitExpanded (false);
        processor.setParamFromUi (modelIdx, savedModel);
        for (const auto vp : { VP::GearBodyNoise, VP::Humanize, VP::GearPitchDepth })
            processor.setParamFromUi (reza::voiceParamIndex (1, vp),
                                      reza::kVoiceParamDescs[static_cast<std::size_t> (vp)].defaultVal);
        editor->selectVoice (0);
    }

    // Synth Deck of REZA: Kick A on REZA as in syn-A-normal.png / syn-A-expanded.png, plus a gated
    // clap-profile voice in the compact deck and the three other modes of the pitch curve
    {
        using VP = reza::VoiceParam;
        const auto setV = [&] (int v, VP p, float val) { processor.setParamFromUi (reza::voiceParamIndex (v, p), val); };
        const float savedModel0 = processor.getParamBank().get (reza::voiceParamIndex (0, VP::Model));
        std::array<float, 14> saved {};
        const VP touched[14] = { VP::Model, VP::SynWave, VP::SynMod, VP::SynNoiseFilter, VP::SynNoiseGate, VP::SynNoiseReso,
                                 VP::GearBodyNoise, VP::Tone, VP::Punch, VP::Drive, VP::GearVelCurve, VP::Humanize,
                                 VP::GearPitchDepth, VP::GearPitchTime };
        for (std::size_t i = 0; i < saved.size(); ++i)
            saved[i] = processor.getParamBank().get (reza::voiceParamIndex (0, touched[i]));

        editor->selectVoice (0);
        editor->setEditorLayerTab (RezaAudioProcessorEditor::EditorLayerTab::Engine);
        setV (0, VP::Model, static_cast<float> (reza::Model::MReza));
        setV (0, VP::SynWave, 0.0f);  setV (0, VP::SynMod, 0.0f);  setV (0, VP::SynNoiseFilter, 1.0f);
        setV (0, VP::SynNoiseGate, 0.0f);  setV (0, VP::SynNoiseReso, 24.0f);  setV (0, VP::GearBodyNoise, -64.0f);
        setV (0, VP::Tone, 52.0f);  setV (0, VP::Punch, 72.0f);  setV (0, VP::Drive, 18.0f);
        setV (0, VP::GearVelCurve, 15.0f);  setV (0, VP::Humanize, 14.0f);
        setV (0, VP::GearPitchDepth, 100.0f);  setV (0, VP::GearPitchTime, 100.0f);
        editor->setKitExpanded (false);
        triggerSampleHits();
        editor->syncFromProcessor();
        if (! savePng (outFile.getSiblingFile ("reza-synth-deck.png")))
            return 1;
        editor->setKitExpanded (true);
        editor->syncFromProcessor();
        if (! savePng (outFile.getSiblingFile ("reza-synth-deck-expanded.png")))
            return 1;

        // Other modes: Sine pitch + HP + gate on the same voice, normal and compact
        setV (0, VP::SynMod, 2.0f);  setV (0, VP::SynWave, 2.0f);  setV (0, VP::SynNoiseFilter, 2.0f);
        setV (0, VP::SynNoiseGate, 1.0f);  setV (0, VP::GearBodyNoise, 38.0f);  setV (0, VP::GearPitchTime, 60.0f);
        editor->syncFromProcessor();
        if (! savePng (outFile.getSiblingFile ("reza-synth-deck-expanded-alt.png")))
            return 1;
        editor->setKitExpanded (false);
        editor->syncFromProcessor();
        if (! savePng (outFile.getSiblingFile ("reza-synth-deck-alt.png")))
            return 1;

        for (std::size_t i = 0; i < saved.size(); ++i)
            setV (0, touched[i], saved[i]);
        juce::ignoreUnused (savedModel0);
        editor->setKitExpanded (false);
        editor->syncFromProcessor();
    }

    // SCULPT tab (09_final_kit_normal.png): Kick A with the four blocks on
    {
        editor->selectVoice (0);
        editor->setEditorLayerTab (RezaAudioProcessorEditor::EditorLayerTab::Sculpt);
        triggerSampleHits();
        editor->syncFromProcessor();
        if (! savePng (outFile.getSiblingFile ("reza-kit-sculpt.png")))
            return 1;
        for (const auto mode : { 1.0f, 2.0f, 3.0f }) // the live COLOR graph of Fold, Metal and Bits
        {
            processor.setParamFromUi (reza::voiceParamIndex (0, reza::VoiceParam::SculptColorMode), mode);
            editor->syncFromProcessor();
            const char* names[] = { "", "fold", "metal", "bits" };
            if (! savePng (outFile.getSiblingFile (juce::String ("reza-kit-sculpt-") + names[static_cast<int> (mode)] + ".png")))
                return 1;
        }
        processor.setParamFromUi (reza::voiceParamIndex (0, reza::VoiceParam::SculptColorMode), 0.0f);
        editor->setEditorLayerTab (RezaAudioProcessorEditor::EditorLayerTab::Engine);
        editor->syncFromProcessor();
    }

    // Expanded KIT view (10_final_kit_expanded.png): rail, ENGINE | SAMPLE and SCULPT side by side
    {
        editor->selectVoice (0);
        editor->setKitExpanded (true);
        triggerSampleHits();
        editor->syncFromProcessor();
        if (! savePng (outFile.getSiblingFile ("reza-kit-expanded.png")))
            return 1;

        // With a user sample loaded: the Sample Layer summary strip, and the SAMPLE panel in the left column
        const char* samplePath = "/Samples/Kick_Sub_C1.wav";
        auto buf = std::make_shared<reza::dsp::SampleBuffer>();
        buf->sampleRate = 48000.0;
        buf->filePath = samplePath;
        buf->samples.resize (12000);
        for (std::size_t i = 0; i < buf->samples.size(); ++i)
            buf->samples[i] = std::sin (0.02f * static_cast<float> (i)) * std::exp (-static_cast<float> (i) / 2500.0f);
        processor.getEngine().publishVoiceSample (0, buf);
        processor.getParamBank().setSamplePath (0, samplePath);
        processor.setParamFromUi (reza::voiceParamIndex (0, reza::VoiceParam::SampleMix), 32.0f);
        editor->syncFromProcessor();
        if (! savePng (outFile.getSiblingFile ("reza-kit-expanded-strip.png")))
            return 1;
        editor->setEditorLayerTab (RezaAudioProcessorEditor::EditorLayerTab::Sample);
        editor->syncFromProcessor();
        if (! savePng (outFile.getSiblingFile ("reza-kit-expanded-sample.png")))
            return 1;

        processor.getEngine().publishVoiceSample (0, nullptr);
        processor.getParamBank().setSamplePath (0, {});
        processor.setParamFromUi (reza::voiceParamIndex (0, reza::VoiceParam::SampleMix), 0.0f);
        editor->setEditorLayerTab (RezaAudioProcessorEditor::EditorLayerTab::Engine);
        editor->setKitExpanded (false);
        editor->syncFromProcessor();
    }

    // Mixed-engine kit: one engine per voice -> pill `MIXED`, `4 ENGINES`, accents on pads and selector
    {
        std::array<float, reza::kNumVoices> savedModels {};
        for (int v = 0; v < reza::kNumVoices; ++v)
        {
            const int idx = reza::voiceParamIndex (v, reza::VoiceParam::Model);
            savedModels[static_cast<std::size_t> (v)] = processor.getParamBank().get (idx);
            processor.setParamFromUi (idx, static_cast<float> ((v * 3 + v / 4) % reza::kNumModels));
        }
        editor->selectVoice (1);
        triggerSampleHits();
        editor->syncFromProcessor();
        if (! savePng (outFile.getSiblingFile ("reza-kit-mixed-engines.png")))
            return 1;
        editor->setViewMode (RezaAudioProcessorEditor::ViewMode::Mixer);
        editor->syncFromProcessor();
        if (! savePng (outFile.getSiblingFile ("reza-mixer-mixed-engines.png")))
            return 1;
        editor->setViewMode (RezaAudioProcessorEditor::ViewMode::Kit);
        for (int v = 0; v < reza::kNumVoices; ++v)
            processor.setParamFromUi (reza::voiceParamIndex (v, reza::VoiceParam::Model), savedModels[static_cast<std::size_t> (v)]);
        editor->selectVoice (0);
        editor->syncFromProcessor();
    }

    // Unsaved kit: the * after the kit name, and the prompt shown before loading another kit
    {
        const int volIndex = reza::voiceParamIndex (0, reza::VoiceParam::Volume);
        const float savedVol = processor.getParamBank().get (volIndex);
        processor.setParamFromUi (volIndex, savedVol - 3.0f);
        editor->syncFromProcessor();
        if (! savePng (outFile.getSiblingFile ("reza-kit-modified.png")))
            return 1;

        auto alert = editor->createUnsavedKitWindowForSnapshot ("Classic Club");
        const auto shot = alert->createComponentSnapshot (alert->getLocalBounds(), true, 2.0f);
        const auto alertFile = outFile.getSiblingFile ("reza-unsaved-kit.png");
        juce::FileOutputStream stream (alertFile);
        if (! stream.openedOk())
            return 1;
        stream.setPosition (0);
        stream.truncate();
        if (! juce::PNGImageFormat().writeImageToStream (shot, stream))
            return 1;

        processor.setParamFromUi (volIndex, savedVol);
        editor->syncFromProcessor();
    }

    // Also render Preset Browser & Settings overlay snapshots alongside main editor snapshot
    const juce::File browserOutFile = outFile.getSiblingFile ("reza-preset-browser.png");
    editor->setPresetBrowserVisible (true);
    if (! savePng (browserOutFile))
        return 1;
    editor->setPresetBrowserEngineFilter (2); // WARM chip
    if (! savePng (outFile.getSiblingFile ("reza-preset-browser-warm.png")))
        return 1;
    editor->setPresetBrowserEngineFilter (5); // REZA chip
    if (! savePng (outFile.getSiblingFile ("reza-preset-browser-reza.png")))
        return 1;
    editor->setPresetBrowserEngineFilter (0);
    editor->setPresetBrowserVisible (false);

    const juce::File settingsOutFile = outFile.getSiblingFile ("reza-settings.png");
    editor->setSettingsVisible (true);
    if (! savePng (settingsOutFile))
        return 1;

    // Settings > MIDI CC. Trado Link must leave exactly the four CC of the Trado Link map (also over a dirty map),
    // a CC reaches the Last CC line, Clear all empties the map.
    {
        using reza::dsp::CcKind;
        auto& ccMap = processor.getCcMap();
        ccMap.assign (20, CcKind::Master, static_cast<int> (reza::MasterParam::Drive)); // must disappear
        editor->setSettingsCcPage (true);
        editor->pressSettingsTradoLink();

        const reza::dsp::CcEntry expected[] = {
            { 1, CcKind::Voice, static_cast<int> (reza::VoiceParam::Decay) },
            { 11, CcKind::Voice, static_cast<int> (reza::VoiceParam::Tone) },
            { 74, CcKind::Voice, static_cast<int> (reza::VoiceParam::Filter) },
            { 71, CcKind::Voice, static_cast<int> (reza::VoiceParam::Drive) } };
        bool trado = ccMap.count() == 4;
        for (const auto& e : expected)
        {
            reza::dsp::CcEntry got;
            trado = trado && ccMap.find (e.cc, got) && got.kind == e.kind && got.param == e.param;
        }
        if (! trado)
        {
            std::cerr << "Trado Link did not leave exactly the 4 CC of the Trado Link map (count " << ccMap.count() << ")\n";
            return 1;
        }

        juce::AudioBuffer<float> lastAudio (2, 256);
        juce::MidiBuffer lastMidi;
        lastMidi.addEvent (juce::MidiMessage::controllerEvent (1, 74, 93), 0);
        lastAudio.clear();
        processor.processBlock (lastAudio, lastMidi);
        editor->syncFromProcessor();
        if (editor->getSettingsLastCcText() != "Last CC: 74 = 93 (ch 1)")
        {
            std::cerr << "Last CC line reads '" << editor->getSettingsLastCcText() << "'\n";
            return 1;
        }
        if (! savePng (outFile.getSiblingFile ("reza-settings-cc.png")))
            return 1;

        editor->pressSettingsClearAll();
        if (ccMap.count() != 0)
        {
            std::cerr << "Clear all left " << ccMap.count() << " entries\n";
            return 1;
        }
        editor->setSettingsCcPage (false);
        processor.releaseCcOverrides();
    }
    editor->setSettingsVisible (false);

    // Trigger fresh hits for the real MIXER console snapshots (2x8 MIX and CHANNEL STRIP) with SPACE rack visible
    triggerSampleHits();
    const juce::File mixerOutFile = outFile.getSiblingFile ("reza-mixer.png");
    editor->setViewMode (RezaAudioProcessorEditor::ViewMode::Mixer);
    editor->setMixerSubView (reza::ui::MixerConsoleView::SubView::Grid2x8);
    editor->setMasterRackTab (RezaAudioProcessorEditor::MasterRackTab::Space);
    editor->syncFromProcessor();
    if (! savePng (mixerOutFile))
        return 1;

    editor->setMixerSubView (reza::ui::MixerConsoleView::SubView::ChannelStrip);
    editor->selectVoice (1); // Snare A with active Room Send (24%) & D2 routing
    triggerSampleHits();
    editor->syncFromProcessor();
    const juce::File mixerStripOutFile = outFile.getSiblingFile ("reza-mixer-strip.png");
    if (! savePng (mixerStripOutFile))
        return 1;

    editor->setMasterRackTab (RezaAudioProcessorEditor::MasterRackTab::DrumBuss);
    editor->setMixerSubView (reza::ui::MixerConsoleView::SubView::Grid2x8);
    editor->selectVoice (0);
    editor->setViewMode (RezaAudioProcessorEditor::ViewMode::Kit);

    // Also verify 125% HiDPI scale snapshot
    const juce::File scaled125OutFile = outFile.getSiblingFile ("reza-editor-125.png");
    editor->setUiScale (1.25f, false);
    editor->syncFromProcessor();
    if (! savePng (scaled125OutFile))
        return 1;

    editor->setUiScale (1.00f, false);

    if (! drawMenus (processor, outFile.getParentDirectory()))
        return 1;

    return 0;
}
