#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "ui/UserPresets.h"

#include <algorithm>
#include <cmath>

namespace
{
juce::String makeParamId (int index)
{
    return juce::String (reza::hostParamId (index)); // test_params checks the 740 IDs for hashCode() collisions
}

juce::String makeParamName (int index)
{
    if (index < reza::kNumVoices * reza::kParamsPerVoice)
    {
        const int voice = index / reza::kParamsPerVoice;
        const auto& vInfo = reza::kVoiceInfo[static_cast<std::size_t> (voice)];
        const auto& desc  = reza::paramDescAt (index);
        return juce::String (vInfo.name) + " " + desc.label;
    }
    return juce::String ("Master ") + reza::paramDescAt (index).label;
}
} // namespace

juce::AudioProcessor::BusesProperties RezaAudioProcessor::makeBusesProperties()
{
    auto props = BusesProperties()
                     .withOutput ("Main", juce::AudioChannelSet::stereo(), true);
    for (int v = 0; v < reza::kNumVoices; ++v)
    {
        const auto& info = reza::kVoiceInfo[static_cast<std::size_t> (v)];
        props = props.withOutput (info.name, juce::AudioChannelSet::stereo(), false);
    }
    return props;
}

RezaAudioProcessor::RezaAudioProcessor()
    : AudioProcessor (makeBusesProperties())
{
    const auto defSnap = reza::factory_kits::all().front().build() /* Reza Signature */;
    juce::StringArray modelChoices; // only used by the per-voice `model` parameter, which needs kHasModelParam
    for (int m = 0; m < reza::kNumModels; ++m)
        modelChoices.add (reza::modelName (static_cast<reza::Model> (m)));

    juce::StringArray driveModeChoices;
    for (int m = 0; m < reza::kNumMasterDriveModes; ++m)
        driveModeChoices.add (reza::masterDriveModeName (static_cast<reza::MasterDriveMode> (m)));

    juce::StringArray compModeChoices; // per-voice `comp_mode`: ChannelCompMode order
    compModeChoices.add ("Punch");
    compModeChoices.add ("Fast");

    juce::StringArray sculptColorChoices; // per-voice `sculpt_color_mode`: SculptColorMode order
    for (const char* n : { "Sub", "Fold", "Metal", "Bits" })
        sculptColorChoices.add (n);

    juce::StringArray sculptFilterChoices; // per-voice `sculpt_filt_mode`: SculptFilterMode order
    for (const char* n : { "Off", "LP", "BP" })
        sculptFilterChoices.add (n);

    juce::StringArray synWaveChoices;   // per-voice `syn_wave`: SynWave order
    for (const char* n : { "Sine", "Tri", "Saw" })
        synWaveChoices.add (n);
    juce::StringArray synModChoices;    // `syn_mod`: SynMod order
    for (const char* n : { "Drop", "Rise", "Sine", "Random" })
        synModChoices.add (n);
    juce::StringArray synFilterChoices; // `syn_noise_filter`: SynNoiseFilter order
    for (const char* n : { "LP", "BP", "HP" })
        synFilterChoices.add (n);
    juce::StringArray offOnChoices;     // `syn_noise_gate`
    for (const char* n : { "Off", "On" })
        offOnChoices.add (n);

    juce::StringArray tuneScopeChoices;
    for (int s = 0; s < reza::kNumGlobalTuneScopes; ++s)
        tuneScopeChoices.add (reza::globalTuneScopeName (static_cast<reza::GlobalTuneScope> (s)));

    for (int i = 0; i < reza::kTotalParams; ++i)
    {
        const auto& desc = reza::paramDescAt (i);
        const float initVal = defSnap.values[static_cast<std::size_t> (i)];
        const juce::ParameterID pid { makeParamId (i), 1 };
        const juce::String name = makeParamName (i);

        juce::RangedAudioParameter* param = nullptr;
        if (desc.kind == reza::ParamKind::Choice)
        {
            const bool isMasterDriveMode = (i == reza::masterParamIndex (reza::MasterParam::DriveMode));
            const bool isMacroTuneScope  = (i == reza::masterParamIndex (reza::MasterParam::MacroTuneScope));
            const bool isCompMode = (i < reza::kNumVoices * reza::kParamsPerVoice
                                     && i % reza::kParamsPerVoice == static_cast<int> (reza::VoiceParam::CompMode));
            const bool isVoiceParam = i < reza::kNumVoices * reza::kParamsPerVoice;
            const int voiceParamIdx = isVoiceParam ? i % reza::kParamsPerVoice : -1;
            const bool isSculptColor  = voiceParamIdx == static_cast<int> (reza::VoiceParam::SculptColorMode);
            const bool isSculptFilter = voiceParamIdx == static_cast<int> (reza::VoiceParam::SculptFilterMode);
            const bool isSynWave   = voiceParamIdx == static_cast<int> (reza::VoiceParam::SynWave);
            const bool isSynMod    = voiceParamIdx == static_cast<int> (reza::VoiceParam::SynMod);
            const bool isSynFilter = voiceParamIdx == static_cast<int> (reza::VoiceParam::SynNoiseFilter);
            const bool isSynGate   = voiceParamIdx == static_cast<int> (reza::VoiceParam::SynNoiseGate);
            const auto& choices = isMasterDriveMode ? driveModeChoices
                                : (isMacroTuneScope ? tuneScopeChoices
                                : (isCompMode ? compModeChoices
                                : (isSculptColor ? sculptColorChoices
                                : (isSculptFilter ? sculptFilterChoices
                                : (isSynWave ? synWaveChoices
                                : (isSynMod ? synModChoices
                                : (isSynFilter ? synFilterChoices
                                : (isSynGate ? offOnChoices : modelChoices))))))));
            const int defaultIdx = std::clamp (static_cast<int> (std::lround (initVal)), 0, choices.size() - 1);
            auto p = std::make_unique<juce::AudioParameterChoice> (pid, name, choices, defaultIdx);
            param = p.get();
            addParameter (p.release());
        }
        else if (desc.kind == reza::ParamKind::Bool)
        {
            auto p = std::make_unique<juce::AudioParameterBool> (pid, name, initVal >= 0.5f);
            param = p.get();
            addParameter (p.release());
        }
        else
        {
            juce::NormalisableRange<float> range (desc.minVal, desc.maxVal, 0.01f);
            if (i < reza::kNumVoices * reza::kParamsPerVoice && reza::isLogHzVoiceParam (i % reza::kParamsPerVoice))
            {
                // Logarithmic taper for the SCULPT Hz knobs: the middle of the knob is the geometric mean.
                const float mid = std::sqrt (desc.minVal * desc.maxVal);
                range.setSkewForCentre (mid);
            }
            auto p = std::make_unique<juce::AudioParameterFloat> (
                pid, name, range, initVal,
                juce::AudioParameterFloatAttributes().withLabel (desc.unit));
            param = p.get();
            addParameter (p.release());
        }

        hostParams[static_cast<std::size_t> (i)] = param;
    }

    paramBank.applySnapshot (defSnap);
    abCompare.reset (defSnap, currentKitName);
    markKitClean (currentKitName, defSnap);
}

