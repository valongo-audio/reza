#include "check.h"
#include "dsp/CcMap.h"
#include "dsp/CcOverride.h"
#include "dsp/DrumEngine.h"
#include "engines/syn/SynCircuit.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <new>
#include <vector>

namespace
{
std::atomic<bool> gForbidAlloc { false };
std::atomic<int>  gAllocViolations { 0 };
} // namespace

void* operator new (std::size_t size)
{
    if (gForbidAlloc.load (std::memory_order_relaxed))
        gAllocViolations.fetch_add (1, std::memory_order_relaxed);
    if (void* p = std::malloc (size == 0 ? 1 : size))
        return p;
    throw std::bad_alloc();
}

void* operator new[] (std::size_t size)
{
    if (gForbidAlloc.load (std::memory_order_relaxed))
        gAllocViolations.fetch_add (1, std::memory_order_relaxed);
    if (void* p = std::malloc (size == 0 ? 1 : size))
        return p;
    throw std::bad_alloc();
}

void operator delete (void* p) noexcept { std::free (p); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }

TEST (audio_thread_zero_allocations)
{
    reza::ParamBank params;
    const auto engineOwner = std::make_unique<reza::dsp::DrumEngine>();
    reza::dsp::DrumEngine& engine = *engineOwner;
    engine.prepare (48000.0);

    // Pre-publish an immutable SampleBuffer on voice 0 and voice 3 before entering the audio thread
    auto testSample = std::make_shared<reza::dsp::SampleBuffer>();
    testSample->sampleRate = 48000.0;
    testSample->filePath = "in_memory_test.wav";
    testSample->samples.resize (4800, 0.25f);
    engine.publishVoiceSample (0, testSample);
    engine.publishVoiceSample (3, testSample);
    params.setVoice (0, reza::VoiceParam::SampleMix, 55.0f);
    params.setVoice (0, reza::VoiceParam::SamplePitch, -3.0f);
    params.setVoice (3, reza::VoiceParam::SampleMix, 100.0f);

    std::array<float, 256> bufL {};
    std::array<float, 256> bufR {};

    constexpr int kBuses = reza::dsp::DrumEngine::kNumOutputBuses;
    std::array<std::array<float, 256>, kBuses> multiBufL {};
    std::array<std::array<float, 256>, kBuses> multiBufR {};
    std::array<float*, kBuses> multiPtrL {};
    std::array<float*, kBuses> multiPtrR {};
    for (int b = 0; b < kBuses; ++b)
    {
        multiPtrL[static_cast<std::size_t> (b)] = multiBufL[static_cast<std::size_t> (b)].data();
        multiPtrR[static_cast<std::size_t> (b)] = multiBufR[static_cast<std::size_t> (b)].data();
    }

    gAllocViolations.store (0, std::memory_order_relaxed);
    gForbidAlloc.store (true, std::memory_order_release);

    // Exercise all 16 voices, all models, all Drum Buss modes & controls, Sample Layer playback, MIDI noteOn, choke, filter, mute/solo, and scope ring buffer
    std::array<float, 256> scopeRead {};
    for (int block = 0; block < 32; ++block)
    {
        const int voice = block % reza::kNumVoices;
        engine.setScopeVoice (voice);
        params.setVoice (voice, reza::VoiceParam::Model, static_cast<float> (block % reza::kNumModels));
        params.setMaster (reza::MasterParam::Glue, 45.0f);
        params.setMaster (reza::MasterParam::Drive, 50.0f);
        params.setMaster (reza::MasterParam::DriveMode, static_cast<float> (block % reza::kNumMasterDriveModes));
        params.setMaster (reza::MasterParam::Transients, (block % 2 == 0) ? 40.0f : -40.0f);
        params.setMaster (reza::MasterParam::Boom, 35.0f);
        params.setMaster (reza::MasterParam::Tilt, (block % 3 == 0) ? 25.0f : -20.0f);
        params.setMaster (reza::MasterParam::Mix, (block % 4 == 0) ? 65.0f : 100.0f);
        params.setMaster (reza::MasterParam::RoomSize, 25.0f + static_cast<float> ((block * 7) % 65));
        params.setMaster (reza::MasterParam::RoomDamp, 40.0f);
        params.setMaster (reza::MasterParam::RoomHpf, 160.0f + static_cast<float> ((block * 29) % 400));
        params.setMaster (reza::MasterParam::RoomReturn, (block % 5 == 0) ? 0.0f : 42.0f);
        params.setMaster (reza::MasterParam::SnareBuzz, 55.0f);
        params.setMaster (reza::MasterParam::MacroDecay, (block % 2 == 0) ? 35.0f : -25.0f);
        params.setMaster (reza::MasterParam::MacroTone,  (block % 3 == 0) ? 20.0f : -15.0f);
        params.setMaster (reza::MasterParam::MacroPunch, (block % 2 == 1) ? 30.0f : -10.0f);
        params.setMaster (reza::MasterParam::MacroTune,  (block % 4 == 0) ? 5.0f : -3.0f);
        params.setMaster (reza::MasterParam::MacroTuneScope, static_cast<float> (block % reza::kNumGlobalTuneScopes));
        params.setVoice (voice, reza::VoiceParam::RoomSend, (voice % 2 == 1) ? 35.0f : 0.0f);
        params.setVoice (0, reza::VoiceParam::SampleFilter, (block % 3 == 0) ? 0.0f : ((block % 2 == 0) ? -40.0f : 40.0f));
        params.setVoice (0, reza::VoiceParam::SampleReverse, (block % 2 == 0) ? 1.0f : 0.0f);
        params.setVoice (0, reza::VoiceParam::SamplePhaseInvert, (block % 3 == 1) ? 1.0f : 0.0f);
        params.setVoice (0, reza::VoiceParam::SampleChromatic, 1.0f);
        params.setVoice (0, reza::VoiceParam::SampleChromaticRange, 12.0f);
        // SCULPT on the move on the hit voice: every block retargets all four blocks and both modes.
        params.setVoice (voice, reza::VoiceParam::SculptColorMode,   static_cast<float> (block % 4));
        params.setVoice (voice, reza::VoiceParam::SculptColorAmount, (block % 5 == 0) ? 0.0f : 20.0f + 15.0f * static_cast<float> (block % 5));
        params.setVoice (voice, reza::VoiceParam::SculptFilterMode,  static_cast<float> (block % 3));
        params.setVoice (voice, reza::VoiceParam::SculptCutoff,      300.0f + 90.0f * static_cast<float> (block % 17));
        params.setVoice (voice, reza::VoiceParam::SculptEnv,         (block % 2 == 0) ? 60.0f : -40.0f);
        params.setVoice (voice, reza::VoiceParam::SculptReso,        (block % 7 == 0) ? 95.0f : 30.0f);
        params.setVoice (voice, reza::VoiceParam::SculptSnap,        (block % 3 == 0) ? 0.0f : 55.0f);
        params.setVoice (voice, reza::VoiceParam::SculptSnapFreq,    200.0f + 40.0f * static_cast<float> (block % 11));
        params.setVoice (voice, reza::VoiceParam::SculptExcite,      (block % 4 == 0) ? 0.0f : 35.0f);
        params.setVoice (voice, reza::VoiceParam::SculptFocus,       800.0f + 150.0f * static_cast<float> (block % 9));
        engine.handlePitchWheel ((block * 2731) % 16384, 1, params); // wheel on the move
        const int note = (voice == 0 && (block % 2 == 1)) ? (params.getMidiNote (0) + 5) : params.getMidiNote (voice);
        engine.noteOn (note, 0.9f, 1, params);
        if (block % 4 == 0)
            params.setVoice (voice, reza::VoiceParam::Filter, (block % 8 == 0) ? -45.0f : 45.0f);
        engine.processBlock (bufL.data(), bufR.data(), 256, params);
        engine.readScopeSamples (scopeRead.data(), scopeRead.size());
    }

    // Exercise rapid 1/32 Snare A & Snare B roll (4-voice wire pool + continuous body recharge + dynamic damping)
    for (int hit = 0; hit < 16; ++hit)
    {
        const float vel = (hit < 6) ? (0.15f + 0.02f * static_cast<float> (hit))
                        : (hit < 11) ? 0.52f : 0.98f;
        engine.triggerVoice ((hit % 2 == 0) ? 1 : 9, vel, params);
        engine.processBlock (bufL.data(), bufR.data(), 256, params);
    }

    // Exercise continuous Kick 10-35 ms flams & Tom/Conga rapid retriggers without allocations
    for (int f = 0; f < 8; ++f)
    {
        engine.triggerVoice (0, (f % 2 == 0) ? 0.60f : 1.0f, params);
        engine.triggerVoice (5, (f % 2 == 0) ? 0.30f : 0.95f, params);
        engine.triggerVoice (11, (f % 2 == 0) ? 0.25f : 0.90f, params);
        engine.processBlock (bufL.data(), bufR.data(), 256, params);
    }

    // Exercise cymbal 1/32 rolls, choke and Tune/Decay/Tone automation
    for (const int v : { 3, 4, 7, 13 })
    for (int hit = 0; hit < 24; ++hit)
    {
        for (const int v : { 3, 4, 7, 13 })
        {
            const auto wobble = static_cast<float> ((hit * 37 + v * 11) % 100);
            params.setVoice (v, reza::VoiceParam::Tune, wobble * 0.24f - 12.0f);
            params.setVoice (v, reza::VoiceParam::Decay, wobble);
            params.setVoice (v, reza::VoiceParam::Tone, 100.0f - wobble);
            params.setVoice (v, reza::VoiceParam::Drive, (hit % 3 == 0) ? wobble : 0.0f);
            engine.triggerVoice (v, (hit % 4 == 0) ? 1.0f : 0.15f, params);
        }
        engine.processBlock (bufL.data(), bufR.data(), 256, params);
    }

    // Exercise snares, toms and clap the same way
    for (const int v : { 1, 2, 5, 9, 10 })
    for (int hit = 0; hit < 24; ++hit)
    {
        for (const int v : { 1, 2, 5, 9, 10 })
        {
            const auto wobble = static_cast<float> ((hit * 37 + v * 11) % 100);
            params.setVoice (v, reza::VoiceParam::Tune, wobble * 0.24f - 12.0f);
            params.setVoice (v, reza::VoiceParam::Decay, wobble);
            params.setVoice (v, reza::VoiceParam::Tone, 100.0f - wobble);
            engine.triggerVoice (v, (hit % 4 == 0) ? 1.0f : 0.15f, params);
        }
        engine.processBlock (bufL.data(), bufR.data(), 256, params);
    }

    // Exercise MIDI Panic CC 120 (All Sound Off) and CC 123 (All Notes Off) without allocations
    engine.handleMidiController (123, 0, 1, params);
    engine.processBlock (bufL.data(), bufR.data(), 256, params);
    engine.noteOn (36, 0.95f, 1, params);
    engine.noteOn (38, 0.95f, 1, params);
    engine.handleMidiController (120, 0, 1, params);
    engine.processBlock (bufL.data(), bufR.data(), 256, params);

    // Exercise 17-bus Multi-Out routing across all 16 direct outputs without allocations
    for (int v = 0; v < reza::kNumVoices; ++v)
        params.setOutputBus (v, v + 1);
    for (int block = 0; block < 16; ++block)
    {
        engine.noteOn (params.getMidiNote (block), 0.9f, 1, params);
        engine.processBlockMulti (multiPtrL.data(), multiPtrR.data(), kBuses, 0, 256, params);
    }

    gForbidAlloc.store (false, std::memory_order_release);

    CHECK (gAllocViolations.load (std::memory_order_relaxed) == 0);
}

