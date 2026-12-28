#include "check.h"
#include "dsp/DrumEngine.h"
#include "dsp/RoomReverb.h"

#include <array>
#include <cmath>
#include <memory>
#include <vector>

using namespace reza;
using namespace reza::dsp;

TEST (room_reverb_exact_bypass_and_send_isolation)
{
    // 1. Direct RoomReverb exact 0.0f bypass when Return == 0%
    RoomReverb rev;
    rev.prepare (48000.0);
    RoomControl offCtrl;
    offCtrl.size01   = 0.85f;
    offCtrl.damp01   = 0.25f;
    offCtrl.hpfHz    = 120.0f;
    offCtrl.return01 = 0.0f;

    for (int i = 0; i < 4096; ++i)
    {
        float outL = 1.0f, outR = 1.0f;
        const float in = (i < 64) ? 0.8f : 0.0f;
        rev.processSample (in, in, offCtrl, outL, outR);
        CHECK (outL == 0.0f && outR == 0.0f);
    }
    CHECK (! rev.isActive());

    // 2. DrumEngine with all RoomSend == 0% must be bit-identical to RoomReturn == 0%
    auto renderKickOnly = [] (float roomReturnPct) -> std::vector<float>
    {
        ParamBank params;
        params.applySnapshot (KitSnapshot::makeDefault());
        params.setMaster (MasterParam::Humanize, 0.0f);
        params.setMaster (MasterParam::RoomReturn, roomReturnPct);
        params.setMaster (MasterParam::RoomSize, 75.0f);

        const auto engOwner = std::make_unique<DrumEngine>();
        DrumEngine& eng = *engOwner;
        eng.prepare (48000.0);
        eng.triggerVoice (0, 0.92f, params);

        std::vector<float> out (9600, 0.0f);
        for (std::size_t i = 0; i < out.size(); ++i)
        {
            float l = 0.0f, r = 0.0f;
            eng.processSample (l, r, params);
            out[i] = 0.5f * (l + r);
        }
        CHECK (! eng.isRoomActive());
        return out;
    };

    const auto dry0   = renderKickOnly (0.0f);
    const auto dry100 = renderKickOnly (100.0f);
    for (std::size_t i = 0; i < dry0.size(); ++i)
        CHECK (dry0[i] == dry100[i]);

    // 3. Selective send isolation: Snare has RoomSend = 65%, Kick has RoomSend = 0%.
    // Triggering ONLY Kick must NOT activate RoomReverb!
    {
        ParamBank params;
        params.applySnapshot (KitSnapshot::makeDefault());
        params.setVoice (0, VoiceParam::RoomSend, 0.0f);
        params.setVoice (1, VoiceParam::RoomSend, 65.0f);
        params.setMaster (MasterParam::RoomReturn, 60.0f);

        const auto engOwner = std::make_unique<DrumEngine>();
        DrumEngine& eng = *engOwner;
        eng.prepare (48000.0);
        eng.triggerVoice (0, 0.95f, params);
        for (int i = 0; i < 4800; ++i)
        {
            float l = 0.0f, r = 0.0f;
            eng.processSample (l, r, params);
        }
        CHECK (! eng.isRoomActive());

        // Now trigger Snare -> Room activates and adds stereo tail
        eng.triggerVoice (1, 0.95f, params);
        float maxSide = 0.0f;
        for (int i = 0; i < 12000; ++i)
        {
            float l = 0.0f, r = 0.0f;
            eng.processSample (l, r, params);
            if (i > 1200)
                maxSide = std::max (maxSide, std::fabs (l - r));
        }
        CHECK (maxSide > 0.005f); // Centered mono Snare produces genuine stereo Room width
    }
}

