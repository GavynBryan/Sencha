#include "LogicStepKindList.h"

#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepReader.h>

namespace
{
struct OnEnterForm
{
};

bool ReadOnEnterStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out, LogicStepReading& reading)
{
    const JsonValue& entering = *authored.Find("on_enter");
    out.Shape.OnEntering = true;
    return (entering.IsBool() && entering.AsBool() && SetLogicBody(out, OnEnterForm{}))
        || reading.Refuse(where, "'on_enter' is true");
}

bool CompileOnEnterStep(const LogicStepDesc&, const std::string&, LogicStepCompilation&,
                        CompiledLogicStep& out)
{
    return SetLogicBody(out, CompiledLogicStart{ .OnEntering = true, .Restarts = false, .Heard = {} });
}
} // namespace

const LogicStepKind kOnEnterStep{
    .What = { .Name = "on_enter",
              .Form = LogicMemberForm::Mark,
              .Label = "When the state starts",
              .Summary = "Begins a flow each time its state is entered." },
    .Part = LogicStepPart::Start,
    .Phrase = "When the state starts",
    .Members = {},
    .InCommands = false,
    .Read = ReadOnEnterStep,
    .Result = nullptr,
    .Compile = CompileOnEnterStep,
    .Run = nullptr,
};
