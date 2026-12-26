#include "logic/LogicExitRows.h"

#include "properties/SettingProperties.h"

#include <logic/steps/LogicStepKind.h>

#include <algorithm>
#include <utility>
#include <vector>

namespace
{
// A flow begins at a start, so nothing leads to one.
std::vector<std::string_view> StepsLedTo(const LogicStepPlace& place)
{
    std::vector<std::string_view> keys;
    for (const LogicStepDesc& step : place.FlowSteps())
        if (step.Kind == nullptr || step.Kind->Part != LogicStepPart::Start)
            keys.push_back(step.Key);
    return keys;
}

void AppendStepChoice(const LogicExitView& exit, PropertyNode& into)
{
    std::vector<std::string_view> offered = StepsLedTo(exit.Place);
    offered.insert(offered.begin(), exit.LeftOut);
    const bool written = exit.Written != nullptr && exit.Written->IsString();
    into.Children.push_back(OpenChoiceProperty(exit.Key, exit.Label, std::move(offered),
                                               written ? std::string_view(exit.Written->AsString()) : exit.LeftOut,
                                               exit.Tooltip));
}

std::optional<JsonValue> LedTo(const LogicExitView& exit, std::string_view part, std::string_view step)
{
    if (!part.empty())
        return std::nullopt;
    if (step == exit.LeftOut)
        return JsonValue();
    const std::vector<std::string_view> steps = StepsLedTo(exit.Place);
    return std::ranges::find(steps, step) != steps.end() ? std::optional(JsonValue(std::string(step))) : std::nullopt;
}

std::optional<JsonValue> NothingToDo(const LogicExitView&, std::string_view, std::string_view, std::string_view)
{
    return std::nullopt;
}
} // namespace

const LogicExitRows kExitsToSteps{ .Spelling = LogicStepSpelling::Keys, .Append = AppendStepChoice,
                                   .Edited = LedTo, .Acted = NothingToDo };