TEST (room_reverb_multirate_stability_controls_and_auto_sleep)
{
    const double rates[] = { 44100.0, 48000.0, 96000.0 };

    for (double sr : rates)
    {
        // 1. Stability, no NaN/Inf, low DC offset, and auto-sleep after decay across 44.1 / 48 / 96 kHz
        RoomReverb rev;
        rev.prepare (sr);

        RoomControl ctrl;
        ctrl.size01   = 0.75f;
        ctrl.damp01   = 0.35f;
        ctrl.hpfHz    = 180.0f;
        ctrl.return01 = 1.0f;

        const int burstLen = static_cast<int> (sr * 0.015);
        const int tailLen  = static_cast<int> (sr * 2.8);
        float maxPeak = 0.0f;
        double sumL = 0.0, sumR = 0.0;
        double earlySq = 0.0, lateSq = 0.0;
        double sideSq = 0.0;

        NoiseGen ng;
        ng.seed (0x12345678u);
        for (int i = 0; i < burstLen + tailLen; ++i)
        {
            const float in = (i < burstLen) ? (0.7f * ng.nextWhite()) : 0.0f;
            float l = 0.0f, r = 0.0f;
            rev.processSample (in, in, ctrl, l, r);
            CHECK (std::isfinite (l) && std::isfinite (r));

            maxPeak = std::max (maxPeak, std::max (std::fabs (l), std::fabs (r)));
            sumL += static_cast<double> (l);
            sumR += static_cast<double> (r);

            const int earlyStart = static_cast<int> (sr * 0.02);
            const int earlyEnd   = static_cast<int> (sr * 0.15);
            const int lateStart  = static_cast<int> (sr * 0.35);
            const int lateEnd    = static_cast<int> (sr * 0.75);
            if (i >= earlyStart && i < earlyEnd)
            {
                earlySq += static_cast<double> (l) * l + static_cast<double> (r) * r;
                const double diff = static_cast<double> (l) - static_cast<double> (r);
                sideSq += diff * diff;
            }
            if (i >= lateStart && i < lateEnd)
                lateSq += static_cast<double> (l) * l + static_cast<double> (r) * r;
        }

        const double totalN = static_cast<double> (burstLen + tailLen);
        const double dcL = std::fabs (sumL / totalN);
        const double dcR = std::fabs (sumR / totalN);
        CHECK (maxPeak > 0.05f && maxPeak < 1.25f);
        CHECK (dcL < 1.0e-3 && dcR < 1.0e-3);
        CHECK (earlySq > 1.0e-2);
        CHECK (lateSq > 1.0e-4 && lateSq < earlySq); // real decaying tail
        CHECK (sideSq > 1.0e-3);                      // genuine stereo decorrelation
        CHECK (! rev.isActive());                     // auto-sleep engaged cleanly after tail

        // 2. Size 100% must sustain noticeably longer than Size 0%
        auto measureTailEnergy = [&] (float size01, float damp01, float hpfHz, float toneHz) -> double
        {
            RoomReverb r2;
            r2.prepare (sr);
            RoomControl c2;
            c2.size01   = size01;
            c2.damp01   = damp01;
            c2.hpfHz    = hpfHz;
            c2.return01 = 1.0f;

            PolyBlepOsc osc;
            osc.prepare (sr);
            const int excN  = static_cast<int> (sr * 0.04);
            const int meas0 = static_cast<int> (sr * 0.12);
            const int meas1 = static_cast<int> (sr * 0.50);
            double sq = 0.0;
            for (int i = 0; i < meas1; ++i)
            {
                const float x = (i < excN) ? (0.5f * osc.nextSine (toneHz)) : 0.0f;
                float l = 0.0f, r = 0.0f;
                r2.processSample (x, x, c2, l, r);
                CHECK (std::isfinite (l) && std::isfinite (r));
                if (i >= meas0)
                    sq += static_cast<double> (l) * l + static_cast<double> (r) * r;
            }
            return sq;
        };

        const double smallTail = measureTailEnergy (0.05f, 0.35f, 180.0f, 1000.0f);
        const double largeTail = measureTailEnergy (0.95f, 0.35f, 180.0f, 1000.0f);
        CHECK (largeTail > smallTail * 4.0);

        // 3. Damp 100% attenuates 6 kHz tail energy compared to Damp 0%
        const double brightTail = measureTailEnergy (0.60f, 0.0f, 180.0f, 6000.0f);
        const double darkTail   = measureTailEnergy (0.60f, 1.0f, 180.0f, 6000.0f);
        CHECK (darkTail < brightTail * 0.35);

        // 4. HPF 1000 Hz cuts 90 Hz sub energy compared to HPF 60 Hz
        const double hpfLow  = measureTailEnergy (0.55f, 0.35f,   60.0f, 90.0f);
        const double hpfHigh = measureTailEnergy (0.55f, 0.35f, 1000.0f, 90.0f);
        CHECK (hpfHigh < hpfLow * 0.15);
    }
}

