#include "check.h"
#include "RezaFactoryKits.h"
#include "dsp/DrumEngine.h"
#include "dsp/OfflineHitRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

using namespace reza;
using namespace reza::dsp;

TEST (slow_voices_all_16_x_models_render_cleanly)
{
    const double sr = 48000.0;

    for (int v = 0; v < kNumVoices; ++v)
    {
        for (int mi = 0; mi < kNumModels; ++mi)
        {
            const Model m = static_cast<Model> (mi);
            // Verify baseFreqHz metadata for Tune note readout
            const float f0 = DrumEngine::voiceBaseFreqHz (v, m);
            CHECK (std::isfinite (f0) && f0 >= 25.0f && f0 <= 8000.0f);

            ParamBank params;
            params.setVoice (v, VoiceParam::Model, static_cast<float> (static_cast<int> (m)));
            params.setMaster (MasterParam::Glue, 0.0f);
            params.setMaster (MasterParam::Drive, 0.0f);
            params.setMaster (MasterParam::SoftClip, 0.0f);

            const auto engineOwner = std::make_unique<DrumEngine>();
            DrumEngine& engine = *engineOwner;
            engine.prepare (sr);
            engine.triggerVoice (v, 1.0f, params);

            float peak = 0.0f;
            double sum = 0.0;
            const int totalSamples = static_cast<int> (sr * 2.5);
            for (int i = 0; i < totalSamples; ++i)
            {
                float l = 0.0f, r = 0.0f;
                engine.processSample (l, r, params);
                CHECK (std::isfinite (l) && std::isfinite (r));
                peak = std::max (peak, std::max (std::fabs (l), std::fabs (r)));
                sum += static_cast<double> (l) + static_cast<double> (r);
            }

            const double dc = std::fabs (sum / static_cast<double> (totalSamples * 2));
            CHECK (peak > 0.10f && peak < 1.5f);
            CHECK (dc < 0.01);
        }
    }
}

TEST (voices_closed_hat_chokes_open_hat_smoothly)
{
    const double sr = 48000.0;
    ParamBank params;
    params.setVoice (4, VoiceParam::Decay, 100.0f); // long open hat
    params.setVoice (3, VoiceParam::Volume, -60.0f); // silence closed hat so we only measure open hat choke
    params.setMaster (MasterParam::Glue, 0.0f);
    params.setMaster (MasterParam::Drive, 0.0f);
    params.setMaster (MasterParam::SoftClip, 0.0f);

    const auto engineOwner = std::make_unique<DrumEngine>();
    DrumEngine& engine = *engineOwner;
    engine.prepare (sr);
    engine.triggerVoice (4, 1.0f, params); // Open Hat (choke group 1)

    // Let open hat ring for 25 ms
    float ringEnergy = 0.0f;
    for (int i = 0; i < 1200; ++i)
    {
        float l = 0.0f, r = 0.0f;
        engine.processSample (l, r, params);
        ringEnergy += l * l + r * r;
    }
    CHECK (ringEnergy > 0.01f);

    // Trigger Closed Hat (choke group 1) to choke Open Hat
    engine.triggerVoice (3, 1.0f, params);

    // Process 10 ms (480 samples) for the 3 ms choke fade to finish
    for (int i = 0; i < 480; ++i)
    {
        float l = 0.0f, r = 0.0f;
        engine.processSample (l, r, params);
        CHECK (std::isfinite (l) && std::isfinite (r));
    }

    // After choke completes, residual energy should be essentially zero
    float tailEnergy = 0.0f;
    for (int i = 0; i < 480; ++i)
    {
        float l = 0.0f, r = 0.0f;
        engine.processSample (l, r, params);
        tailEnergy += l * l + r * r;
    }
    CHECK (tailEnergy < 1e-4f);
}

TEST (voices_kick_fast_retrigger_no_nan_or_blowup)
{
    const double sr = 48000.0;
    ParamBank params;
    params.setVoice (0, VoiceParam::Decay, 90.0f);

    const auto engineOwner = std::make_unique<DrumEngine>();
    DrumEngine& engine = *engineOwner;
    engine.prepare (sr);

    // 16th notes at 150 BPM (~100ms apart = 4800 samples)
    float maxPeak = 0.0f;
    for (int hit = 0; hit < 8; ++hit)
    {
        engine.triggerVoice (0, 1.0f, params);
        for (int i = 0; i < 4800; ++i)
        {
            float l = 0.0f, r = 0.0f;
            engine.processSample (l, r, params);
            CHECK (std::isfinite (l) && std::isfinite (r));
            maxPeak = std::max (maxPeak, std::max (std::fabs (l), std::fabs (r)));
        }
    }
    CHECK (maxPeak > 0.2f && maxPeak <= 1.05f);
}

TEST (voices_closed_hat_mono_and_snare_roll_steal_clean)
{
    const double sr = 48000.0;
    ParamBank params;
    params.setVoice (1, VoiceParam::Decay, 95.0f); // long snare tail
    params.setVoice (3, VoiceParam::Decay, 95.0f); // long closed hat

    const auto engineOwner = std::make_unique<DrumEngine>();
    DrumEngine& engine = *engineOwner;
    engine.prepare (sr);

    // 1/32 roll at 140 BPM (~53.5 ms = 2571 samples between hits)
    float maxPeak = 0.0f;
    float maxDelta = 0.0f;
    float prevL = 0.0f;
    for (int hit = 0; hit < 16; ++hit)
    {
        engine.triggerVoice (3, 0.9f, params); // Closed Hat mono crossfade
        engine.triggerVoice (1, 0.85f, params); // Snare 1/32 roll with overlap ducking + steal fade
        for (int i = 0; i < 2571; ++i)
        {
            float l = 0.0f, r = 0.0f;
            engine.processSample (l, r, params);
            CHECK (std::isfinite (l) && std::isfinite (r));
            maxPeak = std::max (maxPeak, std::max (std::fabs (l), std::fabs (r)));
            if (hit > 0 || i > 0)
                maxDelta = std::max (maxDelta, std::fabs (l - prevL));
            prevL = l;
        }
    }
    CHECK (maxPeak > 0.15f && maxPeak <= 1.0f);
    CHECK (maxDelta < 0.45f); // click-free retrigger and voice stealing
}

TEST (voices_anti_machine_gun_micro_variation_is_deterministic_and_distinct)
{
    const double sr = 48000.0;
    ParamBank params;
    VoiceControl ctrl;
    ctrl.model = Model::MClub;

    SnareVoice snare;
    snare.prepare (sr, 0u);

    // Render two consecutive triggers from the same sub-voice and verify they are subtly distinct (not identical machine-gun)
    snare.trigger (0.85f, ctrl);
    double diffEnergy = 0.0;
    std::vector<float> hit1 (1024, 0.0f);
    for (int i = 0; i < 1024; ++i)
        hit1[static_cast<std::size_t> (i)] = snare.process (ctrl);

    snare.trigger (0.85f, ctrl);
    for (int i = 0; i < 1024; ++i)
    {
        const float s2 = snare.process (ctrl);
        const float d = s2 - hit1[static_cast<std::size_t> (i)];
        diffEnergy += static_cast<double> (d) * d;
    }
    CHECK (diffEnergy > 1.0e-3);

    // After reset(), sequence must be 100% deterministic
    snare.reset();
    snare.trigger (0.85f, ctrl);
    for (int i = 0; i < 1024; ++i)
    {
        const float sAgain = snare.process (ctrl);
        CHECK (std::fabs (sAgain - hit1[static_cast<std::size_t> (i)]) < 1.0e-6f);
    }
}

TEST (voices_sample_layer_wav_aiff_decode_resample_and_mix)
{
    // 1. Write temporary 16-bit WAV file at 24000 Hz (to verify offline resampling to 48000 Hz)
    const std::string wavPath = (std::filesystem::temp_directory_path() / "reza_test_sample_layer.wav").u8string();
    {
        std::ofstream f (wavPath, std::ios::binary | std::ios::trunc);
        CHECK (f.good());
        const std::uint32_t numFrames = 2400; // 100 ms at 24 kHz
        const std::uint32_t dataBytes = numFrames * 2u;
        const std::uint32_t riffSize = 36u + dataBytes;
        const auto write16 = [&] (std::uint16_t v)
        {
            const char b[2] = { static_cast<char> (v & 0xFFu), static_cast<char> ((v >> 8) & 0xFFu) };
            f.write (b, 2);
        };
        const auto write32 = [&] (std::uint32_t v)
        {
            const char b[4] = {
                static_cast<char> (v & 0xFFu),
                static_cast<char> ((v >> 8) & 0xFFu),
                static_cast<char> ((v >> 16) & 0xFFu),
                static_cast<char> ((v >> 24) & 0xFFu)
            };
            f.write (b, 4);
        };
        f.write ("RIFF", 4); write32 (riffSize); f.write ("WAVE", 4);
        f.write ("fmt ", 4); write32 (16u); write16 (1u); write16 (1u);
        write32 (24000u); write32 (48000u); write16 (2u); write16 (16u);
        f.write ("data", 4); write32 (dataBytes);
        for (std::uint32_t i = 0; i < numFrames; ++i)
        {
            const float s = 0.7f * std::sin (kTwoPi * 440.0f * static_cast<float> (i) / 24000.0f);
            const auto pcm = static_cast<std::int16_t> (std::lround (s * 32767.0f));
            write16 (static_cast<std::uint16_t> (pcm));
        }
    }

    // 2. Write temporary 16-bit AIFF file at 48000 Hz
    const std::string aiffPath = (std::filesystem::temp_directory_path() / "reza_test_sample_layer.aiff").u8string();
    {
        std::ofstream f (aiffPath, std::ios::binary | std::ios::trunc);
        CHECK (f.good());
        const std::uint32_t numFrames = 1200;
        const std::uint32_t ssndSize = 8u + numFrames * 2u;
        const std::uint32_t formSize = 4u + (8u + 18u) + (8u + ssndSize);
        const auto writeBe16 = [&] (std::uint16_t v)
        {
            const char b[2] = { static_cast<char> ((v >> 8) & 0xFFu), static_cast<char> (v & 0xFFu) };
            f.write (b, 2);
        };
        const auto writeBe32 = [&] (std::uint32_t v)
        {
            const char b[4] = {
                static_cast<char> ((v >> 24) & 0xFFu),
                static_cast<char> ((v >> 16) & 0xFFu),
                static_cast<char> ((v >> 8) & 0xFFu),
                static_cast<char> (v & 0xFFu)
            };
            f.write (b, 4);
        };
        f.write ("FORM", 4); writeBe32 (formSize); f.write ("AIFF", 4);
        f.write ("COMM", 4); writeBe32 (18u);
        writeBe16 (1u); writeBe32 (numFrames); writeBe16 (16u);
        // 48000.0 Hz in 80-bit IEEE extended: 0x40 0x0E 0xBB 0x80 00 00 00 00 00 00
        const unsigned char rate80[10] = { 0x40, 0x0E, 0xBB, 0x80, 0, 0, 0, 0, 0, 0 };
        f.write (reinterpret_cast<const char*> (rate80), 10);
        f.write ("SSND", 4); writeBe32 (ssndSize); writeBe32 (0u); writeBe32 (0u);
        for (std::uint32_t i = 0; i < numFrames; ++i)
        {
            const float s = 0.65f * std::sin (kTwoPi * 660.0f * static_cast<float> (i) / 48000.0f);
            const auto pcm = static_cast<std::int16_t> (std::lround (s * 32767.0f));
            writeBe16 (static_cast<std::uint16_t> (pcm));
        }
    }

    const auto engineOwner = std::make_unique<DrumEngine>();
    DrumEngine& engine = *engineOwner;
    engine.prepare (48000.0);

    // Missing file must return false gracefully without crashing or throwing
    CHECK (! engine.loadVoiceSampleFromFile (0, "/tmp/definitely_missing_reza_sample_999.wav"));
    CHECK (engine.getVoiceSampleNonRealtime (0) == nullptr);

    // Load WAV (24 kHz -> resampled to 48 kHz = ~4800 frames)
    CHECK (engine.loadVoiceSampleFromFile (0, wavPath));
    auto loadedWav = engine.getVoiceSampleNonRealtime (0);
    CHECK (loadedWav != nullptr);
    CHECK (loadedWav->numFrames() == 4800);

    // Load AIFF (48 kHz = 1200 frames)
    CHECK (engine.loadVoiceSampleFromFile (1, aiffPath));
    auto loadedAiff = engine.getVoiceSampleNonRealtime (1);
    CHECK (loadedAiff != nullptr);
    CHECK (loadedAiff->numFrames() == 1200);

    // Test 100% Sample Mix playback with Pitch (+7 st), Start (15%), and Decay (60%)
    ParamBank params;
    params.setVoice (0, VoiceParam::SampleMix, 100.0f);
    params.setVoice (0, VoiceParam::SamplePitch, 7.0f);
    params.setVoice (0, VoiceParam::SampleStart, 15.0f);
    params.setVoice (0, VoiceParam::SampleDecay, 60.0f);

    engine.triggerVoice (0, 1.0f, params);
    float peak = 0.0f;
    for (int i = 0; i < 2400; ++i)
    {
        float l = 0.0f, r = 0.0f;
        engine.processSample (l, r, params);
        CHECK (std::isfinite (l) && std::isfinite (r));
        peak = std::max (peak, std::max (std::fabs (l), std::fabs (r)));
    }
    CHECK (peak > 0.15f && peak <= 1.0f);

    std::remove (wavPath.c_str());
    std::remove (aiffPath.c_str());
}

TEST (voices_humanize_and_gear_circuit_parameters_shape_output)
{
    const double sr = 48000.0;
    VoiceControl ctrl;
    ctrl.model = Model::MClub;
    ctrl.humanize01 = 0.0f; // zero humanize -> two hits from a re-triggered subvoice with identical seed state

    KickVoice kick;
    kick.prepare (sr, 0u);

    // 1. With humanize = 0, nextMicroVariation returns identity (1.0 pitch/filter/decay scale, 0 phaseOffset)
    std::uint32_t s = 12345u;
    const auto mvZero = nextMicroVariation (s, 0.0f);
    CHECK (std::fabs (mvZero.pitchRatio - 1.0f) < 1e-6f);
    CHECK (std::fabs (mvZero.filterScale - 1.0f) < 1e-6f);
    CHECK (std::fabs (mvZero.decayScale - 1.0f) < 1e-6f);
    CHECK (std::fabs (mvZero.phaseOffset) < 1e-6f);

    // 2. Gear velocity curve: soft/compressed (-1) vs steep/dynamic (+1) at ghost velocity 0.35
    const float gSoft  = velocityGain (0.35f, -1.0f);
    const float gNorm  = velocityGain (0.35f,  0.0f);
    const float gSteep = velocityGain (0.35f,  1.0f);
    CHECK (gSoft > gNorm && gNorm > gSteep);

    // 3. Gear pitch depth measurably alters the Kick waveform
    ctrl.gearPitchDepth = 0.2f;
    kick.reset();
    kick.trigger (0.9f, ctrl);
    std::vector<float> bufA (1024, 0.0f);
    for (int i = 0; i < 1024; ++i)
        bufA[static_cast<std::size_t> (i)] = kick.process (ctrl);

    ctrl.gearPitchDepth = 1.9f;
    kick.reset();
    kick.trigger (0.9f, ctrl);
    double diffSq = 0.0;
    for (int i = 0; i < 1024; ++i)
    {
        const float y = kick.process (ctrl);
        CHECK (std::isfinite (y));
        const float d = y - bufA[static_cast<std::size_t> (i)];
        diffSq += static_cast<double> (d) * d;
    }
    CHECK (diffSq > 0.5);
}

