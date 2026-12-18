#pragma once

// Minimal strict XML reader/writer helpers shared by state, presets and the factory library.
// Pure C++17 (no JUCE dependency). Message-thread / offline use only.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>

namespace reza::xml
{

inline std::string escapeXmlAttr (const std::string& raw)
{
    std::string out;
    out.reserve (raw.size() + 8);
    for (char c : raw)
    {
        switch (c)
        {
            case '&':  out += "&amp;";  break;
            case '<':  out += "&lt;";   break;
            case '>':  out += "&gt;";   break;
            case '"':  out += "&quot;"; break;
            case '\'': out += "&apos;"; break;
            default:   out.push_back (c); break;
        }
    }
    return out;
}

inline bool unescapeXmlAttr (const std::string& raw, std::string& out)
{
    out.clear();
    out.reserve (raw.size());

    for (std::size_t i = 0; i < raw.size(); ++i)
    {
        if (raw[i] != '&')
        {
            out.push_back (raw[i]);
            continue;
        }

        const std::size_t semi = raw.find (';', i + 1);
        if (semi == std::string::npos)
            return false;

        const std::string entity = raw.substr (i + 1, semi - i - 1);
        if (entity == "amp")       out.push_back ('&');
        else if (entity == "lt")   out.push_back ('<');
        else if (entity == "gt")   out.push_back ('>');
        else if (entity == "quot") out.push_back ('"');
        else if (entity == "apos") out.push_back ('\'');
        else if (! entity.empty() && entity[0] == '#')
        {
            // Numeric character reference (decimal &#NN; or hex &#xHH;)
            unsigned long code = 0;
            std::size_t pos = 1;
            int base = 10;
            if (entity.size() > 2 && (entity[1] == 'x' || entity[1] == 'X'))
            {
                base = 16;
                pos = 2;
            }
            if (pos >= entity.size())
                return false;
            for (; pos < entity.size(); ++pos)
            {
                const char ch = entity[pos];
                int digit = -1;
                if (ch >= '0' && ch <= '9') digit = ch - '0';
                else if (base == 16 && ch >= 'a' && ch <= 'f') digit = 10 + (ch - 'a');
                else if (base == 16 && ch >= 'A' && ch <= 'F') digit = 10 + (ch - 'A');
                if (digit < 0)
                    return false;
                code = code * static_cast<unsigned long> (base) + static_cast<unsigned long> (digit);
                if (code > 0x7Fu)
                    return false;
            }
            out.push_back (static_cast<char> (code));
        }
        else
        {
            return false;
        }

        i = semi;
    }
    return true;
}

inline std::string formatFloat (float v)
{
    if (! std::isfinite (v))
        v = 0.0f;
    if (std::fabs (v) < 1.0e-7f)
        v = 0.0f;

    std::ostringstream oss;
    oss.imbue (std::locale::classic());
    oss << std::setprecision (6) << v;
    return oss.str();
}

inline bool parseStrictInt64 (const std::string& s, long long& outVal)
{
    if (s.empty())
        return false;

    std::size_t idx = 0;
    if (s[0] == '+' || s[0] == '-')
    {
        if (s.size() == 1)
            return false;
        idx = 1;
    }

    for (std::size_t i = idx; i < s.size(); ++i)
    {
        if (! std::isdigit (static_cast<unsigned char> (s[i])))
            return false;
    }

    std::istringstream iss (s);
    iss.imbue (std::locale::classic());
    long long v = 0;
    iss >> v;
    if (iss.fail() || ! iss.eof())
        return false;

    outVal = v;
    return true;
}

inline bool parseStrictInt (const std::string& s, int& outVal)
{
    long long v = 0;
    if (! parseStrictInt64 (s, v))
        return false;
    if (v < std::numeric_limits<int>::min() || v > std::numeric_limits<int>::max())
        return false;

    outVal = static_cast<int> (v);
    return true;
}

inline bool parseStrictFloat (const std::string& s, float& outVal)
{
    if (s.empty())
        return false;

    // Reject leading/trailing whitespace and non-decimal tokens (e.g. NaN, Inf, 0x...)
    if (std::isspace (static_cast<unsigned char> (s.front()))
        || std::isspace (static_cast<unsigned char> (s.back())))
        return false;

    for (char c : s)
    {
        const bool ok = (c >= '0' && c <= '9') || c == '.' || c == '+' || c == '-' || c == 'e' || c == 'E';
        if (! ok)
            return false;
    }

    std::istringstream iss (s);
    iss.imbue (std::locale::classic());
    double v = 0.0;
    iss >> v;
    if (iss.fail() || ! iss.eof())
        return false;
    if (! std::isfinite (v))
        return false;

    const float fv = static_cast<float> (v);
    if (! std::isfinite (fv))
        return false;

    outVal = fv;
    return true;
}

struct XmlTag
{
    std::string name;
    std::unordered_map<std::string, std::string> attrs;
    bool isClosing = false;
    bool isSelfClosing = false;
};

class MiniXmlParser
{
public:
    explicit MiniXmlParser (const std::string& input) : src (input)
    {
        // Skip optional UTF-8 BOM
        if (src.size() >= 3
            && static_cast<unsigned char> (src[0]) == 0xEF
            && static_cast<unsigned char> (src[1]) == 0xBB
            && static_cast<unsigned char> (src[2]) == 0xBF)
        {
            pos = 3;
        }
    }

