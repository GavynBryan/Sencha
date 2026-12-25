#include "LogicStepKindList.h"

#include <logic/steps/LogicStepCompiler.h>
#include <logic/steps/LogicStepReader.h>
#include <logic/steps/LogicStepRun.h>

#include <array>
#include <format>

namespace
{
using IfStepDesc = std::vector<AuthoredConditionDesc>;

struct CompiledIfStep
{
    std::vector<std::uint16_t> Conditions;
};

// In the order they are read; the first exit is `next`.
enum IfStepExit : std::uint16_t
{
    Then = 1,
    Else,
    Unknown,
};

bool ReadIfStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out, LogicStepReading& reading)
{
    IfStepDesc conditions;
    const JsonValue& asked = *authored.Find("if");
    out.Shape.NextIsDefault = true;
    const bool read = asked.IsObject()
        ? ReadAuthoredCondition(asked, std::format("{} condition", where), conditions.emplace_back(), reading)
        : ReadAuthoredConditions(authored, "if", std::format("{} condition", where), conditions, reading);
    return reading.Exit("then", authored.Find("then"), where, out)
        && reading.Exit("else", authored.Find("else"), where, out)
        && reading.Exit("unknown", authored.Find("unknown"), where, out) && read
        && SetLogicBody(out, std::move(conditions));
}

bool CompileIfStep(const LogicStepDesc& desc, const std::string& where, LogicStepCompilation& compilation,
                   CompiledLogicStep& out)
{
    // What cannot be told yet is not so, unless it has a way of its own.
    if (desc.Exits[Unknown].To.empty())
        out.Exits[Unknown] = out.Exits[Else];
    return SetLogicBody(out, CompiledIfStep{ compilation.Values.EachCondition(LogicBodyOf<IfStepDesc>(desc),
                                                                              std::format("{} condition", where)) });
}

LogicStepResult RunIfStep(const CompiledLogicStep& step, LogicStepRun& run)
{
    const ConditionAnswer answer =
        run.Evaluator.AnswerAll(run.Table.Conditions, LogicBodyOf<CompiledIfStep>(step).Conditions, run.Read);
    if (answer == ConditionAnswer::NotKnown)
        return { .Exit = Unknown };
    return { .Exit = answer == ConditionAnswer::Yes ? Then : Else };
}

constexpr std::array<LogicStepMember, 3> kMembers = { {
    { .Name = "then", .Form = LogicMemberForm::Exit, .Label = "If so" },
    { .Name = "else", .Form = LogicMemberForm::Exit, .Label = "If not" },
    { .Name = "unknown", .Form = LogicMemberForm::Exit, .Label = "If it cannot be told yet",
      .Summary = "Such as what is inside a volume just after a load. Left out, it goes the way of \"If not\"." },
} };
} // namespace

const LogicStepKind kIfStep{
    .What = { .Name = "if",
              .Form = LogicMemberForm::Conditions,
              .Label = "If",
              .Summary = "Goes one way when its conditions hold and another when they do not." },
    .Part = LogicStepPart::Act,
    .Phrase = "If {if}",
    .Members = kMembers,
    .InCommands = true,
    .Read = ReadIfStep,
    .Result = nullptr,
    .Compile = CompileIfStep,
    .Run = RunIfStep,
};