RezaAudioProcessor::~RezaAudioProcessor()
{
    stopLink();
}

void RezaAudioProcessor::prepareToPlay (double sampleRate, int /*samplesPerBlock*/)
{
    syncHostParamsToBank();
    engine.prepare (sampleRate);
}

void RezaAudioProcessor::releaseResources()
{
    hostPlayingFlag.store (false, std::memory_order_relaxed);
    engine.reset();
}

bool RezaAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    for (const auto& inBus : layouts.inputBuses)
    {
        if (! inBus.isDisabled())
            return false;
    }

    const auto& outputs = layouts.outputBuses;
    if (outputs.isEmpty() || outputs.size() > reza::dsp::DrumEngine::kNumOutputBuses)
        return false;

    if (outputs[0] != juce::AudioChannelSet::stereo())
        return false;

    for (int i = 1; i < outputs.size(); ++i)
    {
        const auto& bus = outputs.getReference (i);
        if (! bus.isDisabled() && bus != juce::AudioChannelSet::stereo())
            return false;
    }

    return true;
}

void RezaAudioProcessor::syncHostParamsToBank() noexcept
{
    for (int i = 0; i < reza::kTotalParams; ++i)
    {
        auto* p = hostParams[static_cast<std::size_t> (i)];
        if (p == nullptr)
            continue;

        if (ccOverride.isActive (i))
            continue; // a CC holds this value; the audio thread decides when the knob takes it back

        const float norm = p->getValue();
        const float plain = p->convertFrom0to1 (norm);
        paramBank.set (i, plain);
    }
}

void RezaAudioProcessor::syncHostParamsToBankRealtime() noexcept
{
    ccOverride.beginBlock();

    for (int i = 0; i < reza::kTotalParams; ++i)
    {
        auto* p = hostParams[static_cast<std::size_t> (i)];
        if (p == nullptr)
            continue;

        const float norm = p->getValue();
        const float plain = p->convertFrom0to1 (norm);
        paramBank.set (i, ccOverride.filterHost (i, plain));
    }
}

