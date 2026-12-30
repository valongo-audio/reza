#pragma once

#include <map>
#include <JuceHeader.h>
#include "RezaFactoryKits.h"
#include "RezaLink.h"
#include "RezaParams.h"
#include "RezaSessionTools.h"
#include "RezaState.h"
#include "dsp/CcMap.h"
#include "dsp/LastCc.h"
#include "dsp/MidiLearn.h"
#include "dsp/CcOverride.h"
#include "dsp/DrumEngine.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>

class RezaAudioProcessor final : public juce::AudioProcessor,
                                 private juce::Timer
{
public:
    RezaAudioProcessor();
    ~RezaAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }

    bool acceptsMidi() const override  { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 2.5; }

    int getNumPrograms() override    { return static_cast<int> (reza::factory_kits::all().size()); }
    int getCurrentProgram() override { return currentProgramIndex; }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;
    void updateTrackProperties (const TrackProperties& properties) override;

    // ---- Link bus & Pazo live Pull/Push (message thread only) ----
    void startLink();
    void startLinkWith (const std::string& segmentName,
                        const std::filesystem::path& liveDirectory,
                        bool startMessageTimer = true);
    void stopLink();
    const reza::live::LiveBridge& getLiveBridge() const noexcept { return liveLink; }
    std::uint32_t getEditRev() const noexcept { return liveLink.editRev(); }

    // ---- Thread-safe accessors for UI ----
    reza::ParamBank& getParamBank() noexcept             { return paramBank; }
    const reza::ParamBank& getParamBank() const noexcept { return paramBank; }
    reza::dsp::DrumEngine& getEngine() noexcept          { return engine; }
    const reza::dsp::DrumEngine& getEngine() const noexcept { return engine; }

    juce::RangedAudioParameter* getHostParam (int index) const noexcept;
    void setParamFromUi (int index, float plainValue);
    void applyKitSnapshot (const reza::KitSnapshot& snap, const std::string& kitName);
    /** Applies a kit that comes from the library or a file: it becomes the saved version of that name. */
    void loadKit (const reza::KitSnapshot& snap, const std::string& kitName, const juce::File& file = {});
    /** The .rezakit the current kit was loaded from or saved to: what Save writes. File() when it has none. */
    juce::File getCurrentKitFile() const;
    /** Samples of the loaded project whose WAV/AIFF is no longer there; answers once after each project load. */
    juce::StringArray takeMissingSamples();
    /** The live kit, with pending host parameter changes included. */
    reza::KitSnapshot captureKit();
    /** True when the live kit differs from the last loaded or saved version (message thread only). */
    bool isKitModified();
    /** True while the live kit came over Link under a new name: saving must ask for a file (message thread only). */
    bool isKitUnfiled() const;
    void setAllVoicesModel (reza::Model model);
    std::string getCurrentKitName() const;
    bool isOutputBusActiveInHost (int busIndex) const noexcept;
    void notifyKitRoutingChanged();

    /** Non-audio thread ONLY: loads/clears an external WAV/AIFF sample for a voice and publishes it lock-free. */
    bool loadVoiceSample (int voiceIndex, const std::string& filePath);

    /** Non-audio thread ONLY: loads a sample picked by the user; on failure the voice keeps the one it had. */
    bool replaceVoiceSample (int voiceIndex, const std::string& filePath);

    /** Lock-free SPSC audition trigger from UI thread to audio thread. */
    void triggerAudition (int voiceIndex, float velocity01) noexcept;

    // ---- CC -> parameter map. The map and the voice it points at are controller settings, not kit data. ----
    reza::dsp::CcMap& getCcMap() noexcept                 { return ccMap; }
    const reza::dsp::CcMap& getCcMap() const noexcept     { return ccMap; }
    const reza::dsp::CcOverride& getCcOverride() const noexcept { return ccOverride; }
    /** Voice the CC entries of kind `voice` point at. The editor publishes its selection here. */
    int getCcVoice() const noexcept { return ccVoice.load (std::memory_order_relaxed); }
    /** Message thread. Publishes the voice; a change hands the overridden knobs back. */
    void setCcVoice (int voiceIndex) noexcept;
    /** Message thread. Call after editing the map: every CC override goes back to its knob. */
    void releaseCcOverrides() noexcept { ccOverride.requestRelease(); }

    // ---- Per-voice presets, Copy/Paste/Swap/Init & lock-free MIDI Learn ----
    void applyVoiceSnapshot (int voiceIndex, const reza::VoiceSnapshot& vs);
    void initVoice (int voiceIndex);
    void copyVoiceToClipboard (int voiceIndex);
    bool canPasteVoiceFromClipboard() const noexcept { return hasCopiedVoice; }
    bool pasteVoiceFromClipboard (int targetVoiceIndex);
    bool swapVoices (int voiceA, int voiceB);

    void startMidiLearn (int voiceIndex) noexcept;
    void cancelMidiLearn() noexcept;
    int getMidiLearnVoice() const noexcept { return midiLearn.noteVoice(); }

    // ---- MIDI Learn of a knob's CC: one learn at a time, shared with the pad's note learn ----
    /** Message thread. Waits for the next CC for a destination; drops a note learn. False if not assignable. */
    bool startCcLearn (reza::dsp::CcKind kind, int param) noexcept { return midiLearn.armCc (kind, param); }
    /** Message thread. Cancels whichever learn is running (note or CC). */
    void cancelCcLearn() noexcept { midiLearn.cancel(); }
    bool getCcLearnTarget (reza::dsp::CcKind& kind, int& param) const noexcept { return midiLearn.ccTarget (kind, param); }
    /**
     * Message thread (editor timer). If the audio thread noted a CC, links it to the destination of the learn and
     * hands the overridden knobs back; returns true when the map changed (also when the map was full: false).
     */
    bool applyCcLearnCapture() noexcept;
    /** Message thread. Removes the CC of a destination (Clear MIDI Learn). */
    bool clearCcFor (reza::dsp::CcKind kind, int param) noexcept;
    /** Message thread. Settings > MIDI CC: replaces the whole map with Trado Link / empties it. */
    void applyTradoLinkPreset() noexcept;
    void clearAllCc() noexcept;
    /** Message thread. Removes the entry of a CC number (the x of the Settings table). */
    bool removeCc (int cc) noexcept;
    /** Last controller message the audio thread saw, assigned or not (Settings > MIDI CC). */
    reza::dsp::LastCcSnapshot getLastCc() const noexcept { return lastCc.read(); }
    std::uint32_t getMidiLearnGeneration() const noexcept { return midiLearnGeneration.load (std::memory_order_acquire); }

    // ---- Global Undo / Redo & A/B Compare (message-thread ONLY) ----
    void beginUndoTransaction (const std::string& actionLabel);
    bool commitUndoTransaction();
    void cancelUndoTransaction() noexcept;
    bool canUndo() const noexcept { return undoHistory.canUndo(); }
    bool canRedo() const noexcept { return undoHistory.canRedo(); }
    std::string getNextUndoLabel() const { return undoHistory.nextUndoLabel(); }
    std::string getNextRedoLabel() const { return undoHistory.nextRedoLabel(); }
    bool performUndo();
    bool performRedo();

    reza::AbSlot getActiveAbSlot() const noexcept { return abCompare.getActiveSlot(); }
    bool switchAbSlot (reza::AbSlot targetSlot);
    void copyActiveAbToOther();

