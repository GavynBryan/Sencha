#include "LogicStepKindList.h"

#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepReader.h>

#include <array>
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
    CompiledLogicJoin compiled;
    for (std::size_t exit = 1; exit < out.Exits.size(); ++exit)
        compiled.Branches.push_back({ .Head = out.Exits[exit], .Then = out.Exits.front() });
    return SetLogicBody(out, std::move(compiled));
}
constexpr std::array<LogicStepMember, 1> kBranch = { { { .Form = LogicMemberForm::Exit, .Label = "Branch" } } };
} // namespace

const LogicStepKind kAllOfStep{
    .What = { .Name = "all_of",
              .Form = LogicMemberForm::List,
              .Label = "All of",
              .Summary = "Starts several branches, and goes on once every one has ended.", .Each = kBranch },
    .Part = LogicStepPart::Join,
    .Phrase = "Do all of these",
    .Members = {},
    .InCommands = false,
    .Read = ReadAllOfStep,
    .Result = nullptr,
    .Compile = CompileAllOfStep,
    .Run = nullptr,
};