reza::KitSnapshot RezaAudioProcessor::captureHostSnapshot()
{
    syncHostParamsToBank();
    auto snap = paramBank.captureSnapshot();

    for (int i = 0; i < reza::kTotalParams; ++i)
    {
        if (! ccOverride.isActive (i))
            continue;
        if (auto* p = hostParams[static_cast<std::size_t> (i)])
            snap.values[static_cast<std::size_t> (i)] = p->convertFrom0to1 (p->getValue());
    }
    return snap;
}

reza::CcSettings RezaAudioProcessor::captureCcSettings() const
{
    reza::CcSettings cc;
    cc.ccVoice = std::clamp (ccVoice.load (std::memory_order_relaxed), 0, reza::kNumVoices - 1);

    reza::dsp::CcEntry e;
    for (int slot = 0; slot < reza::dsp::kMaxCcMappings; ++slot)
        if (ccMap.entryAt (slot, e))
            cc.entries.push_back (e);
    return cc;
}

void RezaAudioProcessor::setCcVoice (int voiceIndex) noexcept
{
    const int v = std::clamp (voiceIndex, 0, reza::kNumVoices - 1);
    if (ccVoice.exchange (v, std::memory_order_relaxed) != v)
    {
        ccOverride.requestRelease(); // the previous voice goes back to its knobs
        noteStateChanged();
    }
}

void RezaAudioProcessor::drainAuditionQueue() noexcept
{
    auto tail = auditionTail.load (std::memory_order_relaxed);
    const auto head = auditionHead.load (std::memory_order_acquire);

    while (tail != head)
    {
        const auto ev = auditionQueue[tail & kAuditionQueueMask];
        engine.triggerVoice (ev.voiceIndex, ev.velocity01, paramBank);
        ++tail;
    }

    auditionTail.store (tail, std::memory_order_release);
}

void RezaAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                          juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;

    bool hostPlayingNow = false;
    if (auto* playHead = getPlayHead())
        if (const auto pos = playHead->getPosition())
            hostPlayingNow = pos->getIsPlaying();
    hostPlayingFlag.store (hostPlayingNow, std::memory_order_relaxed);
    audioBlockCounter.fetch_add (1u, std::memory_order_relaxed);

    const int numSamples = buffer.getNumSamples();
    const int busCount = std::min (getBusCount (false), reza::dsp::DrumEngine::kNumOutputBuses);

    std::array<float*, reza::dsp::DrumEngine::kNumOutputBuses> outL {};
    std::array<float*, reza::dsp::DrumEngine::kNumOutputBuses> outR {};

    for (int b = 0; b < busCount; ++b)
    {
        if (const auto* bus = getBus (false, b); bus != nullptr && bus->isEnabled())
        {
            auto busBuf = getBusBuffer (buffer, false, b);
            if (busBuf.getNumChannels() >= 2)
            {
                const auto bu = static_cast<std::size_t> (b);
                outL[bu] = busBuf.getWritePointer (0);
                outR[bu] = busBuf.getWritePointer (1);
            }
            else if (busBuf.getNumChannels() == 1)
            {
                busBuf.clear (0, 0, numSamples);
            }
        }
    }

    if (outL[0] == nullptr || outR[0] == nullptr || numSamples <= 0)
    {
        buffer.clear();
        midiMessages.clear();
        return;
    }

    syncHostParamsToBankRealtime();
    drainAuditionQueue();

    const auto isBendPass = [] (const juce::MidiMessageMetadata& m) noexcept
    {
        return reza::dsp::MidiRouter::isBendPassMessage (m.data, m.numBytes);
    };

    const auto dispatch = [this] (const juce::MidiMessageMetadata& metadata)
    {
        const auto msg = metadata.getMessage();
        if (msg.isPitchWheel())
        {
            engine.handlePitchWheel (msg.getPitchWheelValue(), msg.getChannel(), paramBank);
        }
        else if (msg.isNoteOn())
        {
            const float vel = msg.getFloatVelocity();
            if (vel > 0.0f)
            {
                const int learnVoice = midiLearn.noteVoice();
                if (learnVoice >= 0 && learnVoice < reza::kNumVoices)
                {
                    const int targetChannel = paramBank.getMidiChannel();
                    if (targetChannel == 0 || msg.getChannel() == targetChannel)
                    {
                        const int learnedNote = std::clamp (msg.getNoteNumber(), 0, 127);
                        paramBank.setMidiNote (learnVoice, learnedNote);
                        midiLearn.endNote();
                        midiLearnGeneration.fetch_add (1u, std::memory_order_release);
                    }
                }
                engine.noteOn (msg.getNoteNumber(), vel, msg.getChannel(), paramBank);
            }
        }
        else if (msg.isController())
        {
            lastCc.note (msg.getControllerNumber(), msg.getControllerValue(), msg.getChannel()); // monitor only
            engine.handleMidiController (msg.getControllerNumber(),
                                         msg.getControllerValue(),
                                         msg.getChannel(),
                                         paramBank);
            // A knob waits for a CC: the audio thread only notes the number; the editor timer writes the map.
            if (midiLearn.captureCc (msg.getControllerNumber(), msg.getChannel(), paramBank))
                return;
            // CC 120/121/123 keep their meaning: handleController ignores them (never assignable).
            ccOverride.handleController (ccMap, msg.getControllerNumber(), msg.getControllerValue(),
                                         msg.getChannel(), ccVoice.load (std::memory_order_relaxed), paramBank);
        }
    };

    int samplePos = 0;
    const auto midiEnd = midiMessages.cend();
    for (auto groupStart = midiMessages.cbegin(); groupStart != midiEnd;)
    {
        const int groupPos = (*groupStart).samplePosition;
        auto groupEnd = groupStart;
        while (groupEnd != midiEnd && (*groupEnd).samplePosition == groupPos)
            ++groupEnd;

        const int eventPos = std::clamp (groupPos, 0, numSamples);
        if (eventPos > samplePos)
        {
            engine.processBlockMulti (outL.data(), outR.data(), busCount, samplePos, eventPos - samplePos, paramBank);
            samplePos = eventPos;
        }

        // Two passes per sample position: Pitch Bend and CC 121 before everything else.
        for (const bool bendPass : { true, false })
            for (auto it = groupStart; it != groupEnd; ++it)
                if (const auto metadata = *it; isBendPass (metadata) == bendPass)
                    dispatch (metadata);

        groupStart = groupEnd;
    }

    if (samplePos < numSamples)
        engine.processBlockMulti (outL.data(), outR.data(), busCount, samplePos, numSamples - samplePos, paramBank);

    midiMessages.clear();
}

