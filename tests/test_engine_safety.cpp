#include "check.h"
#include "dsp/DrumEngine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace
{

constexpr int kBuses = reza::dsp::DrumEngine::kNumOutputBuses;

struct ScheduledEvent
{
    int samplePos = 0;
    enum class Kind { NoteOn, MidiCc, ParamModel, ParamMacro } kind = Kind::NoteOn;
    int a = 0;    // note, cc, or voice index
    float b = 0.0f; // velocity, model, or macro value
    int ch = 1;
};

struct MultiBusBuffer
{
    std::array<std::vector<float>, kBuses> L;
    std::array<std::vector<float>, kBuses> R;

    explicit MultiBusBuffer (int frames)
    {
        for (int b = 0; b < kBuses; ++b)
        {
            const auto bu = static_cast<std::size_t> (b);
            L[bu].assign (static_cast<std::size_t> (frames), 0.0f);
            R[bu].assign (static_cast<std::size_t> (frames), 0.0f);
        }
    }
};

std::shared_ptr<const reza::dsp::SampleBuffer> makeTestSample (double sr)
{
    auto buf = std::make_shared<reza::dsp::SampleBuffer>();
    buf->sampleRate = sr;
    buf->filePath = "engine_safety_test.wav";
    const int n = std::max (64, static_cast<int> (std::lround (sr * 0.08)));
    buf->samples.resize (static_cast<std::size_t> (n));
    for (int i = 0; i < n; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        buf->samples[static_cast<std::size_t> (i)] =
            static_cast<float> (0.7 * std::exp (-t * 35.0) * std::sin (6.283185307179586 * 220.0 * t));
    }
    return buf;
}

/** Renders a deterministic multi-event scenario splitting blocks at event boundaries, using a block-size schedule. */
MultiBusBuffer renderWithBlockPattern (reza::dsp::DrumEngine& engine,
                                       reza::ParamBank& params,
                                       const std::vector<ScheduledEvent>& events,
                                       int totalFrames,
                                       const std::vector<int>& blockSizes)
{
    MultiBusBuffer out (totalFrames);
    std::array<float*, kBuses> ptrL {};
    std::array<float*, kBuses> ptrR {};
    for (int b = 0; b < kBuses; ++b)
    {
        const auto bu = static_cast<std::size_t> (b);
        ptrL[bu] = out.L[bu].data();
        ptrR[bu] = out.R[bu].data();
    }

    std::size_t evIdx = 0;
    std::size_t blkIdx = 0;
    int pos = 0;

    while (pos < totalFrames)
    {
        const int hostBlock = blockSizes[blkIdx % blockSizes.size()];
        ++blkIdx;
        const int blkEnd = std::min (totalFrames, pos + hostBlock);

        while (pos < blkEnd)
        {
            while (evIdx < events.size() && events[evIdx].samplePos == pos)
            {
                const auto& e = events[evIdx];
                switch (e.kind)
                {
                    case ScheduledEvent::Kind::NoteOn:
                        engine.noteOn (e.a, e.b, e.ch, params);
                        break;
                    case ScheduledEvent::Kind::MidiCc:
                        engine.handleMidiController (e.a, 0, e.ch, params);
                        break;
                    case ScheduledEvent::Kind::ParamModel:
                        params.setVoice (e.a, reza::VoiceParam::Model, e.b);
                        break;
                    case ScheduledEvent::Kind::ParamMacro:
                        params.setMaster (static_cast<reza::MasterParam> (e.a), e.b);
                        break;
                }
                ++evIdx;
            }

            int segEnd = blkEnd;
            if (evIdx < events.size() && events[evIdx].samplePos < segEnd)
                segEnd = events[evIdx].samplePos;

            const int len = segEnd - pos;
            if (len > 0)
            {
                engine.processBlockMulti (ptrL.data(), ptrR.data(), kBuses, pos, len, params);
                pos = segEnd;
            }
        }
    }
    return out;
}

bool buffersBitEqual (const MultiBusBuffer& a, const MultiBusBuffer& b, int frames, float& outPeak, int& outNanInf)
{
    outPeak = 0.0f;
    outNanInf = 0;
    bool eq = true;

    for (int bus = 0; bus < kBuses; ++bus)
    {
        const auto bu = static_cast<std::size_t> (bus);
        for (int i = 0; i < frames; ++i)
        {
            const auto idx = static_cast<std::size_t> (i);
            const float aL = a.L[bu][idx], aR = a.R[bu][idx];
            const float bL = b.L[bu][idx], bR = b.R[bu][idx];
            if (! std::isfinite (aL) || ! std::isfinite (aR) || ! std::isfinite (bL) || ! std::isfinite (bR))
                ++outNanInf;
            else
                outPeak = std::max ({ outPeak, std::fabs (aL), std::fabs (aR), std::fabs (bL), std::fabs (bR) });

            std::uint32_t uaL = 0, ubL = 0, uaR = 0, ubR = 0;
            std::memcpy (&uaL, &aL, sizeof (uaL));
            std::memcpy (&ubL, &bL, sizeof (ubL));
            std::memcpy (&uaR, &aR, sizeof (uaR));
            std::memcpy (&ubR, &bR, sizeof (ubR));
            if (uaL != ubL || uaR != ubR)
                eq = false;
        }
    }
    return eq;
}

void setupRichParams (reza::ParamBank& params, reza::Model m)
{
    params.applySnapshot (reza::KitSnapshot::makeDefault());
    params.setAllVoicesModel (m);
    params.setMaster (reza::MasterParam::Glue, 40.0f);
    params.setMaster (reza::MasterParam::Drive, 35.0f);
    params.setMaster (reza::MasterParam::DriveMode, static_cast<float> (static_cast<int> (m) % reza::kNumMasterDriveModes));
    params.setMaster (reza::MasterParam::Transients, 25.0f);
    params.setMaster (reza::MasterParam::Boom, 20.0f);
    params.setMaster (reza::MasterParam::Tilt, -15.0f);
    params.setMaster (reza::MasterParam::RoomReturn, 40.0f);
    params.setMaster (reza::MasterParam::SnareBuzz, 55.0f);
    params.setMaster (reza::MasterParam::MacroDecay, 15.0f);
    params.setMaster (reza::MasterParam::MacroTone, -10.0f);
    params.setMaster (reza::MasterParam::MacroPunch, 20.0f);
    params.setMaster (reza::MasterParam::MacroTune, 2.0f);

    for (int v = 0; v < reza::kNumVoices; ++v)
    {
        params.setOutputBus (v, (v % 3 == 0) ? 0 : (v + 1));
        params.setVoice (v, reza::VoiceParam::RoomSend, (v % 2 == 1) ? 35.0f : 0.0f);
        params.setVoice (v, reza::VoiceParam::Filter, (v % 4 == 1) ? -30.0f : ((v % 4 == 3) ? 30.0f : 0.0f));
    }
    params.setVoice (0, reza::VoiceParam::SampleMix, 45.0f);
    params.setVoice (5, reza::VoiceParam::SampleChromatic, 1.0f);
    params.setVoice (5, reza::VoiceParam::SampleChromaticRange, 12.0f);
}

std::vector<ScheduledEvent> makeRichEvents (double sr)
{
    const auto at = [sr] (double ms) { return static_cast<int> (std::lround (sr * ms * 0.001)); };
    std::vector<ScheduledEvent> ev {
        { at (0.0),   ScheduledEvent::Kind::NoteOn, 36, 0.95f, 1 }, // Kick A (+ sample + SnareBuzz)
        { at (0.0),   ScheduledEvent::Kind::NoteOn, 46, 0.90f, 1 }, // Open Hat
        { at (7.3),   ScheduledEvent::Kind::NoteOn, 38, 0.85f, 1 }, // Snare A
        { at (15.1),  ScheduledEvent::Kind::NoteOn, 47, 0.82f, 1 }, // Mid Tom (slot 15)
        { at (22.7),  ScheduledEvent::Kind::NoteOn, 39, 0.88f, 1 }, // Clap (slot 2)
        { at (28.4),  ScheduledEvent::Kind::NoteOn, 42, 0.90f, 1 }, // Closed Hat chokes Open Hat
        { at (35.0),  ScheduledEvent::Kind::NoteOn, 38, 0.72f, 1 }, // Rapid roll hit 2
        { at (48.2),  ScheduledEvent::Kind::NoteOn, 38, 0.96f, 1 }, // Rapid roll hit 3
        { at (55.5),  ScheduledEvent::Kind::NoteOn, 39, 0.80f, 1 }, // Overlapping Clap (slot 2)
        { at (63.9),  ScheduledEvent::Kind::NoteOn, 49, 0.86f, 1 }, // Crash
        { at (74.1),  ScheduledEvent::Kind::ParamMacro, static_cast<int> (reza::MasterParam::MacroDecay), -25.0f, 1 },
        { at (81.0),  ScheduledEvent::Kind::NoteOn, 52, 0.84f, 1 }, // Chromatic Low Tom (+7 st from 45)
        { at (95.0),  ScheduledEvent::Kind::NoteOn, 51, 0.88f, 1 }, // Ride
        { at (112.0), ScheduledEvent::Kind::MidiCc, 123, 0.0f, 1 }, // CC 123 Panic
        { at (130.0), ScheduledEvent::Kind::NoteOn, 35, 0.92f, 1 }, // Kick B resumes after panic
        { at (142.5), ScheduledEvent::Kind::NoteOn, 47, 0.85f, 1 }, // Mid Tom resumes after panic
    };
    std::stable_sort (ev.begin(), ev.end(), [] (const ScheduledEvent& x, const ScheduledEvent& y)
    {
        return x.samplePos < y.samplePos;
    });
    return ev;
}

} // namespace

