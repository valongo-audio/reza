#pragma once

// Complete 16-voice Drum Synthesizer Engine for Reza.
// Pure C++17, zero JUCE dependency, zero allocations, zero locks in audio path.

#include "../RezaParams.h"
#include "DspPrimitives.h"
#include "VoiceBase.h"
#include "VoiceContract.h"
#include "VoicePool.h"
#include "SlotTable.h"
#include "ChannelStrip.h"
#include "SampleLayer.h"
#include "VoiceChain.h"
#include "VoiceControlBuilder.h"
#include "MeterBank.h"
#include "MidiRouter.h"
#include "RoomDuck.h"
#include "RoomReverb.h"
#include "MasterBus.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>

namespace reza::dsp
{

/** 16-slot drum synthesizer engine (Bank A + Bank B) with 2-voice pooling per slot, choke groups, per-channel strips, and MasterBus. */
class DrumEngine
{
public:
    static constexpr int kNumOutputBuses = 1 + kNumVoices; // Bus 0 = Main Master Bus, Buses 1..16 = Direct Stereo Outs

    // Sleeping slots: a slot with no sub-voice, no sample sub-voice and a strip output below
    // -120 dBFS for kSleepAfterSamples in a row stops running until its next hit.
    static constexpr float kSleepLevel = 1.0e-6f;
    static constexpr int kSleepAfterSamples = 2048;

    DrumEngine() noexcept
    {
        slots.configureVoiceModes();
        prepare (44100.0);
    }

    void prepare (double sr) noexcept
    {
        sampleRate = sr > 1000.0 ? sr : 44100.0;

        kickFadeSamples       = std::max (1.0f, static_cast<float> (sampleRate) * 0.002f);  // 2 ms mono crossfade (Kick & Closed Hat)
        stealFadeSamples      = std::max (1.0f, static_cast<float> (sampleRate) * 0.0025f); // 2.5 ms voice-steal fade-out
        snareStealFadeSamples = std::max (1.0f, static_cast<float> (sampleRate) * 0.010f);  // 10 ms musical steal fade-out (Snare A/B)
        chokeFadeSamples      = std::max (1.0f, static_cast<float> (sampleRate) * 0.003f);  // 3 ms choke fade
        rapidRollThresholdSamples = std::max (1, static_cast<int> (sampleRate * 0.090)); // ~90 ms (1/32 roll detection)

        slots.prepare (sampleRate);

        for (auto& sp : samplePools)
            sp.prepare (sampleRate);

        for (auto& ch : channels)
            ch.prepare (sampleRate);

        for (int v = 0; v < kNumVoices; ++v)
        {
            const auto vu = static_cast<std::size_t> (v);
            sculpt[vu].prepare (sampleRate, sculptFamilyForSlot (v), kSlotTable[vu].trim);
        }

        controlBuilder.prepare (sampleRate);

        roomReverb.prepare (sampleRate);
        roomDuck.prepare (sampleRate);
        masterBus.prepare (sampleRate);
        meters.prepare (sampleRate);
        reset();
    }

    void reset() noexcept
    {
        slots.reset();

        for (auto& sp : samplePools)
            sp.reset();

        for (auto& ch : channels)
            ch.reset();

        for (auto& chain : sculpt)
            chain.reset();
        sculptSeen.fill (false); // the first block after a reset adopts the stored SCULPT values without a fade

        for (std::size_t i = 0; i < voiceHumStates.size(); ++i)
            voiceHumStates[i] = 0x51a7c319u + static_cast<std::uint32_t> (i) * 0x9e3779b9u;
        voiceHandParity.fill (0u);
        pitchBendSt = 0.0f;

        // Every slot starts awake and falls asleep after kSleepAfterSamples of silence, like after a hit: those first
        // samples set up SCULPT and the comp (Bits clock, peak blocks) the same way as a slot that never sleeps.
        slotAsleep.fill (false);
        quietSamples.fill (0);
        sleptSamples.fill (0);

        meters.reset();
        controlBuilder.reset();
        roomReverb.reset();
        roomDuck.reset();
        masterBus.reset();
    }