juce::AudioProcessorEditor* RezaAudioProcessor::createEditor()
{
    return new RezaAudioProcessorEditor (*this);
}

void RezaAudioProcessor::setCurrentProgram (int index)
{
    const int count = getNumPrograms();
    if (index < 0 || index >= count)
        return;

    currentProgramIndex = index;
    const auto& kit = reza::factory_kits::all()[static_cast<std::size_t> (index)];
    loadKit (kit.build(), kit.name);
}

const juce::String RezaAudioProcessor::getProgramName (int index)
{
    const int count = getNumPrograms();
    if (index < 0 || index >= count)
        return {};
    return reza::factory_kits::all()[static_cast<std::size_t> (index)].name;
}

void RezaAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    const auto snap = captureHostSnapshot();
    const std::string xml = reza::serializeStateXml (snap, currentKitName, captureCcSettings(), isKitUnfiled(),
                                                      getCurrentKitFile().getFullPathName().toStdString());
    destData.replaceAll (xml.data(), xml.size());
}

void RezaAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (data == nullptr || sizeInBytes <= 0)
        return;

    const std::string xml (static_cast<const char*> (data), static_cast<std::size_t> (sizeInBytes));
    reza::KitSnapshot snap;
    std::string kitName;
    reza::CcSettings cc;
    bool unfiled = false;
    std::string kitFile;

    if (! reza::deserializeStateXml (xml, snap, kitName, &cc, &unfiled, &kitFile))
        return; // Strict validation: reject entire block and keep previous state intact

    applyKitSnapshot (snap, kitName);

    // The controller settings come with the project, not with a kit.
    ccMap.clear();
    for (const auto& e : cc.entries)
        ccMap.assign (e.cc, e.kind, e.param);
    ccVoice.store (cc.ccVoice, std::memory_order_relaxed);
    ccOverride.requestRelease();

    undoHistory.clear();
    abCompare.reset (captureHostSnapshot(), currentKitName);

    missingSamples.clear();
    for (const auto& path : snap.samplePaths)
    {
        const auto text = juce::String::fromUTF8 (path.c_str());
        if (juce::File::isAbsolutePath (text) && ! juce::File (text).existsAsFile())
            missingSamples.addIfNotAlreadyThere (text);
    }

    kitFiles.clear();
    if (juce::File::isAbsolutePath (juce::String::fromUTF8 (kitFile.c_str())))
        kitFiles[currentKitName] = kitFile;

    // The project does not store the saved version of its kit: read it from the kit's own file, else look it up by
    // name (factory, then the user's Kits folder). A kit found nowhere shows as unsaved.
    kitBaselines.clear();
    for (const auto& kit : reza::factory_kits::all())
        if (currentKitName == kit.name)
            markKitClean (currentKitName, kit.build());

    if (const auto file = getCurrentKitFile(); file.existsAsFile())
    {
        reza::KitSnapshot saved;
        std::string savedName;
        if (reza::ui::loadUserKitFile (file, saved, savedName))
            markKitClean (currentKitName, saved);
    }
    else if (isKitModified())
    {
        reza::KitSnapshot saved;
        std::string savedName;
        if (reza::ui::loadUserKitFile (reza::ui::getUserKitFile (juce::String (currentKitName)), saved, savedName)
            && savedName == currentKitName)
        {
            markKitClean (currentKitName, saved);
        }
    }

    // After the lookup: a file with this name is another kit.
    if (unfiled)
        kitBaselines.markUnfiled (currentKitName);

    noteStateChanged();
}

