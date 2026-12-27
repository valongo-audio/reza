#include "check.h"
#include "RezaNumericParser.h"
#include "dsp/DrumEngine.h"
#include "dsp/ScopeRingBuffer.h"

#include <array>
#include <cmath>
#include <limits>
#include <memory>

using namespace reza;

TEST (scope_ring_buffer_wraparound_and_nan_safety)
{
    dsp::ScopeRingBuffer ring;
    CHECK (ring.getWatchedVoice() == 0);

    ring.setWatchedVoice (19);
    CHECK (ring.getWatchedVoice() == kNumVoices - 1);
    ring.setWatchedVoice (-4);
    CHECK (ring.getWatchedVoice() == 0);
    ring.setWatchedVoice (5);
    CHECK (ring.getWatchedVoice() == 5);

    std::array<float, 64> out {};
    out.fill (99.0f);
    CHECK (ring.readLatest (out.data(), out.size()) == 64);
    for (float s : out)
        CHECK (s == 0.0f);

    // Push past kCapacity (2048) to test wrap-around ordering and NaN/Inf sanitization
    constexpr int kTotalPush = 5000;
    for (int i = 0; i < kTotalPush; ++i)
    {
        if (i == kTotalPush - 3)
            ring.push (std::numeric_limits<float>::quiet_NaN());
        else if (i == kTotalPush - 2)
            ring.push (std::numeric_limits<float>::infinity());
        else
            ring.push (static_cast<float> (i) * 0.001f);
    }

    std::array<float, dsp::ScopeRingBuffer::kCapacity> full {};
    const std::size_t copied = ring.readLatest (full.data(), full.size());
    CHECK (copied == dsp::ScopeRingBuffer::kCapacity);

    for (std::size_t i = 0; i < copied; ++i)
    {
        CHECK (std::isfinite (full[i]));
        const int origIdx = kTotalPush - static_cast<int> (copied) + static_cast<int> (i);
        if (origIdx == kTotalPush - 3 || origIdx == kTotalPush - 2)
            CHECK (full[i] == 0.0f);
        else
            CHECK (std::fabs (full[i] - static_cast<float> (origIdx) * 0.001f) < 1.0e-4f);
    }

    // Zero-count and nullptr safety
    CHECK (ring.readLatest (nullptr, 16) == 0);
    CHECK (ring.readLatest (out.data(), 0) == 0);

    // Reset clears buffer but preserves watched voice
    ring.reset();
    CHECK (ring.getWatchedVoice() == 5);
    CHECK (ring.readLatest (out.data(), out.size()) == 64);
    for (float s : out)
        CHECK (s == 0.0f);
}

TEST (drum_engine_scope_tracks_selected_voice_only)
{
    ParamBank params;
    const auto engineOwner = std::make_unique<dsp::DrumEngine>();
    dsp::DrumEngine& engine = *engineOwner;
    engine.prepare (48000.0);

    // Watch voice 1 (Snare A), trigger only voice 0 (Kick A) -> scope stays silent
    engine.setScopeVoice (1);
    engine.triggerVoice (0, 0.9f, params);

    std::array<float, 512> bufL {};
    std::array<float, 512> bufR {};
    engine.processBlock (bufL.data(), bufR.data(), 512, params);

    std::array<float, 512> scope {};
    engine.readScopeSamples (scope.data(), scope.size());
    float maxSil = 0.0f;
    for (float s : scope)
        maxSil = std::max (maxSil, std::fabs (s));
    CHECK (maxSil < 1.0e-5f);

    // Now trigger voice 1 (Snare A) -> scope captures finite non-zero waveform
    engine.triggerVoice (1, 0.9f, params);
    engine.processBlock (bufL.data(), bufR.data(), 512, params);
    engine.readScopeSamples (scope.data(), scope.size());
    float maxSig = 0.0f;
    for (float s : scope)
    {
        CHECK (std::isfinite (s));
        maxSig = std::max (maxSig, std::fabs (s));
    }
    CHECK (maxSig > 0.01f);
}