TEST (room_reverb_midi_panic_fades_tail_cleanly)
{
    ParamBank params;
    params.applySnapshot (KitSnapshot::makeDefault());
    params.setVoice (1, VoiceParam::RoomSend, 80.0f);
    params.setMaster (MasterParam::RoomSize, 90.0f);
    params.setMaster (MasterParam::RoomReturn, 80.0f);

    const auto engOwner = std::make_unique<DrumEngine>();
    DrumEngine& eng = *engOwner;
    eng.prepare (48000.0);
    eng.triggerVoice (1, 0.95f, params);

    // Let room bloom for 80 ms
    for (int i = 0; i < 3840; ++i)
    {
        float l = 0.0f, r = 0.0f;
        eng.processSample (l, r, params);
    }
    CHECK (eng.isRoomActive());

    // Send MIDI Panic CC 123 -> smooth 4 ms fade-out of voices & reverb tail
    eng.handleMidiController (123, 0, 1, params);
    float maxAfter15ms = 0.0f;
    float maxAfter40ms = 0.0f;
    for (int i = 0; i < 2400; ++i) // 50 ms
    {
        float l = 0.0f, r = 0.0f;
        eng.processSample (l, r, params);
        CHECK (std::isfinite (l) && std::isfinite (r));
        const float pk = std::max (std::fabs (l), std::fabs (r));
        if (i >= 720)  // after 15 ms
            maxAfter15ms = std::max (maxAfter15ms, pk);
        if (i >= 1920) // after 40 ms (after MasterBus DC blocker settles)
            maxAfter40ms = std::max (maxAfter40ms, pk);
    }
    CHECK (! eng.isRoomActive());
    CHECK (maxAfter15ms < 2.0e-3f); // < -54 dBFS
    CHECK (maxAfter40ms < 2.0e-4f); // < -74 dBFS
}

