#include "LogicStepKindList.h"

#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepCompiler.h>
#include <logic/steps/LogicStepReader.h>

#include <array>

namespace
{
bool ReadWaitHoldStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out,
                      LogicStepReading& reading)
{
    std::string hold;
    return reading.Name(authored, "wait_hold", "what is held", where, hold)
        && reading.Exit("failed", authored.Find("failed"), where, out) && SetLogicBody(out, std::move(hold));
}

bool CompileWaitHoldStep(const LogicStepDesc& desc, const std::string& where, LogicStepCompilation& compilation,
                         CompiledLogicStep& out)
{
    const std::optional<std::uint16_t> hold = compilation.StepNamed(LogicBodyOf<std::string>(desc), where);
    if (!hold)
        return false;
    if (!compilation.IsHold(*hold))
        return compilation.Values.Report(where, "is not something held");
    if (!compilation.IsOneFor(out, *hold))
        return compilation.Values.Report(where, "is held once for each entity of a list: wait for it where it is held");
    CompiledLogicWait compiled;
    compiled.Hold = *hold;
    if (!desc.Exits.back().To.empty())
        compiled.FailedExit = static_cast<std::uint16_t>(desc.Exits.size() - 1);
    return SetLogicBody(out, std::move(compiled));
}

constexpr std::array<LogicStepMember, 1> kMembers = { {
    { .Name = "failed", .Form = LogicMemberForm::Exit, .Label = "If it fails",
      .Summary = "Where the flow goes when what is held cannot be." },
} };
} // namespace

const LogicStepKind kWaitHoldStep{
    .What = { .Name = "wait_hold",
              .Form = LogicMemberForm::HoldStep,
              .Label = "Wait for a hold",
              .Summary = "Waits until what is held has completed." },
    .Part = LogicStepPart::Wait,
    .Phrase = "Wait until {wait_hold} is done",
    .Members = kMembers,
    .InCommands = false,
    .Read = ReadWaitHoldStep,
    .Result = nullptr,
    .Compile = CompileWaitHoldStep,
    .Run = nullptr,
};