    /**
     * Smooth 3 ms panic fade-out across all 16 synth slots, sample layers, and Space/Room tail (zero allocs, zero locks).
     * Used by MIDI CC 120 (All Sound Off) and CC 123 (All Notes Off).
     */
    void allNotesOff() noexcept
    {
        for (int v = 0; v < kNumVoices; ++v)
            chokeSlot (v, chokeFadeSamples);
        roomReverb.triggerPanicFade();
    }

    /**
     * Handles channel-filtered MIDI CC messages relevant to drum synthesis: CC 120 / CC 123 Panic,
     * which leaves the wheel alone, and CC 121 Reset All Controllers, which recentres it.
     */
    void handleMidiController (int ccNumber, int /*ccValue*/, int midiChannel1To16, const ParamBank& params) noexcept
    {
        if (MidiRouter::shouldTriggerPanic (ccNumber, midiChannel1To16, params))
            allNotesOff();
        else if (MidiRouter::isResetAllControllers (ccNumber) && MidiRouter::matchesChannel (midiChannel1To16, params))
            pitchBendSt = 0.0f;
    }

    /** One channel-filtered wheel value for the whole plugin; only Chromatic slots follow it. */
    void handlePitchWheel (int wheelValue14, int midiChannel1To16, const ParamBank& params) noexcept
    {
        if (MidiRouter::matchesChannel (midiChannel1To16, params))
            pitchBendSt = MidiRouter::pitchBendSemitones (wheelValue14);
    }

    void noteOn (int midiNote, float velocity01, int midiChannel1To16, const ParamBank& params) noexcept
    {
        const MidiHitList hits = MidiRouter::routeNoteOn (midiNote, velocity01, midiChannel1To16, params);
        for (const auto& hit : hits)
            triggerVoice (hit.voiceIndex, hit.velocity01, params, hit.tuneOffsetSt);
    }

    void triggerVoice (int voiceIndex, float velocity01, const ParamBank& params, float hitTuneOffsetSt = 0.0f) noexcept
    {
        if (voiceIndex < 0 || voiceIndex >= kNumVoices || velocity01 <= 0.0f)
            return;

        wakeSlot (voiceIndex); // before the SCULPT trigger below, which waking would otherwise clear
        roomReverb.cancelPanicFade();
        controlBuilder.updateMacrosForSample (params, true);

        // Apply choke groups: fade out active sub-voices in other slots sharing the same choke group (1..4).
        const int chokeGroup = params.getChokeGroup (voiceIndex);
        if (chokeGroup > 0)
        {
            for (int u = 0; u < kNumVoices; ++u)
            {
                if (u != voiceIndex && params.getChokeGroup (u) == chokeGroup)
                    chokeSlot (u, chokeFadeSamples);
            }
        }

        VoiceControl ctrl = controlBuilder.makeVoiceControl (voiceIndex, params);
        const auto vuIdx = static_cast<std::size_t> (voiceIndex);
        const float handSign = ((voiceHandParity[vuIdx] & 1u) == 0u) ? 1.0f : -1.0f;
        voiceHandParity[vuIdx] ^= 1u;
        ctrl.humanizeHand = handSign;

        float vel = clampf (velocity01, 0.01f, 1.0f);
        if (ctrl.humanize01 > 1.0e-5f)
        {
            const auto hv = nextMicroVariation (voiceHumStates[vuIdx], ctrl.humanize01, handSign);
            vel = clampf (vel * hv.gainScale, 0.01f, 1.0f);
        }

        const SlotSpec& spec = kSlotTable[vuIdx];
        const float monoFade  = spec.usesKickMonoFade ? kickFadeSamples : 0.0f;
        const float stealFade = spec.usesSnareStealFade ? snareStealFadeSamples : stealFadeSamples;
        const bool continuousRetrig = resolveAnalogRetrigger (spec.analogRetrig, ctrl.model);
        const float bendSt = bendTargetSt (voiceIndex, params);

        slots.withSlot (voiceIndex, [&] (auto& pool) noexcept
        {
            pool.trigger (vel,
                          ctrl,
                          spec.mono,
                          monoFade,
                          stealFade,
                          rapidRollThresholdSamples,
                          spec.rapidRollRingScale,
                          hitTuneOffsetSt,
                          continuousRetrig,
                          bendSt);
        });
        samplePools[vuIdx].freezeBend(); // also when this hit has no sample of its own

        // SCULPT FILTER ENV restarts on every note on of the slot, velocity before Vel Curve and Humanize.
        sculpt[vuIdx].trigger (clampf (velocity01, 0.0f, 1.0f));

        // Trigger parallel Sample Layer if a buffer is published for this voice (0 locks, 0 allocs).
        const SampleLayerControl sCtrl = controlBuilder.makeSampleControl (voiceIndex, params);
        if (sCtrl.mix01 > 1.0e-4f)
        {
            LockFreeSampleSlot::HeldNode* heldNode = nullptr;
            const SampleBuffer* sBuf = sampleSlots[vuIdx].acquireReader (heldNode);
            if (sBuf != nullptr)
                samplePools[vuIdx].trigger (vel, sCtrl, sBuf, spec.sampleMono, kickFadeSamples, stealFadeSamples,
                                            hitTuneOffsetSt, bendSt);
            LockFreeSampleSlot::releaseReader (heldNode);
        }

        // Optional Snare Sympathetic Buzz: coupled slots subtly excite Snare A wires.
        if (spec.snareBuzzCoupling > 0.0f)
        {
            const float snareBuzzPct = params.getMaster (MasterParam::SnareBuzz);
            if (snareBuzzPct > 1.0e-3f)
            {
                const float strength = clampf (vel * spec.snareBuzzCoupling * (snareBuzzPct * 0.01f), 0.0f, 1.0f);
                const VoiceControl snareCtrl = controlBuilder.makeVoiceControl (1, params);
                exciteSnareSympathetic (strength, snareCtrl, bendTargetSt (1, params));
            }
        }
    }