TEST (voices_gm_multi_note_tom_mapping_and_override)
{
    const double sr = 48000.0;
    auto measureZeroCrossHz = [&] (int midiNote, int expectedVoice) -> float
    {
        ParamBank params;
        params.setVoice (expectedVoice, VoiceParam::Decay, 100.0f);
        params.setVoice (expectedVoice, VoiceParam::Humanize, 0.0f);
        params.setMaster (MasterParam::Humanize, 0.0f);
        params.setMaster (MasterParam::Glue, 0.0f);
        params.setMaster (MasterParam::Drive, 0.0f);
        params.setMaster (MasterParam::SoftClip, 0.0f);

        const auto engineOwner = std::make_unique<DrumEngine>();
        DrumEngine& engine = *engineOwner;
        engine.prepare (sr);
        engine.noteOn (midiNote, 0.9f, 1, params);

        // Skip initial 120 ms pitch sweep, then measure exact first-to-last positive zero-crossing period over 200 ms
        const int skip = 5760;
        const int win  = 9600;
        float prev = 0.0f;
        int crossings = 0;
        double firstCross = -1.0;
        double lastCross = -1.0;
        float peak = 0.0f;
        for (int i = 0; i < skip + win; ++i)
        {
            float l = 0.0f, r = 0.0f;
            engine.processSample (l, r, params);
            CHECK (std::isfinite (l) && std::isfinite (r));
            peak = std::max (peak, std::max (std::fabs (l), std::fabs (r)));
            const float mono = 0.5f * (l + r);
            if (i >= skip && prev <= 0.0f && mono > 0.0f)
            {
                const double frac = static_cast<double> (-prev) / static_cast<double> (mono - prev);
                const double exactPos = static_cast<double> (i - 1) + frac;
                if (crossings == 0)
                    firstCross = exactPos;
                lastCross = exactPos;
                ++crossings;
            }
            prev = mono;
        }
        CHECK (peak > 0.08f);
        CHECK (engine.consumeVoicePeak (expectedVoice) > 0.08f);
        CHECK (crossings >= 5);
        return static_cast<float> ((static_cast<double> (crossings - 1) * sr) / (lastCross - firstCross));
    };

    // 1. Dedicated 3-tom pitches on their own notes: Low Tom (45, slot 5) < Mid Tom (47, slot 15) < High Tom (48, slot 10)
    const float f45 = measureZeroCrossHz (45, 5);
    const float f47 = measureZeroCrossHz (47, 15);
    const float f48 = measureZeroCrossHz (48, 10);

    CHECK (f45 < f47 && f47 < f48);

    // 2. Retired legacy multi-tom detour notes (41, 43, 50) produce exact silence on default kit
    {
        ParamBank defaultParams;
        for (const int retiredNote : { 41, 43, 50 })
        {
            const auto silentEngOwner = std::make_unique<DrumEngine>();
            DrumEngine& silentEng = *silentEngOwner;
            silentEng.prepare (sr);
            silentEng.noteOn (retiredNote, 0.9f, 1, defaultParams);
            float peak = 0.0f;
            for (int i = 0; i < 1024; ++i)
            {
                float l = 0.0f, r = 0.0f;
                silentEng.processSample (l, r, defaultParams);
                peak = std::max (peak, std::max (std::fabs (l), std::fabs (r)));
            }
            CHECK (peak == 0.0f);
            CHECK (silentEng.consumeVoicePeak (5) == 0.0f);
            CHECK (silentEng.consumeVoicePeak (10) == 0.0f);
            CHECK (silentEng.consumeVoicePeak (15) == 0.0f);
        }
    }

    // 3. Assigning note 41 or 50 explicitly to another slot fires only that slot
    ParamBank overrideParams;
    overrideParams.setMidiNote (6, 41);  // Rimshot owns 41
    overrideParams.setMidiNote (11, 50); // Conga owns 50

    const auto engineOwner = std::make_unique<DrumEngine>();
    DrumEngine& engine = *engineOwner;
    engine.prepare (sr);
    engine.noteOn (41, 0.9f, 1, overrideParams);
    for (int i = 0; i < 512; ++i)
    {
        float l = 0.0f, r = 0.0f;
        engine.processSample (l, r, overrideParams);
    }
    CHECK (engine.consumeVoicePeak (6) > 0.05f);
    CHECK (engine.consumeVoicePeak (5) == 0.0f);

    engine.noteOn (50, 0.9f, 1, overrideParams);
    for (int i = 0; i < 512; ++i)
    {
        float l = 0.0f, r = 0.0f;
        engine.processSample (l, r, overrideParams);
    }
    CHECK (engine.consumeVoicePeak (11) > 0.05f);
    CHECK (engine.consumeVoicePeak (10) == 0.0f);
}

TEST (voices_gm_clap_layer_mapping_override_and_polyphony)
{
    constexpr double sr = 48000.0;
    constexpr int kFrames = 14400; // 300 ms
    ParamBank params;
    params.setVoice (2, VoiceParam::Humanize, 0.0f);
    params.setMaster (MasterParam::Humanize, 0.0f);
    params.setMaster (MasterParam::Mix, 0.0f); // bypass MasterBus for clean voice comparison

    auto measureClapNote = [&] (int note)
    {
        const auto engOwner = std::make_unique<DrumEngine>();
        DrumEngine& eng = *engOwner;
        eng.prepare (sr);
        eng.noteOn (note, 0.9f, 1, params);
        float earlyEnergy = 0.0f;
        float tailEnergy = 0.0f;
        for (int i = 0; i < kFrames; ++i)
        {
            float l = 0.0f, r = 0.0f;
            eng.processSample (l, r, params);
            if (i < 1200)
                earlyEnergy += l * l;
            else if (i >= 4800)
                tailEnergy += l * l;
        }
        return std::pair<float, float> { earlyEnergy, tailEnergy };
    };

    // Clap (39) sounds normally; retired clap-layer detour notes (58, 59) produce exact silence
    const auto [earlyMain, tailMain]   = measureClapNote (39);
    const auto [early58, tail58]       = measureClapNote (58);
    const auto [early59, tail59]       = measureClapNote (59);

    CHECK (earlyMain > 0.1f && tailMain > 0.0f);
    CHECK (early58 == 0.0f && tail58 == 0.0f);
    CHECK (early59 == 0.0f && tail59 == 0.0f);

    // Clap polyphony on note 39 stacks overlapping hits cleanly without cutting the previous voice
    const auto stackedOwner = std::make_unique<DrumEngine>();
    DrumEngine& stacked = *stackedOwner;
    stacked.prepare (sr);
    stacked.noteOn (39, 0.9f, 1, params);

    const auto singleOwner = std::make_unique<DrumEngine>();
    DrumEngine& single = *singleOwner;
    single.prepare (sr);
    single.noteOn (39, 0.9f, 1, params);

    float stackedTail = 0.0f;
    float singleTail = 0.0f;
    for (int i = 0; i < kFrames; ++i)
    {
        if (i == 2400)
            stacked.noteOn (39, 0.85f, 1, params);
        float sl = 0.0f, srOut = 0.0f, ol = 0.0f, orOut = 0.0f;
        stacked.processSample (sl, srOut, params);
        single.processSample (ol, orOut, params);
        if (i >= 2400)
        {
            stackedTail += sl * sl;
            singleTail += ol * ol;
        }
    }
    CHECK (stackedTail > singleTail * 1.15f);
    CHECK (stacked.consumeVoicePeak (2) > 0.05f);

    // Explicit assignment of notes 58 and 59 to other slots fires only those slots
    ParamBank overrideParams;
    overrideParams.setMidiNote (12, 58); // Cowbell owns 58
    overrideParams.setMidiNote (15, 59); // Mid Tom owns 59

    const auto ovOwner = std::make_unique<DrumEngine>();
    DrumEngine& ov = *ovOwner;
    ov.prepare (sr);
    ov.noteOn (58, 0.9f, 1, overrideParams);
    ov.noteOn (59, 0.9f, 1, overrideParams);
    for (int i = 0; i < 512; ++i)
    {
        float l = 0.0f, r = 0.0f;
        ov.processSample (l, r, overrideParams);
    }
    CHECK (ov.consumeVoicePeak (12) > 0.05f);
    CHECK (ov.consumeVoicePeak (15) > 0.05f);
    CHECK (ov.consumeVoicePeak (2) == 0.0f);
}

TEST (voices_multi_out_17_stereo_buses_routing_and_fallback)
{
    constexpr int kBuses = DrumEngine::kNumOutputBuses; // 17
    constexpr int kFrames = 256;
    CHECK (kBuses == 17);

    std::array<std::vector<float>, kBuses> bufsL;
    std::array<std::vector<float>, kBuses> bufsR;
    std::array<float*, kBuses> ptrsL {};
    std::array<float*, kBuses> ptrsR {};
    for (int b = 0; b < kBuses; ++b)
    {
        bufsL[static_cast<std::size_t> (b)].assign (kFrames, 0.0f);
        bufsR[static_cast<std::size_t> (b)].assign (kFrames, 0.0f);
        ptrsL[static_cast<std::size_t> (b)] = bufsL[static_cast<std::size_t> (b)].data();
        ptrsR[static_cast<std::size_t> (b)] = bufsR[static_cast<std::size_t> (b)].data();
    }

    auto peakOf = [&] (int bus) -> float
    {
        float pk = 0.0f;
        for (int i = 0; i < kFrames; ++i)
        {
            pk = std::max (pk, std::fabs (bufsL[static_cast<std::size_t> (bus)][static_cast<std::size_t> (i)]));
            pk = std::max (pk, std::fabs (bufsR[static_cast<std::size_t> (bus)][static_cast<std::size_t> (i)]));
        }
        return pk;
    };

    // 1. Voice 0 -> Direct Out 1 (CH 3-4), Voice 15 -> Direct Out 16 (CH 33-34), Voice 1 -> Main (bus 0)
    ParamBank params;
    params.setOutputBus (0, 1);
    params.setOutputBus (1, 0);
    params.setOutputBus (15, 16);
    params.setMaster (MasterParam::Glue, 80.0f);
    params.setMaster (MasterParam::Tilt, 60.0f);

    const auto engineOwner = std::make_unique<DrumEngine>();
    DrumEngine& engine = *engineOwner;
    engine.prepare (48000.0);
    engine.triggerVoice (0, 0.9f, params);
    engine.triggerVoice (15, 0.85f, params);
    engine.processBlockMulti (ptrsL.data(), ptrsR.data(), kBuses, 0, kFrames, params);

    CHECK (peakOf (0) < 1.0e-6f);   // Main stays silent when only Direct voices fire
    CHECK (peakOf (1) > 0.1f);      // Kick A on Direct Out 1
    CHECK (peakOf (16) > 0.05f);    // FX/Zap on Direct Out 16
    for (int b = 2; b < 16; ++b)
        CHECK (peakOf (b) < 1.0e-6f);

    // 2. Voice 1 routed to Main sounds on bus 0 while Kick stays isolated on bus 1
    for (int b = 0; b < kBuses; ++b)
    {
        std::fill (bufsL[static_cast<std::size_t> (b)].begin(), bufsL[static_cast<std::size_t> (b)].end(), 0.0f);
        std::fill (bufsR[static_cast<std::size_t> (b)].begin(), bufsR[static_cast<std::size_t> (b)].end(), 0.0f);
    }
    engine.reset();
    engine.triggerVoice (0, 0.9f, params);
    engine.triggerVoice (1, 0.9f, params);
    engine.processBlockMulti (ptrsL.data(), ptrsR.data(), kBuses, 0, kFrames, params);
    CHECK (peakOf (0) > 0.05f);
    CHECK (peakOf (1) > 0.1f);

    // 3. When host disables aux bus 9 (null pointer), voice 8 routed to bus 9 falls back to Main safely
    for (int b = 0; b < kBuses; ++b)
    {
        std::fill (bufsL[static_cast<std::size_t> (b)].begin(), bufsL[static_cast<std::size_t> (b)].end(), 0.0f);
        std::fill (bufsR[static_cast<std::size_t> (b)].begin(), bufsR[static_cast<std::size_t> (b)].end(), 0.0f);
    }
    engine.reset();
    params.setOutputBus (8, 9);
    ptrsL[9] = nullptr;
    ptrsR[9] = nullptr;
    engine.triggerVoice (8, 0.9f, params);
    engine.processBlockMulti (ptrsL.data(), ptrsR.data(), kBuses, 0, kFrames, params);
    CHECK (peakOf (0) > 0.08f);
}

