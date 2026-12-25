#include "LogicStepKindList.h"

#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepCompiler.h>
#include <logic/steps/LogicStepReader.h>

#include <array>

namespace
{
bool ReadForEachStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out, LogicStepReading& reading)
{
    if (!reading.Name(authored, "for_each", "a list slot", where, out.Shape.List)
        || !reading.Name(authored, "as", "the entity it is at", where, out.As))
        return false;
    const JsonValue* inTurn = authored.Find("in_turn");
    if (inTurn != nullptr && !inTurn->IsBool())
        return reading.Refuse(where, "'in_turn' is true or false");
    if (authored.Find("do") == nullptr)
        return reading.Refuse(where, "'do' is the step it starts for each");
    out.Shape.Join = LogicJoin::Each;
    out.Shape.Together = inTurn == nullptr || !inTurn->AsBool();
    return reading.Branch("each", authored.Find("do"), where, out) && SetLogicBody(out, out.Shape.Together);
}

std::optional<DataFieldSchema> ForEachStepResult(const LogicStepDesc&, const LogicStepEnvironment&)
{
    return MakeDataField(DataFieldKind::Entity, {}, {});
}

bool CompileForEachStep(const LogicStepDesc& desc, const std::string& where, LogicStepCompilation& compilation,
                        CompiledLogicStep& out)
{
    const AuthoredName* list = compilation.Values.Find({ AuthoredNameKind::Slot, desc.Shape.List }, where);
    if (list == nullptr)
        return false;
    if (list->Field.Kind != DataFieldKind::Array)
        return compilation.Values.Report(where, "holds one entity; a list slot holds several");
    CompiledLogicJoin compiled;
    compiled.Join = LogicJoin::Each;
    compiled.Branches.push_back({ .Head = out.Exits.back(), .Then = out.Exits.front() });
    compiled.List = list->Input;
    compiled.Item = out.Result;
    compiled.Together = desc.Shape.Together;
    return SetLogicBody(out, std::move(compiled));
}

constexpr std::array<std::string_view, 3> kMembers = { "as", "in_turn", "do" };
} // namespace

const LogicStepKind kForEachStep{
    .Member = "for_each",
    .Label = "For each",
    .Summary = "Starts the same steps for every entity in a list, at once or in turn, and goes on once all have ended.",
    .Part = LogicStepPart::Join,
    .Members = kMembers,
    .InCommands = false,
    .Read = ReadForEachStep,
    .Result = ForEachStepResult,
    .Compile = CompileForEachStep,
    .Run = nullptr,
};
