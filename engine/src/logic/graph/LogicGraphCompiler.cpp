#include <logic/graph/LogicGraphCompiler.h>

#include <assets/data/DataAssetCache.h>

#include <algorithm>
#include <format>
#include <utility>

namespace
{
// One graph on its way into the table.
struct GraphToUnfold
{
    const LogicGraphDesc& Graph;
    std::span<const std::uint16_t> Slots;
    std::string Path;
    std::uint16_t Number = 0;
};

std::vector<AuthoredName> NamesOfSlots(const GraphToUnfold& unfold)
{
    std::vector<AuthoredName> names{ { .Kind = AuthoredNameKind::Port,
                                       .Name = "self",
                                       .Field = MakeDataField(DataFieldKind::Entity, "self", "Self"),
                                       .Input = kLogicSelfInput } };
    for (std::size_t i = 0; i < unfold.Slots.size(); ++i)
        names.push_back({ .Kind = AuthoredNameKind::Slot,
                          .Name = unfold.Graph.Slots[i].Key,
                          .Field = LogicSlotField(unfold.Graph.Slots[i]),
                          .Input = unfold.Slots[i] });
    return names;
}

class GraphUnfolder
{
public:
    GraphUnfolder(std::string_view path, const LogicStepEnvironment& environment, std::vector<std::string>& errors)
        : Asset(path)
        , Env(environment)
        , Errors(errors)
        , Steps(environment, kLogicSelfInput + 1, errors)
    {
    }

    bool Unfold(const LogicGraphDesc& graph, CompiledLogicGraph& out)
    {
        const std::size_t before = Errors.size();
        std::vector<std::uint16_t> slots;
        for (std::size_t i = 0; i < graph.Slots.size(); ++i)
            slots.push_back(Steps.AddInput());
        out.Parts.push_back(Part({ .Graph = graph, .Slots = slots, .Path = {}, .Number = 0 }));
        for (std::size_t i = 0; i < Steps.GraphsUsed().size() && Errors.size() == before; ++i)
            UnfoldUse(i, out);
        if (Steps.CheckRoom() && Errors.size() == before)
            MeasureAll(graph, out);
        out.Table = Steps.Take();
        return Errors.size() == before;
    }

private:
    void UnfoldUse(std::size_t index, CompiledLogicGraph& out)
    {
        // A copy: unfolding it may ask for more.
        const LogicGraphUse use = Steps.GraphsUsed()[index];
        if (RunsItself(use))
            Errors.push_back(ProblemIn(use, "the graph runs itself"));
        else if (Steps.StepCount() > kMostLogicStepsUnfolded)
            Errors.push_back(std::format("more than {} steps with those of the graphs it runs",
                                         kMostLogicStepsUnfolded));
        if (!Errors.empty())
            return;
        CompiledLogicGraphPart& part = out.Parts.emplace_back(
            Part({ .Graph = *use.Graph, .Slots = use.Slots, .Path = use.Path,
                   .Number = static_cast<std::uint16_t>(index + 1) }));
        part.RunBy = use.RunBy;
        part.Within = use.Within;
    }

    static std::string ProblemIn(const LogicGraphUse& use, std::string_view problem)
    {
        return std::format("{} '{}': {}", std::string_view(use.Path).substr(0, use.Path.size() - 1), use.Asset,
                           problem);
    }

    [[nodiscard]] bool RunsItself(const LogicGraphUse& use) const
    {
        for (std::uint16_t outer = use.Within; outer != 0; outer = Steps.GraphsUsed()[outer - 1u].Within)
            if (Steps.GraphsUsed()[outer - 1u].Asset == use.Asset)
                return true;
        return use.Asset == Asset;
    }

    CompiledLogicGraphPart Part(const GraphToUnfold& unfold)
    {
        CompiledLogicGraphPart part;
        part.Start = static_cast<std::uint16_t>(unfold.Graph.Start);
        std::vector<AuthoredName> names = NamesOfSlots(unfold);
        for (std::size_t i = 1; i < names.size(); ++i)
            part.Slots.push_back({ .Key = names[i].Name, .Field = names[i].Field, .Input = names[i].Input });
        CheckSlotComponents(unfold, names);
        AddVariables(unfold, names, part);
        std::vector<std::string> states;
        for (const LogicStateDesc& state : unfold.Graph.States)
            states.push_back(state.Key);
        for (const LogicStateDesc& state : unfold.Graph.States)
            part.States.push_back(State(unfold, state, names, states));
        return part;
    }

    void CheckSlotComponents(const GraphToUnfold& unfold, std::span<const AuthoredName> names)
    {
        AuthoredValueCompiler values = Steps.ValuesOver(names);
        for (const LogicSlot& slot : unfold.Graph.Slots)
            if (!slot.Component.empty())
                (void)values.ComponentOf(slot.Component, std::format("{}slot '{}'", unfold.Path, slot.Key));
    }