TEST (engine_block_size_invariance)
{
    constexpr double kSr = 48000.0;
    constexpr int kFrames = 8400; // 175 ms
    const auto sample = makeTestSample (kSr);
    const auto events = makeRichEvents (kSr);

    const std::vector<std::vector<int>> patterns {
        { 13 },
        { 64 },
        { 256 },
        { 512 },
        { 1, 7, 13, 31, 64, 127, 256, 3, 512, 19 }
    };

    for (int m = 0; m < reza::kNumModels; ++m)
    {
        const auto model = static_cast<reza::Model> (m);

        reza::ParamBank refParams;
        setupRichParams (refParams, model);
        const auto refEngineOwner = std::make_unique<reza::dsp::DrumEngine>();
        reza::dsp::DrumEngine& refEngine = *refEngineOwner;
        refEngine.publishVoiceSample (0, sample);
        refEngine.prepare (kSr);
        const auto refOut = renderWithBlockPattern (refEngine, refParams, events, kFrames, { 1 });

        for (const auto& pat : patterns)
        {
            reza::ParamBank testParams;
            setupRichParams (testParams, model);
            const auto testEngineOwner = std::make_unique<reza::dsp::DrumEngine>();
            reza::dsp::DrumEngine& testEngine = *testEngineOwner;
            testEngine.publishVoiceSample (0, sample);
            testEngine.prepare (kSr);
            const auto testOut = renderWithBlockPattern (testEngine, testParams, events, kFrames, pat);

            float peak = 0.0f;
            int nanInf = 0;
            const bool equal = buffersBitEqual (refOut, testOut, kFrames, peak, nanInf);
            CHECK (equal);
            CHECK (nanInf == 0);
            CHECK (peak > 0.01f);
        }
    }
}