    void skipWhitespace()
    {
        while (pos < src.size() && std::isspace (static_cast<unsigned char> (src[pos])))
            ++pos;
    }

    bool skipPrologAndComments()
    {
        for (;;)
        {
            skipWhitespace();
            if (pos + 2 <= src.size() && src[pos] == '<' && src[pos + 1] == '?')
            {
                const std::size_t end = src.find ("?>", pos + 2);
                if (end == std::string::npos)
                    return false;
                pos = end + 2;
                continue;
            }
            if (pos + 4 <= src.size() && src.compare (pos, 4, "<!--") == 0)
            {
                const std::size_t end = src.find ("-->", pos + 4);
                if (end == std::string::npos)
                    return false;
                pos = end + 3;
                continue;
            }
            break;
        }
        return true;
    }

    bool atEnd() const { return pos >= src.size(); }
    std::size_t cursor() const noexcept { return pos; }

    bool parseNextTag (XmlTag& tag)
    {
        tag = XmlTag {};
        if (! skipPrologAndComments())
            return false;

        if (pos >= src.size() || src[pos] != '<')
            return false;
        ++pos;

        if (pos >= src.size())
            return false;

        if (src[pos] == '/')
        {
            tag.isClosing = true;
            ++pos;
        }

        if (! readName (tag.name))
            return false;

        if (tag.isClosing)
        {
            skipWhitespace();
            if (pos >= src.size() || src[pos] != '>')
                return false;
            ++pos;
            return true;
        }

        // Parse attributes
        for (;;)
        {
            skipWhitespace();
            if (pos >= src.size())
                return false;

            if (src[pos] == '>')
            {
                ++pos;
                return true;
            }

            if (src[pos] == '/')
            {
                ++pos;
                if (pos >= src.size() || src[pos] != '>')
                    return false;
                ++pos;
                tag.isSelfClosing = true;
                return true;
            }

            std::string attrName;
            if (! readName (attrName))
                return false;

            skipWhitespace();
            if (pos >= src.size() || src[pos] != '=')
                return false;
            ++pos;

            skipWhitespace();
            if (pos >= src.size() || (src[pos] != '"' && src[pos] != '\''))
                return false;

            const char quote = src[pos++];
            const std::size_t start = pos;
            while (pos < src.size() && src[pos] != quote)
                ++pos;
            if (pos >= src.size())
                return false;

            const std::string rawVal = src.substr (start, pos - start);
            ++pos; // consume closing quote

            std::string decoded;
            if (! unescapeXmlAttr (rawVal, decoded))
                return false;

            // Reject duplicate attributes on the same tag
            if (! tag.attrs.emplace (std::move (attrName), std::move (decoded)).second)
                return false;
        }
    }

private:
    static bool isNameStart (char c)
    {
        return std::isalpha (static_cast<unsigned char> (c)) || c == '_';
    }

    static bool isNameChar (char c)
    {
        return std::isalnum (static_cast<unsigned char> (c)) || c == '_' || c == '-' || c == '.';
    }

    bool readName (std::string& out)
    {
        if (pos >= src.size() || ! isNameStart (src[pos]))
            return false;
        const std::size_t start = pos++;
        while (pos < src.size() && isNameChar (src[pos]))
            ++pos;
        out = src.substr (start, pos - start);
        return true;
    }

    const std::string& src;
    std::size_t pos = 0;
};

inline bool requireIntAttr (const XmlTag& tag, const char* key, int minVal, int maxVal, int& outVal)
{
    const auto it = tag.attrs.find (key);
    if (it == tag.attrs.end())
        return false;
    int v = 0;
    if (! parseStrictInt (it->second, v))
        return false;
    if (v < minVal || v > maxVal)
        return false;
    outVal = v;
    return true;
}

inline bool requireFloatAttr (const XmlTag& tag, const char* key, float minVal, float maxVal, float& outVal)
{
    const auto it = tag.attrs.find (key);
    if (it == tag.attrs.end())
        return false;
    float v = 0.0f;
    if (! parseStrictFloat (it->second, v))
        return false;
    if (v < minVal - 1.0e-4f || v > maxVal + 1.0e-4f)
        return false;
    outVal = std::clamp (v, minVal, maxVal);
    return true;
}

} // namespace reza::xml