void RezaAudioProcessor::updateTrackProperties (const TrackProperties& properties)
{
    AudioProcessor::updateTrackProperties (properties);
    const std::string nextTrack = properties.name.has_value() ? properties.name->toStdString() : std::string {};
    {
        std::lock_guard<std::mutex> lock (trackMutex);
        pendingTrackName = nextTrack;
        trackDirty.store (true, std::memory_order_release);
    }
    if (auto* mm = juce::MessageManager::getInstanceWithoutCreating(); mm != nullptr && mm->isThisTheMessageThread())
        syncPendingTrack();
}

juce::RangedAudioParameter* RezaAudioProcessor::getHostParam (int index) const noexcept
{
    if (index < 0 || index >= reza::kTotalParams)
        return nullptr;
    return hostParams[static_cast<std::size_t> (index)];
}

void RezaAudioProcessor::setParamFromUi (int index, float plainValue)
{
    auto* p = getHostParam (index);
    if (p == nullptr)
        return;

    const bool autoWrap = ! undoHistory.isInTransaction();
    if (autoWrap)
    {
        const auto& d = reza::paramDescAt (index);
        beginUndoTransaction (std::string ("Edit ") + d.label);
    }

    const auto& d = reza::paramDescAt (index);
    const float clamped = std::clamp (plainValue, d.minVal, d.maxVal);
    paramBank.set (index, clamped);
    p->beginChangeGesture();
    p->setValueNotifyingHost (p->convertTo0to1 (clamped));
    p->endChangeGesture();

    if (autoWrap)
        commitUndoTransaction();
    noteStateChanged();
}

void RezaAudioProcessor::applyKitSnapshot (const reza::KitSnapshot& snap, const std::string& kitName)
{
    if (! snap.isValid())
        return;

    paramBank.applySnapshot (snap);
    ccOverride.requestRelease(); // a kit or state load puts every knob back in charge
    currentKitName = kitName.empty() ? "Custom" : kitName;
    // The kit arrows step from this program, so it must follow a project load, undo, A/B and Link too.
    currentProgramIndex = reza::factory_kits::programForKitName (currentKitName, currentProgramIndex);

    for (int i = 0; i < reza::kTotalParams; ++i)
    {
        if (auto* p = hostParams[static_cast<std::size_t> (i)])
        {
            const float nextNorm = p->convertTo0to1 (snap.values[static_cast<std::size_t> (i)]);
            if (std::fabs (p->getValue() - nextNorm) > 1.0e-6f)
                p->setValueNotifyingHost (nextNorm);
        }
    }

    // Load and publish any external sample layer paths on the non-audio thread (tolerating missing files gracefully).
    for (int v = 0; v < reza::kNumVoices; ++v)
        engine.loadVoiceSampleFromFile (v, snap.samplePaths[static_cast<std::size_t> (v)]);

    noteStateChanged();
}

void RezaAudioProcessor::loadKit (const reza::KitSnapshot& snap, const std::string& kitName, const juce::File& file)
{
    if (! snap.isValid())
        return;

    applyKitSnapshot (snap, kitName);
    markKitClean (currentKitName, snap);
    if (file == juce::File())
        kitFiles.erase (currentKitName);
    else
        kitFiles[currentKitName] = file.getFullPathName().toStdString();
}