TEST (offline_single_hit_render_24bit_wav_and_isolation)
{
    // Verify offline rendering produces valid, non-empty, NaN-free 24-bit WAVs,
    // respects Tune/Decay/Gear/Sample Layer and optional Master Bus, and has zero impact on a live DrumEngine.
    KitSnapshot snap = factory_kits::byId ("init-club")->build();
    snap.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Tune))] = -4.0f;
    snap.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Decay))] = 72.0f;
    snap.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::GearPitchDepth))] = 140.0f;
    snap.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::SampleMix))] = 35.0f;
    snap.values[static_cast<std::size_t> (voiceParamIndex (0, VoiceParam::Mute))] = 1.0f; // Even if muted in kit, solo hit export must render audibly
    snap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Drive))] = 65.0f;
    snap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::DriveMode))] = 2.0f; // Hard
    snap.values[static_cast<std::size_t> (masterParamIndex (MasterParam::Boom))] = 40.0f;

    auto liveSample = std::make_shared<SampleBuffer>();
    liveSample->sampleRate = 48000.0;
    liveSample->filePath = "mem_click.wav";
    liveSample->samples.resize (2400);
    for (std::size_t i = 0; i < liveSample->samples.size(); ++i)
        liveSample->samples[i] = 0.4f * std::exp (-static_cast<float> (i) / 400.0f) * std::sin (0.15f * static_cast<float> (i));

    // Set up a separate "live" DrumEngine simulating the audio thread before offline export
    ParamBank liveBank;
    liveBank.applySnapshot (factory_kits::byId ("init-club")->build());
    const auto liveEngineOwner = std::make_unique<DrumEngine>();
    DrumEngine& liveEngine = *liveEngineOwner;
    liveEngine.prepare (48000.0);
    std::array<float, 256> liveL {};
    std::array<float, 256> liveR {};
    liveEngine.processBlock (liveL.data(), liveR.data(), 256, liveBank);
    CHECK (liveEngine.consumeVoicePeak (0) == 0.0f);

    // 1. Render with Master Drum Buss enabled
    const RenderedHit hitWithBus = renderVoiceHitOffline (snap, 0, 48000.0, 0.95f, true, liveSample, 2.5);
    CHECK (hitWithBus.isValid());
    CHECK (hitWithBus.left.size() >= 1200u);

    float peakBus = 0.0f;
    for (std::size_t i = 0; i < hitWithBus.left.size(); ++i)
    {
        CHECK (std::isfinite (hitWithBus.left[i]) && std::isfinite (hitWithBus.right[i]));
        peakBus = std::max (peakBus, std::max (std::fabs (hitWithBus.left[i]), std::fabs (hitWithBus.right[i])));
    }
    CHECK (peakBus > 0.1f && peakBus <= 1.0f);

    // 2. Render dry (Master Drum Buss bypassed) and verify audible difference
    const RenderedHit hitDry = renderVoiceHitOffline (snap, 0, 48000.0, 0.95f, false, liveSample, 2.5);
    CHECK (hitDry.isValid());
    double diffSq = 0.0;
    const std::size_t minLen = std::min (hitWithBus.left.size(), hitDry.left.size());
    for (std::size_t i = 0; i < minLen; ++i)
    {
        const double d = static_cast<double> (hitWithBus.left[i]) - static_cast<double> (hitDry.left[i]);
        diffSq += d * d;
    }
    CHECK (diffSq > 0.1);

    // Live audio-thread engine must remain completely untouched
    liveEngine.processBlock (liveL.data(), liveR.data(), 256, liveBank);
    for (int i = 0; i < 256; ++i)
        CHECK (std::fabs (liveL[static_cast<std::size_t> (i)]) < 1.0e-7f);
    CHECK (liveEngine.consumeVoicePeak (0) == 0.0f);

    // 3. Write 24-bit stereo PCM WAV and verify binary RIFF/WAVE header & payload
    const std::string wavPath = (std::filesystem::temp_directory_path() / "reza_offline_hit_test.wav").u8string();
    CHECK (writeWavStereo24 (wavPath, hitWithBus));

    std::ifstream in (wavPath, std::ios::binary);
    CHECK (in.good());
    std::vector<unsigned char> bytes ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());
    in.close();
    std::remove (wavPath.c_str());

    const std::size_t expectedDataBytes = hitWithBus.left.size() * 6u; // 2 ch * 3 bytes/sample
    CHECK (bytes.size() == 44u + expectedDataBytes);
    CHECK (bytes[0] == 'R' && bytes[1] == 'I' && bytes[2] == 'F' && bytes[3] == 'F');
    CHECK (bytes[8] == 'W' && bytes[9] == 'A' && bytes[10] == 'V' && bytes[11] == 'E');
    CHECK (bytes[12] == 'f' && bytes[13] == 'm' && bytes[14] == 't' && bytes[15] == ' ');
    CHECK (bytes[20] == 1 && bytes[21] == 0); // PCM format = 1
    CHECK (bytes[22] == 2 && bytes[23] == 0); // Stereo = 2 channels
    CHECK (bytes[34] == 24 && bytes[35] == 0); // 24 bits per sample
    CHECK (bytes[36] == 'd' && bytes[37] == 'a' && bytes[38] == 't' && bytes[39] == 'a');
}

TEST (voices_ghost_dynamics_smooth_overlap_and_snare_roll)
{
    // 1. Velocity gain & decay curve targets
    const float gGhost15 = velocityGain (15.0f / 127.0f, 0.0f);
    const float gGhost25 = velocityGain (25.0f / 127.0f, 0.0f);
    const float gGhost30 = velocityGain (30.0f / 127.0f, 0.0f);
    const float gAcc127  = velocityGain (1.0f, 0.0f);

    const float contrast25Db = 20.0f * std::log10 (gAcc127 / gGhost25);
    const float contrast30Db = 20.0f * std::log10 (gAcc127 / gGhost30);
    const float contrast15Db = 20.0f * std::log10 (gAcc127 / gGhost15);
    CHECK (contrast30Db >= 19.0f && contrast30Db <= 23.0f);
    CHECK (contrast25Db >= 20.5f && contrast25Db <= 24.5f);
    CHECK (contrast15Db >= 25.0f && contrast15Db <= 30.0f);

    const float decGhost25 = velocityDecayScale (25.0f / 127.0f);
    const float decAcc127  = velocityDecayScale (1.0f);
    CHECK (decGhost25 >= 0.48f && decGhost25 <= 0.57f);
    CHECK (std::fabs (decAcc127 - 1.0f) < 1.0e-5f);

    // 2. Smooth 12 ms overlap ramp: triggering a new hit while a snare rings must NOT cause an instant 1-sample drop
    {
        ParamBank params;
        params.applySnapshot (factory_kits::byId ("init-club")->build());
        params.setVoice (1, VoiceParam::Decay, 90.0f);
        params.setVoice (1, VoiceParam::Humanize, 0.0f);
        params.setMaster (MasterParam::Humanize, 0.0f);
        params.setMaster (MasterParam::Mix, 0.0f);
        params.setMaster (MasterParam::SoftClip, 0.0f);

        const auto engOwner = std::make_unique<DrumEngine>();
        DrumEngine& eng = *engOwner;
        eng.prepare (48000.0);
        eng.triggerVoice (1, 1.0f, params);

        float prevL = 0.0f;
        float maxPreDelta = 0.0f;
        for (int i = 0; i < 1440; ++i) // 30 ms into loud snare tail
        {
            float l = 0.0f, r = 0.0f;
            eng.processSample (l, r, params);
            if (i > 1200)
                maxPreDelta = std::max (maxPreDelta, std::fabs (l - prevL));
            prevL = l;
        }

        // Trigger a very soft 2nd hit so any sudden step would only come from overlapTrim jumping
        eng.triggerVoice (1, 0.05f, params);
        float boundaryMaxDelta = 0.0f;
        for (int i = 0; i < 64; ++i)
        {
            float l = 0.0f, r = 0.0f;
            eng.processSample (l, r, params);
            CHECK (std::isfinite (l) && std::isfinite (r));
            boundaryMaxDelta = std::max (boundaryMaxDelta, std::fabs (l - prevL));
            prevL = l;
        }
        CHECK (boundaryMaxDelta < std::max (0.18f, maxPreDelta * 2.5f));
    }

    // 3. Full Init 909 Snare A & Snare B roll (ghosts 15-35, medium 55-75, accents 120-127) across 44.1 / 48 / 96 kHz
    const double rates[] = { 44100.0, 48000.0, 96000.0 };
    for (double sr : rates)
    {
        ParamBank params;
        params.applySnapshot (factory_kits::byId ("init-club")->build());
        params.setVoice (1, VoiceParam::Humanize, 0.0f);
        params.setVoice (9, VoiceParam::Humanize, 0.0f);
        params.setMaster (MasterParam::Humanize, 0.0f);

        const auto engOwner = std::make_unique<DrumEngine>();
        DrumEngine& eng = *engOwner;
        eng.prepare (sr);

        auto measureSingleSnarePeakDb = [&] (int vel) -> float
        {
            eng.reset();
            eng.triggerVoice (1, static_cast<float> (vel) / 127.0f, params);
            const int n = static_cast<int> (sr * 0.25);
            float pk = 0.0f;
            for (int i = 0; i < n; ++i)
            {
                float l = 0.0f, r = 0.0f;
                eng.processSample (l, r, params);
                CHECK (std::isfinite (l) && std::isfinite (r));
                pk = std::max (pk, std::max (std::fabs (l), std::fabs (r)));
            }
            return (pk > 1.0e-7f) ? (20.0f * std::log10 (pk)) : -120.0f;
        };

        const float ghostDb  = measureSingleSnarePeakDb (25);
        const float mediumDb = measureSingleSnarePeakDb (65);
        const float accentDb = measureSingleSnarePeakDb (127);
        const float contrastDb = accentDb - ghostDb;

        CHECK (contrastDb >= 18.0f);
        CHECK (mediumDb > ghostDb + 4.0f);
        CHECK (accentDb > mediumDb + 4.0f);

        // Rapid 1/32 snare roll exercising 4-voice polyphony + 10 ms steal fade on both Snare A and Snare B
        eng.reset();
        const int rollStep = static_cast<int> (sr * 0.045); // 45 ms (~1/32 at 166 BPM, guarantees >4 active overlaps)
        const std::array<int, 16> rollVels {{ 16, 20, 24, 28, 34, 58, 66, 74, 120, 125, 127, 20, 26, 32, 68, 127 }};
        float maxPeak = 0.0f;
        float maxDelta = 0.0f;
        float prevL = 0.0f;
        double sumL = 0.0;
        int totalFrames = 0;

        for (std::size_t h = 0; h < rollVels.size(); ++h)
        {
            const int slot = (h % 4 == 3) ? 9 : 1; // mix Snare A and Snare B
            eng.triggerVoice (slot, static_cast<float> (rollVels[h]) / 127.0f, params);
            for (int i = 0; i < rollStep; ++i)
            {
                float l = 0.0f, r = 0.0f;
                eng.processSample (l, r, params);
                CHECK (std::isfinite (l) && std::isfinite (r));
                maxPeak = std::max (maxPeak, std::max (std::fabs (l), std::fabs (r)));
                if (totalFrames > 0)
                    maxDelta = std::max (maxDelta, std::fabs (l - prevL));
                prevL = l;
                sumL += static_cast<double> (l);
                ++totalFrames;
            }
        }
        // Tail
        const int tail = static_cast<int> (sr * 0.35);
        for (int i = 0; i < tail; ++i)
        {
            float l = 0.0f, r = 0.0f;
            eng.processSample (l, r, params);
            CHECK (std::isfinite (l) && std::isfinite (r));
            maxPeak = std::max (maxPeak, std::max (std::fabs (l), std::fabs (r)));
            maxDelta = std::max (maxDelta, std::fabs (l - prevL));
            prevL = l;
            sumL += static_cast<double> (l);
            ++totalFrames;
        }
        const double dc = std::fabs (sumL / static_cast<double> (totalFrames));
        CHECK (maxPeak > 0.25f && maxPeak <= 1.0f);
        CHECK (maxDelta < 0.60f);
        CHECK (dc < 0.005);
    }
}

TEST (voices_kick_flam_continuous_recharge_and_sub_preservation)
{
    const double rates[] = { 44100.0, 48000.0, 96000.0 };
    const float flamMsList[] = { 10.0f, 18.0f, 25.0f, 35.0f };

    auto lowPass120Energy = [] (const std::vector<float>& buf, double sr) -> double
    {
        const float a = 1.0f - std::exp (-kTwoPi * 120.0f / static_cast<float> (sr));
        float y1 = 0.0f, y2 = 0.0f;
        double e = 0.0;
        for (float x : buf)
        {
            y1 += a * (x - y1);
            y2 += a * (y1 - y2);
            e += static_cast<double> (y2) * y2;
        }
        return e / std::max<double> (1.0, static_cast<double> (buf.size()));
    };

    for (double sr : rates)
    {
        ParamBank params;
        params.applySnapshot (factory_kits::byId ("init-club")->build());
        params.setVoice (0, VoiceParam::Humanize, 0.0f);
        params.setMaster (MasterParam::Humanize, 0.0f);
        params.setMaster (MasterParam::Mix, 0.0f);     // dry voice check
        params.setMaster (MasterParam::SoftClip, 0.0f);

        // 1. Single Init 909 Kick hit metrics (clean sub + open crest factor)
        const int winSamples = static_cast<int> (sr * 0.32);
        std::vector<float> singleBuf (static_cast<std::size_t> (winSamples), 0.0f);
        {
            const auto engOwner = std::make_unique<DrumEngine>();
            DrumEngine& eng = *engOwner;
            eng.prepare (sr);
            eng.triggerVoice (0, 1.0f, params);
            for (int i = 0; i < winSamples; ++i)
            {
                float l = 0.0f, r = 0.0f;
                eng.processSample (l, r, params);
                CHECK (std::isfinite (l) && std::isfinite (r));
                singleBuf[static_cast<std::size_t> (i)] = 0.5f * (l + r);
            }
        }
        float singlePeak = 0.0f;
        double singleSq = 0.0;
        for (float x : singleBuf)
        {
            singlePeak = std::max (singlePeak, std::fabs (x));
            singleSq += static_cast<double> (x) * x;
        }
        const float singleRms = static_cast<float> (std::sqrt (singleSq / static_cast<double> (winSamples)));
        const float singleCrestDb = 20.0f * std::log10 (singlePeak / std::max (singleRms, 1.0e-7f));
        const double singleSubE = lowPass120Energy (singleBuf, sr);
        CHECK (singlePeak > 0.35f && singlePeak < 1.15f);
        CHECK (singleCrestDb >= 9.0f && singleCrestDb <= 13.5f);
        CHECK (singleSubE > 1.0e-4);

        // 2. Kick flams (10, 18, 25, 35 ms): continuous body re-charge preserves subgrave and adds punch without clicks
        for (float flamMs : flamMsList)
        {
            const int flamSample = static_cast<int> (std::lround (sr * static_cast<double> (flamMs) * 0.001));
            std::vector<float> flamBuf (static_cast<std::size_t> (winSamples), 0.0f);
            const auto engOwner = std::make_unique<DrumEngine>();
            DrumEngine& eng = *engOwner;
            eng.prepare (sr);
            eng.triggerVoice (0, 1.0f, params);

            float prev = 0.0f;
            float boundaryMaxDelta = 0.0f;
            double dcSum = 0.0;
            for (int i = 0; i < winSamples; ++i)
            {
                if (i == flamSample)
                    eng.triggerVoice (0, 1.0f, params);
                float l = 0.0f, r = 0.0f;
                eng.processSample (l, r, params);
                CHECK (std::isfinite (l) && std::isfinite (r));
                const float mono = 0.5f * (l + r);
                flamBuf[static_cast<std::size_t> (i)] = mono;
                dcSum += static_cast<double> (mono);
                if (i >= flamSample && i < flamSample + 16)
                    boundaryMaxDelta = std::max (boundaryMaxDelta, std::fabs (mono - prev));
                prev = mono;
            }

            float flamPeak = 0.0f;
            for (int i = flamSample; i < winSamples; ++i)
                flamPeak = std::max (flamPeak, std::fabs (flamBuf[static_cast<std::size_t> (i)]));

            const double flamSubE = lowPass120Energy (flamBuf, sr);
            const float boostDb = 20.0f * std::log10 (flamPeak / std::max (singlePeak, 1.0e-7f));
            const double dc = std::fabs (dcSum / static_cast<double> (winSamples));

            CHECK (flamSubE >= singleSubE * 0.98);     // Subgrave preserved/reinforced, zero cancellation
            CHECK (boostDb >= 0.7f && boostDb <= 3.5f); // Natural ~+1.5..+2.5 dB flam punch boost
            CHECK (boundaryMaxDelta < 0.40f);           // Click-free continuous re-charge
            CHECK (dc < 0.005);
        }
    }
}

