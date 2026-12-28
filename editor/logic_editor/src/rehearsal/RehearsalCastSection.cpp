#include "rehearsal/RehearsalCastSection.h"

#include "json/JsonObjectEdit.h"
#include "properties/PropertyTree.h"
#include "properties/SettingProperties.h"
#include "vocabulary/AuthoredSettingRows.h"

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <utility>

namespace
{
constexpr std::string_view kStandIns = "stand_ins.";
constexpr std::string_view kComponents = "components.";
constexpr std::string_view kOwnComponents = "own_components";
constexpr std::string_view kSettings = "settings";
} // namespace

std::vector<PropertyNode> RehearsalCastSection::Nodes() const
{
    std::vector<PropertyNode> nodes;
    const LogicGraphDesc* graph = Rehearsal != nullptr ? Rehearsal->Stage().Graph() : nullptr;
    if (graph == nullptr)
        return nodes;
    nodes.push_back(StandInsRow());
    // A setting whose parameter is gone keeps the graph from running until it is emptied here.
    if (const JsonValue& settings = Rehearsal->Script().Settings;
        !graph->Parameters.empty() || !JsonElementsOf(&settings).empty())
        nodes.push_back(AuthoredSettingsRow(std::string(kSettings), "Settings", "What a level would set on this graph.",
                                            graph->Parameters, &Rehearsal->Script().Settings));
    return nodes;
}

PropertyNode RehearsalCastSection::StandInsRow() const
{
    PropertyNode row = GroupProperty("stand_ins", "What stands in for its slots");
    const RehearsalScript& script = Rehearsal->Script();
    const auto componentsRow = [](std::string key, std::string_view label, const std::vector<std::string>& components) {
        std::string names;
        for (const std::string& name : components)
            names += std::format("{}{}", names.empty() ? "" : ", ", name);
        return TextProperty(std::move(key), std::format("{} also has", label), std::move(names),
                            "Components, by their identities, for what the graph asks of who has them.");
    };
    row.Children.push_back(componentsRow(std::string(kOwnComponents), kRehearsedSelf, script.OwnComponents));
    for (const LogicSlot& slot : Rehearsal->Stage().Graph()->Slots)
    {
        const std::string& label = slot.Label.empty() ? slot.Key : slot.Label;
        row.Children.push_back(NumberProperty(std::format("{}{}", kStandIns, slot.Key), label,
                                              RehearsedCountOf(slot, script), slot.Optional ? 0 : 1,
                                              slot.Most.value_or(1), 1, "How many entities it is given."));
        const auto given = script.Components.find(slot.Key);
        row.Children.push_back(componentsRow(std::format("{}{}", kComponents, slot.Key), label,
                                             given != script.Components.end() ? given->second : std::vector<std::string>()));
    }
    return row;
}

PropertyEditResult RehearsalCastSection::CommitEdit(std::string_view key, std::string_view value)
{
    const LogicGraphDesc* graph = Rehearsal != nullptr ? Rehearsal->Stage().Graph() : nullptr;
    if (graph == nullptr)
        return PropertyEditResult::Gone;
    if (key.starts_with(kStandIns))
    {
        const std::optional<double> count = ParseNumber(value);
        if (!count || *count < 0.0 || *count > kEntitySlotMost)
            return PropertyEditResult::Refused;
        Rehearsal->SetCount(std::string(key.substr(kStandIns.size())), static_cast<std::uint32_t>(*count));
        return PropertyEditResult::Applied;
    }
    if (key == kOwnComponents || key.starts_with(kComponents))
        return SetComponents(key, value);
    if (!key.starts_with(kSettings) || key.size() <= kSettings.size() + 1)
        return PropertyEditResult::Gone;
    std::optional<JsonValue> settings = EditedAuthoredSettings(graph->Parameters, &Rehearsal->Script().Settings,
                                                               key.substr(kSettings.size() + 1), value);
    if (!settings)
        return PropertyEditResult::Refused;
    Rehearsal->SetSettings(std::move(*settings));
    return PropertyEditResult::Applied;
}

PropertyEditResult RehearsalCastSection::SetComponents(std::string_view key, std::string_view names)
{
    std::vector<std::string> components;
    for (const JsonValue& name : JsonNamesFromText(names).AsArray())
        components.push_back(name.AsString());
    if (!std::ranges::all_of(components, [&](const std::string& name) { return Rehearsal->Stage().StandIns().CanGive(name); }))
        return PropertyEditResult::Refused;
    if (key == kOwnComponents)
        Rehearsal->SetOwnComponents(std::move(components));
    else
        Rehearsal->SetComponents(std::string(key.substr(kComponents.size())), std::move(components));
    return PropertyEditResult::Applied;
}