juce::File RezaAudioProcessor::getCurrentKitFile() const
{
    const auto it = kitFiles.find (currentKitName);
    return it == kitFiles.end() ? juce::File() : juce::File (juce::String::fromUTF8 (it->second.c_str()));
}

juce::StringArray RezaAudioProcessor::takeMissingSamples()
{
    auto taken = missingSamples;
    missingSamples.clear();
    return taken;
}

void RezaAudioProcessor::markKitClean (const std::string& kitName, reza::KitSnapshot saved)
{
    // Round every value as the host parameter will, so that a freshly loaded kit compares equal.
    for (int i = 0; i < reza::kTotalParams; ++i)
    {
        if (auto* p = hostParams[static_cast<std::size_t> (i)])
        {
            auto& v = saved.values[static_cast<std::size_t> (i)];
            v = p->convertFrom0to1 (p->convertTo0to1 (v));
        }
    }
    kitBaselines.markClean (kitName, saved);
}

reza::KitSnapshot RezaAudioProcessor::captureKit()
{
    return captureHostSnapshot();
}

bool RezaAudioProcessor::isKitModified()
{
    return kitBaselines.isModified (currentKitName, captureKit());
}

bool RezaAudioProcessor::isKitUnfiled() const
{
    return kitBaselines.isUnfiled (currentKitName);
}

bool RezaAudioProcessor::loadVoiceSample (int voiceIndex, const std::string& filePath)
{
    if (voiceIndex < 0 || voiceIndex >= reza::kNumVoices)
        return false;
    paramBank.setSamplePath (voiceIndex, filePath);
    const bool ok = engine.loadVoiceSampleFromFile (voiceIndex, filePath);
    noteStateChanged();
    return ok;
}

bool RezaAudioProcessor::replaceVoiceSample (int voiceIndex, const std::string& filePath)
{
    if (! engine.replaceVoiceSampleFromFile (voiceIndex, filePath))
        return false;
    paramBank.setSamplePath (voiceIndex, filePath);
    noteStateChanged();
    return true;
}

void RezaAudioProcessor::setAllVoicesModel (reza::Model model)
{
    if constexpr (reza::kHasModelParam)
    {
        beginUndoTransaction ("Kit Engine");
        const float val = static_cast<float> (static_cast<int> (model));
        for (int v = 0; v < reza::kNumVoices; ++v)
            setParamFromUi (reza::voiceParamIndex (v, reza::VoiceParam::Model), val);
        commitUndoTransaction();
    }
    else
    {
        (void) model;
    }
}

std::string RezaAudioProcessor::getCurrentKitName() const
{
    return currentKitName;
}

bool RezaAudioProcessor::isOutputBusActiveInHost (int busIndex) const noexcept
{
    if (busIndex < 0 || busIndex >= getBusCount (false))
        return false;
    const auto* bus = getBus (false, busIndex);
    return bus != nullptr && bus->isEnabled();
}

void RezaAudioProcessor::notifyKitRoutingChanged()
{
    updateHostDisplay (juce::AudioProcessor::ChangeDetails().withNonParameterStateChanged (true));
}

void RezaAudioProcessor::triggerAudition (int voiceIndex, float velocity01) noexcept
{
    if (voiceIndex < 0 || voiceIndex >= reza::kNumVoices)
        return;

    const auto head = auditionHead.load (std::memory_order_relaxed);
    const auto tail = auditionTail.load (std::memory_order_acquire);
    if (head - tail >= kAuditionQueueSize)
        return; // Queue full, drop safely without blocking

    auditionQueue[head & kAuditionQueueMask] = { voiceIndex, std::clamp (velocity01, 0.05f, 1.0f) };
    auditionHead.store (head + 1u, std::memory_order_release);
}

void RezaAudioProcessor::applyVoiceSnapshot (int voiceIndex, const reza::VoiceSnapshot& vs)
{
    if (voiceIndex < 0 || voiceIndex >= reza::kNumVoices || ! vs.isValid())
        return;

    beginUndoTransaction ("Apply Voice");
    const auto applyGroup = [&] (const auto& params, const auto& vals)
    {
        for (std::size_t i = 0; i < params.size(); ++i)
            setParamFromUi (reza::voiceParamIndex (voiceIndex, params[i]), vals[i]);
    };

    applyGroup (reza::kVoiceSynthParams, vs.synthValues);
    applyGroup (reza::kVoiceGearParams, vs.gearValues);
    applyGroup (reza::kVoiceSculptParams, vs.sculptValues);
    applyGroup (reza::kVoiceSampleParams, vs.sampleValues);
    loadVoiceSample (voiceIndex, vs.samplePath);
    commitUndoTransaction();
}

