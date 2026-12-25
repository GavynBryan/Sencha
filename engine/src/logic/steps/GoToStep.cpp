#include "LogicStepKindList.h"

#include <logic/steps/LogicStepCompiler.h>
#include <logic/steps/LogicStepReader.h>

namespace
{
struct CompiledGoToStep
{
    std::uint16_t State = 0;
};

bool ReadGoToStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out, LogicStepReading& reading)
{
    return reading.Name(authored, "go_to", "a state", where, out.Shape.State) && SetLogicBody(out, CompiledGoToStep{});
}

bool CompileGoToStep(const LogicStepDesc& desc, const std::string& where, LogicStepCompilation& compilation,
                     CompiledLogicStep& out)
{
    const std::optional<std::uint16_t> state = compilation.StateNamed(desc.Shape.State, where);
    return state && SetLogicBody(out, CompiledGoToStep{ *state });
}

LogicStepResult RunGoToStep(const CompiledLogicStep& step, LogicStepRun&)
{
    return { .What = LogicStepResult::Kind::GoToState, .State = LogicBodyOf<CompiledGoToStep>(step).State };
}
} // namespace

const LogicStepKind kGoToStep{
    .What = { .Name = "go_to",
              .Form = LogicMemberForm::State,
              .Label = "Go to a state",
              .Summary = "Ends the state and starts another." },
    .Part = LogicStepPart::Finish,
    .Phrase = "Go to {go_to}",
    .Members = {},
    .InCommands = false,
    .Read = ReadGoToStep,
    .Result = nullptr,
    .Compile = CompileGoToStep,
    .Run = RunGoToStep,
};
