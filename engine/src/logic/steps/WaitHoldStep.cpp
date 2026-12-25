#include "LogicStepKindList.h"

#include <logic/steps/LogicStepCompiler.h>
#include <logic/steps/LogicStepReader.h>

#include <array>

namespace
{
struct CompiledWaitHoldStep
{
    std::uint16_t Hold = kNoLogicStep;
    // Otherwise it goes on waiting for a hold that has failed.
    bool LeavesOnFailure = false;
};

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
    return SetLogicBody(out, CompiledWaitHoldStep{ *hold, !desc.Exits.back().To.empty() });
}

constexpr std::array<std::string_view, 1> kMembers = { "failed" };
} // namespace

const LogicStepKind kWaitHoldStep{
    .Member = "wait_hold",
    .Label = "Wait for a hold",
    .Summary = "Waits until what is held has completed.",
    .Part = LogicStepPart::Wait,
    .Members = kMembers,
    .InCommands = false,
    .Read = ReadWaitHoldStep,
    .Result = nullptr,
    .Compile = CompileWaitHoldStep,
    .Run = nullptr,
};