    void processSample (float& outL, float& outR, const ParamBank& params) noexcept
    {
        float* ptrL[1] = { &outL };
        float* ptrR[1] = { &outR };
        processSampleMulti (ptrL, ptrR, 1, 0, params);
    }

    void processBlock (float* outL, float* outR, int numSamples, const ParamBank& params) noexcept
    {
        if (outL == nullptr || outR == nullptr || numSamples <= 0)
            return;

        float* ptrL[1] = { outL };
        float* ptrR[1] = { outR };
        processBlockMulti (ptrL, ptrR, 1, 0, numSamples, params);
    }

    /**
     * Multi-Out block renderer (zero allocs, zero locks).
     * Bus 0 receives voices routed to Main (or voices whose direct bus is inactive/null in the host),
     * processed through MasterBus. Buses 1..16 receive direct pre-MasterBus stereo voice outputs.
     */
    void processBlockMulti (float* const* outL,
                            float* const* outR,
                            int numOutputBuses,
                            int sampleOffset,
                            int numSamples,
                            const ParamBank& params) noexcept
    {
        if (outL == nullptr || outR == nullptr || numOutputBuses <= 0 || sampleOffset < 0 || numSamples <= 0)
            return;
        if (outL[0] == nullptr || outR[0] == nullptr)
            return;

        for (int i = 0; i < numSamples; ++i)
            processSampleMulti (outL, outR, numOutputBuses, sampleOffset + i, params);
    }

