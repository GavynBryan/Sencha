#include "WorldConnectionRows.h"

#include "properties/SettingProperties.h"

#include <zone/WorldConnectionComponents.h>
#include <zone/WorldPartitionManifest.h>

#include <algorithm>
#include <array>

namespace
{
constexpr std::array<std::string_view, 3> kDirections = { "Both", "A to B", "B to A" };
constexpr std::array<std::uint32_t, 3> kDirectionValues = { DockDirectionBoth, DockDirectionAToB, DockDirectionBToA };
} // namespace

PropertyNode ZoneChoiceRow(std::string key, std::string label, const WorldPartitionManifest& manifest, ZoneId current)
{
    PropertyNode node;
    node.Key = std::move(key);
    node.Descriptor.Kind = PropertyKind::Choice;
    node.Descriptor.Label = std::move(label);
    for (const ZoneHeader& zone : manifest.Zones)
        node.Descriptor.Choices.push_back(ZoneDisplayName(manifest, zone.Id));
    node.Value = ZoneDisplayName(manifest, current);
    if (std::ranges::find(node.Descriptor.Choices, node.Value) == node.Descriptor.Choices.end())
        node.Descriptor.Choices.push_back(node.Value);
    return node;
}

PropertyNode DirectionsRow(std::uint32_t directions)
{
    const auto at = std::ranges::find(kDirectionValues, directions);
    const std::size_t index =
        at != kDirectionValues.end() ? static_cast<std::size_t>(at - kDirectionValues.begin()) : kDirections.size() - 1;
    return ChoiceProperty("directions", "Directions", kDirections, index);
}

std::optional<std::uint32_t> ParseDirections(std::string_view value)
{
    const std::optional<std::size_t> choice = ParseChoice(value, kDirections);
    return choice.has_value() ? std::optional(kDirectionValues[*choice]) : std::nullopt;
}

void AppendValidationNotes(std::vector<PropertyNode>& rows, std::span<const ContentRiskRecord> records,
                           ContentRiskSourceKind kind, std::uint64_t source, std::string_view valid)
{
    bool reported = false;
    for (const ContentRiskRecord& record : records)
    {
        if (record.Kind != kind || record.SourceId != source)
            continue;
        rows.push_back(NoteProperty("risk" + std::to_string(rows.size()),
                                    record.Severity == ContentRiskSeverity::Error ? "Error" : "Warning",
                                    record.Message));
        reported = true;
    }
    if (!reported)
        rows.push_back(NoteProperty("valid", "Checked", std::string(valid)));
}
