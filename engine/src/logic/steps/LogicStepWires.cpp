#include <logic/steps/LogicStepWires.h>

#include <algorithm>

std::optional<std::size_t> FindLogicStep(std::span<const LogicStepDesc> steps, std::string_view key)
{
    const auto found = std::ranges::find(steps, key, &LogicStepDesc::Key);
    return found != steps.end() ? std::optional(static_cast<std::size_t>(found - steps.begin())) : std::nullopt;
}

std::vector<std::size_t> LogicStepsAfter(std::span<const LogicStepDesc> steps, const LogicStepDesc& from,
                                         LogicWires wires)
{
    std::vector<std::size_t> after;
    for (std::size_t exit = 0; exit < from.Exits.size(); ++exit)
        if (from.TakesExit(exit) && from.Exits[exit].Inside == (wires == LogicWires::Inside))
            if (const std::optional<std::size_t> to = FindLogicStep(steps, from.LeadsTo(exit)))
                after.push_back(*to);
    return after;
}
