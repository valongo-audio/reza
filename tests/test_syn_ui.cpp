#include "check.h"
#include "RezaParams.h"
#include "RezaSculptUi.h"
#include "RezaSynUi.h"

#include <cmath>
#include <string>
#include <vector>

using namespace reza;

// The pure rules behind REZA's Synth Deck, the five-segment engine selector and the knob dots.
// The noise mini-curve is checked against the DSP itself: the same SvfFilter the circuit runs, at the three rates.

namespace
{
bool near (double a, double b, double tol) { return std::fabs (a - b) <= tol; }

/** Steady-state gain in dB of the circuit's noise path (SvfFilter output times 1/sqrt(max(1, Q))) at bin `k` of `n`. */
double measuredDb (int mode, float cutHz, float q, double sr, int k, int n)
{
    dsp::SvfFilter svf;
    svf.prepare (sr);
    svf.setParams (cutHz, q);
    const double w = 2.0 * 3.14159265358979323846 * static_cast<double> (k) / static_cast<double> (n);
    double sumS = 0.0, sumC = 0.0;
    const int warm = 6 * n / 4;
    for (int i = 0; i < warm + n; ++i)
    {
        const double ph = w * static_cast<double> (i);
        const auto o = svf.process (static_cast<float> (std::sin (ph)));
        const double y = mode == 0 ? o.lp : (mode == 1 ? o.bp : o.hp);
        if (i >= warm)
        {
            sumS += y * std::sin (ph);
            sumC += y * std::cos (ph);
        }
    }
    const double amp = 2.0 / static_cast<double> (n) * std::sqrt (sumS * sumS + sumC * sumC);
    const double qComp = 1.0 / std::sqrt (std::max (1.0, static_cast<double> (q)));
    return 20.0 * std::log10 (std::max (1.0e-9, amp * qComp));
}
} // namespace

TEST (synui_knob_dots_follow_the_body_noise_split)
{
    CHECK (synui::knobDot (VoiceParam::Tune) == synui::KnobDot::Body);
    CHECK (synui::knobDot (VoiceParam::Punch) == synui::KnobDot::Body);
    CHECK (synui::knobDot (VoiceParam::Tone) == synui::KnobDot::Noise);
    CHECK (synui::knobDot (VoiceParam::Decay) == synui::KnobDot::Both);
    CHECK (synui::knobDot (VoiceParam::Drive) == synui::KnobDot::None);
    CHECK (synui::knobDot (VoiceParam::Filter) == synui::KnobDot::None);
}

TEST (synui_deck_replaces_the_scope_only_on_reza)
{
    for (int m = 0; m < kNumModels; ++m)
    {
        const auto model = static_cast<Model> (m);
        CHECK (synui::showsSynthDeck (model) == (model == Model::MReza));
        CHECK (synui::showsScopeToggle (model) == (model != Model::MReza));
    }
}

TEST (synui_micro_bar_on_syn_keeps_range_vel_hum)
{
    for (int v = 0; v < kNumVoices; ++v)
    {
        CHECK (sculptui::microPillShown (Model::MReza, v, VoiceParam::GearPitchDepth));
        CHECK (sculptui::microPillShown (Model::MReza, v, VoiceParam::GearVelCurve));
        CHECK (sculptui::microPillShown (Model::MReza, v, VoiceParam::Humanize));
        // Body/Noise and Pitch Time live in the Synth Deck (TIME/RATE and the fader)
        CHECK (! sculptui::microPillShown (Model::MReza, v, VoiceParam::GearPitchTime));
        CHECK (! sculptui::microPillShown (Model::MReza, v, VoiceParam::GearBodyNoise));
        // the four classic engines still follow GearVisibility.h
        for (const auto m : { Model::MClub, Model::MWarm, Model::MSnap, Model::MPcm })
            for (const auto p : { VoiceParam::GearPitchDepth, VoiceParam::GearPitchTime, VoiceParam::GearBodyNoise,
                                  VoiceParam::GearVelCurve, VoiceParam::Humanize })
                CHECK (sculptui::microPillShown (m, v, p) == dsp::gearKnobActs (m, v, p));
    }
}

