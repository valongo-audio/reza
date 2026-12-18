#include "check.h"
#include "RezaParams.h"
#include "RezaSculptUi.h"

#include <cmath>
#include <set>

using namespace reza;

// Pure helpers of the KIT view of Neo-Analog v2: the SC / SM LEDs, the trimpots LED and the
// live COLOR mini-graph. The LEDs must follow the same neutral rule as the VoiceChain bypass.

namespace
{
float defaultOf (VoiceParam p) { return kVoiceParamDescs[static_cast<std::size_t> (p)].defaultVal; }
bool near (float a, float b, float tol) { return std::fabs (a - b) <= tol; }
} // namespace

TEST (sculptui_default_layer_is_inactive)
{
    CHECK (! sculptui::sculptActive (defaultOf (VoiceParam::SculptColorAmount), defaultOf (VoiceParam::SculptFilterMode),
                                     defaultOf (VoiceParam::SculptSnap), defaultOf (VoiceParam::SculptExcite)));
}

TEST (sculptui_each_block_lights_the_led)
{
    CHECK (sculptui::sculptActive (1.0f, 0.0f, 0.0f, 0.0f));
    CHECK (sculptui::sculptActive (0.0f, 1.0f, 0.0f, 0.0f));
    CHECK (sculptui::sculptActive (0.0f, 2.0f, 0.0f, 0.0f));
    CHECK (sculptui::sculptActive (0.0f, 0.0f, 1.0f, 0.0f));
    CHECK (sculptui::sculptActive (0.0f, 0.0f, 0.0f, 1.0f));
    // Cutoff, Reso, Snap Freq and Focus alone never light it: they do nothing with their block off.
    CHECK (! sculptui::filterActive (0.0f));
    CHECK (! sculptui::colorActive (0.005f)); // under the DSP bypass threshold (1e-4 of 0..1)
    CHECK (sculptui::colorActive (0.02f));
}

TEST (sculptui_sample_led_needs_a_sample_and_mix)
{
    CHECK (! sculptui::sampleActive (false, 50.0f));
    CHECK (! sculptui::sampleActive (true, 0.0f));
    CHECK (sculptui::sampleActive (true, 0.5f));
}

TEST (sculptui_trimpots_led_follows_the_defaults)
{
    for (const auto p : { VoiceParam::Humanize, VoiceParam::GearVelCurve, VoiceParam::GearPitchDepth,
                          VoiceParam::GearPitchTime, VoiceParam::GearBodyNoise })
    {
        CHECK (! sculptui::trimpotOffDefault (defaultOf (p), defaultOf (p)));
        CHECK (sculptui::trimpotOffDefault (defaultOf (p) + 1.0f, defaultOf (p)));
    }
}

TEST (sculptui_micro_bar_shows_the_gear_knobs_that_act)
{
    using reza::Model;
    for (const auto m : { Model::MClub, Model::MWarm, Model::MSnap, Model::MPcm })
        for (int v = 0; v < reza::kNumVoices; ++v)
            for (const auto p : reza::dsp::kGearKnobs)
                CHECK (sculptui::microPillShown (m, v, p) == reza::dsp::gearKnobActs (m, v, p));

    // SYN: Body/Noise and Pitch Time live in the Synth Deck header; the other three stay in the bar
    for (int v = 0; v < reza::kNumVoices; ++v)
    {
        CHECK (sculptui::microPillShown (Model::MReza, v, VoiceParam::GearPitchDepth));
        CHECK (sculptui::microPillShown (Model::MReza, v, VoiceParam::GearVelCurve));
        CHECK (sculptui::microPillShown (Model::MReza, v, VoiceParam::Humanize));
        CHECK (! sculptui::microPillShown (Model::MReza, v, VoiceParam::GearPitchTime));
        CHECK (! sculptui::microPillShown (Model::MReza, v, VoiceParam::GearBodyNoise));
    }
    CHECK (! sculptui::microPillShown (Model::MClub, 0, VoiceParam::Tune)); // not a trimpot
}

TEST (sculptui_color_curve_is_dry_at_amount_zero)
{
    for (int i = 0; i <= 20; ++i)
    {
        const float t = static_cast<float> (i) / 20.0f;
        const float x = 2.0f * t - 1.0f;
        CHECK (near (sculptui::colorCurve (dsp::SculptColorMode::Sub, 0.0f, t), 0.0f, 1.0e-4f));
        CHECK (near (sculptui::colorCurve (dsp::SculptColorMode::Fold, 0.0f, t), x, 1.0e-5f));
        CHECK (near (sculptui::colorCurve (dsp::SculptColorMode::Bits, 0.0f, t), x, 1.0e-5f));
    }
}

TEST (sculptui_color_curve_shapes)
{
    // Sub: the full shelf adds about 20 log10 (1 + 0.7) dB at 20 Hz (4.4 dB with the phase lag) and nothing at 2 kHz.
    CHECK (near (sculptui::colorCurve (dsp::SculptColorMode::Sub, 100.0f, 0.0f), 20.0f * std::log10 (1.7f), 0.4f));
    CHECK (near (sculptui::colorCurve (dsp::SculptColorMode::Sub, 100.0f, 1.0f), 0.0f, 0.15f));

    // Bits at 100 %: 4 bits, a handful of steps across -1..1.
    std::set<int> levels;
    for (int i = 0; i <= 400; ++i)
        levels.insert (static_cast<int> (std::lround (1000.0f * sculptui::colorCurve (dsp::SculptColorMode::Bits, 100.0f, i / 400.0f))));
    CHECK (levels.size() <= 17u);
    CHECK (levels.size() >= 9u);
    CHECK (near (sculptui::colorBitsDepth (100.0f), 4.0f, 1.0e-5f));
    CHECK (near (sculptui::colorBitsDepth (0.0f), 12.0f, 1.0e-5f));

    // Fold bends the curve away from the identity and stays finite.
    float maxDev = 0.0f;
    for (int i = 0; i <= 100; ++i)
    {
        const float t = i / 100.0f;
        const float y = sculptui::colorCurve (dsp::SculptColorMode::Fold, 100.0f, t);
        CHECK (std::isfinite (y));
        maxDev = std::max (maxDev, std::fabs (y - (2.0f * t - 1.0f)));
    }
    CHECK (maxDev > 0.1f);
}
