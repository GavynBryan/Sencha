#include <gameplay_tags/TagRows.h>

#include <gameplay_tags/GameplayTagRegistry.h>

#include <algorithm>
#include <format>

namespace
{
bool IsNameUnder(std::string_view tag, std::string_view ancestor)
{
    return ancestor.empty()
        || (tag.starts_with(ancestor) && (tag.size() == ancestor.size() || tag[ancestor.size()] == '.'));
}
} // namespace

bool TagRowAnswers(const GameplayTagRegistry& tags, GameplayTagId row, GameplayTagId tag)
{
    return !row.IsValid() || tags.IsDescendantOf(tag, row);
}

std::optional<GameplayTagId> FindTagOfRow(const GameplayTagRegistry& tags, std::string_view name)
{
    const GameplayTagId id = tags.FindTag(name);
    return name.empty() || id.IsValid() ? std::optional(id) : std::nullopt;
}

std::string WhyTagRowNeverCounts(std::span<const std::string_view> above, std::string_view tag)
{
    const auto answers = std::ranges::find_if(above, [&](std::string_view row) { return IsNameUnder(tag, row); });
    if (answers == above.end())
        return {};
    return answers->empty() ? "never counts, as a row above it answers to every tag"
                            : std::format("never counts, as the row for '{}' above it answers first", *answers);
}