TEST (voices_analog_free_running_retrigger_no_comb_filtering)
{
    const double rates[] = { 44100.0, 48000.0, 96000.0 };
    const int analogVoices[] = { 1, 5, 11 }; // Snare A, Low Tom, Conga
    const Model analogModels[] = { Model::MClub, Model::MClub, Model::MClub };
    const float spacingsMs[] = { 15.0f, 21.0f, 27.0f, 34.0f };

    // Narrow low-pass below 380 Hz isolates the tonal drum body energy across flam spacings.
    auto bodyEnergy = [] (const std::vector<float>& buf, int start, int count, double sr) -> double
    {
        const float a = 1.0f - std::exp (-kTwoPi * 360.0f / static_cast<float> (sr));
        float y = 0.0f;
        double e = 0.0;
        const int end = std::min<int> (static_cast<int> (buf.size()), start + count);
        for (int i = 0; i < end; ++i)
        {
            y += a * (buf[static_cast<std::size_t> (i)] - y);
            if (i >= start)
                e += static_cast<double> (y) * y;
        }
        return e / std::max (1, end - start);
    };

    for (double sr : rates)
    {
        for (int slot : analogVoices)
        {
            for (Model m : analogModels)
            {
                ParamBank params;
                params.setVoice (slot, VoiceParam::Model, static_cast<float> (static_cast<int> (m)));
                params.setVoice (slot, VoiceParam::Decay, 65.0f);
                params.setVoice (slot, VoiceParam::Humanize, 0.0f);
                params.setMaster (MasterParam::Humanize, 0.0f);
                params.setMaster (MasterParam::Mix, 0.0f);
                params.setMaster (MasterParam::SoftClip, 0.0f);

                double minBodyE = 1.0e9;
                double maxBodyE = 0.0;
                const int winSamples = static_cast<int> (sr * 0.16);
                const int measureLen = static_cast<int> (sr * 0.06);

                for (float spMs : spacingsMs)
                {
                    const int hit2 = static_cast<int> (std::lround (sr * static_cast<double> (spMs) * 0.001));
                    const auto engOwner = std::make_unique<DrumEngine>();
                    DrumEngine& eng = *engOwner;
                    eng.prepare (sr);
                    eng.triggerVoice (slot, 0.90f, params);

                    std::vector<float> buf (static_cast<std::size_t> (winSamples), 0.0f);
                    float prev = 0.0f;
                    float boundaryMaxDelta = 0.0f;
                    double dcSum = 0.0;
                    for (int i = 0; i < winSamples; ++i)
                    {
                        if (i == hit2)
                            eng.triggerVoice (slot, 0.90f, params);
                        float l = 0.0f, r = 0.0f;
                        eng.processSample (l, r, params);
                        CHECK (std::isfinite (l) && std::isfinite (r));
                        const float mono = 0.5f * (l + r);
                        buf[static_cast<std::size_t> (i)] = mono;
                        dcSum += static_cast<double> (mono);
                        if (i >= hit2 && i < hit2 + 12)
                            boundaryMaxDelta = std::max (boundaryMaxDelta, std::fabs (mono - prev));
                        prev = mono;
                    }

                    const double bE = bodyEnergy (buf, hit2, measureLen, sr);
                    minBodyE = std::min (minBodyE, bE);
                    maxBodyE = std::max (maxBodyE, bE);
                    CHECK (bE > 1.0e-4);
                    CHECK (boundaryMaxDelta < 0.45f);
                    CHECK (std::fabs (dcSum / static_cast<double> (winSamples)) < 0.005);
                }

                // Without comb filtering, tonal body energy stays consistent across all flam spacings (no deep cancellation notch).
                CHECK (minBodyE > maxBodyE * 0.45);
            }
        }
    }
}

TEST (voices_frequency_dependent_tail_damping)
{
    const double rates[] = { 44100.0, 48000.0, 96000.0 };
    // Clap (2), Low Tom (5), Conga (11).
    // Note: Snare A 909 (slot 1) uses a static snare-wire filter (t60_hi ~394 ms > t60_lo ~238 ms),
    // and Open Hat 909 (slot 4, RomPlayer) reproduces its EPROM (t60_hi ~650 ms > t60_mid ~603 ms).
    struct DampCase { int slot; float bandLoHz; float splitHz; float lateStartMs; float lateEndMs; };
    const DampCase cases[] = {
        {  2,  600.0f, 4200.0f,  80.0f, 200.0f },
        {  5,   40.0f,  650.0f,  75.0f, 200.0f },
        { 11,   60.0f,  850.0f,  55.0f, 140.0f }
    };

    auto hfRatioInWindow = [] (const std::vector<float>& buf, int start, int end, float bandLoHz, float splitHz, double sr) -> double
    {
        const float aLo = 1.0f - std::exp (-kTwoPi * bandLoHz / static_cast<float> (sr));
        const float aHi = 1.0f - std::exp (-kTwoPi * splitHz / static_cast<float> (sr));
        float lpLo = 0.0f;
        float lpHi = 0.0f;
        double hfE = 0.0;
        double bandE = 0.0;
        const int safeEnd = std::min<int> (static_cast<int> (buf.size()), end);
        for (int i = 0; i < safeEnd; ++i)
        {
            const float x = buf[static_cast<std::size_t> (i)];
            lpLo += aLo * (x - lpLo);
            const float band = x - lpLo;
            lpHi += aHi * (band - lpHi);
            const float hi = band - lpHi;
            if (i >= start)
            {
                hfE   += static_cast<double> (hi) * hi;
                bandE += static_cast<double> (band) * band;
            }
        }
        return hfE / std::max (bandE, 1.0e-12);
    };

    for (double sr : rates)
    {
        for (const auto& c : cases)
        {
            ParamBank params;
            params.applySnapshot (factory_kits::byId ("init-club")->build());
            params.setVoice (c.slot, VoiceParam::Decay, 72.0f);
            params.setVoice (c.slot, VoiceParam::Tone, 65.0f);
            params.setVoice (c.slot, VoiceParam::Humanize, 0.0f);
            params.setMaster (MasterParam::Humanize, 0.0f);
            params.setMaster (MasterParam::Mix, 0.0f);
            params.setMaster (MasterParam::SoftClip, 0.0f);

            const int totalSamples = static_cast<int> (sr * 0.36);
            std::vector<float> buf (static_cast<std::size_t> (totalSamples), 0.0f);

            const auto engOwner = std::make_unique<DrumEngine>();
            DrumEngine& eng = *engOwner;
            eng.prepare (sr);
            eng.triggerVoice (c.slot, 1.0f, params);
            for (int i = 0; i < totalSamples; ++i)
            {
                float l = 0.0f, r = 0.0f;
                eng.processSample (l, r, params);
                CHECK (std::isfinite (l) && std::isfinite (r));
                buf[static_cast<std::size_t> (i)] = 0.5f * (l + r);
            }

            const int earlyEnd  = static_cast<int> (sr * 0.030);
            const int lateStart = static_cast<int> (sr * static_cast<double> (c.lateStartMs) * 0.001);
            const int lateEnd   = static_cast<int> (sr * static_cast<double> (c.lateEndMs) * 0.001);

            const double earlyHf = hfRatioInWindow (buf, 0, earlyEnd, c.bandLoHz, c.splitHz, sr);
            const double lateHf  = hfRatioInWindow (buf, lateStart, lateEnd, c.bandLoHz, c.splitHz, sr);

            CHECK (earlyHf > 0.01);
            CHECK (lateHf < earlyHf * 0.90); // Highs decay organically before mids/lows
        }
    }
}

TEST (voices_ghost_vs_accent_timbral_character)
{
    const double rates[] = { 44100.0, 48000.0, 96000.0 };
    // Snare A (1), Clap (2), Closed Hat (3), Low Tom (5), Rimshot (6), Conga (11)
    struct GhostCase { int slot; float splitHz; };
    const GhostCase cases[] = {
        {  1, 2000.0f },
        {  2, 2200.0f },
        {  3, 8500.0f },
        {  5,  650.0f },
        {  6, 2200.0f },
        { 11,  850.0f }
    };

    for (double sr : rates)
    {
        for (const auto& c : cases)
        {
            ParamBank params;
            params.applySnapshot (factory_kits::byId ("init-club")->build());
            params.setVoice (c.slot, VoiceParam::Tone, 60.0f);
            params.setVoice (c.slot, VoiceParam::Punch, 65.0f);
            params.setVoice (c.slot, VoiceParam::Humanize, 0.0f);
            params.setMaster (MasterParam::Humanize, 0.0f);
            params.setMaster (MasterParam::Mix, 0.0f);
            params.setMaster (MasterParam::SoftClip, 0.0f);

            auto renderHit = [&] (float vel01)
            {
                const int n = static_cast<int> (sr * 0.18);
                std::vector<float> buf (static_cast<std::size_t> (n), 0.0f);
                const auto engOwner = std::make_unique<DrumEngine>();
                DrumEngine& eng = *engOwner;
                eng.prepare (sr);
                eng.triggerVoice (c.slot, vel01, params);
                float peak = 0.0f;
                const float a = 1.0f - std::exp (-kTwoPi * c.splitHz / static_cast<float> (sr));
                float lp = 0.0f;
                double hfE = 0.0, totE = 0.0;
                for (int i = 0; i < n; ++i)
                {
                    float l = 0.0f, r = 0.0f;
                    eng.processSample (l, r, params);
                    CHECK (std::isfinite (l) && std::isfinite (r));
                    const float mono = 0.5f * (l + r);
                    buf[static_cast<std::size_t> (i)] = mono;
                    peak = std::max (peak, std::fabs (mono));
                    lp += a * (mono - lp);
                    const float hp = mono - lp;
                    hfE += static_cast<double> (hp) * hp;
                    totE += static_cast<double> (mono) * mono;
                }
                // Attack sharpness: ratio of peak in first 0.5 ms to overall peak (ghost rises softer than accent)
                const int fastWin = std::max (4, static_cast<int> (sr * 0.0005));
                float fastPeak = 0.0f;
                for (int i = 0; i < fastWin; ++i)
                    fastPeak = std::max (fastPeak, std::fabs (buf[static_cast<std::size_t> (i)]));
                struct HitStats { float peak; double hfRatio; float fastAttackFrac; };
                return HitStats { peak, hfE / std::max (totE, 1.0e-12), fastPeak / std::max (peak, 1.0e-7f) };
            };

            const auto ghost  = renderHit (22.0f / 127.0f);
            const auto accent = renderHit (1.0f);

            const float contrastDb = 20.0f * std::log10 (accent.peak / std::max (ghost.peak, 1.0e-7f));
            CHECK (contrastDb >= 17.0f);                  // Full dynamic contrast without accent pre-compression
            CHECK (accent.hfRatio > ghost.hfRatio * 1.10); // Accents are noticeably brighter/snappier than ghosts
            CHECK (ghost.fastAttackFrac <= accent.fastAttackFrac + 0.05f); // Softened attack on ghost notes
        }
    }
}

TEST (voices_lr_hand_groove_alternation_and_determinism)
{
    // 1. Zero humanize returns exact identity (including attackScale == 1.0f)
    std::uint32_t stZero = 0x12345678u;
    const auto mvZero = nextMicroVariation (stZero, 0.0f);
    CHECK (std::fabs (mvZero.pitchRatio  - 1.0f) < 1.0e-6f);
    CHECK (std::fabs (mvZero.filterScale - 1.0f) < 1.0e-6f);
    CHECK (std::fabs (mvZero.decayScale  - 1.0f) < 1.0e-6f);
    CHECK (std::fabs (mvZero.gainScale   - 1.0f) < 1.0e-6f);
    CHECK (std::fabs (mvZero.attackScale - 1.0f) < 1.0e-6f);

    // 2. Alternating L/R hand bias over 32 hits at humanize = 0.50: even vs odd hits show consistent R vs L hand separation
    std::uint32_t st = 0x10203040u;
    double evenGain = 0.0, oddGain = 0.0;
    double evenFilt = 0.0, oddFilt = 0.0;
    double evenAtt  = 0.0, oddAtt  = 0.0;
    for (int i = 0; i < 32; ++i)
    {
        const auto mv = nextMicroVariation (st, 0.50f);
        if ((i & 1) == 0)
        {
            evenGain += mv.gainScale;
            evenFilt += mv.filterScale;
            evenAtt  += mv.attackScale;
        }
        else
        {
            oddGain += mv.gainScale;
            oddFilt += mv.filterScale;
            oddAtt  += mv.attackScale;
        }
    }
    evenGain /= 16.0; oddGain /= 16.0;
    evenFilt /= 16.0; oddFilt /= 16.0;
    evenAtt  /= 16.0; oddAtt  /= 16.0;

    // Dominant hand has higher gain & brighter filter, and faster (smaller) attackScale than off hand
    const double dGain = evenGain - oddGain;
    const double dFilt = evenFilt - oddFilt;
    const double dAtt  = evenAtt  - oddAtt;
    CHECK (std::fabs (dGain) > 0.04);
    CHECK (std::fabs (dFilt) > 0.06);
    CHECK (std::fabs (dAtt)  > 0.08);
    CHECK (dGain * dFilt > 0.0); // Same hand polarity for gain & brightness
    CHECK (dGain * dAtt  < 0.0); // Dominant hand has crisper (shorter) attack

    // 3. In DrumEngine (16th-note Closed Hat roll across multi-slot mono pool), L/R groove alternates cleanly & deterministically
    ParamBank params;
    params.applySnapshot (factory_kits::byId ("init-club")->build());
    params.setVoice (3, VoiceParam::Humanize, 70.0f);
    params.setMaster (MasterParam::Humanize, 70.0f);
    params.setMaster (MasterParam::Mix, 0.0f);
    params.setMaster (MasterParam::SoftClip, 0.0f);

    const auto engOwner = std::make_unique<DrumEngine>();
    DrumEngine& eng = *engOwner;
    eng.prepare (48000.0);

    const int stepSamps = 4800; // 100 ms (16th note at 150 BPM)
    double evenPeakSum = 0.0, oddPeakSum = 0.0;
    std::vector<float> runA (static_cast<std::size_t> (stepSamps * 8), 0.0f);
    for (int h = 0; h < 16; ++h)
    {
        eng.triggerVoice (3, 0.80f, params);
        float pk = 0.0f;
        for (int i = 0; i < stepSamps; ++i)
        {
            float l = 0.0f, r = 0.0f;
            eng.processSample (l, r, params);
            CHECK (std::isfinite (l) && std::isfinite (r));
            const float m = 0.5f * (l + r);
            pk = std::max (pk, std::fabs (m));
            if (h < 8)
                runA[static_cast<std::size_t> (h * stepSamps + i)] = m;
        }
        if ((h & 1) == 0) evenPeakSum += pk; else oddPeakSum += pk;
    }
    // Hit 0 is R (+1), Hit 1 is L (-1), so even hits average stronger than odd hits on Closed Hat
    CHECK (evenPeakSum > oddPeakSum * 1.03);

    // Determinism after reset()
    eng.reset();
    for (int h = 0; h < 8; ++h)
    {
        eng.triggerVoice (3, 0.80f, params);
        for (int i = 0; i < stepSamps; ++i)
        {
            float l = 0.0f, r = 0.0f;
            eng.processSample (l, r, params);
            const float m = 0.5f * (l + r);
            CHECK (std::fabs (m - runA[static_cast<std::size_t> (h * stepSamps + i)]) < 1.0e-6f);
        }
    }
}