    void processSampleMulti (float* const* outL,
                             float* const* outR,
                             int numOutputBuses,
                             int sampleIndex,
                             const ParamBank& params) noexcept
    {
        controlBuilder.updateMacrosForSample (params, false);

        bool anySolo = false;
        for (int v = 0; v < kNumVoices; ++v)
        {
            if (params.getVoice (v, VoiceParam::Solo) > 0.5f)
            {
                anySolo = true;
                break;
            }
        }

        const int scopeVoice = meters.syncScopeVoice();
        const int clampedBuses = (numOutputBuses < kNumOutputBuses) ? numOutputBuses : kNumOutputBuses;
        std::array<float, kNumOutputBuses> busL {};
        std::array<float, kNumOutputBuses> busR {};
        float roomSendL = 0.0f;
        float roomSendR = 0.0f;
        float kickSumL = 0.0f; // Kick-family channel outputs, the Room Duck detector input
        float kickSumR = 0.0f;

        for (int v = 0; v < kNumVoices; ++v)
        {
            const auto vu = static_cast<std::size_t> (v);

            // A sleeping slot runs nothing but the Bits clock: no voice, SCULPT, strip, meters or Room send; its bus gets 0.
            if (slotAsleep[vu])
            {
                if (sleptSamples[vu] < kMaxSleptSamples)
                    ++sleptSamples[vu];
                sculpt[vu].tickSilentClock(); // the Bits clock keeps its exact phase (one add)
                if (v == scopeVoice)
                    meters.recordVoiceSample (v, 0.0f, scopeVoice); // the scope keeps scrolling through silence
                continue;
            }

            const VoiceControl ctrl = controlBuilder.makeVoiceControl (v, params);
            const float bendSt = bendTargetSt (v, params);
            bool synthActive = false;
            const float synthRaw = processSlot (v, ctrl, bendSt, synthActive);

            // Parallel Sample Layer blend before per-channel Drive, DJ Filter, Volume, Pan, and routing.
            float raw = synthRaw;
            bool sampleActive = false; // only a sample layer that runs counts; one frozen at Mix 0 lets the slot sleep
            const SampleLayerControl sCtrl = controlBuilder.makeSampleControl (v, params);
            if (sCtrl.mix01 > 1.0e-4f)
            {
                LockFreeSampleSlot::HeldNode* heldNode = nullptr;
                const SampleBuffer* sBuf = sampleSlots[vu].acquireReader (heldNode);
                if (sBuf != nullptr && ! sBuf->isEmpty())
                {
                    const float sampRaw = samplePools[vu].process (sCtrl, sBuf, bendSt);
                    sampleActive = samplePools[vu].anyActive();
                    raw = synthRaw * (1.0f - sCtrl.mix01) + sampRaw * sCtrl.mix01;
                    // Apply voice Drive to the Sample Layer component so hybrid synth+sample shares character
                    if (ctrl.drive01 > 1.0e-4f && sCtrl.mix01 > 0.01f)
                    {
                        // No `default`: -Wswitch flags a new engine that has not chosen its saturation.
                        float drivenSamp = sampRaw;
                        switch (ctrl.model)
                        {
                            case Model::MClub:
                                drivenSamp = softClipAsym (sampRaw, ctrl.drive01 * 0.85f);
                                break;
                            case Model::MWarm:
                            case Model::MSnap:
                            case Model::MPcm:
                            case Model::MReza:
                            case Model::Count:
                                drivenSamp = softClipSym (sampRaw, ctrl.drive01 * 0.85f);
                                break;
                        }
                        raw = synthRaw * (1.0f - sCtrl.mix01) + drivenSamp * sCtrl.mix01;
                    }
                }
                LockFreeSampleSlot::releaseReader (heldNode);
            }

            // SCULPT layer: between the engine + Sample Layer mix and the channel strip; bit exact when neutral.
            updateSculpt (v, params);
            raw = sculpt[vu].process (raw);

            const bool isMuted  = params.getVoice (v, VoiceParam::Mute) > 0.5f;
            const bool isSoloed = params.getVoice (v, VoiceParam::Solo) > 0.5f;
            const bool audible  = anySolo ? isSoloed : ! isMuted;

            const float filterPct   = params.getVoice (v, VoiceParam::Filter);
            const float volDb       = params.getVoice (v, VoiceParam::Volume);
            const float panPct      = params.getVoice (v, VoiceParam::Pan);
            const float roomSendPct = params.getVoice (v, VoiceParam::RoomSend);

            ChannelStripDynamics dyn;
            dyn.eq.hpfHz       = params.getVoice (v, VoiceParam::EqHpf);
            dyn.eq.lowDb       = params.getVoice (v, VoiceParam::EqLow);
            dyn.eq.midDb       = params.getVoice (v, VoiceParam::EqMid);
            dyn.eq.midFreqHz   = params.getVoice (v, VoiceParam::EqMidFreq);
            dyn.eq.highDb      = params.getVoice (v, VoiceParam::EqHigh);
            dyn.comp.threshDb  = params.getVoice (v, VoiceParam::CompThresh);
            dyn.comp.ratio     = params.getVoice (v, VoiceParam::CompRatio);
            dyn.comp.makeupDb  = params.getVoice (v, VoiceParam::CompMakeup);
            dyn.comp.mode      = params.getVoice (v, VoiceParam::CompMode) > 0.5f ? ChannelCompMode::Fast : ChannelCompMode::Punch;

            float chL = 0.0f;
            float chR = 0.0f;
            float sendL = 0.0f;
            float sendR = 0.0f;
            const float postLevel = channels[vu].process (
                raw, kSlotTable[vu].trim, dyn, filterPct, volDb, panPct, roomSendPct, audible, chL, chR, sendL, sendR);

            meters.recordVoiceSample (v, postLevel, scopeVoice);
            meters.recordVoiceGainReduction (v, channels[vu].gainReductionDb());

            if (synthActive || sampleActive || std::fabs (chL) >= kSleepLevel || std::fabs (chR) >= kSleepLevel)
                quietSamples[vu] = 0;
            else if (++quietSamples[vu] >= kSleepAfterSamples && sleepEnabled)
                slotAsleep[vu] = true; // takes effect from the next sample; this one is already routed below

            roomSendL += sendL;
            roomSendR += sendR;

            if (sculptFamilyForSlot (v) == SculptFamily::Kick)
            {
                kickSumL += chL;
                kickSumR += chR;
            }

            // Route to assigned Direct Out (1..16) if enabled by the host; otherwise fall back to Main (0).
            const int assignedBus = params.getOutputBus (v);
            const bool directActive = (assignedBus >= 1
                                       && assignedBus < clampedBuses
                                       && outL[assignedBus] != nullptr
                                       && outR[assignedBus] != nullptr);
            const int targetBus = directActive ? assignedBus : 0;
            busL[static_cast<std::size_t> (targetBus)] += chL;
            busR[static_cast<std::size_t> (targetBus)] += chR;
        }

        // Internal Space / Room stereo send bus feeding Main pre-MasterBus (exact 0% bypass)
        RoomControl rCtrl;
        rCtrl.size01   = params.getMaster (MasterParam::RoomSize) * 0.01f;
        rCtrl.damp01   = params.getMaster (MasterParam::RoomDamp) * 0.01f;
        rCtrl.hpfHz    = params.getMaster (MasterParam::RoomHpf);
        rCtrl.return01 = params.getMaster (MasterParam::RoomReturn) * 0.01f;

        float roomOutL = 0.0f;
        float roomOutR = 0.0f;
        roomReverb.processSample (roomSendL, roomSendR, rCtrl, roomOutL, roomOutR);
        // Kick -> Room sidechain: ducks only the return; 0 % leaves it untouched.
        roomDuck.process (kickSumL, kickSumR, params.getMaster (MasterParam::RoomDuck) * 0.01f, roomOutL, roomOutR);
        busL[0] += roomOutL;
        busR[0] += roomOutR;

        MasterControl mCtrl;
        mCtrl.glue01     = params.getMaster (MasterParam::Glue) * 0.01f;
        mCtrl.drive01    = params.getMaster (MasterParam::Drive) * 0.01f;
        mCtrl.driveMode  = params.getMasterDriveMode();
        mCtrl.transients = params.getMaster (MasterParam::Transients) * 0.01f;
        mCtrl.boom01     = params.getMaster (MasterParam::Boom) * 0.01f;
        mCtrl.tilt       = params.getMaster (MasterParam::Tilt) * 0.01f;
        mCtrl.mix01      = params.getMaster (MasterParam::Mix) * 0.01f;
        mCtrl.softClip   = params.getMaster (MasterParam::SoftClip) > 0.5f;
        mCtrl.outputDb   = params.getMaster (MasterParam::Output);

        masterBus.processSample (busL[0], busR[0], mCtrl);
        outL[0][sampleIndex] = busL[0];
        outR[0][sampleIndex] = busR[0];

        for (int b = 1; b < clampedBuses; ++b)
        {
            if (outL[b] != nullptr && outR[b] != nullptr)
            {
                const auto bu = static_cast<std::size_t> (b);
                outL[b][sampleIndex] = sanitize (busL[bu]);
                outR[b][sampleIndex] = sanitize (busR[bu]);
            }
        }
    }

