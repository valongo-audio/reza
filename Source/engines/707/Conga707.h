#pragma once

// PCM Conga: invented: the PCM engine has no conga, so it plays the High Tom ROM at a faster clock
// and shorter. Played by Rom707Hit (Rom707.h); data in library/engines/pcm.xml.
// Pure C++17 DSP; zero JUCE, zero allocations.

#include "Rom707.h"

namespace reza::dsp
{

class Conga707 : public Rom707Variants<Conga707Data, 1>
{
public:
    Conga707() noexcept : Rom707Variants (std::array<Source, 1> {{ { &kRom707HighTom, &kDefault707CongaData } }}) {} // named: GCC calls the bare list ambiguous

    static constexpr float baseFreqHz() noexcept { return kDefault707CongaData.baseFreqHz; }
};

} // namespace reza::dsp