TEST (voices_trado_flams_5_to_50ms_60_to_100_vel)
{
    const double rates[] = { 44100.0, 48000.0, 96000.0 };
    const float flamMsList[] = { 5.0f, 12.0f, 25.0f, 38.0f, 50.0f };
    const int midiNotes[] = { 36, 38, 39, 42, 45 }; // Kick A, Snare A, Clap, Closed Hat, Low Tom

    for (double sr : rates)
    {
        ParamBank params;
        params.applySnapshot (factory_kits::byId ("init-club")->build());
        params.setMaster (MasterParam::Humanize, 0.0f);
        params.setMaster (MasterParam::Mix, 0.0f);
        params.setMaster (MasterParam::SoftClip, 0.0f);

        for (int note : midiNotes)
        {
            // Reference single 100% hit peak & RMS
            float refAccentPeak = 0.0f;
            double refAccentSq = 0.0;
            {
                const auto engOwner = std::make_unique<DrumEngine>();
                DrumEngine& eng = *engOwner;
                eng.prepare (sr);
                eng.noteOn (note, 1.0f, 1, params);
                const int n = static_cast<int> (sr * 0.16);
                for (int i = 0; i < n; ++i)
                {
                    float l = 0.0f, r = 0.0f;
                    eng.processSample (l, r, params);
                    refAccentPeak = std::max (refAccentPeak, std::max (std::fabs (l), std::fabs (r)));
                    refAccentSq += static_cast<double> (l) * l + static_cast<double> (r) * r;
                }
            }
            const double refAccentRms = std::sqrt (refAccentSq / (2.0 * sr * 0.16));
            // Init Club sets relative levels (Closed Hat is ~-21 dB vs Kick A).
            CHECK (refAccentPeak > 0.04f && refAccentRms > 0.002);

            for (float flamMs : flamMsList)
            {
                const int flamSample = static_cast<int> (std::lround (sr * static_cast<double> (flamMs) * 0.001));
                const int mainWin = static_cast<int> (sr * 0.16);
                const int totalSamples = flamSample + mainWin;

                const auto engOwner = std::make_unique<DrumEngine>();
                DrumEngine& eng = *engOwner;
                eng.prepare (sr);
                eng.noteOn (note, 0.60f, 1, params); // Grace note (60%)

                float gracePeak = 0.0f;
                float mainPeak = 0.0f;
                double mainSq = 0.0;
                float prevL = 0.0f;
                float boundaryMaxDelta = 0.0f;
                double sumL = 0.0;

                for (int i = 0; i < totalSamples; ++i)
                {
                    if (i == flamSample)
                        eng.noteOn (note, 1.0f, 1, params); // Main accent hit (100%)
                    float l = 0.0f, r = 0.0f;
                    eng.processSample (l, r, params);
                    CHECK (std::isfinite (l) && std::isfinite (r));

                    const float absMax = std::max (std::fabs (l), std::fabs (r));
                    if (i < flamSample)
                    {
                        gracePeak = std::max (gracePeak, absMax);
                    }
                    else
                    {
                        mainPeak = std::max (mainPeak, absMax);
                        mainSq += static_cast<double> (l) * l + static_cast<double> (r) * r;
                    }

                    if (i >= flamSample && i < flamSample + 16)
                        boundaryMaxDelta = std::max (boundaryMaxDelta, std::fabs (l - prevL));
                    prevL = l;
                    sumL += static_cast<double> (l);
                }

                const double mainRms = std::sqrt (mainSq / (2.0 * static_cast<double> (mainWin)));
                const double dc = std::fabs (sumL / static_cast<double> (totalSamples));
                CHECK (mainPeak >= refAccentPeak * 0.72f); // Accounts for stochastic noise crest in Clap/Hat
                CHECK (mainRms  >= refAccentRms  * 0.88);  // Full acoustic energy preserved (no cancellation)
                if (flamMs >= 12.0f)
                    CHECK (mainPeak > gracePeak * 1.15f);  // Natural grace -> accent contrast
                CHECK (boundaryMaxDelta < 0.60f);          // Click-free flam boundary
                CHECK (dc < 0.005);
            }
        }
    }
}

TEST (voices_midi_panic_cc120_cc123_smooth_3ms_fadeout)
{
    const double rates[] = { 44100.0, 48000.0, 96000.0 };
    const int panicCCs[] = { 120, 123 };

    for (double sr : rates)
    {
        for (int cc : panicCCs)
        {
            ParamBank params;
            params.applySnapshot (factory_kits::byId ("init-club")->build());
            params.setVoice (0, VoiceParam::Decay, 100.0f); // Long Kick
            params.setVoice (1, VoiceParam::Decay, 100.0f); // Long Snare
            params.setVoice (4, VoiceParam::Decay, 100.0f); // Long Open Hat
            params.setVoice (7, VoiceParam::Decay, 100.0f); // Long Crash
            params.setVoice (5, VoiceParam::Decay, 100.0f); // Long Low Tom
            params.setVoice (0, VoiceParam::SampleMix, 40.0f);
            params.setMaster (MasterParam::Mix, 0.0f);
            params.setMaster (MasterParam::SoftClip, 0.0f);
            params.setMidiChannel (2); // Test MIDI channel filtering

            auto sampleBuf = std::make_shared<SampleBuffer>();
            sampleBuf->sampleRate = sr;
            sampleBuf->filePath = "panic_test.wav";
            const std::size_t sLen = static_cast<std::size_t> (sr * 0.5);
            sampleBuf->samples.resize (sLen);
            for (std::size_t i = 0; i < sLen; ++i)
                sampleBuf->samples[i] = 0.35f * std::sin (kTwoPi * 330.0f * static_cast<float> (i) / static_cast<float> (sr));

            const auto engOwner = std::make_unique<DrumEngine>();
            DrumEngine& eng = *engOwner;
            eng.prepare (sr);
            eng.publishVoiceSample (0, sampleBuf);

            // Trigger 5 long-ringing voices on channel 2
            eng.noteOn (36, 1.0f, 2, params);
            eng.noteOn (38, 1.0f, 2, params);
            eng.noteOn (46, 1.0f, 2, params);
            eng.noteOn (49, 1.0f, 2, params);
            eng.noteOn (45, 1.0f, 2, params);

            // Ring for 20 ms
            const int ringSamps = static_cast<int> (sr * 0.020);
            float prevL = 0.0f;
            double ringEnergy = 0.0;
            for (int i = 0; i < ringSamps; ++i)
            {
                float l = 0.0f, r = 0.0f;
                eng.processSample (l, r, params);
                ringEnergy += static_cast<double> (l) * l + static_cast<double> (r) * r;
                prevL = l;
            }
            CHECK (ringEnergy > 0.5);

            // Wrong MIDI channel (ch 1) must be ignored when midiChannel == 2
            eng.handleMidiController (cc, 0, 1, params);
            double stillRinging = 0.0;
            const int checkSamps = static_cast<int> (sr * 0.010);
            for (int i = 0; i < checkSamps; ++i)
            {
                float l = 0.0f, r = 0.0f;
                eng.processSample (l, r, params);
                stillRinging += static_cast<double> (l) * l + static_cast<double> (r) * r;
                prevL = l;
            }
            CHECK (stillRinging > 0.1);

            // Matching MIDI channel (ch 2): smooth 3 ms panic fade-out with zero clicks
            eng.handleMidiController (cc, 0, 2, params);
            const int fadeWindow = static_cast<int> (sr * 0.006); // 6 ms (> 3 ms voice fade)
            float panicMaxDelta = 0.0f;
            for (int i = 0; i < fadeWindow; ++i)
            {
                float l = 0.0f, r = 0.0f;
                eng.processSample (l, r, params);
                CHECK (std::isfinite (l) && std::isfinite (r));
                if (i < 16)
                    panicMaxDelta = std::max (panicMaxDelta, std::fabs (l - prevL));
                prevL = l;
            }
            CHECK (panicMaxDelta < 0.50f);

            // Clear peak meters right after the 3 ms fade finishes, then verify high-frequency voices are already silent
            (void) eng.consumeVoicePeak (4);
            (void) eng.consumeVoicePeak (7);
            const int settleWindow = static_cast<int> (sr * 0.045); // allow 18 Hz DC blockers to settle a deep kick sub
            for (int i = 0; i < settleWindow; ++i)
            {
                float l = 0.0f, r = 0.0f;
                eng.processSample (l, r, params);
                CHECK (std::isfinite (l) && std::isfinite (r));
            }
            CHECK (eng.consumeVoicePeak (4) < 0.005f); // Open Hat already silenced by 3 ms fade
            CHECK (eng.consumeVoicePeak (7) < 0.005f); // Crash already silenced by 3 ms fade

            // After 18 Hz DC blocker settles the chopped 49 Hz sub kick, full mix residual RMS is essentially silent (<-46 dBFS)
            (void) eng.consumeVoicePeak (0);
            (void) eng.consumeVoicePeak (1);
            (void) eng.consumeVoicePeak (5);
            double residualEnergy = 0.0;
            for (int i = 0; i < checkSamps; ++i)
            {
                float l = 0.0f, r = 0.0f;
                eng.processSample (l, r, params);
                CHECK (std::isfinite (l) && std::isfinite (r));
                residualEnergy += static_cast<double> (l) * l + static_cast<double> (r) * r;
            }
            const double residualRms = std::sqrt (residualEnergy / (2.0 * static_cast<double> (checkSamps)));
            CHECK (residualRms < 0.005); // < -46 dBFS across 44.1 / 48 / 96 kHz
            CHECK (eng.consumeVoicePeak (0) < 0.01f);
            CHECK (eng.consumeVoicePeak (1) < 0.01f);
            CHECK (eng.consumeVoicePeak (5) < 0.01f);
        }
    }
}

TEST (voices_sample_badge_label_shows_the_file_name)
{
    CHECK (formatSampleBadgeLabel ("") == "Load WAV / AIFF...");
    CHECK (formatSampleBadgeLabel ("/home/x/Samples/Kick.wav") == "Kick.wav");
    CHECK (formatSampleBadgeLabel ("C:\\Samples\\Snare.aif") == "Snare.aif");
    CHECK (formatSampleBadgeLabel ("Hat.wav") == "Hat.wav");
    // Only real files load: the old portable URIs and traversal-looking paths resolve to nothing.
    CHECK (loadSampleFileFromDisk ("factory-not-a-scheme://Kick.wav", 48000.0) == nullptr);
    CHECK (loadSampleFileFromDisk ("/nonexistent/../../etc/nope.wav", 48000.0) == nullptr);
}

TEST (sample_drop_pad_slot_at_point)
{
    using namespace reza::sample_drop;
    // 4x2 grid of 100x50 cards with a 10 px gap, as the KIT view lays them out.
    std::array<PadRect, 8> rects {};
    std::array<bool, 8> visible {};
    for (int i = 0; i < 8; ++i)
    {
        rects[static_cast<std::size_t> (i)] = { (i % 4) * 110, (i / 4) * 60, 100, 50 };
        visible[static_cast<std::size_t> (i)] = true;
    }
    CHECK (padSlotAt (rects.data(), visible.data(), 8, 0, 0) == 0);
    CHECK (padSlotAt (rects.data(), visible.data(), 8, 99, 49) == 0);
    CHECK (padSlotAt (rects.data(), visible.data(), 8, 100, 10) == -1); // gap
    CHECK (padSlotAt (rects.data(), visible.data(), 8, 105, 70) == -1); // gap, left of card 5
    CHECK (padSlotAt (rects.data(), visible.data(), 8, 110, 60) == 5);
    CHECK (padSlotAt (rects.data(), visible.data(), 8, 339, 109) == 7);
    CHECK (padSlotAt (rects.data(), visible.data(), 8, -1, 0) == -1);
    CHECK (padSlotAt (rects.data(), visible.data(), 8, 500, 500) == -1);
    visible[2] = false; // hidden (expanded KIT or Mixer view)
    CHECK (padSlotAt (rects.data(), visible.data(), 8, 230, 10) == -1);
    CHECK (padSlotAt (rects.data(), visible.data(), 0, 0, 0) == -1);
}

TEST (slow_voices_cowbell_tail_decays_without_gated_noise_or_cliff)
{
    // Regression: an old cowbell ran one SVF on two signals per sample, leaking un-enveloped noise
    // at ~-18 dBFS that was then cut dead when the modal bank went idle.
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        for (int mi = 0; mi < kNumModels; ++mi)
        {
            for (const float vel : { 0.16f, 0.63f, 1.0f })
            {
                ParamBank params;
                params.setVoice (12, VoiceParam::Model, static_cast<float> (mi));
                params.setMaster (MasterParam::Glue, 0.0f);
                params.setMaster (MasterParam::Drive, 0.0f);
                params.setMaster (MasterParam::SoftClip, 0.0f);

                const auto engineOwner = std::make_unique<DrumEngine>();
                DrumEngine& engine = *engineOwner;
                engine.prepare (sr);
                engine.triggerVoice (12, vel, params);

                const int win = static_cast<int> (sr * 0.002);
                std::vector<float> peaks (350, 0.0f);
                float peak = 0.0f;
                for (auto& wp : peaks)
                {
                    for (int i = 0; i < win; ++i)
                    {
                        float l = 0.0f, r = 0.0f;
                        engine.processSample (l, r, params);
                        CHECK (std::isfinite (l) && std::isfinite (r));
                        wp = std::max (wp, std::max (std::fabs (l), std::fabs (r)));
                    }
                    peak = std::max (peak, wp);
                }
                CHECK (peak > 1.0e-3f);

                // No window may fall by more than 40 dB (x0.01) while still above -60 dB re peak.
                for (std::size_t w = 1; w + 2 < peaks.size(); ++w)
                {
                    const float before = std::max (peaks[w - 1], peaks[w]);
                    const float after  = std::max (peaks[w + 1], peaks[w + 2]);
                    if (before > peak * 1.0e-3f)
                        CHECK (after > before * 0.01f);
                }

                // Tail: smooth decay (20 ms blocks never rise) down to silence well before the voice stops.
                if (static_cast<Model> (mi) == Model::MClub)
                {
                    float prev = peak;
                    for (std::size_t w = 30; w + 10 <= peaks.size(); w += 10)
                    {
                        const float block = *std::max_element (peaks.begin() + static_cast<std::ptrdiff_t> (w),
                                                               peaks.begin() + static_cast<std::ptrdiff_t> (w + 10));
                        CHECK (block <= prev * 1.05f + 1.0e-6f);
                        prev = block;
                    }
                    CHECK (peaks[120] < peak * 0.01f); // 240 ms: at least 40 dB down
                }
            }
        }
    }
}

