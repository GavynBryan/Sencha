#include <logic/graph/LogicGraphShape.h>

#include "LogicStateShape.h"

#include <core/containers/GraphWalk.h>
#include <logic/steps/LogicStepKind.h>

#include <algorithm>
#include <array>
#include <format>
#include <string_view>

namespace
{
std::optional<std::size_t> StateNumber(const LogicGraphDesc& graph, std::string_view key)
{
    const auto found = std::ranges::find(graph.States, key, &LogicStateDesc::Key);
    return found != graph.States.end() ? std::optional(static_cast<std::size_t>(found - graph.States.begin()))
                                       : std::nullopt;
}

// Every state one leads to, by an exit or a step of its own.
std::vector<std::string_view> StatesAfter(const LogicStateDesc& state)
{
    std::vector<std::string_view> after;
    for (const LogicStateExitDesc& exit : state.Exits)
        after.push_back(exit.To);
    for (const LogicStepDesc& step : state.Steps)
        after.push_back(step.Shape.State);
    return after;
}

bool CheckStatesReached(const LogicGraphDesc& graph, std::vector<std::string>& errors)
{
    const std::size_t before = errors.size();
    std::vector<std::vector<std::size_t>> after(graph.States.size());
    for (std::size_t i = 0; i < after.size(); ++i)
        for (const std::string_view key : StatesAfter(graph.States[i]))
        {
            const std::optional<std::size_t> to = StateNumber(graph, key);
            if (to)
                after[i].push_back(*to);
            else if (!key.empty())
                errors.push_back(std::format("{}: leads to state '{}', which the graph does not have",
                                             graph.States[i].Key, key));
        }
    if (errors.size() != before)
        return false;
    const std::vector<bool> reached = ReachableFrom(std::array{ graph.Start }, after);
    for (std::size_t i = 0; i < reached.size(); ++i)
        if (!reached[i])
            errors.push_back(std::format("{}: nothing leads to this state", graph.States[i].Key));
    return errors.size() == before;
}

// Where entering a state can lead in the same tick.
struct FinishAtOnce
{
    bool EndsGraph = false;
    std::vector<std::size_t> States;
};

FinishAtOnce FinishesReachedAtOnce(const LogicGraphDesc& graph, const std::vector<LogicStateShape>& shapes,
                                   std::size_t state)
{
    FinishAtOnce finish;
    const std::vector<bool> reached = shapes[state].ReachedAtOnce();
    for (std::size_t i = 0; i < reached.size(); ++i)
    {
        const LogicStepDesc& step = graph.States[state].Steps[i];
        if (!reached[i] || step.Kind->Part != LogicStepPart::Finish)
            continue;
        if (step.Shape.State.empty())
            finish.EndsGraph = true;
        else
            finish.States.push_back(*StateNumber(graph, step.Shape.State));
    }
    return finish;
}

// A graph changes state at most once in a tick.
bool CanEndAtOnce(const LogicGraphDesc& graph, const std::vector<LogicStateShape>& shapes)
{
    const FinishAtOnce first = FinishesReachedAtOnce(graph, shapes, graph.Start);
    return first.EndsGraph || std::ranges::any_of(first.States, [&](std::size_t next) {
               return FinishesReachedAtOnce(graph, shapes, next).EndsGraph;
           });
}

struct Limit
{
    std::string_view What;
    std::size_t Has = 0;
    std::size_t Most = 0;
};

bool CheckLimits(std::span<const Limit> limits, std::vector<std::string>& errors)
{
    const std::size_t before = errors.size();
    for (const Limit& limit : limits)
        if (limit.Has > limit.Most)
            errors.push_back(std::format("{} {}; a graph has at most {}", limit.Has, limit.What, limit.Most));
    return errors.size() == before;
}

std::size_t OwnSteps(const LogicGraphDesc& graph)
{
    std::size_t steps = 0;
    for (const LogicStateDesc& state : graph.States)
        steps += state.Steps.size();
    return steps;
}
} // namespace

std::optional<LogicGraphMeasure> MeasureLogicGraph(const LogicGraphDesc& graph, const LogicGraphsWithin& within,
                                                   std::vector<std::string>& errors)
{
    if (!CheckLimits(std::array{ Limit{ "states", graph.States.size(), kMostLogicStates },
                                 Limit{ "slots", graph.Slots.size(), kMostLogicSlots },
                                 Limit{ "steps", OwnSteps(graph), kMostLogicSteps } },
                     errors)
        || !CheckStatesReached(graph, errors))
        return std::nullopt;
    std::vector<LogicStateShape> shapes;
    bool ok = true;
    for (const LogicStateDesc& state : graph.States)
        ok = shapes.emplace_back(graph, state, within).Check(errors) && ok;
    if (!ok)
        return std::nullopt;

    LogicGraphMeasure total;
    for (const LogicStateShape& shape : shapes)
    {
        const LogicGraphMeasure state = shape.Measure();
        total.Steps += state.Steps;
        total.Flows = std::max(total.Flows, state.Flows);
        total.LongestRun += state.LongestRun;
    }
    total.EndsAtOnce = CanEndAtOnce(graph, shapes);
    const std::array limits{ Limit{ "steps with those of the graphs it runs", total.Steps, kMostLogicStepsUnfolded },
                             Limit{ "flows at once", total.Flows, kMostLogicFlows },
                             Limit{ "steps in one tick", total.LongestRun, kLongestLogicRun } };
    return CheckLimits(limits, errors) ? std::optional(total) : std::nullopt;
}