TEST (synui_deck_height_and_compact_threshold)
{
    // The deck grows by a few pixels below the height where the editor goes compact; the compact flag follows the width.
    CHECK (synui::deckHeight (330) == synui::kDeckHeight);
    CHECK (synui::deckHeight (329) > synui::kDeckHeight && synui::deckHeight (270) == synui::deckHeight (329));
    CHECK (! synui::useCompactDeck (520) && synui::useCompactDeck (270));
}

TEST (synui_selector_geometry_five_segments_with_separator)
{
    const float inner = static_cast<float> (synui::kSelectorWidth) - 2.0f * synui::kSelectorPad;
    // four equal segments, the separator, then REZA closing the strip
    const float rw = synui::selectorClassicW (inner);
    CHECK (near (rw, (inner - 7.0f - 48.0f) * 0.25f, 1.0e-4));
    CHECK (near (synui::selectorSegmentX (0, inner), 0.0, 1.0e-4));
    CHECK (near (synui::selectorSegmentX (3, inner), 3.0 * rw, 1.0e-3));
    CHECK (near (synui::selectorSegmentX (4, inner) + synui::selectorSegmentW (4, inner), inner, 1.0e-3));
    for (int m = 0; m < kNumModels; ++m)
    {
        const float mid = synui::selectorSegmentX (m, inner) + synui::selectorSegmentW (m, inner) * 0.5f;
        CHECK (synui::selectorSegmentAt (mid, inner) == m);
    }
    const float sepMid = synui::selectorSegmentX (3, inner) + rw + synui::kSelectorSepW * 0.5f;
    CHECK (synui::selectorSegmentAt (sepMid, inner) == -1);
    CHECK (synui::selectorSegmentAt (-1.0f, inner) == -1);
    CHECK (synui::selectorSegmentAt (inner, inner) == -1);
    CHECK (synui::selectorSegmentAt (inner - 0.5f, inner) == 4);
}

TEST (synui_every_slot_has_the_profile_of_its_family)
{
    using namespace reza::dsp;
    CHECK (&synui::profileForSlot (0) == &kDefaultSynKickData && &synui::profileForSlot (8) == &kDefaultSynKickData);
    CHECK (&synui::profileForSlot (1) == &kDefaultSynSnareData && &synui::profileForSlot (9) == &kDefaultSynSnareData);
    CHECK (&synui::profileForSlot (2) == &kDefaultSynClapData);
    CHECK (&synui::profileForSlot (3) == &kDefaultSynChData && &synui::profileForSlot (4) == &kDefaultSynOhData);
    CHECK (&synui::profileForSlot (5) == &kDefaultSynTomData && &synui::profileForSlot (10) == &kDefaultSynTomData
           && &synui::profileForSlot (15) == &kDefaultSynTomData);
    CHECK (&synui::profileForSlot (6) == &kDefaultSynRimData);
    CHECK (&synui::profileForSlot (7) == &kDefaultSynCrashData && &synui::profileForSlot (13) == &kDefaultSynRideData);
    CHECK (&synui::profileForSlot (11) == &kDefaultSynCongaData && &synui::profileForSlot (12) == &kDefaultSynCowbellData);
    CHECK (&synui::profileForSlot (14) == &kDefaultSynShakerData);
}

