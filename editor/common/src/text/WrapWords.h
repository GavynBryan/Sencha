#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// `text` in lines of at most `length` bytes, broken between words, for a surface that writes a line at a time.
// What is over `most` lines is left out, and the last then ends in "...".
[[nodiscard]] inline std::vector<std::string> WrapWords(std::string_view text, std::size_t length, std::size_t most)
{
    std::vector<std::string> lines;
    while (!text.empty() && lines.size() < most)
    {
        const std::size_t space = text.size() > length ? text.rfind(' ', length) : text.size();
        // A word longer than a line is left whole, for the surface to cut.
        const std::size_t end = space != std::string_view::npos ? space : std::min(text.find(' '), text.size());
        lines.emplace_back(text.substr(0, end));
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    if (!text.empty() && !lines.empty())
        lines.back() += "...";
    return lines;
}