    void AddVariables(const GraphToUnfold& unfold, std::vector<AuthoredName>& names, CompiledLogicGraphPart& part)
    {
        const std::vector<AuthoredName> slots = names;
        for (const LogicVariableDesc& variable : unfold.Graph.Variables)
        {
            CompiledLogicVariable& compiled = part.Variables.emplace_back();
            compiled.Key = variable.Key;
            compiled.Field = variable.Field;
            compiled.Input = Steps.AddInput();
            if (variable.Starts)
                Steps.ValuesOver(slots).Value(*variable.Starts, variable.Field,
                                              std::format("{}variable '{}'", unfold.Path, variable.Key),
                                              compiled.Starts);
            names.push_back({ .Kind = AuthoredNameKind::Variable, .Name = variable.Key, .Field = variable.Field,
                              .Input = compiled.Input });
        }
    }

    CompiledLogicState State(const GraphToUnfold& unfold, const LogicStateDesc& state,
                             std::span<const AuthoredName> names, std::span<const std::string> states)
    {
        CompiledLogicState compiled;
        compiled.Key = unfold.Path + state.Key;
        compiled.FirstStep = Steps.Append({ .Steps = state.Steps, .Names = names, .States = states,
                                            .Path = compiled.Key + "/", .Graph = unfold.Number });
        compiled.FirstHold = static_cast<std::uint16_t>(compiled.FirstStep + state.FlowSteps());
        compiled.EndStep = static_cast<std::uint16_t>(compiled.FirstStep + state.Steps.size());
        for (const LogicStateExitDesc& exit : state.Exits)
            compiled.Exits.push_back(Exit(compiled.Key, exit, names, states));
        return compiled;
    }

    CompiledLogicExit Exit(const std::string& state, const LogicStateExitDesc& exit,
                           std::span<const AuthoredName> names, std::span<const std::string> states)
    {
        CompiledLogicExit compiled{ .Key = exit.Key, .Heard = {}, .To = kNoLogicState };
        const std::string where = std::format("{}/exit '{}'", state, exit.Key);
        if (const auto to = std::ranges::find(states, exit.To); to != states.end())
            compiled.To = static_cast<std::uint16_t>(to - states.begin());
        std::vector<AuthoredName> known(names.begin(), names.end());
        if (exit.Heard.Event.empty())
        {
            compiled.Heard.When = Steps.ValuesOver(known).EachCondition(exit.Heard.When, where + " condition");
            return compiled;
        }
        const std::uint16_t payload = Steps.AddInput();
        if (const std::optional<DataFieldSchema> field = HeardEventPayload(exit.Heard, Env.Events);
            field && !exit.As.empty())
            known.push_back({ .Kind = AuthoredNameKind::Result, .Name = exit.As, .Field = *field, .Input = payload });
        AuthoredValueCompiler values = Steps.ValuesOver(known);
        CompileHeardEvent(exit.Heard, where, payload, values, Env.Events, compiled.Heard);
        return compiled;
    }

    // Inside out: a graph is asked for only once the graph that runs it is in the table.
    void MeasureAll(const LogicGraphDesc& graph, CompiledLogicGraph& out)
    {
        LogicGraphsWithin within;
        for (std::size_t i = Steps.GraphsUsed().size(); i-- > 0;)
        {
            const LogicGraphUse& use = Steps.GraphsUsed()[i];
            std::vector<std::string> problems;
            const std::optional<LogicGraphMeasure> measure = MeasureLogicGraph(*use.Graph, within, problems);
            for (const std::string& problem : problems)
                Errors.push_back(ProblemIn(use, problem));
            if (!measure)
                return;
            within[use.Step] = *measure;
        }
        out.Measure = MeasureLogicGraph(graph, within, Errors).value_or(LogicGraphMeasure{});
    }

    std::string_view Asset;
    const LogicStepEnvironment& Env;
    std::vector<std::string>& Errors;
    LogicStepCompiler Steps;
};
} // namespace

std::shared_ptr<const LogicGraphDesc> FindLogicGraph(const DataAssetCache* assets, std::string_view path,
                                                     std::span<const AuthoredParameterValue> given,
                                                     std::vector<std::string>& errors)
{
    const auto asset = assets != nullptr
        ? assets->TryGetShared<LogicGraphAsset>(assets->Find(path), kLogicGraphType)
        : nullptr;
    if (asset == nullptr)
    {
        errors.push_back(std::format("'{}' is not a logic graph that is loaded", path));
        return nullptr;
    }
    if (given.empty())
        return asset->Graph;
    auto graph = std::make_shared<LogicGraphDesc>();
    return ReadLogicGraph(*asset->Authored, given, *graph, errors) ? graph : nullptr;
}

bool CompileLogicGraph(std::string_view path, std::span<const AuthoredParameterValue> given,
                       const LogicStepEnvironment& environment, CompiledLogicGraph& out,
                       std::vector<std::string>& errors)
{
    out = CompiledLogicGraph{};
    std::vector<std::string> problems;
    const std::shared_ptr<const LogicGraphDesc> graph =
        FindLogicGraph(environment.Values.Bindings.DataAssets, path, given, problems);
    const bool ok = graph != nullptr && GraphUnfolder(path, environment, problems).Unfold(*graph, out);
    errors.insert(errors.end(), problems.begin(), problems.end());
    return ok;
}