TEST (synui_mod_curve_shapes)
{
    CHECK (std::string (synui::timeLabel (0)) == "TIME" && std::string (synui::timeLabel (1)) == "TIME");
    CHECK (std::string (synui::timeLabel (2)) == "RATE" && std::string (synui::timeLabel (3)) == "RATE");

    for (const float pt : { 25.0f, 100.0f, 250.0f })
    {
        CHECK (near (synui::modCurve (0, pt, 0.0f), 1.0, 1.0e-6));          // Drop starts at the top and falls
        CHECK (near (synui::modCurve (1, pt, 0.0f), -1.0, 1.0e-6));         // Rise starts below and climbs
        CHECK (near (synui::modCurve (2, pt, 0.0f), 0.0, 1.0e-6));          // Sine starts on the baseline
        float prev = 2.0f;
        for (int i = 0; i <= 40; ++i)
        {
            const float t = static_cast<float> (i) / 40.0f;
            const float d = synui::modCurve (0, pt, t);
            CHECK (d <= prev + 1.0e-6f && d >= 0.0f && d <= 1.0f);
            prev = d;
            CHECK (near (synui::modCurve (1, pt, t), -d, 1.0e-6));
            CHECK (std::fabs (synui::modCurve (2, pt, t)) <= 1.0f + 1.0e-6f);
            CHECK (std::fabs (synui::modCurve (3, pt, t)) <= 1.0f + 1.0e-6f);
        }
    }
    // A longer Pitch Time stretches the glide: at the same t the curve is still higher
    CHECK (synui::modCurve (0, 250.0f, 0.2f) > synui::modCurve (0, 100.0f, 0.2f));
    CHECK (synui::modCurve (0, 100.0f, 0.2f) > synui::modCurve (0, 25.0f, 0.2f));
    // ... and slows Sine / Random: fewer cycles drawn
    CHECK (near (synui::modCycles (25.0f), 7.0, 1.0e-5) && near (synui::modCycles (250.0f), 1.5, 1.0e-5));
    CHECK (synui::modCycles (60.0f) > synui::modCycles (180.0f));

    // Random is deterministic and continuous (no jumps between neighbouring points)
    for (int i = 0; i < 200; ++i)
    {
        const float t = static_cast<float> (i) / 200.0f;
        CHECK (synui::modCurve (3, 100.0f, t) == synui::modCurve (3, 100.0f, t));
        CHECK (std::fabs (synui::modCurve (3, 100.0f, t + 0.005f) - synui::modCurve (3, 100.0f, t)) < 0.45f);
    }
}

TEST (synui_time_readouts_follow_the_circuit)
{
    const auto& kick = synui::profileForSlot (0);
    CHECK (near (synui::glideMs (kick, 100.0f), kick.tauMs, 1.0e-4));
    CHECK (near (synui::glideMs (kick, 250.0f), kick.tauMs * 2.5, 1.0e-4));
    CHECK (near (synui::modRateHz (kick, 25.0f), kick.rateMaxHz, 1.0e-2));
    CHECK (near (synui::modRateHz (kick, 250.0f), kick.rateMinHz, 1.0e-3));
    CHECK (synui::modRateHz (kick, 25.0f) > synui::modRateHz (kick, 100.0f));
    CHECK (near (synui::modRateHz (kick, 100.0f), dsp::SynCircuit::modRateHz (kick, 1.0f), 1.0e-4));
}

