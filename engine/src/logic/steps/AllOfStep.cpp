#include "LogicStepKindList.h"

#include <logic/steps/LogicStepReader.h>

#include <format>

namespace
{
struct AllOfForm
{
};

bool ReadAllOfStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out, LogicStepReading& reading)
{
    const JsonValue& branches = *authored.Find("all_of");
    if (!branches.IsArray() || branches.AsArray().empty())
        return reading.Refuse(where, "'all_of' lists the steps it starts");
    out.Shape.Join = LogicJoin::All;
    bool ok = true;
    for (std::size_t i = 0; i < branches.AsArray().size(); ++i)
        ok = reading.Branch(std::format("branch {}", i + 1), &branches.AsArray()[i], where, out) && ok;
    return ok && SetLogicBody(out, AllOfForm{});
}

bool CompileAllOfStep(const LogicStepDesc&, const std::string&, LogicStepCompilation&,
                      CompiledLogicStep& out)
{
    return SetLogicBody(out, AllOfForm{});
}
} // namespace

const LogicStepKind kAllOfStep{
    .Member = "all_of",
    .Label = "All of",
    .Summary = "Starts several branches, and goes on once every one has ended.",
    .Part = LogicStepPart::Join,
    .Members = {},
    .InCommands = false,
    .Read = ReadAllOfStep,
    .Result = nullptr,
    .Compile = CompileAllOfStep,
    .Run = nullptr,
};
