#include "LogicStepKindList.h"

#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepCompiler.h>
#include <logic/steps/LogicStepReader.h>
#include <logic/steps/VerbCall.h>

#include <array>

namespace
{
struct HoldStepDesc
{
    VerbCallDesc Call;
    // The step whose end lets go; empty holds until the state ends.
    std::string Until;
};

bool ReadHoldStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out, LogicStepReading& reading)
{
    HoldStepDesc hold;
    if (AuthoredTextMember(authored, "until") == out.Key)
        return reading.Refuse(where, "'until' names another step");
    return ReadVerbCall(authored, "hold", where, hold.Call, reading)
        && reading.OptionalName(authored, "until", "a step", where, hold.Until)
        && reading.Exit("failed", authored.Find("failed"), where, out) && SetLogicBody(out, std::move(hold));
}

bool CompileHoldStep(const LogicStepDesc& desc, const std::string& where, LogicStepCompilation& compilation,
                     CompiledLogicStep& out)
{
    const HoldStepDesc& authored = LogicBodyOf<HoldStepDesc>(desc);
    CompiledLogicHold compiled;
    if (CompileVerbCall(authored.Call, VerbKind::Lease, where, compilation.Values, compiled.Call) == nullptr)
        return false;
    if (!authored.Until.empty())
    {
        const std::optional<std::uint16_t> until = compilation.StepNamed(authored.Until, where);
        if (!until)
            return false;
        compiled.Until = *until;
    }
    compiled.First = compilation.AddHold(out, compiled.Until);
    return SetLogicBody(out, std::move(compiled));
}

constexpr std::array<LogicStepMember, 3> kMembers = { {
    { .Name = "arguments", .Form = LogicMemberForm::Fields },
    { .Name = "until", .Form = LogicMemberForm::Step, .Label = "Until",
      .Summary = "Lets go once this step has ended. Left out, it holds until the state ends." },
    { .Name = "failed", .Form = LogicMemberForm::Exit, .Label = "If it fails",
      .Summary = "Where the flow goes when it cannot be held." },
} };
} // namespace

const LogicStepKind kHoldStep{
    .What = { .Name = "hold",
              .Form = LogicMemberForm::Lease,
              .Label = "Hold",
              .Summary = "Keeps something so until the state ends, or a step it names does." },
    .Part = LogicStepPart::Hold,
    .Phrase = "{hold}[ until {until} ends]",
    .Members = kMembers,
    .InCommands = false,
    .Read = ReadHoldStep,
    .Result = nullptr,
    .Compile = CompileHoldStep,
    .Run = nullptr,
};