TEST (engine_repeated_prepare_clean_state)
{
    constexpr std::array<double, 3> kFinalRates {{ 44100.0, 48000.0, 96000.0 }};

    struct Stage
    {
        double sr;
        int blockSize;
        reza::Model model;
    };
    const std::array<Stage, 4> dirtyStages {{
        { 44100.0,   64, reza::Model::MClub },
        { 96000.0, 1024, reza::Model::MClub },
        { 48000.0,   32, reza::Model::MClub },
        { 44100.0,  512, reza::Model::MClub }
    }};

    for (const double finalSr : kFinalRates)
    {
        const int finalFrames = static_cast<int> (std::lround (finalSr * 0.16));
        const auto finalSample = makeTestSample (finalSr);
        const auto finalEvents = makeRichEvents (finalSr);

        const auto dirtyEngineOwner = std::make_unique<reza::dsp::DrumEngine>();
        reza::dsp::DrumEngine& dirtyEngine = *dirtyEngineOwner;

        // Pollute every subsystem across multiple sample rates and block sizes
        for (const auto& st : dirtyStages)
        {
            dirtyEngine.prepare (st.sr);
            dirtyEngine.publishVoiceSample (0, makeTestSample (st.sr));
            dirtyEngine.publishVoiceSample (4, makeTestSample (st.sr));

            reza::ParamBank p;
            setupRichParams (p, st.model);
            p.setVoice (4, reza::VoiceParam::SampleMix, 75.0f);
            for (int v = 0; v < reza::kNumVoices; ++v)
                dirtyEngine.noteOn (p.getMidiNote (v), 0.95f, 1, p);

            std::vector<float> tmpL (static_cast<std::size_t> (st.blockSize), 0.0f);
            std::vector<float> tmpR (static_cast<std::size_t> (st.blockSize), 0.0f);
            dirtyEngine.processBlock (tmpL.data(), tmpR.data(), st.blockSize, p);
            dirtyEngine.handleMidiController (123, 0, 1, p);
            dirtyEngine.processBlock (tmpL.data(), tmpR.data(), st.blockSize, p);
        }

        // Clear extra sample slot 4; publish identical final sample on slot 0 for both engines
        dirtyEngine.publishVoiceSample (4, nullptr);
        dirtyEngine.publishVoiceSample (0, finalSample);
        dirtyEngine.prepare (finalSr);

        // Immediately after prepare(), peaks and room active flag must be clean
        CHECK (! dirtyEngine.isRoomActive());
        for (int v = 0; v < reza::kNumVoices; ++v)
            CHECK (dirtyEngine.getVoicePeak (v) == 0.0f);

        // Compare bit-identically against a freshly constructed engine prepared once at finalSr
        for (int mi = 0; mi < reza::kNumModels; ++mi)
        {
            const auto model = static_cast<reza::Model> (mi);
            dirtyEngine.prepare (finalSr);

            const auto freshEngineOwner = std::make_unique<reza::dsp::DrumEngine>();
            reza::dsp::DrumEngine& freshEngine = *freshEngineOwner;
            freshEngine.publishVoiceSample (0, finalSample);
            freshEngine.prepare (finalSr);

            reza::ParamBank pDirty;
            reza::ParamBank pFresh;
            setupRichParams (pDirty, model);
            setupRichParams (pFresh, model);

            const auto outDirty = renderWithBlockPattern (dirtyEngine, pDirty, finalEvents, finalFrames, { 128 });
            const auto outFresh = renderWithBlockPattern (freshEngine, pFresh, finalEvents, finalFrames, { 128 });

            float peak = 0.0f;
            int nanInf = 0;
            const bool equal = buffersBitEqual (outDirty, outFresh, finalFrames, peak, nanInf);
            CHECK (equal);
            CHECK (nanInf == 0);
            CHECK (peak > 0.01f);
        }
    }
}

