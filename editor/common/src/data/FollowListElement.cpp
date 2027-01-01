#include "data/FollowListElement.h"

#include <algorithm>

bool NamesOnlyOne(std::span<const std::string> names, std::string_view name)
{
    return !name.empty() && std::ranges::count(names, name) == 1;
}

bool IsToldByName(std::span<const std::string> names, std::size_t index)
{
    return index < names.size() && NamesOnlyOne(names, names[index])
        && names[index].find_first_of("{}#") == std::string::npos;
}

std::optional<std::size_t> FollowListElement(std::span<const std::string> were, std::span<const std::string> are,
                                             std::size_t index)
{
    if (index >= were.size())
        return std::nullopt;
    const std::string& name = were[index];
    if (NamesOnlyOne(were, name) && NamesOnlyOne(are, name))
        return static_cast<std::size_t>(std::ranges::find(are, name) - are.begin());
    const bool stayed = were.size() == are.size()
        && (are[index] == name || std::ranges::find(were, are[index]) == were.end());
    return stayed ? std::optional(index) : std::nullopt;
}
