#include <logic/graph/LogicGraphRun.h>

#include <utility>

void ResetLogicGraphRun(LogicGraphRun& run, std::shared_ptr<const CompiledLogicGraph> graph, std::uint64_t seed)
{
    run.Graph = std::move(graph);
    const CompiledLogicSteps& table = run.Graph->Table;
    run.Values.assign(table.Values, AuthoredValue{});
    run.Values[table.Inputs[kLogicSelfInput].First] = AuthoredValue::Entity(run.Self);
    run.Untold.clear();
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
    run.Choices.Places.assign(table.Choices.size(), LogicChoicePlace{});
    run.Slots = {};
}