    float getVoicePeak (int voiceIndex) const noexcept     { return meters.getVoicePeak (voiceIndex); }
    float consumeVoicePeak (int voiceIndex) noexcept       { return meters.consumeVoicePeak (voiceIndex); }
    float getVoiceGainReductionDb (int voiceIndex) const noexcept { return meters.getVoiceGainReductionDb (voiceIndex); }
    float consumeVoiceGainReductionDb (int voiceIndex) noexcept   { return meters.consumeVoiceGainReductionDb (voiceIndex); }

    float getMasterPeakL() const noexcept { return masterBus.getPeakL(); }
    float getMasterPeakR() const noexcept { return masterBus.getPeakR(); }
    float consumeMasterPeakL() noexcept   { return masterBus.consumePeakL(); }
    float consumeMasterPeakR() noexcept   { return masterBus.consumePeakR(); }
    float getMasterGainReductionDb() const noexcept { return masterBus.getGainReductionDb(); }
    float consumeMasterGainReductionDb() noexcept   { return masterBus.consumeGainReductionDb(); }
    bool isRoomActive() const noexcept              { return roomReverb.isActive(); }
    float getRoomDuckGain() const noexcept          { return roomDuck.currentGain(); }

    /** True while slot `voiceIndex` sleeps; tests and tools only. */
    bool isSlotAsleep (int voiceIndex) const noexcept
    {
        return voiceIndex >= 0 && voiceIndex < kNumVoices && slotAsleep[static_cast<std::size_t> (voiceIndex)];
    }