private:
    struct AuditionEvent
    {
        int voiceIndex = 0;
        float velocity01 = 1.0f;
    };

    static constexpr std::uint32_t kAuditionQueueSize = 32u;
    static constexpr std::uint32_t kAuditionQueueMask = kAuditionQueueSize - 1u;

    static BusesProperties makeBusesProperties();

    /** Message thread: host values into the bank, except where a CC override holds the value. */
    void syncHostParamsToBank() noexcept;
    /** Audio thread: host values into the bank through the CC override layer. */
    void syncHostParamsToBankRealtime() noexcept;
    /** The kit as the knobs hold it: a CC override does not leak into saved or compared kits. */
    reza::KitSnapshot captureHostSnapshot();
    reza::CcSettings captureCcSettings() const;
    void markKitClean (const std::string& kitName, reza::KitSnapshot saved);
    std::map<std::string, std::string> kitFiles; // kit name -> its file, keyed like the baselines so Undo and A/B keep it
    juce::StringArray missingSamples;
    void drainAuditionQueue() noexcept;

    void timerCallback() override;
    void noteAudioBlocks() noexcept;
    bool isHostPlayingNow() const noexcept;
    void syncPendingTrack();
    void noteStateChanged() noexcept;
    reza::live::TrackedState captureTrackedState();
    bool applyPazoPatch (const reza::KitSnapshot& snap, const std::string& kitName);

    std::array<juce::RangedAudioParameter*, reza::kTotalParams> hostParams {};
    reza::ParamBank paramBank;
    reza::dsp::DrumEngine engine;

    std::array<AuditionEvent, kAuditionQueueSize> auditionQueue {};
    std::atomic<std::uint32_t> auditionHead { 0u };
    std::atomic<std::uint32_t> auditionTail { 0u };

    reza::dsp::CcMap ccMap;
    reza::dsp::CcOverride ccOverride;
    std::atomic<int> ccVoice { 0 };

    reza::dsp::MidiLearn midiLearn;
    reza::dsp::LastCc lastCc;
    std::atomic<std::uint32_t> midiLearnGeneration { 0u };

    bool hasCopiedVoice = false;
    reza::VoiceSnapshot copiedVoiceSnapshot;

    // Message-thread ONLY session tools (never touched in processBlock)
    reza::GlobalUndoHistory undoHistory;
    reza::AbCompareState abCompare;
    reza::KitBaselines kitBaselines;

    int currentProgramIndex = 0;
    std::string currentKitName { "Reza Signature" };

    // Audio-thread playhead liveness (lock-free atomics only)
    std::atomic<bool> hostPlayingFlag { false };
    std::atomic<std::uint32_t> audioBlockCounter { 0u };
    std::uint32_t seenAudioBlocks = 0u;
    juce::uint32 lastAudioBlockMs = 0u;

    // Message-thread track property handoff and Link bridge (never touched in processBlock)
    std::mutex trackMutex;
    std::string pendingTrackName;
    std::atomic<bool> trackDirty { false };
    reza::live::LiveBridge liveLink;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RezaAudioProcessor)
};
