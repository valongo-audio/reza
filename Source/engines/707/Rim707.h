#pragma once

// PCM Rimshot: ROM RIM (note 37). Played by Rom707Hit (Rom707.h); data in
// library/engines/pcm.xml.
// Pure C++17 DSP; zero JUCE, zero allocations.

#include "Rom707.h"

namespace reza::dsp
{

class Rim707 : public Rom707Variants<Rom707Data, 1>
{
public:
    Rim707() noexcept : Rom707Variants (std::array<Source, 1> {{ { &kRom707Rim, &kDefault707RimData } }}) {} // named: GCC calls the bare list ambiguous

    static constexpr float baseFreqHz() noexcept { return kDefault707RimData.baseFreqHz; }
};

} // namespace reza::dsp
