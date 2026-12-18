#pragma once

// PCM Toms: Low, Mid and High Tom play ROM LT (note 41), MT (45) and HT (48). Played by
// Rom707Hit (Rom707.h); data in library/engines/pcm.xml.
// Pure C++17 DSP; zero JUCE, zero allocations.

#include "Rom707.h"

namespace reza::dsp
{

class Tom707 : public Rom707Variants<Rom707Data, 3>
{
public:
    Tom707() noexcept
        : Rom707Variants ({{ { &kRom707LowTom, &kDefault707LowTomData },
                             { &kRom707MidTom, &kDefault707MidTomData },
                             { &kRom707HighTom, &kDefault707HighTomData } }}) {}

    /** 0 = Low, 1 = Mid, 2 = High (TomRegister order). */
    void setRegister (int reg) noexcept { select (static_cast<std::size_t> (reg < 0 ? 0 : reg)); }

    static constexpr float baseFreqHz (int reg) noexcept
    {
        return reg >= 2 ? kDefault707HighTomData.baseFreqHz
                        : (reg == 1 ? kDefault707MidTomData.baseFreqHz : kDefault707LowTomData.baseFreqHz);
    }
};

} // namespace reza::dsp
