#include "LogicStepKindList.h"

#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepReader.h>

#include <array>
#include <format>

namespace
{
// Exit 2i + 1 starts branch i, and exit 2i + 2 is where the flow goes on when that one ends first.
struct FirstOfForm
{
};

constexpr std::array<LogicStepMember, 2> kBranchMembers = { {
    { .Name = "do", .Form = LogicMemberForm::Exit, .Label = "Starts", .Needed = true },
    { .Name = "then", .Form = LogicMemberForm::Exit, .Label = "Then",
      .Summary = "Where the flow goes on when this branch ends first." },
} };

bool ReadFirstOfBranch(const JsonValue& authored, const std::string& where, std::size_t index, LogicStepDesc& out,
                       LogicStepReading& reading)
{
    if (!authored.IsObject() || authored.Find("do") == nullptr)
        return reading.Refuse(where, "a branch is {do, then}");
    return reading.OnlyMembers(authored, LogicMemberNames(kBranchMembers), where)
        && reading.Branch(std::format("first_of.{}.do", index), authored.Find("do"), where, out)
        && reading.Exit(std::format("first_of.{}.then", index), authored.Find("then"), where, out);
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
        ok = ReadFirstOfBranch(branches.AsArray()[i], where, i, out, reading) && ok;
    return ok && SetLogicBody(out, FirstOfForm{});
}

bool CompileFirstOfStep(const LogicStepDesc&, const std::string&, LogicStepCompilation&,
                        CompiledLogicStep& out)
{
    CompiledLogicJoin compiled;
    compiled.Join = LogicJoin::First;
    for (std::uint16_t exit = 1; exit + 1u < out.Exits.size(); exit += 2)
        compiled.Branches.push_back({ .Starts = exit, .Then = static_cast<std::uint16_t>(exit + 1) });
    return SetLogicBody(out, std::move(compiled));
}
} // namespace

const LogicStepKind kFirstOfStep{
    .What = { .Name = "first_of",
              .Form = LogicMemberForm::List,
              .Label = "First of",
              .Summary = "Starts several branches, and goes on once one has ended. The others are cancelled.", .Each = kBranchMembers },
    .Part = LogicStepPart::Join,
    .Phrase = "Do these until one ends",
    .Members = {},
    .InCommands = false,
    .Read = ReadFirstOfStep,
    .Result = nullptr,
    .Compile = CompileFirstOfStep,
    .Run = nullptr,
};