TEST (snare_sympathetic_buzz_exact_bypass_and_organic_excitation)
{
    const double rates[] = { 44100.0, 48000.0, 96000.0 };

    for (double sr : rates)
    {
        auto renderSnareDirectOnKickAndTom = [&] (float buzzPct, float& outPeak, float& outMaxDelta)
        {
            ParamBank params;
            params.applySnapshot (KitSnapshot::makeDefault());
            params.setMaster (MasterParam::Humanize, 0.0f);
            params.setMaster (MasterParam::RoomReturn, 0.0f);
            params.setMaster (MasterParam::SnareBuzz, buzzPct);
            // Isolate Snare A on Direct Out 2 (bus index 2) so we can measure ONLY Snare A output cleanly
            params.setOutputBus (1, 2);

            const auto engOwner = std::make_unique<DrumEngine>();
            DrumEngine& eng = *engOwner;
            eng.prepare (sr);

            constexpr int kBuses = 3;
            constexpr int kBlock = 256;
            std::array<std::array<float, kBlock>, kBuses> bL {};
            std::array<std::array<float, kBlock>, kBuses> bR {};
            std::array<float*, kBuses> pL { bL[0].data(), bL[1].data(), bL[2].data() };
            std::array<float*, kBuses> pR { bR[0].data(), bR[1].data(), bR[2].data() };

            // Trigger Kick A, then Low Tom 60 ms later (never triggering Snare A directly!)
            eng.triggerVoice (0, 0.95f, params);
            const int tomDelayBlocks = std::max (1, static_cast<int> (std::lround (sr * 0.060 / kBlock)));
            const int totalBlocks = static_cast<int> (std::lround (sr * 0.35 / kBlock));

            outPeak = 0.0f;
            outMaxDelta = 0.0f;
            float prev = 0.0f;
            for (int blk = 0; blk < totalBlocks; ++blk)
            {
                if (blk == tomDelayBlocks)
                    eng.triggerVoice (5, 0.95f, params);
                eng.processBlockMulti (pL.data(), pR.data(), kBuses, 0, kBlock, params);
                for (int i = 0; i < kBlock; ++i)
                {
                    const float s = bL[2][static_cast<std::size_t> (i)];
                    CHECK (std::isfinite (s));
                    outPeak = std::max (outPeak, std::fabs (s));
                    outMaxDelta = std::max (outMaxDelta, std::fabs (s - prev));
                    prev = s;
                }
            }
        };

        float peakOff = 0.0f, deltaOff = 0.0f;
        float peakOn  = 0.0f, deltaOn  = 0.0f;
        renderSnareDirectOnKickAndTom (0.0f,  peakOff, deltaOff);
        renderSnareDirectOnKickAndTom (80.0f, peakOn,  deltaOn);

        // Exact 0% bypass: zero energy on Snare A when Buzz == 0%
        CHECK (peakOff == 0.0f);
        // Musical subtle wire buzz when Buzz == 80% (clearly audible, never overpowering a real snare hit)
        CHECK (peakOn > 0.008f && peakOn < 0.25f);
        CHECK (deltaOn < 0.25f);

        // Mid Tom (slot 15, coupling 0.75) also excites Snare A when Buzz > 0 and bypasses cleanly at 0%
        auto renderMidTomBuzz = [&] (float buzzPct) -> float
        {
            ParamBank params;
            params.applySnapshot (KitSnapshot::makeDefault());
            params.setMaster (MasterParam::Humanize, 0.0f);
            params.setMaster (MasterParam::RoomReturn, 0.0f);
            params.setMaster (MasterParam::SnareBuzz, buzzPct);
            params.setOutputBus (1, 2);

            const auto engOwner = std::make_unique<DrumEngine>();
            DrumEngine& eng = *engOwner;
            eng.prepare (sr);

            constexpr int kBuses = 3;
            constexpr int kBlock = 256;
            std::array<std::array<float, kBlock>, kBuses> bL {};
            std::array<std::array<float, kBlock>, kBuses> bR {};
            std::array<float*, kBuses> pL { bL[0].data(), bL[1].data(), bL[2].data() };
            std::array<float*, kBuses> pR { bR[0].data(), bR[1].data(), bR[2].data() };

            eng.triggerVoice (15, 0.95f, params);
            float pk = 0.0f;
            const int totalBlocks = std::max (4, static_cast<int> (std::lround (sr * 0.20 / kBlock)));
            for (int blk = 0; blk < totalBlocks; ++blk)
            {
                eng.processBlockMulti (pL.data(), pR.data(), kBuses, 0, kBlock, params);
                for (int i = 0; i < kBlock; ++i)
                    pk = std::max (pk, std::fabs (bL[2][static_cast<std::size_t> (i)]));
            }
            return pk;
        };
        CHECK (renderMidTomBuzz (0.0f) == 0.0f);
        const float midTomBuzzPk = renderMidTomBuzz (80.0f);
        CHECK (midTomBuzzPk > 0.008f && midTomBuzzPk < 0.25f);
    }
}

