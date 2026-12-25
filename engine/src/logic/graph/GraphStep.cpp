#include "GraphStep.h"

#include "../steps/LogicStepKindList.h"

#include <authored/AuthoredDataRead.h>
#include <logic/graph/LogicGraphCompiler.h>
#include <logic/steps/LogicStepCompiler.h>
#include <logic/steps/LogicStepReader.h>

#include <algorithm>
#include <array>
#include <format>

namespace
{
struct GraphStepDesc
{
    std::vector<AuthoredArgumentDesc> Slots;
    std::vector<AuthoredParameterValue> Settings;
};

bool ReadGraphPath(const JsonValue& authored, const std::string& where, LogicStepDesc& out,
                   const AuthoredDescReading& reading)
{
    AuthoredValueDesc reference;
    if (!ReadAuthoredValue(*authored.Find("graph"), where, reference, reading) || !reference.IsPlainConstant()
        || reference.Constant.Source != VerbArgumentSource::DataAsset)
        return reading.Refuse(where, "'graph' is {data}, a logic graph");
    out.About = reference.Constant.Text;
    return true;
}

bool ReadGraphStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out, LogicStepReading& reading)
{
    GraphStepDesc graph;
    if (!ReadGraphPath(authored, where, out, reading)
        || !ReadAuthoredArguments(authored.Find("slots"), std::format("{} slot", where), graph.Slots, reading))
        return false;
    std::string problem;
    if (const JsonValue* settings = authored.Find("parameters");
        settings != nullptr && !CheckAndReadAuthoredData(*settings, graph.Settings, problem, where + " parameters"))
    {
        reading.Errors.push_back(std::move(problem));
        return false;
    }
    return SetLogicBody(out, std::move(graph));
}

bool FillsSlot(const LogicSlot& slot, const AuthoredValueDesc& given, const std::string& where,
               AuthoredValueCompiler& values, CompiledAuthoredValue& out)
{
    const DataFieldSchema takes = LogicSlotField(slot);
    if (!values.Value(given, takes, where, out))
        return false;
    const AuthoredName* named = given.Form == AuthoredValueForm::Named ? values.Find(given.Named, where) : nullptr;
    if (named == nullptr || !named->Field.MaxElements || *named->Field.MaxElements <= takes.MaxElements.value_or(0))
        return true;
    return values.Report(where, std::format("may hold {}, and this slot takes {}", *named->Field.MaxElements,
                                            takes.MaxElements.value_or(0)));
}

// Adds an input for each slot of `graph`, and what this step gives it.
bool CompileSlots(const std::vector<LogicSlot>& declared, const std::vector<AuthoredArgumentDesc>& given,
                  const std::string& where, LogicStepCompilation& compilation, LogicGraphUse& use,
                  CompiledGraphStep& out)
{
    bool ok = true;
    // What the graph keeps is there once for each instance of the step that runs it.
    const std::uint16_t frame = use.Frame;
    for (const AuthoredArgumentDesc& slot : given)
        if (std::ranges::find(declared, slot.Key, &LogicSlot::Key) == declared.end())
            ok = compilation.Values.Report(where, std::format("the graph has no slot '{}'", slot.Key));
    for (const LogicSlot& slot : declared)
    {
        use.Slots.push_back(compilation.AddInput(
            frame, { .Key = std::format("{}slots:{}", use.Path, slot.Key), .Field = LogicSlotField(slot) }));
        const auto found = std::ranges::find(given, slot.Key, &AuthoredArgumentDesc::Key);
        if (found == given.end())
        {
            if (!slot.Optional)
                ok = compilation.Values.Report(where, std::format("slot '{}' is not given", slot.Key));
            continue;
        }
        CompiledLogicSlotFill& fill = out.Slots.emplace_back(use.Slots.back());
        ok = FillsSlot(slot, found->Value, std::format("{} slot '{}'", where, slot.Key), compilation.Values, fill.Value)
            && ok;
    }
    return ok;
}

bool CompileGraphStep(const LogicStepDesc& desc, const std::string& where, LogicStepCompilation& compilation,
                      CompiledLogicStep& out)
{
    const GraphStepDesc& authored = LogicBodyOf<GraphStepDesc>(desc);
    std::vector<std::string> errors;
    LogicGraphUse use{ .Graph = FindLogicGraph(compilation.Environment().Values.Bindings.DataAssets, desc.About,
                                               authored.Settings, errors),
                       .Asset = desc.About,
                       .Slots = {},
                       .Step = &desc,
                       .Path = out.Key + "/",
                       .Frame = out.Frame };
    for (const std::string& error : errors)
        compilation.Values.Report(where, error);
    CompiledGraphStep compiled;
    if (use.Graph == nullptr
        || !CompileSlots(use.Graph->Slots, authored.Slots, where, compilation, use, compiled))
        return false;
    compiled.Part = compilation.AddGraph(std::move(use), out);
    return SetLogicBody(out, std::move(compiled));
}

constexpr std::array<LogicStepMember, 2> kMembers = { {
    { .Name = "slots", .Form = LogicMemberForm::Fields },
    { .Name = "parameters", .Form = LogicMemberForm::GraphSettings, .Label = "Settings",
      .Summary = "What this use sets the graph's parameters to." },
} };
} // namespace

const LogicStepKind kGraphStep{
    .What = { .Name = "graph",
              .Form = LogicMemberForm::Graph,
              .Label = "Run a graph",
              .Summary = "Runs another graph whole, and goes on once it has ended." },
    .Part = LogicStepPart::RunGraph,
    .Phrase = "Run {graph}",
    .Members = kMembers,
    .InCommands = false,
    .Read = ReadGraphStep,
    .Result = nullptr,
    .Compile = CompileGraphStep,
    .Run = nullptr,
};