    /** Tests and tools only: with sleep off every slot runs every sample, the reference for the tail tests. */
    void setSlotSleepEnabled (bool enabled) noexcept
    {
        sleepEnabled = enabled;
        if (! enabled)
            for (int v = 0; v < kNumVoices; ++v)
                wakeSlot (v);
    }

    int numSlotsAsleep() const noexcept
    {
        return static_cast<int> (std::count (slotAsleep.begin(), slotAsleep.end(), true));
    }

    void setScopeVoice (int voiceIndex) noexcept { meters.setScopeVoice (voiceIndex); }
    int getScopeVoice() const noexcept { return meters.getScopeVoice(); }
    std::size_t readScopeSamples (float* dest, std::size_t count) const noexcept { return meters.readScopeSamples (dest, count); }
    double getScopeSampleRate() const noexcept { return meters.getScopeSampleRate(); }

    /**
     * Non-audio thread ONLY: publishes an immutable decoded SampleBuffer to a voice slot lock-free.
     * Pass nullptr to clear the voice's sample layer.
     */
    void publishVoiceSample (int voiceIndex, std::shared_ptr<const SampleBuffer> sampleBuf)
    {
        if (voiceIndex < 0 || voiceIndex >= kNumVoices)
            return;
        sampleSlots[static_cast<std::size_t> (voiceIndex)].publish (std::move (sampleBuf));
    }

