#include "LogicStepKindList.h"

#include <logic/steps/LogicStepCompiler.h>
#include <logic/steps/LogicStepReader.h>

#include <format>

namespace
{
using WaitUntilStepDesc = std::vector<AuthoredConditionDesc>;

struct CompiledWaitUntilStep
{
    std::vector<std::uint16_t> Conditions;
};

bool ReadWaitUntilStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out,
                       LogicStepReading& reading)
{
    WaitUntilStepDesc conditions;
    if (!ReadAuthoredConditions(authored, "wait_until", std::format("{} condition", where), conditions, reading))
        return false;
    if (conditions.empty())
        return reading.Refuse(where, "'wait_until' lists what must be true");
    return SetLogicBody(out, std::move(conditions));
}

bool CompileWaitUntilStep(const LogicStepDesc& desc, const std::string& where, LogicStepCompilation& compilation,
                          CompiledLogicStep& out)
{
    return SetLogicBody(out, CompiledWaitUntilStep{ compilation.Values.EachCondition(
                                 LogicBodyOf<WaitUntilStepDesc>(desc), std::format("{} condition", where)) });
}
} // namespace

const LogicStepKind kWaitUntilStep{
    .Member = "wait_until",
    .Label = "Wait until",
    .Summary = "Waits until its conditions hold.",
    .Part = LogicStepPart::Wait,
    .Members = {},
    .InCommands = false,
    .Read = ReadWaitUntilStep,
    .Result = nullptr,
    .Compile = CompileWaitUntilStep,
    .Run = nullptr,
};
