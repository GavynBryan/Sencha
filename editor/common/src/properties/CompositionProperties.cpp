#include "properties/CompositionProperties.h"

#include <charconv>
#include <format>
#include <utility>

PropertyNode SourceProperty(std::string key, std::string label, std::string path, std::string tooltip, AssetType kind)
{
    PropertyNode row{ .Key = std::move(key),
                      .Descriptor = { .Kind = PropertyKind::Asset, .Label = std::move(label), .Tooltip = std::move(tooltip),
                                      .Asset = kind } };
    if (!path.empty())
        row.Descriptor.Verbs.push_back({ .Id = std::string(kOpenSourceVerb), .Label = "Open" });
    row.Value = std::move(path);
    return row;
}

PropertyNode IncludeProperty(std::string_view list, std::size_t index, std::string path, AssetType kind)
{
    PropertyNode row = SourceProperty(IncludeKey(list, index), std::format("Include {}", index + 1), std::move(path), {}, kind);
    row.Descriptor.Verbs.push_back({ .Id = std::string(kDeleteIncludeVerb), .Label = "Delete", .Removes = true });
    return row;
}

PropertyNode AddIncludeProperty(std::string_view list, std::size_t count, std::string tooltip, AssetType kind)
{
    return SourceProperty(IncludeKey(list, count), "Add", {}, std::move(tooltip), kind);
}

std::string IncludeKey(std::string_view list, std::size_t index)
{
    return std::format("{}[{}]", list, index);
}

std::optional<std::size_t> IncludeIndex(std::string_view list, std::string_view key)
{
    if (!key.starts_with(list) || key.size() <= list.size() + 1)
        return std::nullopt;
    std::size_t index = 0;
    (void)std::from_chars(key.data() + list.size() + 1, key.data() + key.size(), index);
    return IncludeKey(list, index) == key ? std::optional(index) : std::nullopt;
}
