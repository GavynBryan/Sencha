#include "LogicStepKindList.h"

#include <logic/steps/LogicStepCompiler.h>
#include <logic/steps/LogicStepReader.h>
#include <logic/steps/LogicStepRun.h>

#include <array>

namespace
{
struct SetStepDesc
{
    std::string Variable;
    AuthoredValueDesc To;
};

struct CompiledSetStep
{
    std::uint16_t Variable = kNoAuthoredInput;
    CompiledAuthoredValue To;
};

bool ReadSetStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out, LogicStepReading& reading)
{
    SetStepDesc desc;
    if (!reading.Name(authored, "set", "a variable", where, desc.Variable))
        return false;
    return ReadAuthoredValue(*authored.Find("to"), where, desc.To, reading) && SetLogicBody(out, std::move(desc));
}

bool CompileSetStep(const LogicStepDesc& desc, const std::string& where, LogicStepCompilation& compilation,
                    CompiledLogicStep& out)
{
    const SetStepDesc& authored = LogicBodyOf<SetStepDesc>(desc);
    const AuthoredName* variable =
        compilation.Values.Find({ AuthoredNameKind::Variable, authored.Variable }, where);
    CompiledSetStep compiled;
    if (variable == nullptr || !compilation.Values.Value(authored.To, variable->Field, where, compiled.To))
        return false;
    compiled.Variable = variable->Input;
    return SetLogicBody(out, std::move(compiled));
}

LogicStepResult RunSetStep(const CompiledLogicStep& step, LogicStepRun& run)
{
    const CompiledSetStep& compiled = LogicBodyOf<CompiledSetStep>(step);
    AuthoredValue* variable = run.Memory.Writable(compiled.Variable);
    AuthoredValue value;
    // One with no value now leaves the variable as it was.
    if (variable == nullptr || run.Evaluator.ReadToKeep(compiled.To, run.Read, value).Value == nullptr)
        return { .What = LogicStepResult::Kind::Failed, .Answer = VerbAdmission::InvalidArguments };
    *variable = std::move(value);
    return {};
}

constexpr std::array<LogicStepMember, 1> kMembers = { {
    { .Name = "to", .Form = LogicMemberForm::Value, .Label = "To", .Summary = "The value it is set to.", .Needed = true },
} };
} // namespace

const LogicStepKind kSetStep{
    .What = { .Name = "set",
              .Form = LogicMemberForm::Variable,
              .Label = "Set a variable",
              .Summary = "Gives one of the graph's variables a new value." },
    .Part = LogicStepPart::Act,
    .Phrase = "Set {set} to {to}",
    .Members = kMembers,
    .InCommands = false,
    .Read = ReadSetStep,
    .Result = nullptr,
    .Compile = CompileSetStep,
    .Run = RunSetStep,
};