TEST (audio_thread_zero_allocations_all_16x7)
{
    constexpr int kBlockSize = 64;
    constexpr int kBuses = reza::dsp::DrumEngine::kNumOutputBuses;

    reza::ParamBank params;
    const auto engineOwner = std::make_unique<reza::dsp::DrumEngine>();
    reza::dsp::DrumEngine& engine = *engineOwner;
    engine.prepare (48000.0);

    // Pre-publish immutable synthetic samples before entering the real-time section
    auto testSample = std::make_shared<reza::dsp::SampleBuffer>();
    testSample->sampleRate = 48000.0;
    testSample->filePath = "noalloc_16x7.wav";
    testSample->samples.resize (2400, 0.2f);
    for (const int sv : { 0, 4, 10 })
        engine.publishVoiceSample (sv, testSample);

    std::array<std::array<float, kBlockSize>, kBuses> multiBufL {};
    std::array<std::array<float, kBlockSize>, kBuses> multiBufR {};
    std::array<float*, kBuses> multiPtrL {};
    std::array<float*, kBuses> multiPtrR {};
    for (int b = 0; b < kBuses; ++b)
    {
        const auto bu = static_cast<std::size_t> (b);
        multiPtrL[bu] = multiBufL[bu].data();
        multiPtrR[bu] = multiBufR[bu].data();
    }

    for (int v = 0; v < reza::kNumVoices; ++v)
        params.setOutputBus (v, v + 1);
    params.setVoice (0, reza::VoiceParam::SampleMix, 50.0f);
    params.setVoice (4, reza::VoiceParam::SampleMix, 40.0f);
    params.setVoice (10, reza::VoiceParam::SampleMix, 60.0f);
    params.setMaster (reza::MasterParam::RoomReturn, 35.0f);
    params.setMaster (reza::MasterParam::SnareBuzz, 60.0f);

    int nanInfCount = 0;
    const auto checkBusesFinite = [&] () noexcept
    {
        for (int b = 0; b < kBuses; ++b)
        {
            const auto bu = static_cast<std::size_t> (b);
            for (int i = 0; i < kBlockSize; ++i)
            {
                if (! std::isfinite (multiBufL[bu][static_cast<std::size_t> (i)])
                    || ! std::isfinite (multiBufR[bu][static_cast<std::size_t> (i)]))
                    ++nanInfCount;
            }
        }
    };

    gAllocViolations.store (0, std::memory_order_relaxed);
    gForbidAlloc.store (true, std::memory_order_release);

    // Exhaustively cover every slot (0..15) x every model (0..6) with single hit, rapid roll/stealing,
    // mid-sound model switching, choke, chromatic tracking, macros, and CC 123/120 panic.
    for (int v = 0; v < reza::kNumVoices; ++v)
    {
        const int peer = (v + 1) % reza::kNumVoices;
        params.setVoice (v, reza::VoiceParam::RoomSend, 25.0f);

        for (int m = 0; m < reza::kNumModels; ++m)
        {
            const int nextM = (m + 1) % reza::kNumModels;
            params.setVoice (v, reza::VoiceParam::Model, static_cast<float> (m));
            params.setVoice (peer, reza::VoiceParam::Model, static_cast<float> (m));

            // Macros cycling across all combinations
            params.setMaster (reza::MasterParam::MacroDecay, (m % 2 == 0) ? 30.0f : -25.0f);
            params.setMaster (reza::MasterParam::MacroTone,  (m % 3 == 0) ? -20.0f : 25.0f);
            params.setMaster (reza::MasterParam::MacroPunch, (m % 2 == 1) ? 35.0f : -15.0f);
            params.setMaster (reza::MasterParam::MacroTune,  static_cast<float> ((m - 3) * 2));
            params.setMaster (reza::MasterParam::MacroTuneScope, static_cast<float> (m % reza::kNumGlobalTuneScopes));

            // Single hit + rapid roll (6 triggers -> forces stealing on all pools including 6-slot Snare/Clap)
            const int note = params.getMidiNote (v);
            for (int hit = 0; hit < 6; ++hit)
            {
                engine.noteOn (note, 0.30f + 0.12f * static_cast<float> (hit), 1, params);
                engine.processBlockMulti (multiPtrL.data(), multiPtrR.data(), kBuses, 0, kBlockSize, params);
            }

            // Switch model while sounding + retrigger
            params.setVoice (v, reza::VoiceParam::Model, static_cast<float> (nextM));
            engine.processBlockMulti (multiPtrL.data(), multiPtrR.data(), kBuses, 0, kBlockSize, params);
            engine.noteOn (note, 0.88f, 1, params);
            engine.processBlockMulti (multiPtrL.data(), multiPtrR.data(), kBuses, 0, kBlockSize, params);

            // Choke between slot v and peer
            const int oldChokeV = params.getChokeGroup (v);
            const int oldChokeP = params.getChokeGroup (peer);
            params.setChokeGroup (v, 4);
            params.setChokeGroup (peer, 4);
            engine.noteOn (note, 0.90f, 1, params);
            engine.processBlockMulti (multiPtrL.data(), multiPtrR.data(), kBuses, 0, kBlockSize, params);
            engine.noteOn (params.getMidiNote (peer), 0.85f, 1, params);
            engine.processBlockMulti (multiPtrL.data(), multiPtrR.data(), kBuses, 0, kBlockSize, params);
            params.setChokeGroup (v, oldChokeV);
            params.setChokeGroup (peer, oldChokeP);

            // Chromatic mode pitch tracking
            params.setVoice (v, reza::VoiceParam::SampleChromatic, 1.0f);
            params.setVoice (v, reza::VoiceParam::SampleChromaticRange, 12.0f);
            engine.noteOn (std::clamp (note + 5, 0, 127), 0.80f, 1, params);
            engine.noteOn (std::clamp (note - 4, 0, 127), 0.75f, 1, params);
            engine.handlePitchWheel ((m % 2 == 0) ? 16383 : 0, 1, params);
            engine.processBlockMulti (multiPtrL.data(), multiPtrR.data(), kBuses, 0, kBlockSize, params);
            params.setVoice (v, reza::VoiceParam::SampleChromatic, 0.0f);

            checkBusesFinite();
        }

        // CC 123 / CC 120 panic after each slot sweep
        engine.handleMidiController ((v % 2 == 0) ? 123 : 120, 0, 1, params);
        engine.handleMidiController (121, 0, 1, params);
        engine.processBlockMulti (multiPtrL.data(), multiPtrR.data(), kBuses, 0, kBlockSize, params);
        checkBusesFinite();
    }

    // Exercise MIDI notes 41..59 across all 7 models with zero allocations
    for (int m = 0; m < reza::kNumModels; ++m)
    {
        params.setAllVoicesModel (static_cast<reza::Model> (m));
        for (int note = 41; note <= 59; ++note)
        {
            engine.noteOn (note, 0.85f, 1, params);
            engine.processBlockMulti (multiPtrL.data(), multiPtrR.data(), kBuses, 0, kBlockSize, params);
        }
        checkBusesFinite();
    }

    gForbidAlloc.store (false, std::memory_order_release);

    CHECK (gAllocViolations.load (std::memory_order_relaxed) == 0);
    CHECK (nanInfCount == 0);
}

