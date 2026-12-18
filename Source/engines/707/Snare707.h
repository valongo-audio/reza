#pragma once

// PCM Snare: Snare A plays ROM SD1 (note 38) and Snare B plays SD2 (note 40). Played by
// Rom707Hit (Rom707.h); data in library/engines/pcm.xml.
// Pure C++17 DSP; zero JUCE, zero allocations.

#include "Rom707.h"

namespace reza::dsp
{

class Snare707 : public Rom707Variants<Rom707Data, 2>
{
public:
    Snare707() noexcept
        : Rom707Variants ({{ { &kRom707SnareA, &kDefault707SnareAData }, { &kRom707SnareB, &kDefault707SnareBData } }}) {}

    void setSecondary (bool snareB) noexcept { select (snareB ? 1 : 0); }

    static constexpr float baseFreqHz (bool snareB) noexcept
    {
        return snareB ? kDefault707SnareBData.baseFreqHz : kDefault707SnareAData.baseFreqHz;
    }
};

} // namespace reza::dsp
