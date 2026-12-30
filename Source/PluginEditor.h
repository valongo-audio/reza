#pragma once

#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "RezaEngineUi.h"
#include "RezaRandomizer.h"
#include "ui/RezaLookAndFeel.h"
#include "ui/RezaWidgets.h"
#include "ui/MixerConsoleView.h"
#include "ui/PresetBrowserOverlay.h"
#include "ui/SettingsOverlay.h"
#include "ui/VoicePanels.h"

#include <array>
#include <memory>
#include <optional>
#include <vector>

/**
 * Main Reza editor (Neo-Analog v2).
 * Resizable layout (default 980x640, min 980x640, max 1800x1100):
 * Header + KIT (4x2 Voice Pads 52 % | voice editor 48 % with ENGINE / SCULPT / SAMPLE tabs)
 * or MIXER (2x8 MIX / CHANNEL STRIP) + Master Bus Rack.
 */
class RezaAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                          public juce::FileDragAndDropTarget,
                                          public juce::DragAndDropContainer,
                                          private juce::Timer
{
public:
    explicit RezaAudioProcessorEditor (RezaAudioProcessor& processor);
    ~RezaAudioProcessorEditor() override;

    void paint (juce::Graphics& g) override;
    void paintOverChildren (juce::Graphics& g) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress& key) override;
    /** Any click inside the editor cancels a running CC learn. */
    void mouseDown (const juce::MouseEvent& e) override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray& files, int x, int y) override;
    void fileDragMove (const juce::StringArray& files, int x, int y) override;
    void fileDragExit (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

    /** Syncs all UI controls immediately from the processor's current ParamBank. */
    void syncFromProcessor();

    /** Selects which voice is displayed in the right-hand editor panel. */
    void selectVoice (int voiceIndex);

    /** Switches the 4x2 pad matrix between Bank A (0) and Bank B (1). */
    void selectBank (int bankIndex);

    enum class ViewMode { Kit = 0, Mixer = 1 };
    enum class MasterRackTab { DrumBuss = 0, Space = 1, Macros = 2 };
    enum class EditorLayerTab { Engine = 0, Sculpt = 1, Sample = 2 };

    /** Switches the bottom Master Rack between DRUM BUSS, SPACE (Room / Snare Buzz), and MACRO (Kit Macros / Kit Key). */
    void setMasterRackTab (MasterRackTab tab);
    MasterRackTab getMasterRackTab() const noexcept { return activeMasterRackTab; }

    /** Switches the right-hand voice editor between the ENGINE, SCULPT and SAMPLE tabs. */
    void setEditorLayerTab (EditorLayerTab tab);

    /** Opens or closes the modal PresetBrowserOverlay. */
    void setPresetBrowserVisible (bool shouldBeVisible);

#ifdef REZA_UI_SNAPSHOT
    // Hooks of the snapshot tool (tools/reza_ui_snapshot.cpp); the plugin itself is built without them.

    /** The unsaved-changes prompt, built but not shown. */
    std::unique_ptr<juce::AlertWindow> createUnsavedKitWindowForSnapshot (const juce::String& targetName)
    {
        return createUnsavedKitWindow (targetName);
    }

    /** Selects an engine chip of the preset browser. */
    void setPresetBrowserEngineFilter (int chip);

    /** Opens or closes the modal SettingsOverlay. */
    void setSettingsVisible (bool shouldBeVisible);
    /** Settings page: false = KIT & MIDI, true = MIDI CC. */
    void setSettingsCcPage (bool showCc);
    /** Presses Trado Link / Clear all on the MIDI CC page as a click would. */
    void pressSettingsTradoLink();
    void pressSettingsClearAll();
    juce::String getSettingsLastCcText() const;
#endif

    /**
     * Switches the KIT view between the normal layout (pads + tabbed editor) and the expanded one (16-voice rail,
     * ENGINE | SAMPLE and SCULPT side by side). The mode is not saved anywhere.
     */
    void setKitExpanded (bool shouldExpand);
    bool isKitExpanded() const noexcept { return kitExpanded; }

    /** Switches the main workspace between KIT (4x2 pads + voice editor) and MIXER (2x8 MIX / CHANNEL STRIP). */
    void setViewMode (ViewMode mode);
    ViewMode getViewMode() const noexcept { return activeViewMode; }

    /** Switches MIXER sub-view between 2x8 MIX and CHANNEL STRIP. */
    void setMixerSubView (reza::ui::MixerConsoleView::SubView subView);

    /** Sets HiDPI UI scale factor (0.85, 1.00, 1.25, 1.50) and optionally persists to user preferences. */
    void setUiScale (float scale, bool persist = true);
    float getUiScale() const noexcept { return uiScale; }

private:
    class ContentSurface final : public juce::Component
    {
    public:
        explicit ContentSurface (RezaAudioProcessorEditor& o) : owner (o) {}
        void paint (juce::Graphics& g) override { owner.paintContent (g); }
        void paintOverChildren (juce::Graphics& g) override { owner.paintOverContent (g); }
        void resized() override { owner.layoutContent(); }
    private:
        RezaAudioProcessorEditor& owner;
    };

    void paintContent (juce::Graphics& g);
    void paintOverContent (juce::Graphics& g);
    void paintSampleSummary (juce::Graphics& g);
    void layoutContent();

    void timerCallback() override;

    void bindVoiceKnob (reza::ui::RotaryKnob& knob, reza::VoiceParam param);
    void bindMasterKnob (reza::ui::RotaryKnob& knob, reza::MasterParam param);

    // ---- MIDI Learn of the knobs of the selected voice and of MASTER ----
    struct CcKnob
    {
        reza::ui::RotaryKnob* knob = nullptr;
        reza::dsp::CcKind kind = reza::dsp::CcKind::Voice;
        int param = 0;               // VoiceParam or MasterParam, according to `kind`
        int lastIndex = -1;          // bank index the hit counter below belongs to
        std::uint32_t lastHits = 0u;
        std::uint32_t flashUntilMs = 0u;
    };
    void registerCcKnob (reza::ui::RotaryKnob& knob, reza::dsp::CcKind kind, int param);
    void showCcKnobMenu (reza::ui::RotaryKnob& knob, reza::dsp::CcKind kind, int param);
    void updateCcKnobs();
    int ccBankIndex (const CcKnob& k) const noexcept;
    std::vector<CcKnob> ccKnobs;
    void showKitKeyMenu();
    void resetAllMacros();
    void showChromaticRangeMenu (juce::Component& anchor);
    void toggleSelectedVoiceSampleFlag (reza::VoiceParam flag);
    void openChannelStripForVoice (int voiceIndex);
    void openSculptForVoice (int voiceIndex);
    void openSampleForVoice (int voiceIndex);
    void browseSampleForSelectedVoice();
    void clearSampleForSelectedVoice();
    void loadSampleFileForSelectedVoice (const juce::File& file);
    void loadSampleFileForVoice (const juce::File& file, int voice);
    /** SL.3: voice of the visible pad card under editor point (x, y), or -1. */
    int padVoiceAtEditorPoint (int x, int y) const;
    void setDropTargetPad (int voice);
    void showKitMenu();
    void openKitsFolderInFinder();
    void openVoicesFolderInFinder();
    void showFileMenu();   // the header's menu button: the same commands as Trado and Casal
    void newKit();
    void openKitDialog();
    /** Opens "Save Kit As..."; onSaved runs only if the file was written. */
    void saveCurrentKitAsUserPreset (std::function<void()> onSaved = {});
    /** Saves over the user kit that is loaded, or asks for a file name when there is none (a factory kit). */
    void saveCurrentKit (std::function<void()> onSaved);
    /** Runs load(), asking first what to do with unsaved changes to the current kit. */
    void requestKitChange (const juce::String& targetName, std::function<void()> load);
    void showKitSaveError (const juce::File& file);
    std::unique_ptr<juce::AlertWindow> createUnsavedKitWindow (const juce::String& targetName);
    void saveVoiceAsUserPreset (int voiceIndex);
    void showVoicePresetMenu (int voiceIndex, juce::Component* anchor = nullptr);
    void showPadContextMenu (int voiceIndex);
    juce::File renderVoiceHitToTempWav24 (int voiceIndex);
    void startVoiceWavDragExport (int voiceIndex, juce::Component* sourceComp);
    void exportVoiceWavWithDialog (int voiceIndex);
    void showDragExportOptionsMenu (int voiceIndex, juce::Component* anchor = nullptr);
    void showUiScaleMenu();
    void randomizeWholeKit();
    void randomizeSelectedVoice();
    void performUndo();
    void performRedo();
    void switchAbSlot (reza::AbSlot targetSlot);
    void copyActiveAbToOther();
    void toggleSelectedVoiceLock();
    void stepFactoryKit (int delta);
    void refreshKitDisplay();
    void refreshGlobalEngineBox();
    void showGlobalEngineMenu();
    void refreshUndoRedoAndAbUi();

    RezaAudioProcessor& processorRef;
    reza::ui::RezaLookAndFeel lookAndFeel;
    ContentSurface contentView { *this };
    float uiScale = 1.00f;
    bool applyingScaleResize = false;

    ViewMode activeViewMode = ViewMode::Kit;
    MasterRackTab activeMasterRackTab = MasterRackTab::DrumBuss;
    bool roomBusHasActiveSend = false;
    bool macrosHaveOffset = false;
    int activeBank = 0;
    int selectedVoice = 0;
    int activeDragParamIndex = -1;
    EditorLayerTab activeLayerTab = EditorLayerTab::Engine;
    bool kitExpanded = false;   // KIT view mode; never saved
    bool sculptLedOn = false;   // SCULPT tab LED (selected voice)
    bool sampleLedOn = false;   // SAMPLE tab LED (selected voice)
    bool dragHoveringSample = false;
    int dropTargetVoice = -1; // SL.3: pad highlighted while dragging a sample
    std::uint32_t lastMidiLearnGen = 0u;
    std::uint32_t lastEditRev = 0u;
    bool exportIncludeMasterBus = true;
    std::uint32_t exportDragCounter = 0u;

    // ---- Header controls ----
    juce::TextButton kitViewBtn { "   KIT" };
    juce::TextButton mixerViewBtn { "   MIXER" };
    juce::TextButton fileMenuBtn;
    juce::TextButton prevKitBtn { "<" };
    juce::TextButton kitMenuBtn;
    juce::String kitDisplayName;
    juce::TextButton nextKitBtn { ">" };
    juce::TextButton kitDiceBtn { "DICE" };
    juce::TextButton undoBtn;
    juce::TextButton redoBtn;
    juce::TextButton abSlotABtn { "A" };
    juce::TextButton abSlotBBtn { "B" };
    juce::TextButton abCopyBtn;
    juce::TextButton globalEngineBtn;   // global engine pill `KIT ●●●● MIXED ▾`
    reza::engineui::KitEngines kitEnginesNow;
    juce::TextButton scaleBtn;
    juce::TextButton settingsBtn;

    // ---- Full-width 16-Channel MIXER Console ----
    std::unique_ptr<reza::ui::MixerConsoleView> mixerConsoleView;

    // ---- Left: Bank Switcher + Global Humanize + 4x2 Voice Pad Matrix ----
    juce::TextButton bankABtn;
    juce::TextButton bankBBtn;
    bool kitBankAHasMute = false;
    bool kitBankAHasSolo = false;
    bool kitBankBHasMute = false;
    bool kitBankBHasSolo = false;
    std::unique_ptr<reza::ui::InlinePercentPill> masterHumanizePill;
    std::array<std::unique_ptr<reza::ui::VoicePadCard>, reza::kVoicesPerBank> padCards;

    // ---- Right: Active Voice Editor ----
    reza::ui::EngineSelector voiceEngineSel; // one-click [CLUB][WARM][PCM][SNAP]
    juce::TextButton engineTabBtn { "ENGINE" };
    juce::TextButton sculptTabBtn { "SCULPT" };
    juce::TextButton sampleTabBtn { "SAMPLE" };
    juce::TextButton scopeToggleBtn;
    juce::TextButton expandBtn;
    juce::TextButton voicePresetBtn;
    reza::ui::VoiceDragExportButton voiceDragExportBtn;
    juce::TextButton voiceLockBtn { "LOCK" };
    juce::TextButton voiceDiceBtn { "DICE" };
    std::array<float, 1024> scopeScratch {};

    // The four panels of the voice editor: placed as tabs here, side by side in the expanded view
    std::unique_ptr<reza::ui::EnginePanel> enginePanel;
    std::unique_ptr<reza::ui::SculptPanel> sculptPanel;
    std::unique_ptr<reza::ui::SamplePanel> samplePanel;

    /** Click area over the Sample Layer summary of the expanded view: shows the SAMPLE panel. */
    class HitArea final : public juce::Component, public juce::SettableTooltipClient
    {
    public:
        std::function<void()> onClick;
        void mouseDown (const juce::MouseEvent& e) override { if (! e.mods.isPopupMenu() && onClick) onClick(); }
    };

    // Expanded KIT view: the same 16-voice rail as CHANNEL STRIP and a Sample Layer summary strip
    std::unique_ptr<reza::ui::VoiceRail> kitRail;
    HitArea sampleSummaryHit;
    juce::String sampleSummaryName;
    int sampleSummaryMix = 0;
    bool sampleSummaryHas = false;
    juce::Rectangle<int> sampleSummaryBounds;

    std::unique_ptr<reza::ui::RotaryKnob> volKnob;
    std::unique_ptr<reza::ui::RotaryKnob> panKnob;
    std::unique_ptr<reza::ui::RotaryKnob> roomSendKnob;
    juce::TextButton outputBusBtn;

    // ---- Bottom: Master Rack (DRUM BUSS | SPACE | MACRO + always-visible Output / Clip / Meter) ----
    juce::TextButton masterBussTabBtn;
    juce::TextButton masterSpaceTabBtn;
    juce::TextButton masterMacroTabBtn;
    std::unique_ptr<reza::ui::RotaryKnob> masterGlueKnob;
    std::unique_ptr<reza::ui::RotaryKnob> masterDriveKnob;
    std::array<juce::TextButton, reza::kNumMasterDriveModes> masterDriveModeBtns;
    std::unique_ptr<reza::ui::RotaryKnob> masterTransientsKnob;
    std::unique_ptr<reza::ui::RotaryKnob> masterBoomKnob;
    std::unique_ptr<reza::ui::RotaryKnob> masterTiltKnob;
    std::unique_ptr<reza::ui::RotaryKnob> masterMixKnob;
    std::unique_ptr<reza::ui::RotaryKnob> masterRoomSizeKnob;
    std::unique_ptr<reza::ui::RotaryKnob> masterRoomDampKnob;
    std::unique_ptr<reza::ui::RotaryKnob> masterRoomHpfKnob;
    std::unique_ptr<reza::ui::RotaryKnob> masterRoomReturnKnob;
    std::unique_ptr<reza::ui::RotaryKnob> masterRoomDuckKnob;
    std::unique_ptr<reza::ui::RotaryKnob> masterSnareBuzzKnob;
    std::unique_ptr<reza::ui::RotaryKnob> masterMacroDecayKnob;
    std::unique_ptr<reza::ui::RotaryKnob> masterMacroToneKnob;
    std::unique_ptr<reza::ui::RotaryKnob> masterMacroPunchKnob;
    std::unique_ptr<reza::ui::RotaryKnob> masterMacroTuneKnob;
    juce::TextButton masterKeySelectBtn;
    juce::TextButton masterTuneScopeTonalBtn { "TONAL" };
    juce::TextButton masterTuneScopeAllBtn { "ALL" };
    juce::TextButton masterMacroResetBtn;
    std::unique_ptr<reza::ui::RotaryKnob> masterOutputKnob;
    juce::TextButton masterClipBtn { "CLIP" };
    reza::ui::MasterMeterWidget masterMeter;

    // ---- Smart Randomizer ----
    reza::SmartRandomizer randomizer;

    // ---- Modal Overlays ----
    struct BrowserBackup
    {
        bool active = false;
        bool previewed = false;
        reza::KitSnapshot snapshot;
        std::string kitName;
    };
    BrowserBackup browserBackup;
    void cancelPresetBrowser();
    std::unique_ptr<reza::ui::PresetBrowserOverlay> presetBrowserOverlay;
    juce::Component::SafePointer<juce::AlertWindow> unsavedKitWindow;
    std::unique_ptr<reza::ui::SettingsOverlay> settingsOverlay;
    std::unique_ptr<juce::FileChooser> fileChooser;

    // Cached layout regions for clean panel painting
    juce::Rectangle<int> headerBounds;
    juce::Rectangle<int> modePillBounds;
    juce::Rectangle<int> abPillBounds;
    juce::Rectangle<int> mixerConsoleBounds;
    juce::Rectangle<int> padsPanelBounds;
    juce::Rectangle<int> bankBarBounds;
    juce::Rectangle<int> editorPanelBounds;
    juce::Rectangle<int> masterPanelBounds;
    juce::Rectangle<int> masterTabWellBounds;
    int masterSpaceDividerX = 0;
    int masterMacroDividerX = 0;
    juce::Rectangle<int> voiceHeaderBounds;
    juce::Rectangle<int> editorContentBounds;
    juce::Rectangle<int> mixerFooterBounds;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RezaAudioProcessorEditor)
};