TEST (slot_table_and_voice_contract_invariants)
{
    using namespace reza::dsp;

    static_assert (kSlotTable.size() == static_cast<std::size_t> (reza::kNumVoices));
    static_assert (kSatisfiesVoiceContract<KickVoice>);
    static_assert (kSatisfiesVoiceContract<SnareVoice>);
    static_assert (kSatisfiesVoiceContract<ClapVoice>);
    static_assert (kSatisfiesVoiceContract<HatVoice>);
    static_assert (kSatisfiesVoiceContract<TomVoice>);
    static_assert (kSatisfiesVoiceContract<PercVoice>);
    static_assert (kSatisfiesVoiceContract<CymbalVoice>);
    static_assert (kSatisfiesVoiceContract<CongaVoice>);
    static_assert (kSatisfiesVoiceContract<ShakerVoice>);
    static_assert (kSlotTable[15].trim == 0.67f);
    static_assert (kSlotTable[15].snareBuzzCoupling == 0.75f);
    static_assert (kSlotTable[15].analogRetrig == AnalogRetrigPolicy::ModelControlled);
    static_assert (slotBaseFreqHz (15, reza::Model::MClub) == TomVoice::baseFreqHz (reza::Model::MClub, TomRegister::Mid));

    // Verify optional capability detection precision (true where implemented, false elsewhere)
    static_assert (HasExciteSympathetic<SnareVoice>::value);
    static_assert (! HasExciteSympathetic<KickVoice>::value);
    static_assert (! HasExciteSympathetic<TomVoice>::value);

    // Verify non-conforming mock fails the contract trait cleanly
    struct IncompleteVoice
    {
        void reset() noexcept {}
    };
    static_assert (! kSatisfiesVoiceContract<IncompleteVoice>);

    for (int v = 0; v < reza::kNumVoices; ++v)
    {
        const auto& spec = kSlotTable[static_cast<std::size_t> (v)];
        CHECK (spec.seedBase == static_cast<std::uint32_t> (v * 10));
        CHECK (spec.trim > 0.0f && spec.trim <= 1.0f);
        CHECK (spec.rapidRollRingScale > 0.0f && spec.rapidRollRingScale <= 1.0f);
        CHECK (spec.snareBuzzCoupling >= 0.0f && spec.snareBuzzCoupling <= 1.0f);
        CHECK (spec.baseFreqFn != nullptr);

        for (int m = 0; m < reza::kNumModels; ++m)
        {
            const auto model = static_cast<reza::Model> (m);
            const float f = DrumEngine::voiceBaseFreqHz (v, model);
            CHECK (f > 20.0f && f < 20000.0f);
            CHECK (f == spec.baseFreqFn (model));
        }
    }

    // Out-of-range fallback matches legacy contract
    CHECK (DrumEngine::voiceBaseFreqHz (-1, reza::Model::MClub) == 100.0f);
    CHECK (DrumEngine::voiceBaseFreqHz (reza::kNumVoices, reza::Model::MClub) == 100.0f);
}

