// Reads `Key=Value` options from a command line in plain C++. The whole value is kept, commas
// included, so a list such as -PlanetAnchor=3,0.25,0.75 arrives intact. (FParse::Value stops at
// the first comma unless told otherwise; that cut the planet anchor to one number in #82.)
// Native tests: Tools/check Foundation
#pragma once

#include <cctype>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cmdline
{
inline bool sameIgnoringCase(std::string_view a, std::string_view b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    return true;
}

// `key` includes the '=', e.g. "PlanetAnchor=". Matches at the start of a token, after any dashes.
// The value ends at whitespace; a double-quoted value may contain spaces. The last match wins.
inline std::optional<std::string> value(std::string_view line, std::string_view key)
{
    std::optional<std::string> found;
    size_t i = 0;
    while (i < line.size())
    {
        while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i])))
            ++i;
        size_t start = i;
        while (start < line.size() && line[start] == '-')
            ++start;
        if (start + key.size() <= line.size() && sameIgnoringCase(line.substr(start, key.size()), key))
        {
            size_t v = start + key.size();
            std::string out;
            if (v < line.size() && line[v] == '"')
            {
                ++v;
                while (v < line.size() && line[v] != '"')
                    out += line[v++];
                if (v < line.size())
                    ++v;
            }
            else
                while (v < line.size() && !std::isspace(static_cast<unsigned char>(line[v])))
                    out += line[v++];
            found = out;
            i = v;
            continue;
        }
        while (i < line.size() && !std::isspace(static_cast<unsigned char>(line[i])))
        {
            if (line[i] == '"')
            {
                ++i;
                while (i < line.size() && line[i] != '"')
                    ++i;
            }
            if (i < line.size())
                ++i;
        }
    }
    return found;
}

// Splits "a,b,c" into numbers. Returns nothing unless every part is a complete number.
inline std::optional<std::vector<double>> numbers(std::string_view text, char separator = ',')
{
    std::vector<double> out;
    size_t from = 0;
    while (true)
    {
        const size_t to = text.find(separator, from);
        const std::string part(text.substr(from, to == std::string_view::npos ? std::string_view::npos : to - from));
        if (part.empty())
            return std::nullopt;
        char* end = nullptr;
        const double v = std::strtod(part.c_str(), &end);
        if (end != part.c_str() + part.size())
            return std::nullopt;
        out.push_back(v);
        if (to == std::string_view::npos)
            return out;
        from = to + 1;
    }
}
} // namespace cmdline