TEST (cc_map_resolve_zero_allocations)
{
    using namespace reza;
    using namespace reza::dsp;

    CcMap map;
    applyTradoLink (map);
    map.assign (20, CcKind::Master, static_cast<int> (MasterParam::Output));
    map.assign (5, CcKind::Voice, static_cast<int> (VoiceParam::SculptCutoff));

    float sink = 0.0f;
    int validCount = 0;

    gAllocViolations.store (0, std::memory_order_relaxed);
    gForbidAlloc.store (true, std::memory_order_release);

    for (int cc = 0; cc < 128; ++cc)
        for (int value = 0; value < 128; ++value)
            for (int voice = 0; voice < kNumVoices; ++voice)
            {
                const CcResolved r = map.resolve (cc, value, voice);
                if (r.valid)
                {
                    ++validCount;
                    sink += r.value;
                }
            }

    gForbidAlloc.store (false, std::memory_order_release);

    CHECK (gAllocViolations.load (std::memory_order_relaxed) == 0);
    CHECK (validCount == 6 * 128 * kNumVoices);
    CHECK (std::isfinite (sink));

    // Control: the hook does count a real allocation, so the zero above means something.
    gAllocViolations.store (0, std::memory_order_relaxed);
    gForbidAlloc.store (true, std::memory_order_release);
    {
        std::vector<int> v (64, 1);
        sink += static_cast<float> (v[3]);
    }
    gForbidAlloc.store (false, std::memory_order_release);
    CHECK (gAllocViolations.load (std::memory_order_relaxed) > 0);
}