TEST (snare_buzz_does_not_revive_fading_snare)
{
    constexpr double sr = 44100.0;
    constexpr int kFadeWait = 88;    // ~2 ms into 3 ms choke fade (fadeGain ~ 0.33)
    constexpr int kPostFade = 160;   // ~3.6 ms after kick (past remaining choke fade)
    constexpr int kMeasureN = 1024;  // ~23 ms measurement window

    auto setupParams = [] (reza::ParamBank& p)
    {
        p.applySnapshot (reza::KitSnapshot::makeDefault());
        p.setAllVoicesModel (reza::Model::MClub);
        p.setVoice (1, reza::VoiceParam::Decay, 85.0f);
        p.setVoice (1, reza::VoiceParam::Solo, 1.0f); // isolate Snare A on Main bus
        p.setMaster (reza::MasterParam::SnareBuzz, 60.0f);
        p.setMaster (reza::MasterParam::RoomReturn, 0.0f);
    };

    auto computeRms = [] (const std::vector<float>& buf, int start, int count) -> float
    {
        double sumSq = 0.0;
        for (int i = 0; i < count; ++i)
        {
            const float x = buf[static_cast<std::size_t> (start + i)];
            sumSq += static_cast<double> (x) * static_cast<double> (x);
        }
        return static_cast<float> (std::sqrt (sumSq / static_cast<double> (count)));
    };

    // Reference: pure sympathetic buzz from Kick A on a silent Snare A
    reza::ParamBank params;
    setupParams (params);
    float refBuzzRms = 0.0f;
    {
        const auto refOwner = std::make_unique<reza::dsp::DrumEngine>();
        reza::dsp::DrumEngine& ref = *refOwner;
        ref.prepare (sr);
        ref.triggerVoice (0, 1.0f, params);
        std::vector<float> l (static_cast<std::size_t> (kPostFade + kMeasureN), 0.0f);
        std::vector<float> r (l.size(), 0.0f);
        ref.processBlock (l.data(), r.data(), static_cast<int> (l.size()), params);
        refBuzzRms = computeRms (l, kPostFade, kMeasureN);
        CHECK (refBuzzRms > 1.0e-4f);
    }

    // Reference: full un-choked Snare A RMS at the same point in its tail
    float fullSnareRms = 0.0f;
    {
        const auto fullOwner = std::make_unique<reza::dsp::DrumEngine>();
        reza::dsp::DrumEngine& full = *fullOwner;
        full.prepare (sr);
        full.triggerVoice (1, 1.0f, params);
        std::vector<float> l (static_cast<std::size_t> (88 + kFadeWait + kPostFade + kMeasureN), 0.0f);
        std::vector<float> r (l.size(), 0.0f);
        full.processBlock (l.data(), r.data(), static_cast<int> (l.size()), params);
        fullSnareRms = computeRms (l, 88 + kFadeWait + kPostFade, kMeasureN);
        CHECK (fullSnareRms > refBuzzRms * 5.0f);
    }

    // Case 1: Single Snare A choked via CC 123 (allNotesOff), Kick + SnareBuzz fires mid-fade.
    // Free slots exist (slots 1..5); slot 0 must finish fading out rather than jumping back to gain 1.0.
    {
        const auto engOwner = std::make_unique<reza::dsp::DrumEngine>();
        reza::dsp::DrumEngine& eng = *engOwner;
        eng.prepare (sr);
        eng.triggerVoice (1, 1.0f, params);

        std::vector<float> warmL (88, 0.0f), warmR (88, 0.0f);
        eng.processBlock (warmL.data(), warmR.data(), 88, params);

        eng.allNotesOff();

        std::vector<float> fadeL (kFadeWait, 0.0f), fadeR (kFadeWait, 0.0f);
        eng.processBlock (fadeL.data(), fadeR.data(), kFadeWait, params);

        eng.triggerVoice (0, 1.0f, params); // Kick A -> exciteSnareSympathetic

        std::vector<float> postL (static_cast<std::size_t> (kPostFade + kMeasureN), 0.0f);
        std::vector<float> postR (postL.size(), 0.0f);
        eng.processBlock (postL.data(), postR.data(), static_cast<int> (postL.size()), params);

        const float postRms = computeRms (postL, kPostFade, kMeasureN);
        // Must stay close to pure sympathetic buzz, not revive the full snare body,
        // and still produce sympathetic buzz on a free slot.
        CHECK (postRms > refBuzzRms * 0.5f);
        CHECK (postRms < refBuzzRms * 2.0f);
        CHECK (postRms < fullSnareRms * 0.25f);
    }

    // Case 2: All 6 Snare A sub-voices busy and fading (6 chromatic hits -> allNotesOff -> mid-fade -> Kick + Buzz).
    // No fading slot may be revived or disturbed; output must match SnareBuzz = 0% identically.
    {
        reza::ParamBank noBuzzParams;
        setupParams (noBuzzParams);
        noBuzzParams.setMaster (reza::MasterParam::SnareBuzz, 0.0f);

        auto renderAllSixFading = [&] (const reza::ParamBank& p)
        {
            const auto engOwner = std::make_unique<reza::dsp::DrumEngine>();
            reza::dsp::DrumEngine& eng = *engOwner;
            eng.prepare (sr);
            for (int i = 0; i < 6; ++i)
            {
                eng.triggerVoice (1, 1.0f, p, static_cast<float> (i));
                std::vector<float> stepL (16, 0.0f), stepR (16, 0.0f);
                eng.processBlock (stepL.data(), stepR.data(), 16, p);
            }

            eng.allNotesOff();

            std::vector<float> fadeL (kFadeWait, 0.0f), fadeR (kFadeWait, 0.0f);
            eng.processBlock (fadeL.data(), fadeR.data(), kFadeWait, p);

            eng.triggerVoice (0, 1.0f, p); // Kick A -> exciteSnareSympathetic

            std::vector<float> postL (static_cast<std::size_t> (kPostFade + kMeasureN), 0.0f);
            std::vector<float> postR (postL.size(), 0.0f);
            eng.processBlock (postL.data(), postR.data(), static_cast<int> (postL.size()), p);
            return postL;
        };

        const auto postBuzz = renderAllSixFading (params);
        const auto postNoBuzz = renderAllSixFading (noBuzzParams);

        float maxDiff = 0.0f;
        for (std::size_t i = 0; i < postBuzz.size(); ++i)
            maxDiff = std::max (maxDiff, std::fabs (postBuzz[i] - postNoBuzz[i]));

        CHECK (maxDiff == 0.0f);
        CHECK (computeRms (postBuzz, kPostFade, kMeasureN) < fullSnareRms * 0.25f);
    }

    // Case 3: Kick A and Snare A share Choke Group 1 with SnareBuzz > 0.
    // Kick A chokes Snare A and calls exciteSnareSympathetic in the same triggerVoice call;
    // the choke must NOT be cancelled by SnareBuzz.
    {
        reza::ParamBank chokeParams;
        setupParams (chokeParams);
        chokeParams.setChokeGroup (0, 1);
        chokeParams.setChokeGroup (1, 1);

        const auto engOwner = std::make_unique<reza::dsp::DrumEngine>();
        reza::dsp::DrumEngine& eng = *engOwner;
        eng.prepare (sr);
        eng.triggerVoice (1, 1.0f, chokeParams);

        std::vector<float> warmL (88, 0.0f), warmR (88, 0.0f);
        eng.processBlock (warmL.data(), warmR.data(), 88, chokeParams);

        eng.triggerVoice (0, 1.0f, chokeParams); // chokes Snare A AND excites snare buzz

        std::vector<float> postL (static_cast<std::size_t> (kPostFade + kMeasureN), 0.0f);
        std::vector<float> postR (postL.size(), 0.0f);
        eng.processBlock (postL.data(), postR.data(), static_cast<int> (postL.size()), chokeParams);

        const float postRms = computeRms (postL, kPostFade, kMeasureN);
        CHECK (postRms < refBuzzRms * 2.5f);
        CHECK (postRms < fullSnareRms * 0.25f);
    }
}