void RezaAudioProcessor::initVoice (int voiceIndex)
{
    if (voiceIndex < 0 || voiceIndex >= reza::kNumVoices)
        return;
    beginUndoTransaction ("Init Voice");
    applyVoiceSnapshot (voiceIndex, reza::VoiceSnapshot::makeDefault());
    commitUndoTransaction();
}

void RezaAudioProcessor::copyVoiceToClipboard (int voiceIndex)
{
    if (voiceIndex < 0 || voiceIndex >= reza::kNumVoices)
        return;
    copiedVoiceSnapshot = reza::VoiceSnapshot::fromParamBank (paramBank, voiceIndex);
    hasCopiedVoice = true;
}

bool RezaAudioProcessor::pasteVoiceFromClipboard (int targetVoiceIndex)
{
    if (! hasCopiedVoice || targetVoiceIndex < 0 || targetVoiceIndex >= reza::kNumVoices)
        return false;
    beginUndoTransaction ("Paste Voice");
    applyVoiceSnapshot (targetVoiceIndex, copiedVoiceSnapshot);
    commitUndoTransaction();
    return true;
}

bool RezaAudioProcessor::swapVoices (int voiceA, int voiceB)
{
    if (voiceA < 0 || voiceA >= reza::kNumVoices
        || voiceB < 0 || voiceB >= reza::kNumVoices
        || voiceA == voiceB)
        return false;

    beginUndoTransaction ("Swap Voices");
    const auto snapA = reza::VoiceSnapshot::fromParamBank (paramBank, voiceA);
    const auto snapB = reza::VoiceSnapshot::fromParamBank (paramBank, voiceB);
    applyVoiceSnapshot (voiceA, snapB);
    applyVoiceSnapshot (voiceB, snapA);
    commitUndoTransaction();
    return true;
}

void RezaAudioProcessor::startMidiLearn (int voiceIndex) noexcept
{
    midiLearn.armNote (voiceIndex); // exclusive with the CC learn of a knob
}

void RezaAudioProcessor::cancelMidiLearn() noexcept
{
    midiLearn.cancel();
}

bool RezaAudioProcessor::applyCcLearnCapture() noexcept
{
    int cc = 0;
    reza::dsp::CcKind kind = reza::dsp::CcKind::Voice;
    int param = 0;
    if (! midiLearn.takeCcCapture (cc, kind, param))
        return false;
    if (ccMap.assign (cc, kind, param) != reza::dsp::CcAssignResult::Ok)
        return false;
    ccOverride.requestRelease(); // every knob goes back to its host value
    noteStateChanged();
    return true;
}

bool RezaAudioProcessor::clearCcFor (reza::dsp::CcKind kind, int param) noexcept
{
    const bool removed = ccMap.removeParam (kind, param);
    if (removed)
    {
        ccOverride.requestRelease();
        noteStateChanged();
    }
    return removed;
}

void RezaAudioProcessor::applyTradoLinkPreset() noexcept
{
    reza::dsp::applyTradoLink (ccMap);
    ccOverride.requestRelease();
    noteStateChanged();
}

void RezaAudioProcessor::clearAllCc() noexcept
{
    ccMap.clear();
    ccOverride.requestRelease();
    noteStateChanged();
}

bool RezaAudioProcessor::removeCc (int cc) noexcept
{
    const bool removed = ccMap.removeCc (cc);
    if (removed)
    {
        ccOverride.requestRelease();
        noteStateChanged();
    }
    return removed;
}

void RezaAudioProcessor::beginUndoTransaction (const std::string& actionLabel)
{
    undoHistory.beginTransaction (captureHostSnapshot(), currentKitName, actionLabel);
}

bool RezaAudioProcessor::commitUndoTransaction()
{
    const bool committed = undoHistory.commitTransaction (captureHostSnapshot(), currentKitName);
    if (committed)
        noteStateChanged();
    return committed;
}

void RezaAudioProcessor::cancelUndoTransaction() noexcept
{
    undoHistory.cancelTransaction();
}

bool RezaAudioProcessor::performUndo()
{
    reza::KitSnapshot outSnap;
    std::string outName;
    if (! undoHistory.undo (captureHostSnapshot(), currentKitName, outSnap, outName))
        return false;

    applyKitSnapshot (outSnap, outName);
    notifyKitRoutingChanged();
    return true;
}

bool RezaAudioProcessor::performRedo()
{
    reza::KitSnapshot outSnap;
    std::string outName;
    if (! undoHistory.redo (captureHostSnapshot(), currentKitName, outSnap, outName))
        return false;

    applyKitSnapshot (outSnap, outName);
    notifyKitRoutingChanged();
    return true;
}

