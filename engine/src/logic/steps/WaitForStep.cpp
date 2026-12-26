#include "LogicStepKindList.h"

#include <logic/steps/HeardEvent.h>
#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepCompiler.h>
#include <logic/steps/LogicStepReader.h>

namespace
{
bool ReadWaitForStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out, LogicStepReading& reading)
{
    HeardEventDesc event;
    return reading.OptionalName(authored, "as", "the event", where, out.As)
        && ReadHeardEvent(authored, "wait_for", where, event, reading) && SetLogicBody(out, std::move(event));
}

std::optional<DataFieldSchema> WaitForStepResult(const LogicStepDesc& desc, const LogicStepEnvironment& environment)
{
    return HeardEventPayload(LogicBodyOf<HeardEventDesc>(desc), environment.Events);
}

bool CompileWaitForStep(const LogicStepDesc& desc, const std::string& where, LogicStepCompilation& compilation,
                        CompiledLogicStep& out)
{
    CompiledLogicWait compiled;
    return CompileHeardEvent(LogicBodyOf<HeardEventDesc>(desc), where, out.Result, compilation.Values,
                             compilation.Environment().Events, compiled.Heard)
        && SetLogicBody(out, std::move(compiled));
}

constexpr std::array kMembers = { kHeardAt, kHeardAnywhere, kHeardWith, kHeardWhen, kHeardAs };
} // namespace

const LogicStepKind kWaitForStep{
    .What = { .Name = "wait_for",
              .Form = LogicMemberForm::Event,
              .Label = "Wait for an event",
              .Summary = "Waits until an event happens at an entity, or anywhere." },
    .Part = LogicStepPart::Wait,
    .Phrase = "Wait until {wait_for}[, if {when}]",
    .Members = kMembers,
    .InCommands = false,
    .Read = ReadWaitForStep,
    .Result = WaitForStepResult,
    .Compile = CompileWaitForStep,
    .Run = nullptr,
};
