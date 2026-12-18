#pragma once

// Direct numeric entry parser & clamping for Reza knobs.
// Pure C++17 (zero JUCE dependency) so unit tests can verify parsing & clamping directly.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>
#include <string_view>

namespace reza
{

enum class NumericUnitKind
{
    Generic = 0,
    Percent,
    Decibels,
    Semitones,
    Kilohertz,
    Hertz,
    Milliseconds,
    Pan,
    Filter,
    BodyNoise
};

struct NumericParamSpec
{
    const char* label = "";
    float minVal = 0.0f;
    float maxVal = 100.0f;
    float defaultVal = 50.0f;
    NumericUnitKind unitKind = NumericUnitKind::Percent;
};

namespace detail
{

inline std::string normalizeLowerCompact (std::string_view sv)
{
    std::string out;
    out.reserve (sv.size());
    for (char ch : sv)
    {
        if (! std::isspace (static_cast<unsigned char> (ch)))
            out.push_back (static_cast<char> (std::tolower (static_cast<unsigned char> (ch))));
    }
    return out;
}

inline bool parseStrictFloat (const std::string& str, std::size_t startPos, float& outNum, std::size_t& outEndPos) noexcept
{
    if (startPos >= str.size())
        return false;

    std::string numBuf;
    numBuf.reserve (str.size() - startPos);
    bool replacedComma = false;
    const bool hasDot = (str.find ('.', startPos) != std::string::npos);

    std::size_t i = startPos;
    if (str[i] == '+' || str[i] == '-')
    {
        numBuf.push_back (str[i]);
        ++i;
    }

    bool sawDigit = false;
    bool sawDot = false;
    while (i < str.size())
    {
        const char c = str[i];
        if (std::isdigit (static_cast<unsigned char> (c)))
        {
            numBuf.push_back (c);
            sawDigit = true;
            ++i;
        }
        else if ((c == '.' || (c == ',' && ! hasDot && ! replacedComma)) && ! sawDot)
        {
            if (c == ',')
                replacedComma = true;
            numBuf.push_back ('.');
            sawDot = true;
            ++i;
        }
        else
        {
            break;
        }
    }

    if (! sawDigit)
        return false;

    char* endPtr = nullptr;
    const float val = std::strtof (numBuf.c_str(), &endPtr);
    if (endPtr == numBuf.c_str() || ! std::isfinite (val))
        return false;

    outNum = val;
    outEndPos = i;
    return true;
}

} // namespace detail

/**
 * Parses a human-friendly numeric string (with optional units like dB, %, st, Hz, kHz, ms, L/R, LP/HP)
 * and clamps the result safely into [spec.minVal, spec.maxVal].
 * Returns false if the input cannot be parsed as a finite value.
 */
inline bool parseNumericParamInput (std::string_view rawInput,
                                    const NumericParamSpec& spec,
                                    float& outValue) noexcept
{
    const std::string s = detail::normalizeLowerCompact (rawInput);
    if (s.empty())
        return false;

    const float lo = std::min (spec.minVal, spec.maxVal);
    const float hi = std::max (spec.minVal, spec.maxVal);
    auto finish = [&] (float v) noexcept -> bool
    {
        if (! std::isfinite (v))
            return false;
        outValue = std::clamp (v, lo, hi);
        return true;
    };

    // Named symbolic shortcuts by parameter kind
    if (spec.unitKind == NumericUnitKind::Decibels)
    {
        if (s == "-inf" || s == "-infdb" || s == "inf-")
            return finish (lo);
    }

    if (spec.unitKind == NumericUnitKind::Pan)
    {
        if (s == "c" || s == "center" || s == "centre")
            return finish (0.0f);

        // Leading L/R: e.g. "L35", "L 35%", "R50"
        if ((s.front() == 'l' || s.front() == 'r') && s.size() > 1)
        {
            const float sign = (s.front() == 'l') ? -1.0f : 1.0f;
            float num = 0.0f;
            std::size_t endPos = 0;
            if (detail::parseStrictFloat (s, 1, num, endPos))
            {
                const std::string rest = s.substr (endPos);
                if (rest.empty() || rest == "%")
                    return finish (sign * std::fabs (num));
            }
            return false;
        }
    }

    if (spec.unitKind == NumericUnitKind::Filter)
    {
        if (s == "off" || s == "bypass" || s == "bp")
            return finish (0.0f);

        if (s.rfind ("lp", 0) == 0 || s.rfind ("hp", 0) == 0)
        {
            const float sign = (s[0] == 'l') ? -1.0f : 1.0f;
            float num = 0.0f;
            std::size_t endPos = 0;
            if (detail::parseStrictFloat (s, 2, num, endPos))
            {
                const std::string rest = s.substr (endPos);
                if (rest.empty() || rest == "%")
                    return finish (sign * std::fabs (num));
            }
            return false;
        }
    }

    if (spec.unitKind == NumericUnitKind::BodyNoise)
    {
        if (s == "bal" || s == "center" || s == "centre")
            return finish (0.0f);

        if ((s.front() == 'b' || s.front() == 'n') && s.size() > 1)
        {
            const float sign = (s.front() == 'b') ? -1.0f : 1.0f;
            float num = 0.0f;
            std::size_t endPos = 0;
            if (detail::parseStrictFloat (s, 1, num, endPos))
            {
                const std::string rest = s.substr (endPos);
                if (rest.empty() || rest == "%")
                    return finish (sign * std::fabs (num));
            }
            return false;
        }
    }

    if (spec.unitKind == NumericUnitKind::Percent && s == "lin")
        return finish (0.0f);

    // General numeric value + optional unit suffix
    float val = 0.0f;
    std::size_t endPos = 0;
    if (! detail::parseStrictFloat (s, 0, val, endPos))
        return false;

    const std::string suffix = s.substr (endPos);
    if (suffix.empty())
        return finish (val);

    if (spec.unitKind == NumericUnitKind::Pan)
    {
        if (suffix == "l" || suffix == "%l")
            return finish (-std::fabs (val));
        if (suffix == "r" || suffix == "%r")
            return finish (std::fabs (val));
        if (suffix == "%")
            return finish (val);
        return false;
    }

    if (suffix == "%" || suffix == "st" || suffix == "db")
        return finish (val);

    if (suffix == "ms")
    {
        return finish (val);
    }

    if (suffix == "s")
    {
        if (spec.unitKind == NumericUnitKind::Milliseconds)
            return finish (val * 1000.0f);
        return false;
    }

    if (suffix == "hz")
    {
        if (spec.unitKind == NumericUnitKind::Kilohertz)
            return finish (val * 0.001f);
        return finish (val);
    }

    if (suffix == "khz" || suffix == "k")
    {
        if (spec.unitKind == NumericUnitKind::Hertz)
            return finish (val * 1000.0f);
        return finish (val);
    }

    return false;
}

} // namespace reza