TEST (slow_voices_tune_reaches_24_semitones_without_clamping_or_nan)
{
    // All 16 slots (all 10 voice types) must honour tuneSt up to +-24 st
    // (e.g. Tune +-12 st + Kit Tune +-12 st, or chromatic mode) instead of clamping at +-12 st,
    // and remain finite across all 7 models and 44.1 / 48 / 96 kHz.
    auto renderHit = [] (int voiceIdx, Model m, float voiceTune, float macroTune, double sr, int frames)
    {
        ParamBank params;
        params.setVoice (voiceIdx, VoiceParam::Model, static_cast<float> (static_cast<int> (m)));
        params.setVoice (voiceIdx, VoiceParam::Tune, voiceTune);
        params.setVoice (voiceIdx, VoiceParam::Humanize, 0.0f);
        params.setMaster (MasterParam::Humanize, 0.0f);
        params.setMaster (MasterParam::MacroTune, macroTune);
        params.setMaster (MasterParam::MacroTuneScope, static_cast<float> (static_cast<int> (GlobalTuneScope::All)));
        params.setMaster (MasterParam::Glue, 0.0f);
        params.setMaster (MasterParam::Drive, 0.0f);
        params.setMaster (MasterParam::SoftClip, 0.0f);

        const auto engineOwner = std::make_unique<DrumEngine>();
        DrumEngine& engine = *engineOwner;
        engine.prepare (sr);
        engine.triggerVoice (voiceIdx, 0.9f, params);

        std::vector<float> out (static_cast<std::size_t> (frames), 0.0f);
        for (int i = 0; i < frames; ++i)
        {
            float l = 0.0f, r = 0.0f;
            engine.processSample (l, r, params);
            CHECK (std::isfinite (l) && std::isfinite (r));
            out[static_cast<std::size_t> (i)] = 0.5f * (l + r);
        }
        return out;
    };

    auto maxAbsDiff = [] (const std::vector<float>& a, const std::vector<float>& b)
    {
        float d = 0.0f;
        for (std::size_t i = 0; i < a.size(); ++i)
            d = std::max (d, std::fabs (a[i] - b[i]));
        return d;
    };

    // 1. Beyond +-12 st must differ from +-12 st on every slot, for every engine.
    for (int v = 0; v < kNumVoices; ++v)
    {
        for (const Model m : { Model::MClub, Model::MClub })
        {
            const auto pos12 = renderHit (v, m,  12.0f,   0.0f, 48000.0, 2048);
            const auto pos24 = renderHit (v, m,  12.0f,  12.0f, 48000.0, 2048);
            const auto neg12 = renderHit (v, m, -12.0f,   0.0f, 48000.0, 2048);
            const auto neg24 = renderHit (v, m, -12.0f, -12.0f, 48000.0, 2048);

            CHECK (maxAbsDiff (pos12, pos24) > 1.0e-3f);
            CHECK (maxAbsDiff (neg12, neg24) > 1.0e-3f);
        }
    }

    // 2. Mid-hit modulation past +12 st (exercises cachedTune update paths in SnareVoice and ClapVoice).
    for (const int v : { 1, 2 })
    {
        auto renderMod = [&] (float targetMacro)
        {
            ParamBank params;
            params.setVoice (v, VoiceParam::Tune, 12.0f);
            params.setVoice (v, VoiceParam::Decay, 80.0f);
            params.setVoice (v, VoiceParam::Humanize, 0.0f);
            params.setMaster (MasterParam::Humanize, 0.0f);
            params.setMaster (MasterParam::MacroTune, 0.0f);
            params.setMaster (MasterParam::MacroTuneScope, static_cast<float> (static_cast<int> (GlobalTuneScope::All)));
            params.setMaster (MasterParam::Glue, 0.0f);
            params.setMaster (MasterParam::Drive, 0.0f);
            params.setMaster (MasterParam::SoftClip, 0.0f);

            const auto engineOwner = std::make_unique<DrumEngine>();
            DrumEngine& engine = *engineOwner;
            engine.prepare (48000.0);
            engine.triggerVoice (v, 0.9f, params);

            std::vector<float> out (4096, 0.0f);
            for (int i = 0; i < 4096; ++i)
            {
                if (i == 256)
                    params.setMaster (MasterParam::MacroTune, targetMacro);
                float l = 0.0f, r = 0.0f;
                engine.processSample (l, r, params);
                CHECK (std::isfinite (l) && std::isfinite (r));
                out[static_cast<std::size_t> (i)] = 0.5f * (l + r);
            }
            return out;
        };

        const auto stay12 = renderMod (0.0f);
        const auto go24   = renderMod (12.0f);
        CHECK (maxAbsDiff (stay12, go24) > 1.0e-3f);
    }

    // 3. Extreme tuning (+-24 st) stays finite and bounded across all 16 slots x 7 models x 3 sample rates.
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const int frames = static_cast<int> (sr * 0.05);
        for (int v = 0; v < kNumVoices; ++v)
        {
            for (int mi = 0; mi < kNumModels; ++mi)
            {
                const Model m = static_cast<Model> (mi);
                for (const float macro : { -12.0f, 12.0f })
                {
                    const auto buf = renderHit (v, m, macro, macro, sr, frames);
                    float peak = 0.0f;
                    for (float s : buf)
                        peak = std::max (peak, std::fabs (s));
                    CHECK (std::isfinite (peak) && peak < 4.0f);
                }
            }
        }
    }
}

TEST (voices_snare_pitch_bend_bounded_at_high_tune)
{
    // Scaling SnareVoice upward (tuneSt > 0) must keep the pitch-bend jump bounded in Hz
    // (no multiplicative "laser zap" at +12..+24 st) while leaving tuneSt <= 0 untouched.

    // 1. Algebraic properties of pitchBendScale: exact 1.0 for tuneSt <= 0, continuous at 0, constant Hz jump above 0.
    for (const float st : { -24.0f, -12.0f, -7.0f, 0.0f })
        CHECK (Snare909::pitchBendScale (semitonesToRatio (st)) == 1.0f);

    for (const float st : { 0.5f, 7.0f, 12.0f, 24.0f })
    {
        const float r = semitonesToRatio (st);
        const float s = Snare909::pitchBendScale (r);
        CHECK (s < 1.0f && s > 0.0f);
        CHECK (std::fabs (r * s - 1.0f) < 1.0e-5f);
    }

    // 2. Measure peak body frequency in the initial attack (0.5..6.5 ms).
    auto measureEarlyAttackHz = [] (Model m, bool isSnareB, float tuneSt, float punch01, float pitchDepth)
    {
        constexpr double sr = 48000.0;
        constexpr double kPiLocal = 3.14159265358979323846;
        SnareVoice v (isSnareB);
        v.prepare (sr, 0u);

        VoiceControl ctrl {};
        ctrl.model = m;
        ctrl.tuneSt = tuneSt;
        ctrl.decay01 = 0.55f;
        ctrl.tone01 = 0.0f;
        ctrl.punch01 = punch01;
        ctrl.drive01 = 0.0f;
        ctrl.humanize01 = 0.0f;
        ctrl.gearPitchDepth = pitchDepth;
        ctrl.gearPitchTime = 1.0f;
        ctrl.gearBodyNoise = -1.0f;
        v.trigger (0.95f, ctrl);

        const int skip = 24;   // 0.5 ms
        const int win  = 288;  // 6.0 ms
        for (int i = 0; i < skip; ++i)
            (void) v.process (ctrl);

        std::vector<double> buf (static_cast<std::size_t> (win), 0.0);
        for (int i = 0; i < win; ++i)
        {
            const float s = v.process (ctrl);
            CHECK (std::isfinite (s));
            const double w = 0.5 - 0.5 * std::cos (2.0 * kPiLocal * i / (win - 1));
            buf[static_cast<std::size_t> (i)] = static_cast<double> (s) * w;
        }

        // Search around fundamental up to 2.2 kHz (avoid upper shell harmonics dominating).
        const double f0 = SnareVoice::baseFreqHz (m, isSnareB) * semitonesToRatio (tuneSt);
        const int loHz = std::max (60, static_cast<int> (f0 * 0.8));
        const int hiHz = std::min (2400, static_cast<int> (f0 * 2.2));
        // 1 Hz grid + parabolic refinement: a 10 Hz grid quantised small (~1-10 Hz) bends to 0 or 10 Hz.
        auto magAt = [&buf] (double hz)
        {
            double re = 0.0, im = 0.0;
            const double w = 2.0 * kPiLocal * hz / sr;
            for (int i = 0; i < win; ++i)
            {
                re += buf[static_cast<std::size_t> (i)] * std::cos (w * i);
                im -= buf[static_cast<std::size_t> (i)] * std::sin (w * i);
            }
            return re * re + im * im;
        };
        double bestHz = f0;
        double bestMag = -1.0;
        for (int hz = loHz; hz <= hiHz; ++hz)
        {
            const double mag = magAt (static_cast<double> (hz));
            if (mag > bestMag)
            {
                bestMag = mag;
                bestHz = static_cast<double> (hz);
            }
        }
        const double mL = magAt (bestHz - 1.0), mR = magAt (bestHz + 1.0);
        const double den = mL - 2.0 * bestMag + mR;
        if (den < 0.0)
            bestHz += std::clamp (0.5 * (mL - mR) / den, -0.5, 0.5);
        return bestHz;
    };

    // At +24 st (4x baseHz), multiplicative bend would push early attack > 1100 Hz; with bounded Hz excursion,
    // peak stays close to baseHz + nominal_jump (< 1020 Hz) while still bending upward.
    {
        constexpr Model m = Model::MClub;
        const double f0_24 = SnareVoice::baseFreqHz (m, false) * 4.0;
        const double noBend24 = measureEarlyAttackHz (m, false, 24.0f, 0.80f, 0.0f);
        const double bent24   = measureEarlyAttackHz (m, false, 24.0f, 0.80f, 1.0f);
        const double noBend0  = measureEarlyAttackHz (m, false,  0.0f, 0.80f, 0.0f);
        const double bent0    = measureEarlyAttackHz (m, false,  0.0f, 0.80f, 1.0f);

        const double jump0Hz  = bent0  - noBend0;
        const double jump24Hz = bent24 - noBend24;

        // MClub has a subtle ~10-20 Hz pitch drop.
        CHECK (jump0Hz >= 5.0);
        CHECK (jump24Hz > 1.0);                         // still has upward attack bend
        CHECK (jump24Hz <= jump0Hz * 1.6 + 40.0);       // bounded near 0 st Hz jump, not 4x runaway
        CHECK (bent24 < f0_24 + 260.0);                 // no laser zap
    }

    // 3. All 7 models x Snare A/B x {-24, -7, 0, +12, +24} st + mid-hit sweep stay finite and bounded at 44.1/48/96 kHz.
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        for (int mi = 0; mi < kNumModels; ++mi)
        {
            const Model m = static_cast<Model> (mi);
            for (const bool sb : { false, true })
            {
                SnareVoice v (sb);
                v.prepare (sr, 0u);
                VoiceControl ctrl {};
                ctrl.model = m;
                ctrl.decay01 = 0.5f;
                ctrl.tone01 = 0.5f;
                ctrl.punch01 = 0.75f;
                ctrl.humanize01 = 0.0f;
                ctrl.gearPitchDepth = 1.0f;
                ctrl.gearPitchTime = 1.0f;

                for (const float st : { -24.0f, -7.0f, 0.0f, 12.0f, 24.0f })
                {
                    ctrl.tuneSt = st;
                    v.trigger (0.9f, ctrl);
                    float peak = 0.0f;
                    for (int i = 0; i < 1024; ++i)
                    {
                        if (i == 128 && st == 0.0f)
                            ctrl.tuneSt = 24.0f; // mid-hit upward sweep
                        const float s = v.process (ctrl);
                        CHECK (std::isfinite (s));
                        peak = std::max (peak, std::fabs (s));
                    }
                    CHECK (peak < 4.0f);
                }
            }
        }
    }
}

TEST (voices_drive_is_audible_below_hot_peaks_and_loudness_bounded)
{
    // Voice transients reach the saturator at ~0.25 .. 0.65, so Drive must not need hot peaks.
    constexpr int kPeriod = 48;
    for (const float amp : { 0.20f, 0.45f })
        {
            const float minThd[] = { 0.04f, 0.12f, 0.20f };
            const float drives[] = { 0.35f, 0.65f, 1.00f };
            float prevThd = 0.0f;
            for (int k = 0; k < 3; ++k)
            {
                double re[5] = {}, im[5] = {}, inSq = 0.0, outSq = 0.0, peak = 0.0;
                for (int i = 0; i < kPeriod; ++i)
                {
                    const double ph = 2.0 * 3.14159265358979323846 * i / kPeriod;
                    const float x = amp * static_cast<float> (std::sin (ph));
                    const float y = voiceSatAsym (x, drives[k], 0.8f, 0.0f);
                    CHECK (std::isfinite (y));
                    inSq += static_cast<double> (x) * x;
                    outSq += static_cast<double> (y) * y;
                    peak = std::max (peak, static_cast<double> (std::fabs (y)));
                    for (int h = 1; h <= 5; ++h)
                    {
                        re[h - 1] += y * std::cos (h * ph);
                        im[h - 1] += y * std::sin (h * ph);
                    }
                }
                double harm = 0.0;
                for (int h = 1; h < 5; ++h)
                    harm += re[h] * re[h] + im[h] * im[h];
                const float thd = static_cast<float> (std::sqrt (harm) / std::hypot (re[0], im[0]));
                // The quiet sine sits where hats and drum bodies live: half the THD target is enough there.
                CHECK (thd > minThd[k] * (amp < 0.3f ? 0.5f : 1.0f));
                CHECK (thd > prevThd);
                prevThd = thd;

                const double rmsDb = 10.0 * std::log10 (outSq / inSq);
                CHECK (rmsDb > -6.5 && rmsDb < 7.0); // worst case: a steady hot sine at 100%
                CHECK (peak < amp * 1.9);
            }

            // Continuous from 0: just above the bypass threshold the stage is still the identity.
            const float x = amp * 0.9f;
            CHECK (std::fabs (voiceSatAsym (x, 0.002f, 0.8f, 0.0f) - x) < 0.002f);
        }
}

TEST (voices_cymbals_and_hats_ceiling_t60_and_rate_invariance)
{
    auto hpEnergy = [] (const std::vector<float>& buf, double sr, float cutoffHz, int start, int len) -> double
    {
        SvfFilter hp1, hp2;
        hp1.prepare (sr);
        hp2.prepare (sr);
        hp1.setParams (cutoffHz, 0.707f);
        hp2.setParams (cutoffHz, 0.707f);
        double e = 0.0;
        const int end = std::min<int> (static_cast<int> (buf.size()), start + len);
        for (int i = 0; i < end; ++i)
        {
            const float y = hp2.processHP (hp1.processHP (buf[static_cast<std::size_t> (i)]));
            if (i >= start)
                e += static_cast<double> (y) * static_cast<double> (y);
        }
        return e;
    };

    auto rmsDb = [] (const std::vector<float>& buf) -> double
    {
        double sq = 0.0;
        for (const float x : buf)
            sq += static_cast<double> (x) * static_cast<double> (x);
        return 20.0 * std::log10 (std::sqrt (sq / std::max<double> (1.0, static_cast<double> (buf.size()))) + 1.0e-12);
    };

    auto testVoice = [&] (Model model, auto makeVoice, double renderSec, double maxSpreadDb)
    {
        double minDb = 1.0e9;
        double maxDb = -1.0e9;
        for (const double sr : { 44100.0, 48000.0, 96000.0 })
        {
            auto v = makeVoice();
            v.prepare (sr, 0u);
            VoiceControl ctrl {};
            ctrl.model = model;
            ctrl.decay01 = 0.55f;
            ctrl.tone01 = 0.50f;
            ctrl.punch01 = 0.50f;
            ctrl.drive01 = 0.0f;
            ctrl.humanize01 = 0.0f;
            v.trigger (1.0f, ctrl);

            const int n = static_cast<int> (sr * renderSec);
            std::vector<float> buf (static_cast<std::size_t> (n), 0.0f);
            for (int i = 0; i < n; ++i)
            {
                const float s = v.process (ctrl);
                CHECK (std::isfinite (s));
                buf[static_cast<std::size_t> (i)] = s;
            }

            const double db = rmsDb (buf);
            minDb = std::min (minDb, db);
            maxDb = std::max (maxDb, db);

            if (sr == 48000.0)
            {
                // 1. Noise/air ceiling: energy above 17.2 kHz must be strictly bounded (< 2.5% of total).
                double totalE = 0.0;
                for (const float x : buf)
                    totalE += static_cast<double> (x) * static_cast<double> (x);
                const double ultraHiE = hpEnergy (buf, sr, 17200.0f, 0, n);
                CHECK (totalE > 1.0e-4);
                CHECK (ultraHiE / totalE < 0.025);

                // 2. 32-sample coefficient refresh remains click-free during live Tone sweep.
                v.reset();
                v.trigger (1.0f, ctrl);
                float prev = 0.0f;
                float maxDelta = 0.0f;
                const int sweepN = static_cast<int> (sr * 0.15);
                for (int i = 0; i < sweepN; ++i)
                {
                    ctrl.tone01 = static_cast<float> (i) / static_cast<float> (sweepN);
                    const float s = v.process (ctrl);
                    CHECK (std::isfinite (s));
                    if (i > 128)
                        maxDelta = std::max (maxDelta, std::fabs (s - prev));
                    prev = s;
                }
                CHECK (maxDelta < 1.2f);
            }
        }
        CHECK ((maxDb - minDb) < maxSpreadDb);
    };

    // MClub Crash, Ride, Closed Hat and Open Hat.
    // All four CLUB EPROM voices (RomPlayer) reproduce their ROMs where t60_hi ~= t60_mid.
    testVoice (Model::MClub, [] { return CymbalVoice (false); }, 0.80, 1.2); // Crash 909
    testVoice (Model::MClub, [] { return CymbalVoice (true);  }, 0.70, 1.2); // Ride 909
    testVoice (Model::MClub, [] { return HatVoice (false);    }, 0.12, 1.8); // Closed Hat 909
    testVoice (Model::MClub, [] { return HatVoice (true);     }, 0.45, 1.4); // Open Hat 909
}

