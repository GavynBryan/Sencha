#include "authoring/AnatomyRegions.h"

#include <algorithm>
#include <cstddef>
#include <set>
#include <string_view>
#include <utility>

namespace
{
std::string_view TagAbove(std::string_view tag)
{
    const std::size_t dot = tag.rfind('.');
    return dot == std::string_view::npos ? std::string_view{} : tag.substr(0, dot);
}

std::string LastWord(std::string_view tag)
{
    const std::size_t dot = tag.rfind('.');
    return std::string(dot == std::string_view::npos ? tag : tag.substr(dot + 1));
}

bool HoldsText(std::span<const RegionChoice> choices, const std::string& text)
{
    return std::ranges::find(choices, text, &RegionChoice::Text) != choices.end();
}
} // namespace

std::vector<RegionChoice> RegionChoices(std::span<const std::string> used, std::span<const std::string> tags,
                                        const std::string& current)
{
    std::set<std::string_view> families;
    std::set<std::string> regions(used.begin(), used.end());
    if (!current.empty())
        regions.insert(current);
    for (const std::string& region : regions)
        if (!TagAbove(region).empty())
            families.insert(TagAbove(region));
    std::set<std::string> others;
    for (const std::string& tag : tags)
        (families.contains(TagAbove(tag)) ? regions : others).insert(tag);

    std::vector<RegionChoice> choices{ { .Tag = {}, .Text = "Nothing in particular" } };
    for (const std::string& region : regions)
    {
        std::string text = LastWord(region);
        choices.push_back({ .Tag = region, .Text = HoldsText(choices, text) ? region : std::move(text) });
    }
    for (const std::string& tag : others)
        if (!regions.contains(tag))
            choices.push_back({ .Tag = tag, .Text = tag });
    return choices;
}
