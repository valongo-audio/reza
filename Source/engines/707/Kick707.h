#pragma once

// PCM Kick: Kick A plays ROM BD2 (note 36) and Kick B plays BD1 (note 35). Played by Rom707Hit
// (Rom707.h); data in library/engines/pcm.xml.
// Pure C++17 DSP; zero JUCE, zero allocations.

#include "Rom707.h"

namespace reza::dsp
{

class Kick707 : public Rom707Variants<Rom707Data, 2>
{
public:
    Kick707() noexcept
        : Rom707Variants ({{ { &kRom707KickA, &kDefault707KickAData }, { &kRom707KickB, &kDefault707KickBData } }}) {}

    void setSecondary (bool kickB) noexcept { select (kickB ? 1 : 0); }

    static constexpr float baseFreqHz (bool kickB) noexcept
    {
        return kickB ? kDefault707KickBData.baseFreqHz : kDefault707KickAData.baseFreqHz;
    }
};

} // namespace reza::dsp
