#pragma once

#include <span>
#include <string>
#include <vector>

// Something a hit can count as: a gameplay tag, and what it is called where one is picked.
struct RegionChoice
{
    std::string Tag; // empty for a hit with no name
    std::string Text;
};

// A plain hit first; then the regions bodies already use and the tags beside those, by their last words; then the rest of
// the project's tags in full. `current` is among them whatever else is.
[[nodiscard]] std::vector<RegionChoice> RegionChoices(std::span<const std::string> used,
                                                      std::span<const std::string> tags, const std::string& current);