bool RezaAudioProcessor::switchAbSlot (reza::AbSlot targetSlot)
{
    auto snap = captureHostSnapshot();
    std::string name = currentKitName;
    if (! abCompare.switchToSlot (targetSlot, snap, name))
        return false;

    undoHistory.cancelTransaction();
    applyKitSnapshot (snap, name);
    notifyKitRoutingChanged();
    return true;
}

void RezaAudioProcessor::copyActiveAbToOther()
{
    abCompare.copyActiveToOther (captureHostSnapshot(), currentKitName);
}

void RezaAudioProcessor::startLink()
{
    char segBuf[linkbus::kMaxSegmentName + 1] {};
    const std::string seg = linkbus::defaultSegmentName (segBuf) ? std::string (segBuf) : std::string {};
    const auto fallbackLive = valongo::userDataDirectory().getChildFile ("live");
    const auto liveDir = reza::live::resolveLiveDirectory (valongo::toStdPath (fallbackLive));
    startLinkWith (seg, liveDir, true);
}

void RezaAudioProcessor::startLinkWith (const std::string& segmentName,
                                        const std::filesystem::path& liveDirectory,
                                        bool startMessageTimer)
{
    stopLink();

    reza::live::LiveBridge::HostAdapter adapter;
    adapter.captureState = [this] { return captureTrackedState(); };
    adapter.applyPazoPatch = [this] (const reza::KitSnapshot& snap, const std::string& kitName)
    {
        return applyPazoPatch (snap, kitName);
    };
    adapter.isPlaying = [this] { return isHostPlayingNow(); };

    noteAudioBlocks();
    liveLink.start (std::move (adapter), segmentName, liveDirectory, linkbus::nowMs());
    syncPendingTrack();

    if (startMessageTimer && juce::MessageManager::getInstanceWithoutCreating() != nullptr)
        startTimer (reza::live::kTimerIntervalMs);
}

void RezaAudioProcessor::stopLink()
{
    stopTimer();
    liveLink.stop();
}

void RezaAudioProcessor::timerCallback()
{
    noteAudioBlocks();
    syncPendingTrack();
    liveLink.tick (linkbus::nowMs());
}

void RezaAudioProcessor::noteAudioBlocks() noexcept
{
    const auto blocks = audioBlockCounter.load (std::memory_order_relaxed);
    if (blocks != seenAudioBlocks)
    {
        seenAudioBlocks = blocks;
        lastAudioBlockMs = juce::Time::getMillisecondCounter();
    }
}

bool RezaAudioProcessor::isHostPlayingNow() const noexcept
{
    return hostPlayingFlag.load (std::memory_order_relaxed)
        && (juce::Time::getMillisecondCounter() - lastAudioBlockMs) < 250u;
}

void RezaAudioProcessor::syncPendingTrack()
{
    if (! trackDirty.exchange (false, std::memory_order_acquire))
        return;

    std::string nextTrack;
    {
        std::lock_guard<std::mutex> lock (trackMutex);
        nextTrack = pendingTrackName;
    }
    liveLink.setTrack (std::move (nextTrack), linkbus::nowMs());
}

void RezaAudioProcessor::noteStateChanged() noexcept
{
    try
    {
        if (auto* mm = juce::MessageManager::getInstanceWithoutCreating();
            mm != nullptr && mm->isThisTheMessageThread())
        {
            noteAudioBlocks();
            liveLink.notifyStateChanged (linkbus::nowMs());
        }
    }
    catch (...)
    {
    }
}

reza::live::TrackedState RezaAudioProcessor::captureTrackedState()
{
    reza::live::TrackedState s;
    s.snapshot = captureHostSnapshot();
    s.kitName = currentKitName;
    s.cc = captureCcSettings();
    return s;
}

bool RezaAudioProcessor::applyPazoPatch (const reza::KitSnapshot& snap, const std::string& kitName)
{
    if (! snap.isValid())
        return false;

    const std::string previousName = currentKitName;
    beginUndoTransaction ("Pazo");
    applyKitSnapshot (snap, kitName);
    commitUndoTransaction();
    // Same name: a retouch of the loaded kit. Another name: a kit that no file holds yet.
    if (currentKitName != previousName)
    {
        kitBaselines.markUnfiled (currentKitName);
        kitFiles.erase (currentKitName);
    }
    notifyKitRoutingChanged();
    return true;
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    auto* processor = new RezaAudioProcessor();
    processor->startLink();
    return processor;
}
