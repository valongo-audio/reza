#pragma once

// PCM Clap: ROM HCP (note 39). Played by Rom707Hit (Rom707.h); data in
// library/engines/pcm.xml.
// Pure C++17 DSP; zero JUCE, zero allocations.

#include "Rom707.h"

namespace reza::dsp
{

class Clap707 : public Rom707Variants<Rom707Data, 1>
{
public:
    Clap707() noexcept : Rom707Variants (std::array<Source, 1> {{ { &kRom707Clap, &kDefault707ClapData } }}) {} // named: GCC calls the bare list ambiguous

    static constexpr float baseFreqHz() noexcept { return kDefault707ClapData.baseFreqHz; }
};

} // namespace reza::dsp