TEST (global_macros_clamping_smoothing_and_tonal_vs_all_scope)
{
    const double rates[] = { 44100.0, 48000.0, 96000.0 };

    for (double sr : rates)
    {
        // 1. Safe clamping at extreme macro offsets (+/-100%, +/-12 st) + live sweep without zipper noise
        {
            ParamBank params;
            params.applySnapshot (KitSnapshot::makeDefault());
            params.setMaster (MasterParam::Humanize, 0.0f);
            params.setMaster (MasterParam::RoomReturn, 0.0f);
            params.setVoice (0, VoiceParam::Tune, 12.0f);
            params.setVoice (0, VoiceParam::Decay, 95.0f);
            params.setVoice (0, VoiceParam::Tone, 95.0f);
            params.setVoice (0, VoiceParam::Punch, 95.0f);

            const auto engOwner = std::make_unique<DrumEngine>();
            DrumEngine& eng = *engOwner;
            eng.prepare (sr);
            eng.triggerVoice (0, 0.95f, params);

            const int totalSamples = static_cast<int> (sr * 0.40);
            float prevL = 0.0f;
            float maxStep = 0.0f;
            float maxPeak = 0.0f;

            for (int i = 0; i < totalSamples; ++i)
            {
                // Sweep macros across full bipolar range mid-note to verify 5 ms smoothing and zero zipper clicks
                const float phase = static_cast<float> (i) / static_cast<float> (totalSamples);
                params.setMaster (MasterParam::MacroDecay, -100.0f + 200.0f * phase);
                params.setMaster (MasterParam::MacroTone,   100.0f - 200.0f * phase);
                params.setMaster (MasterParam::MacroPunch, -100.0f + 200.0f * phase);
                params.setMaster (MasterParam::MacroTune,   -12.0f +  24.0f * phase);

                float l = 0.0f, r = 0.0f;
                eng.processSample (l, r, params);
                CHECK (std::isfinite (l) && std::isfinite (r));
                maxPeak = std::max (maxPeak, std::fabs (l));
                if (i > 4)
                    maxStep = std::max (maxStep, std::fabs (l - prevL));
                prevL = l;
            }
            CHECK (maxPeak > 0.10f && maxPeak <= 1.05f);
            CHECK (maxStep < 0.22f); // Smooth continuous waveform without zipper spikes
        }

        // 2. MacroDecay +80% produces noticeably more tail energy than MacroDecay -80%
        auto measureTailEnergyWithDecayMacro = [&] (float macroDecayPct) -> double
        {
            ParamBank params;
            params.applySnapshot (KitSnapshot::makeDefault());
            params.setMaster (MasterParam::Humanize, 0.0f);
            params.setMaster (MasterParam::RoomReturn, 0.0f);
            params.setMaster (MasterParam::MacroDecay, macroDecayPct);

            const auto engOwner = std::make_unique<DrumEngine>();
            DrumEngine& eng = *engOwner;
            eng.prepare (sr);
            eng.triggerVoice (0, 0.92f, params);

            const int tailStart = static_cast<int> (sr * 0.08);
            const int totalN    = static_cast<int> (sr * 0.45);
            double tailSq = 0.0;
            for (int i = 0; i < totalN; ++i)
            {
                float l = 0.0f, r = 0.0f;
                eng.processSample (l, r, params);
                if (i >= tailStart)
                    tailSq += static_cast<double> (l) * l;
            }
            return tailSq;
        };

        const double tightTail = measureTailEnergyWithDecayMacro (-80.0f);
        const double openTail  = measureTailEnergyWithDecayMacro ( 80.0f);
        CHECK (openTail > tightTail * 2.5);

        // 3. Global Tune Scope: TONAL must shift tonal voices (Kick A = 0, Low Tom = 5) while leaving
        // non-tonal voices (Closed Hat = 3, Crash = 7, Shaker = 14) bit-identical to 0 st; ALL shifts both.
        auto renderVoiceWithGlobalTune = [&] (int voiceIdx, float macroTuneSt, GlobalTuneScope scope) -> std::vector<float>
        {
            ParamBank params;
            params.applySnapshot (KitSnapshot::makeDefault());
            params.setMaster (MasterParam::Humanize, 0.0f);
            params.setMaster (MasterParam::RoomReturn, 0.0f);
            params.setVoice (voiceIdx, VoiceParam::Humanize, 0.0f);
            params.setMaster (MasterParam::MacroTune, macroTuneSt);
            params.setMaster (MasterParam::MacroTuneScope, static_cast<float> (static_cast<int> (scope)));

            const auto engOwner = std::make_unique<DrumEngine>();
            DrumEngine& eng = *engOwner;
            eng.prepare (sr);
            eng.triggerVoice (voiceIdx, 0.90f, params);

            std::vector<float> out (2048, 0.0f);
            for (std::size_t i = 0; i < out.size(); ++i)
            {
                float l = 0.0f, r = 0.0f;
                eng.processSample (l, r, params);
                out[i] = l;
            }
            return out;
        };

        const auto maxAbsDiff = [] (const std::vector<float>& a, const std::vector<float>& b) -> float
        {
            float m = 0.0f;
            for (std::size_t i = 0; i < a.size() && i < b.size(); ++i)
                m = std::max (m, std::fabs (a[i] - b[i]));
            return m;
        };

        // Kick A (tonal) changes in TONAL scope
        const auto kickBase  = renderVoiceWithGlobalTune (0, 0.0f, GlobalTuneScope::Tonal);
        const auto kickTonal = renderVoiceWithGlobalTune (0, 7.0f, GlobalTuneScope::Tonal);
        CHECK (maxAbsDiff (kickBase, kickTonal) > 0.05f);

        // Closed Hat (non-tonal) is bit-identical in TONAL scope, but changes in ALL scope
        const auto hatBase  = renderVoiceWithGlobalTune (3, 0.0f, GlobalTuneScope::Tonal);
        const auto hatTonal = renderVoiceWithGlobalTune (3, 7.0f, GlobalTuneScope::Tonal);
        const auto hatAll   = renderVoiceWithGlobalTune (3, 7.0f, GlobalTuneScope::All);
        CHECK (maxAbsDiff (hatBase, hatTonal) == 0.0f);
        CHECK (maxAbsDiff (hatBase, hatAll)   > 0.02f);
    }
}

