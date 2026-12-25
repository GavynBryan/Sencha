#include "LogicStepKindList.h"

#include <logic/steps/LogicStepReader.h>

#include <array>
#include <format>

namespace
{
// Branch i starts at exit 2i + 1, and when it ends first the flow goes on from exit 2i + 2.
struct FirstOfForm
{
};

bool ReadFirstOfBranch(const JsonValue& authored, const std::string& where, std::size_t number, LogicStepDesc& out,
                       LogicStepReading& reading)
{
    static constexpr std::array<std::string_view, 2> kMembers = { "do", "then" };
    if (!authored.IsObject() || authored.Find("do") == nullptr)
        return reading.Refuse(where, "a branch is {do, then}");
    return reading.OnlyMembers(authored, kMembers, where)
        && reading.Branch(std::format("branch {}", number), authored.Find("do"), where, out)
        && reading.Exit(std::format("after branch {}", number), authored.Find("then"), where, out);
}

bool ReadFirstOfStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out, LogicStepReading& reading)
{
    const JsonValue& branches = *authored.Find("first_of");
    if (!branches.IsArray() || branches.AsArray().empty())
        return reading.Refuse(where, "'first_of' lists the branches it starts");
    out.Shape.Join = LogicJoin::First;
    out.Shape.NextIsDefault = true;
    bool ok = true;
    for (std::size_t i = 0; i < branches.AsArray().size(); ++i)
        ok = ReadFirstOfBranch(branches.AsArray()[i], where, i + 1, out, reading) && ok;
    return ok && SetLogicBody(out, FirstOfForm{});
}

bool CompileFirstOfStep(const LogicStepDesc&, const std::string&, LogicStepCompilation&,
                        CompiledLogicStep& out)
{
    return SetLogicBody(out, FirstOfForm{});
}
} // namespace

const LogicStepKind kFirstOfStep{
    .Member = "first_of",
    .Label = "First of",
    .Summary = "Starts several branches, and goes on once one has ended. The others are cancelled.",
    .Part = LogicStepPart::Join,
    .Members = {},
    .InCommands = false,
    .Read = ReadFirstOfStep,
    .Result = nullptr,
    .Compile = CompileFirstOfStep,
    .Run = nullptr,
};
