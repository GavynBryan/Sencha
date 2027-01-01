#include "DecisionExplorers.h"

#include "json/JsonObjectEdit.h"
#include "map/DecisionParts.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>

std::vector<OutlineNode> DecisionPartNodes(const JsonValue& data, std::span<const std::string> selected)
{
    std::vector<OutlineNode> nodes;
    const auto add = [&](const DecisionPart& part, int depth) {
        std::string path = DecisionPartPath(part);
        const bool current = std::ranges::find(selected, path) != selected.end();
        nodes.push_back({ .Key = std::move(path), .Label = DecisionPartTitle(data, part), .Depth = depth, .Current = current });
    };
    const auto addExits = [&](std::optional<std::size_t> state) {
        for (DecisionPart exit{ .State = state, .Exit = 0 }; FindDecisionPart(data, exit) != nullptr; ++*exit.Exit)
            add(exit, 1);
    };
    for (std::size_t state = 0; state < JsonElementsOf(FindMember(data, "states")).size(); ++state)
    {
        add({ .State = state, .Exit = std::nullopt }, 0);
        addExits(state);
    }
    if (FindDecisionPart(data, { .State = std::nullopt, .Exit = 0 }) != nullptr)
    {
        add({}, 0);
        addExits(std::nullopt);
    }
    return nodes;
}
