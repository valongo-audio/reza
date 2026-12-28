#pragma once

// PCM Cowbell: ROM COW (note 56). Played by Rom707Hit (Rom707.h); data in
// library/engines/pcm.xml.
// Pure C++17 DSP; zero JUCE, zero allocations.

#include "Rom707.h"

namespace reza::dsp
{

class Cowbell707 : public Rom707Variants<Rom707Data, 1>
{
public:
    Cowbell707() noexcept : Rom707Variants (std::array<Source, 1> {{ { &kRom707Cowbell, &kDefault707CowbellData } }}) {} // named: GCC calls the bare list ambiguous

    static constexpr float baseFreqHz() noexcept { return kDefault707CowbellData.baseFreqHz; }
};

} // namespace reza::dsp
