#include "LogicStepKindList.h"

#include <logic/steps/LogicStepCompiler.h>
#include <logic/steps/LogicStepReader.h>

#include <array>

namespace
{
struct CompiledForEachStep
{
    std::uint16_t List = kNoAuthoredInput;
    bool Together = true;
};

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
    return SetLogicBody(out, CompiledForEachStep{ list->Input, desc.Shape.Together });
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
