#include "LogicStepKindList.h"

#include <logic/steps/LogicStepReader.h>

namespace
{
struct EndForm
{
};

bool ReadEndStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out, LogicStepReading& reading)
{
    const JsonValue& end = *authored.Find("end");
    return (end.IsBool() && end.AsBool() && SetLogicBody(out, EndForm{})) || reading.Refuse(where, "'end' is true");
}

bool CompileEndStep(const LogicStepDesc&, const std::string&, LogicStepCompilation&,
                    CompiledLogicStep& out)
{
    return SetLogicBody(out, EndForm{});
}

LogicStepResult RunEndStep(const CompiledLogicStep&, LogicStepRun&)
{
    return { .What = LogicStepResult::Kind::EndGraph };
}
} // namespace

const LogicStepKind kEndStep{
    .What = { .Name = "end",
              .Form = LogicMemberForm::Mark,
              .Label = "End the graph",
              .Summary = "Ends the graph. It does not start again." },
    .Part = LogicStepPart::Finish,
    .Phrase = "End the graph",
    .Members = {},
    .InCommands = false,
    .Read = ReadEndStep,
    .Result = nullptr,
    .Compile = CompileEndStep,
    .Run = RunEndStep,
};
