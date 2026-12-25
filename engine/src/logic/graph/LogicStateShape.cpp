#include "LogicStateShape.h"

#include <core/containers/GraphWalk.h>
#include <logic/steps/LogicStepKind.h>
#include <logic/steps/LogicStepWires.h>

#include <algorithm>
#include <format>

namespace
{
// Lists within lists multiply; counting stops here, far past every limit, so that no count wraps round.
constexpr std::size_t kCountsUpTo = std::size_t{ 1 } << 20;

std::size_t Multiplied(std::size_t count, std::size_t times)
{
    return std::min(count * times, kCountsUpTo);
}

// The flow can end after it.
bool LeadsNowhere(const LogicStepDesc& step)
{
    if (step.StopsOnFailure)
        return true;
    for (std::size_t exit = 0; exit < step.Exits.size(); ++exit)
        if (step.TakesExit(exit) && !step.Exits[exit].Inside && step.LeadsTo(exit).empty())
            return true;
    return false;
}
} // namespace

LogicStateShape::LogicStateShape(const LogicGraphDesc& graph, const LogicStateDesc& state,
                                 const LogicGraphsWithin& within)
    : Graph(graph)
    , State(state)
    , Within(within)
    , Branches(1)
    , BranchOf(state.FlowSteps())
    , Passes(state.FlowSteps())
    , Passing(state.FlowSteps())
{
    for (std::size_t i = 0; i < state.FlowSteps(); ++i)
    {
        Onward.push_back(LogicStepsAfter(state.Steps, state.Steps[i], LogicWires::Onward));
        Inside.push_back(LogicStepsAfter(state.Steps, state.Steps[i], LogicWires::Inside));
    }
}

bool LogicStateShape::Check(std::vector<std::string>& errors)
{
    if (!CheckWires(errors))
        return false;
    const std::size_t before = errors.size();
    for (const std::size_t start : Starts())
        Enter(start, 0, errors);
    if (errors.size() != before || !CheckReached(errors))
        return false;
    FindPassing();
    return CheckEveryLoopWaits(errors);
}

bool LogicStateShape::CheckWires(std::vector<std::string>& errors)
{
    bool ok = true;
    for (std::size_t i = 0; i < State.Steps.size(); ++i)
    {
        const LogicStepDesc& step = State.Steps[i];
        if (FindLogicStep(State.Steps, step.Key) != i)
        {
            errors.push_back(std::format("{}/{}: the state has two steps of this key", State.Key, step.Key));
            ok = false;
        }
        for (const LogicExitDesc& exit : step.Exits)
            ok = (exit.To.empty() || CheckWire(step, exit.To, errors)) && ok;
    }
    return ok;
}

bool LogicStateShape::CheckWire(const LogicStepDesc& from, const std::string& to,
                                std::vector<std::string>& errors) const
{
    const std::optional<std::size_t> found = FindLogicStep(State.Steps, to);
    std::string_view problem;
    if (!found)
        problem = "which the state does not have";
    else if (*found >= State.FlowSteps())
        problem = "which the state holds from its start to its end";
    else if (State.Steps[*found].Kind->Part == LogicStepPart::Start)
        problem = "where a flow of its own begins";
    if (problem.empty())
        return true;
    errors.push_back(std::format("{}/{}: leads to '{}', {}", State.Key, from.Key, to, problem));
    return false;
}

void LogicStateShape::Enter(std::size_t step, std::size_t branch, std::vector<std::string>& errors)
{
    if (BranchOf[step])
    {
        if (*BranchOf[step] != branch)
            errors.push_back(std::format("{}/{}: more than one branch leads to it; a branch goes on only through the "
                                         "step that joins it",
                                         State.Key, State.Steps[step].Key));
        return;
    }
    BranchOf[step] = branch;
    for (const std::size_t next : Onward[step])
        Enter(next, branch, errors);
    for (const std::size_t head : Inside[step])
    {
        Branches.push_back({ Multiplied(Branches[branch].Times, MostInList(State.Steps[step])) });
        Enter(head, Branches.size() - 1, errors);
    }
}

bool LogicStateShape::CheckReached(std::vector<std::string>& errors) const
{
    const std::size_t before = errors.size();
    for (std::size_t i = 0; i < BranchOf.size(); ++i)
        if (!BranchOf[i])
            errors.push_back(std::format("{}/{}: nothing leads to it", State.Key, State.Steps[i].Key));
    return errors.size() == before;
}

bool LogicStateShape::CheckEveryLoopWaits(std::vector<std::string>& errors) const
{
    const std::vector<std::size_t> loop = FindLoop(InsideAnd(Passing));
    if (loop.empty())
        return true;
    std::string way;
    for (const std::size_t step : loop)
        way += std::format("'{}', ", State.Steps[step].Key);
    errors.push_back(std::format("{}: {}and back to '{}' without waiting; a loop needs a wait on the way round",
                                 State.Key, way, State.Steps[loop.front()].Key));
    return false;
}

