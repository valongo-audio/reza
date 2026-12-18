#pragma once

// PCM Shaker: the slot plays ROM TAMB (note 54), the 707 tambourine. Played by Rom707Hit
// (Rom707.h); data in library/engines/pcm.xml.
// Pure C++17 DSP; zero JUCE, zero allocations.

#include "Rom707.h"

namespace reza::dsp
{

class Shaker707 : public Rom707Variants<Rom707Data, 1>
{
public:
    Shaker707() noexcept : Rom707Variants ({{ { &kRom707Shaker, &kDefault707ShakerData } }}) {}

    static constexpr float baseFreqHz() noexcept { return kDefault707ShakerData.baseFreqHz; }
};

} // namespace reza::dsp