TEST (synui_noise_response_matches_the_dsp_at_three_rates)
{
    constexpr int n = 8192;
    int checked = 0;
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        for (const int slot : { 0, 1, 2, 3, 14 })
        {
            const auto& p = synui::profileForSlot (slot);
            for (const float reso : { 0.0f, 60.0f, 100.0f })
            {
                const auto st = synui::noiseFilterSettings (p, 50.0f, reso);
                CHECK (near (st.cutHz, std::max (1.0f, p.noiseCutHz.eval (0.5f)), 1.0e-3));
                CHECK (near (st.q, dsp::SynCircuit::noiseQ (p, reso * 0.01f), 1.0e-4));
                for (int mode = 0; mode < 3; ++mode)
                {
                    // bins that sit on exact cycles, from ~120 Hz to ~16 kHz
                    for (const double target : { 120.0, 450.0, 1500.0, 4000.0, 9000.0, 16000.0 })
                    {
                        const int k = std::max (1, static_cast<int> (std::lround (target * n / sr)));
                        const double hz = static_cast<double> (k) * sr / n;
                        const double expected = synui::noiseResponseDb (mode, st.cutHz, st.q, static_cast<float> (hz), static_cast<float> (sr));
                        if (expected < -45.0)
                            continue; // deep in the stop band the float filter's own noise floor decides
                        const double got = measuredDb (mode, st.cutHz, st.q, sr, k, n);
                        if (! near (got, expected, 0.12))
                            std::printf ("    sr %.0f slot %d reso %.0f mode %d hz %.0f: dsp %.3f dB, ui %.3f dB\n", sr, slot, reso, mode, hz, got, expected);
                        CHECK (near (got, expected, 0.12));
                        ++checked;
                    }
                }
            }
        }
    }
    CHECK (checked > 500);
}

TEST (synui_noise_response_shape_per_mode)
{
    const float fs = synui::kCurveSampleRate;
    // LP passes the lows, HP the highs, BP peaks at the cutoff (peak gain Q, then the circuit's 1/sqrt(Q))
    CHECK (synui::noiseResponseDb (0, 2000.0f, 0.7f, 100.0f, fs) > synui::noiseResponseDb (0, 2000.0f, 0.7f, 12000.0f, fs) + 20.0f);
    CHECK (synui::noiseResponseDb (2, 2000.0f, 0.7f, 100.0f, fs) < synui::noiseResponseDb (2, 2000.0f, 0.7f, 12000.0f, fs) - 20.0f);
    const float peak = synui::noiseResponseDb (1, 2000.0f, 4.0f, 2000.0f, fs);
    CHECK (near (peak, 20.0 * std::log10 (4.0 / std::sqrt (4.0)), 0.05));
    CHECK (peak > synui::noiseResponseDb (1, 2000.0f, 4.0f, 500.0f, fs) + 6.0f);
    CHECK (peak > synui::noiseResponseDb (1, 2000.0f, 4.0f, 8000.0f, fs) + 6.0f);
    // curve axis
    CHECK (near (synui::curveHz (0.0f), 20.0, 1.0e-3) && near (synui::curveHz (1.0f), 20000.0, 1.0));
    CHECK (near (synui::curveNormY (-24.0f), 0.0, 1.0e-6) && near (synui::curveNormY (12.0f), 1.0, 1.0e-6));
    CHECK (near (synui::curveNormY (-60.0f), 0.0, 1.0e-6) && near (synui::curveNormY (30.0f), 1.0, 1.0e-6));
}

TEST (synui_labels)
{
    using namespace reza::dsp;
    CHECK (std::string (synui::envLabel (kDefaultSynKickData, false)) == "EXP");
    CHECK (std::string (synui::envLabel (kDefaultSynClapData, false)) == "CLAP");
    CHECK (std::string (synui::envLabel (kDefaultSynClapData, true)) == "GATE");
    CHECK (std::string (synui::envLabel (kDefaultSynSnareData, true)) == "GATE");

    CHECK (synui::bodyNoiseText (0.0f) == "BAL");
    CHECK (synui::bodyNoiseText (0.4f) == "BAL");
    CHECK (synui::bodyNoiseText (-82.0f) == "B 82%");
    CHECK (synui::bodyNoiseText (60.0f) == "N 60%");
    CHECK (synui::bodyNoiseText (-100.0f) == "B 100%" && synui::bodyNoiseText (100.0f) == "N 100%");
    CHECK (near (synui::bodyNoiseNorm (-100.0f), 0.0, 1.0e-6) && near (synui::bodyNoiseNorm (0.0f), 0.5, 1.0e-6)
           && near (synui::bodyNoiseNorm (100.0f), 1.0, 1.0e-6));
}