LogicGraphMeasure LogicStateShape::Measure() const
{
    LogicGraphMeasure measure{ .Steps = State.Holds, .Flows = 0, .LongestRun = 0, .EndsAtOnce = false };
    for (std::size_t i = 0; i < BranchOf.size(); ++i)
        measure.Steps += 1 + GraphRunBy(i).Steps;
    for (const std::size_t start : Starts())
    {
        measure.Flows += FlowsFrom(start);
        measure.LongestRun += LongestRunFrom(start);
    }
    return measure;
}

std::size_t LogicStateShape::LongestRunFrom(std::size_t start) const
{
    const std::vector<bool> run = ReachableFrom(std::span(&start, 1), InsideAnd(Onward));
    std::size_t steps = 0;
    for (std::size_t i = 0; i < run.size(); ++i)
        if (run[i])
            steps += Branches[*BranchOf[i]].Times * (1 + GraphRunBy(i).LongestRun);
    return steps;
}

std::vector<bool> LogicStateShape::ReachedAtOnce() const
{
    std::vector<std::size_t> starts = Starts();
    std::erase_if(starts, [this](std::size_t start) { return !State.Steps[start].Shape.OnEntering; });
    return ReachableFrom(starts, InsideAnd(Passing));
}

std::vector<std::size_t> LogicStateShape::Starts() const
{
    std::vector<std::size_t> starts;
    for (std::size_t i = 0; i < State.FlowSteps(); ++i)
        if (State.Steps[i].Kind->Part == LogicStepPart::Start)
            starts.push_back(i);
    return starts;
}

LogicGraphMeasure LogicStateShape::GraphRunBy(std::size_t step) const
{
    const auto found = Within.find(&State.Steps[step]);
    if (found != Within.end())
        return found->second;
    const bool unknown = State.Steps[step].Kind->Part == LogicStepPart::RunGraph;
    return { .Steps = 0, .Flows = unknown ? 1u : 0u, .LongestRun = 0, .EndsAtOnce = false };
}

std::size_t LogicStateShape::MostInList(const LogicStepDesc& step) const
{
    const auto slot = std::ranges::find(Graph.Slots, step.Shape.List, &LogicSlot::Key);
    return slot != Graph.Slots.end() ? static_cast<std::size_t>(slot->Most.value_or(1)) : 1;
}

void LogicStateShape::FindPassing()
{
    // A branch is numbered after the one it starts from.
    for (std::size_t branch = Branches.size(); branch-- > 0;)
        for (std::size_t step = 0; step < Passes.size(); ++step)
            if (BranchOf[step] == branch && CanPassAtOnce(step))
            {
                Passes[step] = true;
                Passing[step] = Onward[step];
            }
}

bool LogicStateShape::CanPassAtOnce(std::size_t step) const
{
    const LogicStepDesc& desc = State.Steps[step];
    switch (desc.Kind->Part)
    {
    case LogicStepPart::Start:
    case LogicStepPart::Act:
    case LogicStepPart::Hold: return true;
    case LogicStepPart::RunGraph: return GraphRunBy(step).EndsAtOnce;
    case LogicStepPart::Wait:
    case LogicStepPart::Finish: return false;
    case LogicStepPart::Join: break;
    }
    const std::vector<std::size_t>& heads = Inside[step];
    const auto ends = [this](std::size_t head) { return EndsAtOnce(head); };
    // A list may be empty.
    return desc.Shape.Join == LogicJoin::Each
        || (desc.Shape.Join == LogicJoin::All ? std::ranges::all_of(heads, ends) : std::ranges::any_of(heads, ends));
}

bool LogicStateShape::EndsAtOnce(std::size_t head) const
{
    const std::vector<bool> reached = ReachableFrom(std::span(&head, 1), Passing);
    for (std::size_t step = 0; step < reached.size(); ++step)
        if (reached[step] && Passes[step] && LeadsNowhere(State.Steps[step]))
            return true;
    return false;
}

std::vector<std::vector<std::size_t>> LogicStateShape::InsideAnd(
    const std::vector<std::vector<std::size_t>>& onward) const
{
    std::vector<std::vector<std::size_t>> wires = Inside;
    for (std::size_t i = 0; i < wires.size(); ++i)
        wires[i].insert(wires[i].end(), onward[i].begin(), onward[i].end());
    return wires;
}

std::size_t LogicStateShape::FlowsFrom(std::size_t head) const
{
    const std::vector<bool> passed = ReachableFrom(std::span(&head, 1), Onward);
    std::size_t most = 1;
    for (std::size_t i = 0; i < passed.size(); ++i)
        if (passed[i])
            most = std::max(most, FlowsAt(i));
    return most;
}

// While it is at `step`: its own, and those the step has started.
std::size_t LogicStateShape::FlowsAt(std::size_t step) const
{
    const LogicStepShape& shape = State.Steps[step].Shape;
    std::size_t started = GraphRunBy(step).Flows;
    for (const std::size_t head : Inside[step])
        started += FlowsFrom(head);
    const bool forEachAtOnce = shape.Join == LogicJoin::Each && shape.Together;
    return 1 + Multiplied(started, forEachAtOnce ? MostInList(State.Steps[step]) : 1);
}
