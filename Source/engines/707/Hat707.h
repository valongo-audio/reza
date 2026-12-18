#pragma once

// PCM Hats: the Closed Hat plays ROM CH (note 42) and the Open Hat plays OH (note 46); the
// pool does the choke. Played by Rom707Hit (Rom707.h); data in library/engines/pcm.xml.
// Pure C++17 DSP; zero JUCE, zero allocations.

#include "Rom707.h"

namespace reza::dsp
{

class Hat707 : public Rom707Variants<Rom707Data, 2>
{
public:
    Hat707() noexcept
        : Rom707Variants ({{ { &kRom707Ch, &kDefault707ChData }, { &kRom707Oh, &kDefault707OhData } }}) {}

    void setOpen (bool open) noexcept { select (open ? 1 : 0); }

    static constexpr float baseFreqHz (bool open) noexcept
    {
        return open ? kDefault707OhData.baseFreqHz : kDefault707ChData.baseFreqHz;
    }
};

} // namespace reza::dsp
