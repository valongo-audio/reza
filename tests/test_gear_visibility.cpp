// The trimpots panel (formerly the Gear drawer) shows only the knobs that act on a voice.

#include "check.h"
#include "dsp/GearVisibility.h"
#include "dsp/OfflineHitRenderer.h"

#include <string>

using namespace reza;
using namespace reza::dsp;

namespace
{

/** One dry hit on the voice's direct bus. Velocity below full so Vel Curve has room to act. */
RenderedHit gearHit (Model model, int voice, VoiceParam knob, float value)
{
    KitSnapshot snap = KitSnapshot::makeDefault();
    if constexpr (kHasModelParam)
        snap.values[static_cast<std::size_t> (voiceParamIndex (voice, VoiceParam::Model))] = static_cast<float> (static_cast<int> (model));
    CHECK (snap.voiceModel (voice) == model);
    snap.values[static_cast<std::size_t> (voiceParamIndex (voice, knob))] = value;
    return renderVoiceHitOffline (snap, voice, 48000.0, 0.60f, false, nullptr, 1.0);
}

} // namespace

TEST (slow_gear_visibility_matches_the_render)
{
    for (int m = 0; m < kNumModels; ++m)
    {
        const auto model = static_cast<Model> (m);
        for (int v = 0; v < kNumVoices; ++v)
        {
            std::string measured;
            std::string declared;
            for (const VoiceParam knob : kGearKnobs)
            {
                const ParamDesc& desc = paramDescAt (voiceParamIndex (v, knob));
                const auto neutral = gearHit (model, v, knob, desc.defaultVal);
                CHECK (neutral.isValid());
                bool changes = false;
                for (const float extreme : { desc.minVal, desc.maxVal })
                {
                    const auto hit = gearHit (model, v, knob, extreme);
                    changes = changes || hit.left != neutral.left || hit.right != neutral.right;
                }
                measured += changes ? '1' : '0';
                declared += gearKnobActs (model, v, knob) ? '1' : '0';
            }
            if (measured != declared)
                std::printf ("gear model %d voice %2d: measured %s, table %s\n",
                             m, v, measured.c_str(), declared.c_str());
            CHECK (measured == declared);
        }
    }
}