    /**
     * Non-audio thread ONLY: loads, decodes, and resamples a WAV/AIFF file from disk and publishes it lock-free.
     * Missing or invalid files safely clear the slot and return false without throwing.
     */
    bool loadVoiceSampleFromFile (int voiceIndex, const std::string& filePath)
    {
        if (voiceIndex < 0 || voiceIndex >= kNumVoices)
            return false;
        if (filePath.empty())
        {
            publishVoiceSample (voiceIndex, nullptr);
            return true;
        }
        auto buf = loadSampleFileFromDisk (filePath, sampleRate);
        if (buf == nullptr)
        {
            publishVoiceSample (voiceIndex, nullptr);
            return false;
        }
        publishVoiceSample (voiceIndex, std::move (buf));
        return true;
    }

    /**
     * Non-audio thread ONLY: like loadVoiceSampleFromFile, but a missing or invalid file leaves the
     * slot as it was (sample browser, Load and drag and drop).
     */
    bool replaceVoiceSampleFromFile (int voiceIndex, const std::string& filePath)
    {
        if (voiceIndex < 0 || voiceIndex >= kNumVoices)
            return false;
        auto buf = loadSampleFileFromDisk (filePath, sampleRate);
        if (buf == nullptr)
            return false;
        publishVoiceSample (voiceIndex, std::move (buf));
        return true;
    }

    /** Non-audio thread ONLY: returns currently published SampleBuffer for UI waveform display or inspection. */
    std::shared_ptr<const SampleBuffer> getVoiceSampleNonRealtime (int voiceIndex) const noexcept
    {
        if (voiceIndex < 0 || voiceIndex >= kNumVoices)
            return nullptr;
        return sampleSlots[static_cast<std::size_t> (voiceIndex)].getCurrentBufferNonRealtime();
    }

    /**
     * Tools only (reza_render --engine-data): visits every sub-voice of the 16 slots as fn (slot, voice) to
     * swap its engine data, then prepares again so values derived in prepare() follow. Never call it while audio runs.
     */
    template <typename Fn>
    void configureVoices (Fn&& fn) noexcept
    {
        slots.forEachSlot ([&fn] (int slotIndex, auto& pool) noexcept
        {
            for (auto& voice : pool.voices)
                fn (slotIndex, voice);
        });
        prepare (sampleRate);
    }

    static constexpr float voiceBaseFreqHz (int voiceIndex, Model m) noexcept
    {
        return slotBaseFreqHz (voiceIndex, m);
    }

private:
    void chokeSlot (int voiceIndex, float fadeSamples) noexcept
    {
        if (voiceIndex >= 0 && voiceIndex < kNumVoices)
            samplePools[static_cast<std::size_t> (voiceIndex)].chokeAll (fadeSamples);

        slots.withSlot (voiceIndex, [fadeSamples] (auto& pool) noexcept
        {
            pool.chokeAll (fadeSamples);
        });
    }

    /** The wheel for a Chromatic slot, 0 for the rest; toggling Chromatic is smoothed like the wheel. */
    float bendTargetSt (int voiceIndex, const ParamBank& params) const noexcept
    {
        return params.getVoice (voiceIndex, VoiceParam::SampleChromatic) > 0.5f ? pitchBendSt : 0.0f;
    }

    /** Reads the 10 SCULPT knobs of a voice; the layer is only retargeted when one moved (setSettings takes logs). */
    void updateSculpt (int v, const ParamBank& params) noexcept
    {
        const auto vu = static_cast<std::size_t> (v);
        std::array<float, kVoiceSculptParams.size()> now;
        for (std::size_t i = 0; i < now.size(); ++i)
            now[i] = params.getVoice (v, kVoiceSculptParams[i]);

        const bool first = ! sculptSeen[vu];
        if (! first && now == sculptLast[vu])
            return;
        sculptSeen[vu] = true;
        sculptLast[vu] = now;

        SculptSettings s;
        s.colorMode    = static_cast<SculptColorMode> (std::clamp (static_cast<int> (std::lround (now[0])), 0, kSculptColorModes - 1));
        s.colorAmount  = clampf (now[1] * 0.01f, 0.0f, 1.0f);
        s.filterMode   = static_cast<SculptFilterMode> (std::clamp (static_cast<int> (std::lround (now[2])), 0, 2));
        s.cutoffHz     = now[3];
        s.envAmount    = clampf (now[4] * 0.01f, -1.0f, 1.0f);
        s.reso         = clampf (now[5] * 0.01f, 0.0f, 1.0f);
        s.snapAmount   = clampf (now[6] * 0.01f, 0.0f, 1.0f);
        s.snapHz       = now[7];
        s.exciteAmount = clampf (now[8] * 0.01f, 0.0f, 1.0f);
        s.focusHz      = now[9];
        sculpt[vu].setSettings (s, first);
    }