TEST (numeric_param_input_parsing_and_clamping)
{
    float v = 0.0f;

    // Percent
    NumericParamSpec pctSpec { "Decay", 0.0f, 100.0f, 50.0f, NumericUnitKind::Percent };
    CHECK (parseNumericParamInput ("75", pctSpec, v) && std::fabs (v - 75.0f) < 1e-4f);
    CHECK (parseNumericParamInput (" 33.5 % ", pctSpec, v) && std::fabs (v - 33.5f) < 1e-4f);
    CHECK (parseNumericParamInput ("140%", pctSpec, v) && std::fabs (v - 100.0f) < 1e-4f);
    CHECK (parseNumericParamInput ("-12%", pctSpec, v) && std::fabs (v - 0.0f) < 1e-4f);

    // Decibels + -inf
    NumericParamSpec dbSpec { "Volume", -60.0f, 6.0f, 0.0f, NumericUnitKind::Decibels };
    CHECK (parseNumericParamInput ("-6.5 dB", dbSpec, v) && std::fabs (v - (-6.5f)) < 1e-4f);
    CHECK (parseNumericParamInput ("+3db", dbSpec, v) && std::fabs (v - 3.0f) < 1e-4f);
    CHECK (parseNumericParamInput ("12 dB", dbSpec, v) && std::fabs (v - 6.0f) < 1e-4f);
    CHECK (parseNumericParamInput ("-inf", dbSpec, v) && std::fabs (v - (-60.0f)) < 1e-4f);
    CHECK (parseNumericParamInput ("-inf dB", dbSpec, v) && std::fabs (v - (-60.0f)) < 1e-4f);

    // Semitones + comma decimal
    NumericParamSpec stSpec { "Tune", -12.0f, 12.0f, 0.0f, NumericUnitKind::Semitones };
    CHECK (parseNumericParamInput ("-3,5 st", stSpec, v) && std::fabs (v - (-3.5f)) < 1e-4f);
    CHECK (parseNumericParamInput ("+24st", stSpec, v) && std::fabs (v - 12.0f) < 1e-4f);

    // Kilohertz / Hertz conversion
    NumericParamSpec khzSpec { "707 Clock", 12.0f, 36.0f, 24.5f, NumericUnitKind::Kilohertz };
    CHECK (parseNumericParamInput ("22.5k", khzSpec, v) && std::fabs (v - 22.5f) < 1e-4f);
    CHECK (parseNumericParamInput ("18500 Hz", khzSpec, v) && std::fabs (v - 18.5f) < 1e-4f);
    CHECK (parseNumericParamInput ("50 kHz", khzSpec, v) && std::fabs (v - 36.0f) < 1e-4f);
    CHECK (parseNumericParamInput ("4000 Hz", khzSpec, v) && std::fabs (v - 12.0f) < 1e-4f);

    // Hertz / Milliseconds
    NumericParamSpec hzSpec { "Freq", 20.0f, 20000.0f, 440.0f, NumericUnitKind::Hertz };
    CHECK (parseNumericParamInput ("1.5 kHz", hzSpec, v) && std::fabs (v - 1500.0f) < 1e-2f);
    NumericParamSpec msSpec { "Time", 1.0f, 500.0f, 50.0f, NumericUnitKind::Milliseconds };
    CHECK (parseNumericParamInput ("125 ms", msSpec, v) && std::fabs (v - 125.0f) < 1e-4f);
    CHECK (parseNumericParamInput ("0.2 s", msSpec, v) && std::fabs (v - 200.0f) < 1e-3f);

    // Pan L / R / C
    NumericParamSpec panSpec { "Pan", -100.0f, 100.0f, 0.0f, NumericUnitKind::Pan };
    CHECK (parseNumericParamInput ("C", panSpec, v) && std::fabs (v - 0.0f) < 1e-4f);
    CHECK (parseNumericParamInput ("L35", panSpec, v) && std::fabs (v - (-35.0f)) < 1e-4f);
    CHECK (parseNumericParamInput ("35% L", panSpec, v) && std::fabs (v - (-35.0f)) < 1e-4f);
    CHECK (parseNumericParamInput ("R 60", panSpec, v) && std::fabs (v - 60.0f) < 1e-4f);
    CHECK (parseNumericParamInput ("150R", panSpec, v) && std::fabs (v - 100.0f) < 1e-4f);

    // Filter LP / HP / OFF & Body/Noise B+ / N+ / BAL
    NumericParamSpec fltSpec { "Filter", -100.0f, 100.0f, 0.0f, NumericUnitKind::Filter };
    CHECK (parseNumericParamInput ("OFF", fltSpec, v) && std::fabs (v - 0.0f) < 1e-4f);
    CHECK (parseNumericParamInput ("LP 45%", fltSpec, v) && std::fabs (v - (-45.0f)) < 1e-4f);
    CHECK (parseNumericParamInput ("HP 28", fltSpec, v) && std::fabs (v - 28.0f) < 1e-4f);

    NumericParamSpec bnSpec { "Body/Noise", -100.0f, 100.0f, 0.0f, NumericUnitKind::BodyNoise };
    CHECK (parseNumericParamInput ("BAL", bnSpec, v) && std::fabs (v - 0.0f) < 1e-4f);
    CHECK (parseNumericParamInput ("B+30", bnSpec, v) && std::fabs (v - (-30.0f)) < 1e-4f);
    CHECK (parseNumericParamInput ("N+42", bnSpec, v) && std::fabs (v - 42.0f) < 1e-4f);

    // Invalid inputs rejected
    v = 12.34f;
    CHECK (! parseNumericParamInput ("", pctSpec, v));
    CHECK (! parseNumericParamInput ("   ", pctSpec, v));
    CHECK (! parseNumericParamInput ("abc", pctSpec, v));
    CHECK (! parseNumericParamInput ("50xyz", pctSpec, v));
    CHECK (! parseNumericParamInput ("NaN", dbSpec, v));
    CHECK (! parseNumericParamInput ("+inf", dbSpec, v));
    CHECK (std::fabs (v - 12.34f) < 1e-5f);
}
