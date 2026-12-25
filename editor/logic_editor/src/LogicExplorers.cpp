#include "LogicExplorers.h"

#include "data/JsonObjectEdit.h"
#include "logic/LogicGraphElementRows.h"
#include "logic/LogicStepRows.h"
#include "map/LogicMapKeys.h"
#include "text/PathLeaf.h"

#include <algorithm>
#include <format>
#include <map>
#include <utility>

namespace
{
constexpr std::string_view kStep = "step:";
constexpr std::string_view kHold = "hold:";
constexpr std::string_view kStates = "states";

OutlineNode GroupOf(std::string title)
{
    std::string key = std::format("{}{}", kLogicGroupKey, title);
    return { .Key = std::move(key), .Label = std::move(title), .StartsClosed = true };
}

// Every verb there is would be too long a list, so those of a kind are together, by the start of their names.
void AppendChoices(const LogicStepPlace& place, std::vector<OutlineNode>& nodes)
{
    std::map<std::string, std::vector<OutlineNode>, std::less<>> groups;
    for (const std::string& choice : AddLogicStepVerb("add", {}, place).Choices)
    {
        OutlineNode node{ .Key = std::format("{}{}", place.Holding ? kHold : kStep, choice), .Label = choice };
        const std::size_t dot = choice.find('.');
        if (place.Holding || dot == std::string::npos)
        {
            nodes.push_back(std::move(node));
            continue;
        }
        node.Depth = 1;
        groups[choice.substr(0, dot)].push_back(std::move(node));
    }
    for (auto& [title, choices] : groups)
    {
        nodes.push_back(GroupOf(title));
        std::ranges::move(choices, std::back_inserter(nodes));
    }
}
} // namespace

std::vector<OutlineNode> LogicGraphNodes(std::span<const ProjectFile> graphs, std::string_view open)
{
    std::vector<OutlineNode> nodes;
    for (const ProjectFile& file : graphs)
        nodes.push_back({ .Key = file.AssetPath, .Label = std::string(PathLeaf(file.AssetPath)),
                          .Current = file.AssetPath == open });
    return nodes;
}

std::vector<OutlineNode> LogicElementNodes(const JsonValue& data, const LogicGraphOutline& outline,
                                           std::span<const std::string> selected)
{
    std::vector<OutlineNode> nodes;
    const auto add = [&](const LogicGraphElement& element, int depth) {
        std::string key = LogicMapKey(element);
        const bool current = std::ranges::find(selected, key) != selected.end();
        nodes.push_back({ .Key = std::move(key), .Label = LogicGraphElementTitle(data, element, outline),
                          .Depth = depth, .Current = current });
    };
    const JsonValue::Array& states = JsonElementsOf(FindMember(data, kStates));
    for (std::size_t state = 0; state < states.size(); ++state)
    {
        add({ .List = kStates, .Index = state }, 0);
        for (const std::string_view list : { kLogicStateHolds, kLogicFlowSteps, kLogicStateExits })
            for (std::size_t i = 0; i < JsonElementsOf(FindMember(states[state], list)).size(); ++i)
                add({ .List = list, .Index = i, .State = state }, 1);
    }
    return nodes;
}

std::vector<OutlineNode> LogicStepNodes(const LogicGraphOutline& outline, std::size_t state)
{
    std::vector<OutlineNode> nodes;
    AppendChoices(outline.StepAt(state, kLogicFlowSteps, {}), nodes);
    std::vector<OutlineNode> held;
    AppendChoices(outline.StepAt(state, kLogicStateHolds, {}), held);
    if (held.empty())
        return nodes;
    nodes.push_back(GroupOf("While the state lasts"));
    for (OutlineNode& node : held)
    {
        node.Depth = 1;
        nodes.push_back(std::move(node));
    }
    return nodes;
}

LogicStepChosen LogicStepOfNode(std::string_view key)
{
    if (key.starts_with(kHold))
        return { .Choice = key.substr(kHold.size()), .Held = true };
    return { .Choice = key.substr(std::min(kStep.size(), key.size())) };
}