TEST (cc_override_zero_allocations)
{
    using namespace reza;
    using namespace reza::dsp;

    CcMap map;
    applyTradoLink (map);
    ParamBank bank;
    CcOverride ov;
    float sink = 0.0f;

    gAllocViolations.store (0, std::memory_order_relaxed);
    gForbidAlloc.store (true, std::memory_order_release);

    for (int block = 0; block < 64; ++block)
    {
        ov.beginBlock();
        for (int i = 0; i < kTotalParams; ++i)
            sink += ov.filterHost (i, bank.get (i));
        for (int cc = 0; cc < 128; ++cc)
            ov.handleController (map, cc, (cc * 7 + block) & 127, 1, block % kNumVoices, bank);
        if (block % 16 == 0)
            ov.requestRelease();
    }

    gForbidAlloc.store (false, std::memory_order_release);

    CHECK (gAllocViolations.load (std::memory_order_relaxed) == 0);
    CHECK (std::isfinite (sink));
}

// The SYN circuit triggers and runs every mode, wave, filter and the gate without allocating.
TEST (engine_syn_process_zero_allocations)
{
    using namespace reza::dsp;
    SynCircuit circuit;
    circuit.setProfile (&kDefaultSynClapData, 0);
    circuit.prepare (48000.0, 3u);

    gAllocViolations.store (0, std::memory_order_relaxed);
    gForbidAlloc.store (true, std::memory_order_release);
    float sink = 0.0f;
    for (int hit = 0; hit < 24; ++hit)
    {
        SynCircuit::TriggerInput t {};
        t.velAmp = (hit % 3 == 0) ? 0.1f : 0.9f;
        t.vel01 = t.velAmp;
        t.bodyAttackMs = 0.5f;
        t.punch01 = 1.0f;
        t.pitchDepth = 2.0f;
        t.pitchTime = 0.25f + 0.1f * static_cast<float> (hit);
        t.wave = static_cast<SynWave> (hit % 3);
        t.mod = static_cast<SynMod> (hit % 4);
        t.filter = static_cast<SynNoiseFilter> ((hit / 3) % 3);
        t.gate = (hit % 2) == 1;
        circuit.trigger (t);
        for (int i = 0; i < 2000; ++i)
        {
            const float x = static_cast<float> (i) / 2000.0f;
            sink += circuit.process ({ 12.0f * x, x, 1.0f - x, x, 2.0f * x - 1.0f, 0.5f * x });
        }
    }
    gForbidAlloc.store (false, std::memory_order_release);
    CHECK (gAllocViolations.load (std::memory_order_relaxed) == 0);
    CHECK (std::isfinite (sink));
}
