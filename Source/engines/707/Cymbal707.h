#pragma once

// PCM Crash and Ride: ROM CRASH (note 49) and RIDE (note 51). Played by Rom707Hit (Rom707.h);
// data in library/engines/pcm.xml.
// Pure C++17 DSP; zero JUCE, zero allocations.

#include "Rom707.h"

namespace reza::dsp
{

class Cymbal707 : public Rom707Variants<Rom707Data, 2>
{
public:
    Cymbal707() noexcept
        : Rom707Variants ({{ { &kRom707Crash, &kDefault707CrashData }, { &kRom707Ride, &kDefault707RideData } }}) {}

    void setRide (bool ride) noexcept { select (ride ? 1 : 0); }

    static constexpr float baseFreqHz (bool ride) noexcept
    {
        return ride ? kDefault707RideData.baseFreqHz : kDefault707CrashData.baseFreqHz;
    }
};

} // namespace reza::dsp