TEST (voices_snare909_character_and_coherence)
{
    auto bandEnergy = [] (const std::vector<float>& buf, double sr, float loHz, float hiHz, int start, int len) -> double
    {
        SvfFilter hp, lp;
        hp.prepare (sr);
        lp.prepare (sr);
        hp.setParams (loHz, 0.707f);
        lp.setParams (hiHz, 0.707f);
        double e = 0.0;
        const int end = std::min<int> (static_cast<int> (buf.size()), start + len);
        for (int i = 0; i < end; ++i)
        {
            const float y = lp.processLP (hp.processHP (buf[static_cast<std::size_t> (i)]));
            if (i >= start)
                e += static_cast<double> (y) * static_cast<double> (y);
        }
        return e;
    };

    auto windowRmsDb = [] (const std::vector<float>& buf, int start, int len) -> double
    {
        const int end = std::min<int> (static_cast<int> (buf.size()), start + len);
        double sq = 0.0;
        const int count = std::max (1, end - start);
        for (int i = start; i < end; ++i)
        {
            const double x = static_cast<double> (buf[static_cast<std::size_t> (i)]);
            sq += x * x;
        }
        return 20.0 * std::log10 (std::sqrt (sq / static_cast<double> (count)) + 1.0e-12);
    };

    // 1. Snare A & B MClub: hold/gate plateau, Q40 coupling products (~88/145 Hz), ~8 kHz presence,
    //    3-rate coherence (44.1 / 48 / 96 kHz), protected attack/hold under Decay change, click-free sweeps.
    for (const bool isB : { false, true })
    {
        double minR50 = 1.0e9, maxR50 = -1.0e9;
        for (const double sr : { 44100.0, 48000.0, 96000.0 })
        {
            SnareVoice v (isB);
            v.prepare (sr, 0u);
            VoiceControl ctrl {};
            ctrl.model = Model::MClub;
            ctrl.decay01 = 0.50f;
            ctrl.tone01 = 0.50f;
            ctrl.punch01 = 0.50f;
            ctrl.drive01 = 0.0f;
            ctrl.humanize01 = 0.0f;
            v.trigger (1.0f, ctrl);

            const int n = static_cast<int> (sr * 0.35);
            std::vector<float> buf (static_cast<std::size_t> (n), 0.0f);
            for (int i = 0; i < n; ++i)
            {
                const float s = v.process (ctrl);
                CHECK (std::isfinite (s));
                buf[static_cast<std::size_t> (i)] = s;
            }

            const double r50 = windowRmsDb (buf, 0, static_cast<int> (sr * 0.050));
            minR50 = std::min (minR50, r50);
            maxR50 = std::max (maxR50, r50);

            if (sr == 48000.0)
            {
                // Noise gate/hold plateau (12-40 ms) stays full, then drops cleanly post-hold (90-170 ms).
                const double holdWireE = bandEnergy (buf, sr, 2000.0f, 12000.0f, static_cast<int> (sr * 0.012), static_cast<int> (sr * 0.028));
                const double lateWireE = bandEnergy (buf, sr, 2000.0f, 12000.0f, static_cast<int> (sr * 0.090), static_cast<int> (sr * 0.080));
                CHECK (holdWireE > 1.0e-3);
                CHECK (lateWireE / 0.080 < (holdWireE / 0.028) * 0.25);

                // ~8 kHz snare sizzle band is active while ultrasonic energy > 17.2 kHz stays low.
                const double peak8kE = bandEnergy (buf, sr, 6500.0f, 9500.0f, 0, static_cast<int> (sr * 0.12));
                const double wireAllE = bandEnergy (buf, sr, 1500.0f, 16000.0f, 0, static_cast<int> (sr * 0.12));
                const double ultraHiE = bandEnergy (buf, sr, 17200.0f, 22000.0f, 0, n);
                double totalE = 0.0;
                for (const float x : buf)
                    totalE += static_cast<double> (x) * static_cast<double> (x);
                CHECK (wireAllE > 1.0e-4 && peak8kE / wireAllE > 0.10);
                CHECK (ultraHiE / std::max (totalE, 1.0e-12) < 0.025);

                // Q40 difference/intermodulation product near f2 - f1 (~88 Hz Snare A, ~105 Hz Snare B), bounded below < 120 Hz limit.
                SnareVoice vb (isB);
                vb.prepare (sr, 0u);
                VoiceControl bCtrl = ctrl;
                bCtrl.gearBodyNoise = -1.0f;
                bCtrl.tone01 = 0.20f;
                vb.trigger (1.0f, bCtrl);
                std::vector<float> bBuf (static_cast<std::size_t> (sr * 0.14), 0.0f);
                for (std::size_t i = 0; i < bBuf.size(); ++i)
                    bBuf[i] = vb.process (bCtrl);
                auto tonePower = [&] (double loHz, double hiHz) -> double
                {
                    constexpr double kPiL = 3.14159265358979323846;
                    const int start = static_cast<int> (sr * 0.015);
                    const int len   = static_cast<int> (sr * 0.100);
                    double peakP = 0.0;
                    for (double hz = loHz; hz <= hiHz; hz += 2.0)
                    {
                        double re = 0.0, im = 0.0;
                        const double w = 2.0 * kPiL * hz / sr;
                        for (int i = 0; i < len; ++i)
                        {
                            const double win = 0.5 - 0.5 * std::cos (2.0 * kPiL * i / (len - 1));
                            const double s = static_cast<double> (bBuf[static_cast<std::size_t> (start + i)]) * win;
                            re += s * std::cos (w * i);
                            im -= s * std::sin (w * i);
                        }
                        peakP = std::max (peakP, re * re + im * im);
                    }
                    return peakP;
                };
                const double baseF = static_cast<double> (SnareVoice::baseFreqHz (Model::MClub, isB));
                // CLUB body ratio (1.2084 - 1.0 = ~0.21 * baseF difference tone).
                const double diffP = tonePower (baseF * 0.16, baseF * 0.28);
                const double fundP = tonePower (baseF * 0.90, baseF * 1.08);
                CHECK (fundP > 1.0);
                CHECK (diffP / fundP > 1.0e-5 && diffP / fundP < 0.15);

                // Decay stretches post-hold noise tail without altering initial noise attack/hold (~12-16 ms).
                SnareVoice vs (isB), vl (isB);
                vs.prepare (sr, 0u);
                vl.prepare (sr, 0u);
                VoiceControl cShort = ctrl, cLong = ctrl;
                cShort.gearBodyNoise = 1.0f;
                cLong.gearBodyNoise  = 1.0f;
                cShort.decay01 = 0.15f;
                cLong.decay01  = 0.88f;
                vs.trigger (1.0f, cShort);
                vl.trigger (1.0f, cLong);
                std::vector<float> sBuf (static_cast<std::size_t> (n), 0.0f);
                std::vector<float> lBuf (static_cast<std::size_t> (n), 0.0f);
                for (int i = 0; i < n; ++i)
                {
                    sBuf[static_cast<std::size_t> (i)] = vs.process (cShort);
                    lBuf[static_cast<std::size_t> (i)] = vl.process (cLong);
                }
                const double earlyShort = bandEnergy (sBuf, sr, 2000.0f, 14000.0f, 0, static_cast<int> (sr * 0.014));
                const double earlyLong  = bandEnergy (lBuf, sr, 2000.0f, 14000.0f, 0, static_cast<int> (sr * 0.014));
                const double tailShort  = bandEnergy (sBuf, sr, 2000.0f, 14000.0f, static_cast<int> (sr * 0.090), static_cast<int> (sr * 0.22));
                const double tailLong   = bandEnergy (lBuf, sr, 2000.0f, 14000.0f, static_cast<int> (sr * 0.090), static_cast<int> (sr * 0.22));
                const double earlyDiffDb = std::fabs (10.0 * std::log10 ((earlyLong + 1.0e-12) / (earlyShort + 1.0e-12)));
                CHECK (earlyDiffDb < 0.35);
                CHECK (tailLong > tailShort * 2.5);

                // Click-free live Tone and Decay sweeps.
                v.reset();
                v.trigger (1.0f, ctrl);
                float prev = 0.0f, maxDelta = 0.0f;
                const int sweepN = static_cast<int> (sr * 0.18);
                for (int i = 0; i < sweepN; ++i)
                {
                    const float t = static_cast<float> (i) / static_cast<float> (sweepN);
                    ctrl.tone01  = t;
                    ctrl.decay01 = 0.20f + 0.75f * t;
                    const float s = v.process (ctrl);
                    CHECK (std::isfinite (s));
                    if (i > 128)
                        maxDelta = std::max (maxDelta, std::fabs (s - prev));
                    prev = s;
                }
                CHECK (maxDelta < 1.2f);
            }
        }
        CHECK ((maxR50 - minR50) < 0.8);
    }
}