    float processSlot (int voiceIndex, const VoiceControl& ctrl, float bendSt, bool& stillActive) noexcept
    {
        return slots.withSlot (voiceIndex, [&ctrl, bendSt, &stillActive] (auto& pool) noexcept -> float
        {
            const float out = pool.process (ctrl, bendSt);
            stillActive = pool.activeMask != 0u;
            return out;
        });
    }

    /**
     * Wakes a sleeping slot. Every path that starts a sub-voice comes through here first: triggerVoice
     * and the Snare Buzz (a choke only fades sub-voices that already sound). The slot comes from silence: the linear
     * filter states of SCULPT, EQ and strip restart from zero and the smoothers jump to the current targets, while
     * the memories that still matter on the next hit (SCULPT's level followers and Bits clock, the comp detector and
     * its release) catch up on the slept samples as if the slot had kept running.
     */
    void wakeSlot (int voiceIndex) noexcept
    {
        const auto vu = static_cast<std::size_t> (voiceIndex);
        quietSamples[vu] = 0;
        if (! slotAsleep[vu])
            return;

        slotAsleep[vu] = false;
        const int slept = sleptSamples[vu];
        sleptSamples[vu] = 0;
        slots.withSlot (voiceIndex, [slept] (auto& pool) noexcept { pool.skipIdleSamples (slept); });
        samplePools[vu].reset();          // no sub-voice plays while asleep; this restarts its DJ filter and smoothers
        sculpt[vu].skipSilence (slept);
        sculptSeen[vu] = false;           // the next updateSculpt adopts the stored values without a fade
        channels[vu].wakeFromSilence (slept);
    }

    void exciteSnareSympathetic (float strength01, const VoiceControl& snareCtrl, float bendSt) noexcept
    {
        if (strength01 <= 1.0e-4f)
            return;

        wakeSlot (1); // Snare A

        if (slots.exciteSnareSympathetic (strength01, snareCtrl, bendSt))
            samplePools[1].freezeBend(); // Snare A: a freshly claimed sub-voice is a new hit
    }

    double sampleRate = 44100.0;
    float kickFadeSamples = 88.2f;
    float stealFadeSamples = 110.25f;
    float snareStealFadeSamples = 441.0f;
    float chokeFadeSamples = 132.3f;
    int rapidRollThresholdSamples = 3969;
    float pitchBendSt = 0.0f; // audio thread only

    VoiceSlotBank slots;

    std::array<LockFreeSampleSlot, kNumVoices> sampleSlots {};
    std::array<SampleVoicePool, kNumVoices> samplePools {};
    std::array<ChannelStrip, kNumVoices> channels {};
    std::array<VoiceChain, kNumVoices> sculpt {};
    std::array<std::array<float, kVoiceSculptParams.size()>, kNumVoices> sculptLast {};
    std::array<bool, kNumVoices> sculptSeen {};
    std::array<std::uint32_t, kNumVoices> voiceHumStates {};
    std::array<std::uint8_t, kNumVoices> voiceHandParity {};
    static constexpr int kMaxSleptSamples = 1000000; // the roll detector saturates there too
    bool sleepEnabled = true;
    std::array<bool, kNumVoices> slotAsleep {};
    std::array<int, kNumVoices> quietSamples {};
    std::array<int, kNumVoices> sleptSamples {};
    MeterBank meters;
    VoiceControlBuilder controlBuilder;
    RoomReverb roomReverb;
    RoomDuck roomDuck;
    MasterBus masterBus;
};

} // namespace reza::dsp
