#pragma once

// Control-mapping curve primitive for data-driven engine parameters (R0).
// Pure C++17, depends only on DspPrimitives.h; zero allocations in audio path.

#include "../dsp/DspPrimitives.h"

#include <array>
#include <cstdint>

namespace reza::dsp
{

struct EngineCurve
{
    enum class Kind : std::uint8_t { Lin = 0, Exp = 1, Knots5 = 2 };

    Kind kind = Kind::Lin;
    // Lin:    p[0] + p[1] * x (preserves exact `a + b * x` float evaluation order)
    // Exp:    expRange (x, p[0], p[1])
    // Knots5: piecewise-linear across the 5 equally spaced control positions (0, 0.25, 0.5, 0.75, 1)
    std::array<float, 5> p {{ 0.0f, 0.0f, 0.0f, 0.0f, 0.0f }};

    static constexpr EngineCurve lin (float a, float b) noexcept
    {
        return { Kind::Lin, {{ a, b, 0.0f, 0.0f, 0.0f }} };
    }

    static constexpr EngineCurve exp (float lo, float hi) noexcept
    {
        return { Kind::Exp, {{ lo, hi, 0.0f, 0.0f, 0.0f }} };
    }

    static constexpr EngineCurve knots5 (float k0, float k1, float k2, float k3, float k4) noexcept
    {
        return { Kind::Knots5, {{ k0, k1, k2, k3, k4 }} };
    }

    inline float eval (float x) const noexcept
    {
        if (kind == Kind::Lin)
            return p[0] + p[1] * x;
        if (kind == Kind::Exp)
            return expRange (x, p[0], p[1]);

        const float t = clampf (x, 0.0f, 1.0f) * 4.0f;
        const int i = (t >= 4.0f) ? 3 : static_cast<int> (t);
        const float frac = t - static_cast<float> (i);
        const auto idx = static_cast<std::size_t> (i);
        return p[idx] + (p[idx + 1] - p[idx]) * frac;
    }
};

} // namespace reza::dsp