TEST (f24_5_1_voice_control_glide)
{
    constexpr double kSr = 48000.0;
    constexpr int kTauSamples = static_cast<int> (kSr * 0.015);     // 15 ms (~63% of step)
    constexpr int kSettleSamples = static_cast<int> (kSr * 0.250);  // 250 ms (converged to exact target)

    auto bitEqual = [] (float a, float b)
    {
        std::uint32_t ua = 0, ub = 0;
        std::memcpy (&ua, &a, sizeof (ua));
        std::memcpy (&ub, &b, sizeof (ub));
        return ua == ub;
    };
    auto pct = [] (float p) { return p * 0.01f; };

    // 1. Every engine glides smoothly on Tone, Punch, Drive, and all Gear fields, and converges to exact target.
    for (int mi = 0; mi < reza::kNumModels; ++mi)
    {
        const auto m = static_cast<reza::Model> (mi);
        reza::ParamBank params;
        params.applySnapshot (reza::KitSnapshot::makeDefault());
        params.setVoice (0, reza::VoiceParam::Model, static_cast<float> (m));
        params.setVoice (0, reza::VoiceParam::Tone, 20.0f);
        params.setVoice (0, reza::VoiceParam::Punch, 15.0f);
        params.setVoice (0, reza::VoiceParam::Drive, 10.0f);
        params.setVoice (0, reza::VoiceParam::GearPitchDepth, 50.0f);
        params.setVoice (0, reza::VoiceParam::GearPitchTime, 50.0f);
        params.setVoice (0, reza::VoiceParam::GearBodyNoise, -50.0f);
        params.setVoice (0, reza::VoiceParam::GearVelCurve, -40.0f);

        reza::dsp::VoiceControlBuilder builder;
        builder.prepare (kSr);

        // Initial sample snaps to exact targets (bit-exact static identity).
        builder.updateMacrosForSample (params, false);
        const auto c0 = builder.makeVoiceControl (0, params);
        CHECK (bitEqual (c0.tone01, pct (20.0f)));
        CHECK (bitEqual (c0.punch01, pct (15.0f)));
        CHECK (bitEqual (c0.drive01, pct (10.0f)));
        CHECK (bitEqual (c0.gearPitchDepth, pct (50.0f)));
        CHECK (bitEqual (c0.gearPitchTime, pct (50.0f)));
        CHECK (bitEqual (c0.gearBodyNoise, pct (-50.0f)));
        CHECK (bitEqual (c0.gearVelCurve, pct (-40.0f)));

        // Static controls across 128 samples remain bit-for-bit exact.
        for (int i = 0; i < 128; ++i)
            builder.updateMacrosForSample (params, false);
        const auto cStatic = builder.makeVoiceControl (0, params);
        CHECK (bitEqual (cStatic.tone01, c0.tone01));
        CHECK (bitEqual (cStatic.punch01, c0.punch01));
        CHECK (bitEqual (cStatic.drive01, c0.drive01));
        CHECK (bitEqual (cStatic.gearPitchDepth, c0.gearPitchDepth));
        CHECK (bitEqual (cStatic.gearPitchTime, c0.gearPitchTime));
        CHECK (bitEqual (cStatic.gearBodyNoise, c0.gearBodyNoise));
        CHECK (bitEqual (cStatic.gearVelCurve, c0.gearVelCurve));

        // Step all Tone, Punch, Drive, and Gear targets simultaneously.
        params.setVoice (0, reza::VoiceParam::Tone, 90.0f);
        params.setVoice (0, reza::VoiceParam::Punch, 85.0f);
        params.setVoice (0, reza::VoiceParam::Drive, 80.0f);
        params.setVoice (0, reza::VoiceParam::GearPitchDepth, 180.0f);
        params.setVoice (0, reza::VoiceParam::GearPitchTime, 200.0f);
        params.setVoice (0, reza::VoiceParam::GearBodyNoise, 75.0f);
        params.setVoice (0, reza::VoiceParam::GearVelCurve, 60.0f);

        // After 1 sample: small smooth increment, NO full step jump.
        builder.updateMacrosForSample (params, false);
        const auto c1 = builder.makeVoiceControl (0, params);
        CHECK (c1.tone01 > 0.20f && c1.tone01 < 0.22f);
        CHECK (c1.punch01 > 0.15f && c1.punch01 < 0.17f);
        CHECK (c1.drive01 > 0.10f && c1.drive01 < 0.12f);
        CHECK (c1.gearPitchDepth > 0.50f && c1.gearPitchDepth < 0.53f);
        CHECK (c1.gearPitchTime > 0.50f && c1.gearPitchTime < 0.53f);
        CHECK (c1.gearBodyNoise > -0.50f && c1.gearBodyNoise < -0.47f);
        CHECK (c1.gearVelCurve > -0.40f && c1.gearVelCurve < -0.37f);

        // After 1 tau (~15 ms): smoothly mid-way (~63% of step).
        for (int i = 1; i < kTauSamples; ++i)
            builder.updateMacrosForSample (params, false);
        const auto cMid = builder.makeVoiceControl (0, params);
        CHECK (cMid.tone01 > 0.55f && cMid.tone01 < 0.72f);
        CHECK (cMid.punch01 > 0.50f && cMid.punch01 < 0.67f);
        CHECK (cMid.drive01 > 0.45f && cMid.drive01 < 0.62f);

        // After 250 ms: converged to exact targets.
        for (int i = kTauSamples; i < kSettleSamples; ++i)
            builder.updateMacrosForSample (params, false);
        const auto cEnd = builder.makeVoiceControl (0, params);
        CHECK (bitEqual (cEnd.tone01, pct (90.0f)));
        CHECK (bitEqual (cEnd.punch01, pct (85.0f)));
        CHECK (bitEqual (cEnd.drive01, pct (80.0f)));
        CHECK (bitEqual (cEnd.gearPitchDepth, pct (180.0f)));
        CHECK (bitEqual (cEnd.gearPitchTime, pct (200.0f)));
        CHECK (bitEqual (cEnd.gearBodyNoise, pct (75.0f)));
        CHECK (bitEqual (cEnd.gearVelCurve, pct (60.0f)));
    }

    // 2. prepare()/reset() cleanly clears mid-glide state and snaps to new initial values.
    {
        reza::ParamBank params;
        params.applySnapshot (reza::KitSnapshot::makeDefault());
        params.setVoice (0, reza::VoiceParam::Tone, 10.0f);

        reza::dsp::VoiceControlBuilder builder;
        builder.prepare (kSr);
        builder.updateMacrosForSample (params, false);

        params.setVoice (0, reza::VoiceParam::Tone, 95.0f);
        for (int i = 0; i < 100; ++i)
            builder.updateMacrosForSample (params, false);
        CHECK (builder.makeVoiceControl (0, params).tone01 < 0.50f); // mid-glide

        builder.reset();
        params.setVoice (0, reza::VoiceParam::Tone, 42.0f);
        builder.updateMacrosForSample (params, false);
        CHECK (bitEqual (builder.makeVoiceControl (0, params).tone01, pct (42.0f)));

        builder.prepare (96000.0);
        params.setVoice (0, reza::VoiceParam::Tone, 73.0f);
        builder.updateMacrosForSample (params, false);
        CHECK (bitEqual (builder.makeVoiceControl (0, params).tone01, pct (73.0f)));
    }

    // 3. End-to-end DrumEngine sweep produces finite, audible output with no NaN/Inf.
    {
        reza::ParamBank params;
        params.applySnapshot (reza::KitSnapshot::makeDefault());
        params.setVoice (0, reza::VoiceParam::Decay, 85.0f);
        params.setVoice (0, reza::VoiceParam::Tone, 20.0f);
        params.setVoice (0, reza::VoiceParam::Punch, 20.0f);
        params.setVoice (0, reza::VoiceParam::Drive, 10.0f);

        const auto engineOwner = std::make_unique<reza::dsp::DrumEngine>();
        reza::dsp::DrumEngine& engine = *engineOwner;
        engine.prepare (kSr);
        engine.triggerVoice (0, 1.0f, params);

        std::vector<float> outL (2048, 0.0f), outR (2048, 0.0f);
        engine.processBlock (outL.data(), outR.data(), 512, params);

        params.setVoice (0, reza::VoiceParam::Tone, 95.0f);
        params.setVoice (0, reza::VoiceParam::Punch, 90.0f);
        params.setVoice (0, reza::VoiceParam::Drive, 75.0f);
        params.setVoice (0, reza::VoiceParam::GearBodyNoise, 60.0f);
        engine.processBlock (outL.data() + 512, outR.data() + 512, 1536, params);

        int nanInf = 0;
        float peak = 0.0f;
        for (std::size_t i = 0; i < outL.size(); ++i)
        {
            if (! std::isfinite (outL[i]) || ! std::isfinite (outR[i]))
                ++nanInf;
            else
                peak = std::max ({ peak, std::fabs (outL[i]), std::fabs (outR[i]) });
        }
        CHECK (nanInf == 0);
        CHECK (peak > 0.01f);
    }
}