TEST (voices_kick909_character_and_coherence)
{
    auto windowRmsDb = [] (const std::vector<float>& buf, int start, int len) -> double
    {
        const int end = std::min<int> (static_cast<int> (buf.size()), start + len);
        double sq = 0.0;
        const int count = std::max (1, end - start);
        for (int i = start; i < end; ++i)
        {
            const double x = static_cast<double> (buf[static_cast<std::size_t> (i)]);
            sq += x * x;
        }
        return 20.0 * std::log10 (std::sqrt (sq / static_cast<double> (count)) + 1.0e-12);
    };

    // Estimate dominant pitch in [start, end) via positive-going zero crossings on a low-passed body copy.
    auto estimatePitchHz = [] (const std::vector<float>& buf, double sr, int start, int end) -> double
    {
        SvfFilter lp;
        lp.prepare (sr);
        lp.setParams (360.0f, 0.707f);
        const int safeEnd = std::min<int> (static_cast<int> (buf.size()), end);
        float prev = 0.0f;
        double firstCross = -1.0;
        double lastCross  = -1.0;
        int crossings = 0;
        for (int i = 0; i < safeEnd; ++i)
        {
            const float y = lp.processLP (buf[static_cast<std::size_t> (i)]);
            if (i > start && prev <= 0.0f && y > 0.0f)
            {
                const double frac = static_cast<double> (-prev) / static_cast<double> (y - prev);
                const double pos = static_cast<double> (i - 1) + frac;
                if (firstCross < 0.0)
                    firstCross = pos;
                lastCross = pos;
                ++crossings;
            }
            prev = y;
        }
        if (crossings < 2 || lastCross <= firstCross)
            return 0.0;
        return sr * static_cast<double> (crossings - 1) / (lastCross - firstCross);
    };

    auto bandEnergy = [] (const std::vector<float>& buf, double sr, float loHz, float hiHz, int start, int len) -> double
    {
        SvfFilter hp, lp;
        hp.prepare (sr);
        lp.prepare (sr);
        hp.setParams (loHz, 0.707f);
        lp.setParams (hiHz, 0.707f);
        double e = 0.0;
        const int end = std::min<int> (static_cast<int> (buf.size()), start + len);
        for (int i = 0; i < end; ++i)
        {
            const float y = lp.processLP (hp.processHP (buf[static_cast<std::size_t> (i)]));
            if (i >= start)
                e += static_cast<double> (y) * static_cast<double> (y);
        }
        return e;
    };

    // Kick A & B MClub: ~55-65 ms hold plateau, protected attack/hold under Decay & Macro Decay,
    //    organic longer pitch drop, coherent initial phase across Tune, 3-rate coherence, click-free sweeps & flams.
    for (const bool isB : { false, true })
    {
        double minR50 = 1.0e9, maxR50 = -1.0e9;
        for (const double sr : { 44100.0, 48000.0, 96000.0 })
        {
            KickVoice v (isB);
            v.prepare (sr, 0u);
            VoiceControl ctrl {};
            ctrl.model = Model::MClub;
            ctrl.decay01 = 0.50f;
            ctrl.tone01  = 0.50f;
            ctrl.punch01 = 0.50f;
            ctrl.drive01 = 0.0f;
            ctrl.humanize01 = 0.0f;
            v.trigger (1.0f, ctrl);

            const int n = static_cast<int> (sr * 0.40);
            std::vector<float> buf (static_cast<std::size_t> (n), 0.0f);
            double dcSum = 0.0;
            double totalE = 0.0;
            for (int i = 0; i < n; ++i)
            {
                const float s = v.process (ctrl);
                CHECK (std::isfinite (s));
                buf[static_cast<std::size_t> (i)] = s;
                dcSum += static_cast<double> (s);
                totalE += static_cast<double> (s) * static_cast<double> (s);
            }
            CHECK (std::fabs (dcSum / static_cast<double> (n)) < 0.005);

            const double r50 = windowRmsDb (buf, 0, static_cast<int> (sr * 0.050));
            minR50 = std::min (minR50, r50);
            maxR50 = std::max (maxR50, r50);

            if (sr == 48000.0)
            {
                // Hold plateau stays full across 10-55 ms, then decays cleanly post-hold (120-200 ms).
                const double holdEarlyDb = windowRmsDb (buf, static_cast<int> (sr * 0.010), static_cast<int> (sr * 0.025));
                const double holdLateDb  = windowRmsDb (buf, static_cast<int> (sr * 0.032), static_cast<int> (sr * 0.024));
                const double postDecayDb = windowRmsDb (buf, static_cast<int> (sr * 0.120), static_cast<int> (sr * 0.080));
                CHECK (std::fabs (holdEarlyDb - holdLateDb) < 2.0);
                CHECK (postDecayDb < holdLateDb - 5.5);

                // Ultrasonic noise stays negligible (< 0.5% of total energy).
                const double ultraHiE = bandEnergy (buf, sr, 17200.0f, 22000.0f, 0, n);
                CHECK (ultraHiE / std::max (totalE, 1.0e-12) < 0.005);

                // Attack & hold are protected under Decay changes; post-hold tail stretches clearly.
                KickVoice vs (isB), vl (isB);
                vs.prepare (sr, 0u);
                vl.prepare (sr, 0u);
                VoiceControl cShort = ctrl, cLong = ctrl;
                cShort.decay01 = 0.12f;
                cLong.decay01  = 0.90f;
                vs.trigger (1.0f, cShort);
                vl.trigger (1.0f, cLong);
                std::vector<float> sBuf (static_cast<std::size_t> (n), 0.0f);
                std::vector<float> lBuf (static_cast<std::size_t> (n), 0.0f);
                for (int i = 0; i < n; ++i)
                {
                    sBuf[static_cast<std::size_t> (i)] = vs.process (cShort);
                    lBuf[static_cast<std::size_t> (i)] = vl.process (cLong);
                }
                const double earlyShortDb = windowRmsDb (sBuf, 0, static_cast<int> (sr * 0.055));
                const double earlyLongDb  = windowRmsDb (lBuf, 0, static_cast<int> (sr * 0.055));
                const double tailShortDb  = windowRmsDb (sBuf, static_cast<int> (sr * 0.130), static_cast<int> (sr * 0.200));
                const double tailLongDb   = windowRmsDb (lBuf, static_cast<int> (sr * 0.130), static_cast<int> (sr * 0.200));
                CHECK (std::fabs (earlyLongDb - earlyShortDb) < 0.35);
                CHECK (tailLongDb > tailShortDb + 8.0);

                // Organic longer pitch sweep (~2.2x tau): still well above baseHz in 12-30 ms before settling at baseHz.
                const double baseF = static_cast<double> (KickVoice::baseFreqHz (Model::MClub, isB));
                KickVoice vp (isB);
                vp.prepare (sr, 0u);
                VoiceControl pCtrl = ctrl;
                pCtrl.gearBodyNoise = -1.0f;
                vp.trigger (1.0f, pCtrl);
                std::vector<float> pBuf (static_cast<std::size_t> (sr * 0.26), 0.0f);
                for (std::size_t i = 0; i < pBuf.size(); ++i)
                    pBuf[i] = vp.process (pCtrl);
                const double fEarly = estimatePitchHz (pBuf, sr, 0, static_cast<int> (sr * 0.014));
                const double fMid   = estimatePitchHz (pBuf, sr, static_cast<int> (sr * 0.012), static_cast<int> (sr * 0.036));
                const double fTail  = estimatePitchHz (pBuf, sr, static_cast<int> (sr * 0.075), static_cast<int> (sr * 0.190));
                CHECK (fEarly > baseF * 2.0);
                CHECK (fMid > baseF * 1.12 && fMid < fEarly * 0.85);
                CHECK (std::fabs (fTail - baseF) < baseF * 0.07);

                // Coherent initial phase (-0.33*pi) across Tune (-12, 0, +12 st).
                for (const float tuneSt : { -12.0f, 0.0f, 12.0f })
                {
                    KickVoice vt (isB);
                    vt.prepare (sr, 0u);
                    VoiceControl tCtrl = ctrl;
                    tCtrl.tuneSt = tuneSt;
                    tCtrl.gearBodyNoise = -1.0f;
                    vt.trigger (1.0f, tCtrl);
                    std::vector<float> tBuf (256, 0.0f);
                    for (std::size_t i = 0; i < tBuf.size(); ++i)
                        tBuf[i] = vt.process (tCtrl);
                    CHECK (std::fabs (tBuf[0]) < 0.20f);
                    const int troughIdx = std::max (6, static_cast<int> (sr * 0.00030));
                    CHECK (tBuf[static_cast<std::size_t> (troughIdx)] < -0.04f);
                }

                // Continuous HoldDecayEnv recharge() on 20 ms flam stays click-free.
                v.reset();
                v.trigger (0.75f, ctrl);
                const int flamAt = static_cast<int> (sr * 0.020);
                float prev = 0.0f, boundaryDelta = 0.0f;
                for (int i = 0; i < flamAt + 256; ++i)
                {
                    if (i == flamAt)
                        v.trigger (1.0f, ctrl);
                    const float s = v.process (ctrl);
                    CHECK (std::isfinite (s));
                    if (i >= flamAt && i < flamAt + 16)
                        boundaryDelta = std::max (boundaryDelta, std::fabs (s - prev));
                    prev = s;
                }
                CHECK (boundaryDelta < 0.35f);

                // Click-free live parameter sweeps.
                v.reset();
                v.trigger (1.0f, ctrl);
                prev = 0.0f;
                float maxDelta = 0.0f;
                const int sweepN = static_cast<int> (sr * 0.22);
                for (int i = 0; i < sweepN; ++i)
                {
                    const float t = static_cast<float> (i) / static_cast<float> (sweepN);
                    ctrl.tone01  = t;
                    ctrl.decay01 = 0.15f + 0.80f * t;
                    ctrl.punch01 = 1.0f - t;
                    ctrl.tuneSt  = -6.0f + 12.0f * t;
                    ctrl.drive01 = 0.5f * t;
                    const float s = v.process (ctrl);
                    CHECK (std::isfinite (s));
                    if (i > 64)
                        maxDelta = std::max (maxDelta, std::fabs (s - prev));
                    prev = s;
                }
                CHECK (maxDelta < 0.35f);
            }
        }
        CHECK ((maxR50 - minR50) < 0.25);
    }

    // 3. Macro Decay through DrumEngine also protects Kick A 909 attack/hold while stretching post-hold tail.
    {
        const double sr = 48000.0;
        auto renderMacro = [&] (float macroDecay)
        {
            ParamBank params;
            params.applySnapshot (factory_kits::byId ("init-club")->build());
            params.setVoice (0, VoiceParam::Humanize, 0.0f);
            params.setMaster (MasterParam::Humanize, 0.0f);
            params.setMaster (MasterParam::MacroDecay, macroDecay);
            params.setMaster (MasterParam::Glue, 0.0f);
            params.setMaster (MasterParam::Drive, 0.0f);
            params.setMaster (MasterParam::SoftClip, 0.0f);
            params.setMaster (MasterParam::RoomReturn, 0.0f);

            const auto engOwner = std::make_unique<DrumEngine>();
            DrumEngine& eng = *engOwner;
            eng.prepare (sr);
            eng.triggerVoice (0, 1.0f, params);
            std::vector<float> out (static_cast<std::size_t> (sr * 0.40), 0.0f);
            for (std::size_t i = 0; i < out.size(); ++i)
            {
                float l = 0.0f, r = 0.0f;
                eng.processSample (l, r, params);
                CHECK (std::isfinite (l) && std::isfinite (r));
                out[i] = 0.5f * (l + r);
            }
            return out;
        };
        const auto mShort = renderMacro (-60.0f);
        const auto mLong  = renderMacro ( 60.0f);
        const double earlyShortDb = windowRmsDb (mShort, 0, static_cast<int> (sr * 0.055));
        const double earlyLongDb  = windowRmsDb (mLong,  0, static_cast<int> (sr * 0.055));
        const double tailShortDb  = windowRmsDb (mShort, static_cast<int> (sr * 0.140), static_cast<int> (sr * 0.200));
        const double tailLongDb   = windowRmsDb (mLong,  static_cast<int> (sr * 0.140), static_cast<int> (sr * 0.200));
        CHECK (std::fabs (earlyLongDb - earlyShortDb) < 0.40);
        CHECK (tailLongDb > tailShortDb + 5.0);
    }
}

TEST (voices_cowbell_conga_shaker_909_peak_dc_and_tone)
{
    // The 808 sections of this test left with the 808 engine; the 909 keeps their peak, DC and Tone checks.
    auto renderSlot = [] (int slot, double sr, float tonePct)
    {
        ParamBank params;
        params.setVoice (slot, VoiceParam::Tone, tonePct);
        params.setVoice (slot, VoiceParam::Humanize, 0.0f);
        params.setMaster (MasterParam::Humanize, 0.0f);
        params.setMaster (MasterParam::Glue, 0.0f);
        params.setMaster (MasterParam::Drive, 0.0f);
        params.setMaster (MasterParam::SoftClip, 0.0f);
        params.setMaster (MasterParam::RoomReturn, 0.0f);

        const auto engOwner = std::make_unique<DrumEngine>();
        DrumEngine& eng = *engOwner;
        eng.prepare (sr);
        eng.triggerVoice (slot, 1.0f, params);
        std::vector<float> out (static_cast<std::size_t> (sr * 0.4), 0.0f);
        for (auto& x : out)
        {
            float l = 0.0f, r = 0.0f;
            eng.processSample (l, r, params);
            CHECK (std::isfinite (l) && std::isfinite (r));
            x = 0.5f * (l + r);
        }
        return out;
    };

    auto highEnergyRatio = [] (const std::vector<float>& buf, double sr, float hpHz)
    {
        SvfFilter hp;
        hp.prepare (sr);
        hp.setParams (hpHz, 0.707f);
        double tot = 0.0, hi = 0.0;
        for (const float x : buf)
        {
            const float h = hp.processHP (x);
            tot += static_cast<double> (x) * x;
            hi  += static_cast<double> (h) * h;
        }
        return tot > 1.0e-12 ? hi / tot : 0.0;
    };

    struct Case { int slot; float hpHz; };
    for (const Case c : { Case { 12, 3000.0f }, Case { 11, 1000.0f }, Case { 14, 6000.0f } })
        for (const double sr : { 44100.0, 48000.0, 96000.0 })
        {
            const auto mid = renderSlot (c.slot, sr, 50.0f);
            float peak = 0.0f;
            double sum = 0.0;
            for (const float x : mid)
            {
                peak = std::max (peak, std::fabs (x));
                sum += static_cast<double> (x);
            }
            CHECK (peak > 0.02f && peak < 1.2f);
            CHECK (std::fabs (sum / static_cast<double> (mid.size())) < 0.005);

            // Tone brightens the voice (one rate is enough: the rates already match above).
            if (sr != 48000.0)
                continue;
            const double dark   = highEnergyRatio (renderSlot (c.slot, sr, 10.0f), sr, c.hpHz);
            const double bright = highEnergyRatio (renderSlot (c.slot, sr, 90.0f), sr, c.hpHz);
            CHECK (bright > dark * 1.1);
        }
}

TEST (voices_rom_player_and_hat909)
{
    // 1. RomPlayer ZOH variable clock & 6-bit DAC quantization (the ROM's native depth; COLOR Bits replaced ROM Bits).
    CHECK (kRom909Chat.data != nullptr && kRom909Chat.length > 1000u && kRom909Chat.bitDepth == 6u);
    CHECK (kRom909Hat.data != nullptr && kRom909Hat.length > 1000u && kRom909Hat.bitDepth == 6u);
    CHECK (kRom909Crash.data != nullptr && kRom909Crash.length > 1000u && kRom909Crash.bitDepth == 6u);
    CHECK (kRom909Ride.data != nullptr && kRom909Ride.length > 1000u && kRom909Ride.bitDepth == 6u);

    RomPlayer pFast, pSlow;
    pFast.prepare (48000.0);
    pSlow.prepare (48000.0);
    pFast.setTable (&kRom909Hat);
    pSlow.setTable (&kRom909Hat);
    pFast.trigger();
    pSlow.trigger();
    int fastLen = 0, slowLen = 0;
    while (pFast.isPlaying() && fastLen < 200000)
    {
        CHECK (std::isfinite (pFast.nextRaw (2.0f, 6.0f)));
        ++fastLen;
    }
    while (pSlow.isPlaying() && slowLen < 200000)
    {
        CHECK (std::isfinite (pSlow.nextRaw (0.5f, 6.0f)));
        ++slowLen;
    }
    CHECK (fastLen > 1000 && slowLen > fastLen * 3);

    // 2. Hat909 OH at decay=100% terminates cleanly when ROM ends (does not hang open) and CH/OH use split IC54 ROMs.
    HatVoice ch (false), oh (true);
    ch.prepare (48000.0, 1u);
    oh.prepare (48000.0, 2u);
    VoiceControl ctrl {};
    ctrl.model = Model::MClub;
    ctrl.humanize01 = 0.0f;
    ctrl.decay01 = 1.0f;

    oh.trigger (1.0f, ctrl);
    float ohPeak = 0.0f;
    for (int i = 0; i < 48000; ++i)
    {
        const float s = oh.process (ctrl);
        CHECK (std::isfinite (s));
        ohPeak = std::max (ohPeak, std::fabs (s));
    }
    CHECK (ohPeak > 0.12f && ohPeak < 1.2f);
    CHECK (! oh.isActive());

    ctrl.decay01 = 0.5f;
    ch.trigger (1.0f, ctrl);
    float chPeak = 0.0f;
    for (int i = 0; i < 24000; ++i)
    {
        const float s = ch.process (ctrl);
        CHECK (std::isfinite (s));
        chPeak = std::max (chPeak, std::fabs (s));
    }
    CHECK (chPeak > 0.10f && chPeak < 1.2f);
}

TEST (voices_cymbal909_rom_player)
{
    auto measureHiRatio = [] (bool ride, float tuneSt) -> double
    {
        CymbalVoice v (ride);
        v.prepare (48000.0, 0u);
        VoiceControl ctrl {};
        ctrl.model = Model::MClub;
        ctrl.humanize01 = 0.0f;
        ctrl.tuneSt = tuneSt;
        v.trigger (1.0f, ctrl);

        SvfFilter hp;
        hp.prepare (48000.0);
        hp.setParams (6500.0f, 0.707f);
        double totalE = 0.0, hiE = 0.0;
        for (int i = 0; i < 48000; ++i)
        {
            const float s = v.process (ctrl);
            CHECK (std::isfinite (s));
            const float h = hp.processHP (s);
            totalE += static_cast<double> (s) * static_cast<double> (s);
            hiE += static_cast<double> (h) * static_cast<double> (h);
        }
        CHECK (totalE > 1.0e-3);
        return hiE / totalE;
    };

    for (const bool ride : { false, true })
    {
        // 1. Positive Tune speeds up ZOH clock and raises high-frequency energy (not inverted).
        const double lowTuneHi  = measureHiRatio (ride, -12.0f);
        const double highTuneHi = measureHiRatio (ride, +12.0f);
        CHECK (highTuneHi > lowTuneHi * 1.15);

        // 2. Decay=100% terminates cleanly when ROM ends (never hangs open), while Decay=0% shortens tail.
        CymbalVoice vLong (ride), vShort (ride);
        vLong.prepare (48000.0, 1u);
        vShort.prepare (48000.0, 1u);
        VoiceControl ctrl {};
        ctrl.model = Model::MClub;
        ctrl.humanize01 = 0.0f;

        ctrl.decay01 = 1.0f;
        vLong.trigger (1.0f, ctrl);
        double lateLong = 0.0;
        float peak = 0.0f;
        for (int i = 0; i < 60000; ++i)
        {
            const float s = vLong.process (ctrl);
            CHECK (std::isfinite (s));
            peak = std::max (peak, std::fabs (s));
            if (i >= 14400 && i < 38400)
                lateLong += static_cast<double> (s) * static_cast<double> (s);
        }
        CHECK (peak > 0.10f && peak < 1.2f);
        CHECK (! vLong.isActive());

        ctrl.decay01 = 0.0f;
        vShort.trigger (1.0f, ctrl);
        double lateShort = 0.0;
        for (int i = 0; i < 48000; ++i)
        {
            const float s = vShort.process (ctrl);
            CHECK (std::isfinite (s));
            if (i >= 14400 && i < 38400)
                lateShort += static_cast<double> (s) * static_cast<double> (s);
        }
        CHECK (lateShort < lateLong * 0.25);
    }
}
