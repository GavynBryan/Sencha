#include <logic/graph/LogicGraphRun.h>

#include <algorithm>
#include <utility>

namespace
{
bool KeepsTheSame(const LogicInputPlace& left, const LogicInputPlace& right)
{
    return left.Frame == right.Frame && left.First == right.First;
}

bool WiredTheSame(const CompiledLogicStep& left, const CompiledLogicStep& right)
{
    return left.Key == right.Key && left.Kind == right.Kind && left.Exits == right.Exits && left.Result == right.Result
        && left.Frame == right.Frame;
}

bool LeadsTheSame(const CompiledLogicState& left, const CompiledLogicState& right)
{
    return left.Key == right.Key && left.FirstStep == right.FirstStep && left.FirstHold == right.FirstHold
        && left.EndStep == right.EndStep;
}

bool NamesTheSame(const CompiledLogicVariable& left, const CompiledLogicVariable& right)
{
    return left.Key == right.Key && left.Input == right.Input && left.Field.Kind == right.Field.Kind;
}

bool TakesTheSame(const CompiledLogicSlot& left, const CompiledLogicSlot& right)
{
    return left.Key == right.Key && left.Input == right.Input && left.Field.Kind == right.Field.Kind;
}

bool MadeTheSame(const CompiledLogicGraphPart& left, const CompiledLogicGraphPart& right)
{
    return left.Start == right.Start && left.FirstRun == right.FirstRun && left.Frame == right.Frame
        && std::ranges::equal(left.States, right.States, LeadsTheSame)
        && std::ranges::equal(left.Variables, right.Variables, NamesTheSame)
        && std::ranges::equal(left.Slots, right.Slots, TakesTheSame);
}
} // namespace

void ResetLogicGraphRun(LogicGraphRun& run, std::shared_ptr<const CompiledLogicGraph> graph, std::uint64_t seed)
{
    run.Graph = std::move(graph);
    const CompiledLogicSteps& table = run.Graph->Table;
    run.Values.assign(table.Values, AuthoredValue{});
    run.Values[table.Inputs[kLogicSelfInput].First] = AuthoredValue::Entity(run.Self);
    run.Flows.assign(run.Graph->Measure.Flows, LogicFlow{});
    run.Holds.assign(table.Holds, LogicHold{});
    for (std::size_t i = 0; i < run.Holds.size(); ++i)
        run.Holds[i].Number = static_cast<std::uint16_t>(i);
    run.Parts.clear();
    for (std::size_t part = 0; part < run.Graph->Parts.size(); ++part)
        for (std::uint16_t i = 0; i < table.Frames[run.Graph->Parts[part].Frame].Instances; ++i)
            run.Parts.push_back({ .Part = static_cast<std::uint16_t>(part), .Instance = i });
    run.Choices.Seed = seed;
    run.Choices.Drawn = 0;
    run.Choices.Places.assign(table.Choices, LogicChoicePlace{});
    run.Slots = {};
}

bool SwapLogicGraph(LogicGraphRun& run, const std::shared_ptr<const CompiledLogicGraph>& graph)
{
    const CompiledLogicSteps& ours = run.Graph->Table;
    const CompiledLogicSteps& theirs = graph->Table;
    if (ours.Holds != theirs.Holds || ours.Choices != theirs.Choices
        || run.Graph->Measure.Flows != graph->Measure.Flows
        || !std::ranges::equal(ours.Inputs, theirs.Inputs, KeepsTheSame)
        || !std::ranges::equal(ours.Steps, theirs.Steps, WiredTheSame)
        || !std::ranges::equal(run.Graph->Parts, graph->Parts, MadeTheSame))
        return false;
    run.Graph = graph;
    return true;
}