TEST (sample_layer_reverse_phase_filter_and_chromatic_mode)
{
    const double rates[] = { 44100.0, 48000.0, 96000.0 };

    for (double sr : rates)
    {
        // Build asymmetric test sample (strong positive ramp at start, quiet tail at end)
        auto makeRampSample = [&] () -> std::shared_ptr<SampleBuffer>
        {
            auto buf = std::make_shared<SampleBuffer>();
            buf->sampleRate = sr;
            buf->filePath = "ramp_test.wav";
            const int n = static_cast<int> (sr * 0.12);
            buf->samples.resize (static_cast<std::size_t> (n));
            for (int i = 0; i < n; ++i)
            {
                const float t = static_cast<float> (i) / static_cast<float> (n);
                // Early transient bright + low, late tail quiet
                const float env = (t < 0.25f) ? (1.0f - t * 2.5f) : (0.15f * (1.0f - t));
                const float sig = 0.65f * std::sin (6.2831853f * 110.0f * (static_cast<float> (i) / static_cast<float> (sr)))
                                + 0.35f * std::sin (6.2831853f * 4200.0f * (static_cast<float> (i) / static_cast<float> (sr)));
                buf->samples[static_cast<std::size_t> (i)] = sig * env;
            }
            return buf;
        };

        const auto sampleBuf = makeRampSample();

        // 1. SampleVoicePool direct test: Phase Ø polarity inversion & Reverse playback & Filter 0% exact bypass
        {
            auto renderPool = [&] (bool rev, bool phaseInv, float filterPct) -> std::vector<float>
            {
                SampleVoicePool pool;
                pool.prepare (sr);
                SampleLayerControl ctrl;
                ctrl.mix01       = 1.0f;
                ctrl.pitchSt     = 0.0f;
                ctrl.start01     = 0.0f;
                ctrl.decay01     = 1.0f;
                ctrl.filterPct   = filterPct;
                ctrl.reverse     = rev;
                ctrl.phaseInvert = phaseInv;

                pool.trigger (1.0f, ctrl, sampleBuf.get(), true, 64.0f, 64.0f, 0.0f);
                const int n = sampleBuf->numFrames();
                std::vector<float> out (static_cast<std::size_t> (n), 0.0f);
                for (int i = 0; i < n; ++i)
                {
                    out[static_cast<std::size_t> (i)] = pool.process (ctrl, sampleBuf.get());
                    CHECK (std::isfinite (out[static_cast<std::size_t> (i)]));
                }
                return out;
            };

            const auto fwdNorm = renderPool (false, false, 0.0f);
            const auto fwdInv  = renderPool (false, true,  0.0f);
            const auto revNorm = renderPool (true,  false, 0.0f);

            // Phase Ø must invert polarity cleanly (fwdInv == -fwdNorm)
            double maxPhaseErr = 0.0;
            for (std::size_t i = 0; i < fwdNorm.size(); ++i)
                maxPhaseErr = std::max (maxPhaseErr, static_cast<double> (std::fabs (fwdNorm[i] + fwdInv[i])));
            CHECK (maxPhaseErr < 1.0e-5);

            // Forward has more energy in first quarter than last quarter; Reverse swaps that profile
            const std::size_t q = fwdNorm.size() / 4;
            double fwdEarly = 0.0, fwdLate = 0.0, revEarly = 0.0, revLate = 0.0;
            for (std::size_t i = 0; i < q; ++i)
            {
                fwdEarly += static_cast<double> (fwdNorm[i]) * fwdNorm[i];
                revEarly += static_cast<double> (revNorm[i]) * revNorm[i];
            }
            for (std::size_t i = fwdNorm.size() - q; i < fwdNorm.size() - 64; ++i)
            {
                fwdLate += static_cast<double> (fwdNorm[i]) * fwdNorm[i];
                revLate += static_cast<double> (revNorm[i]) * revNorm[i];
            }
            CHECK (fwdEarly > fwdLate * 4.0);
            CHECK (revLate  > revEarly);

            // Bipolar DJ Filter on Sample Layer: LPF (-85%) attenuates total high-freq energy, HPF (+85%) attenuates low-freq energy
            const auto lpfOut = renderPool (false, false, -85.0f);
            const auto hpfOut = renderPool (false, false,  85.0f);
            double normEnergy = 0.0, lpfEnergy = 0.0, hpfEnergy = 0.0;
            for (std::size_t i = 0; i < fwdNorm.size(); ++i)
            {
                normEnergy += static_cast<double> (fwdNorm[i]) * fwdNorm[i];
                lpfEnergy  += static_cast<double> (lpfOut[i])  * lpfOut[i];
                hpfEnergy  += static_cast<double> (hpfOut[i])  * hpfOut[i];
            }
            CHECK (lpfEnergy < normEnergy * 0.85);
            CHECK (hpfEnergy < normEnergy * 0.55);
        }

        // 2. Chromatic Mode MIDI pitch-tracking in DrumEngine::noteOn (synth + sample)
        {
            ParamBank params;
            params.applySnapshot (KitSnapshot::makeDefault());
            params.setMaster (MasterParam::Humanize, 0.0f);
            params.setMaster (MasterParam::RoomReturn, 0.0f);
            params.setVoice (0, VoiceParam::Humanize, 0.0f);
            params.setVoice (0, VoiceParam::SampleMix, 50.0f);
            params.setVoice (0, VoiceParam::SampleChromatic, 1.0f);
            params.setVoice (0, VoiceParam::SampleChromaticRange, 7.0f); // +/-7 st around C1 (36): covers 29..43
            // Move Rimshot (37), Snare A (38), Clap (39), Closed Hat (42), Kick B (35) out of 29..43 so we test pure chromatic tracking
            params.setMidiNote (1, 91);
            params.setMidiNote (2, 92);
            params.setMidiNote (3, 93);
            params.setMidiNote (6, 96);
            params.setMidiNote (8, 98);

            auto renderNote = [&] (int midiNote) -> std::vector<float>
            {
                const auto engOwner = std::make_unique<DrumEngine>();
                DrumEngine& eng = *engOwner;
                eng.prepare (sr);
                eng.publishVoiceSample (0, sampleBuf);
                eng.noteOn (midiNote, 0.92f, 1, params);

                std::vector<float> out (1024, 0.0f);
                for (std::size_t i = 0; i < out.size(); ++i)
                {
                    float l = 0.0f, r = 0.0f;
                    eng.processSample (l, r, params);
                    out[i] = l;
                }
                return out;
            };

            const auto rootC1  = renderNote (36); // +0 st
            const auto fifthG1 = renderNote (43); // +7 st (within +/-7 st range; also overrides GM tom 43 fallback!)
            const auto outHigh = renderNote (44); // +8 st (outside +/-7 st range -> must stay silent!)

            float peakC1 = 0.0f, peakG1 = 0.0f, peakOut = 0.0f, diffC1G1 = 0.0f;
            for (std::size_t i = 0; i < rootC1.size(); ++i)
            {
                peakC1   = std::max (peakC1,   std::fabs (rootC1[i]));
                peakG1   = std::max (peakG1,   std::fabs (fifthG1[i]));
                peakOut  = std::max (peakOut,  std::fabs (outHigh[i]));
                diffC1G1 = std::max (diffC1G1, std::fabs (rootC1[i] - fifthG1[i]));
            }
            CHECK (peakC1 > 0.10f);
            CHECK (peakG1 > 0.10f);
            CHECK (diffC1G1 > 0.05f); // +7 st clearly shifts pitch compared to root C1
            CHECK (peakOut == 0.0f);  // Note 44 (+8 st) is outside +/-7 st range -> not triggered
        }
    }
}
