#include "LogicStepKindList.h"

#include <logic/steps/KeptLogicSteps.h>
#include <logic/steps/LogicStepCompiler.h>
#include <logic/steps/LogicStepReader.h>

#include <array>
#include <format>

namespace
{
// A time is drawn between the two; the same twice when only one is given.
struct WaitStepDesc
{
    AuthoredValueDesc From;
    AuthoredValueDesc To;
};

bool ReadWaitBetween(const JsonValue& between, const std::string& where, WaitStepDesc& out,
                     const AuthoredDescReading& reading)
{
    if (!between.IsArray() || between.AsArray().size() != 2)
        return reading.Refuse(where, "'between' is the shortest and the longest time, in seconds");
    const JsonValue& shortest = between.AsArray()[0];
    const JsonValue& longest = between.AsArray()[1];
    if (shortest.IsNumber() && longest.IsNumber() && shortest.AsNumber() > longest.AsNumber())
        return reading.Refuse(where, "'between' gives the shortest time first");
    return ReadAuthoredValue(shortest, where, out.From, reading)
        && ReadAuthoredValue(longest, where, out.To, reading);
}

bool ReadWaitStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out, LogicStepReading& reading)
{
    static constexpr std::array<std::string_view, 1> kBetween = { "between" };
    WaitStepDesc wait;
    const JsonValue& time = *authored.Find("wait");
    const JsonValue* between = time.IsObject() ? time.Find("between") : nullptr;
    if (between != nullptr)
        return reading.OnlyMembers(time, kBetween, where) && ReadWaitBetween(*between, where, wait, reading)
            && SetLogicBody(out, std::move(wait));
    if (!ReadAuthoredValue(time, where, wait.From, reading))
        return false;
    wait.To = wait.From;
    return SetLogicBody(out, std::move(wait));
}

bool CompileWaitStep(const LogicStepDesc& desc, const std::string& where, LogicStepCompilation& compilation,
                     CompiledLogicStep& out)
{
    const WaitStepDesc& authored = LogicBodyOf<WaitStepDesc>(desc);
    DataFieldSchema seconds = MakeDataField(DataFieldKind::Float, "seconds", "Seconds");
    seconds.Numeric.Minimum = 0.0;
    CompiledLogicWait compiled;
    CompiledWaitTime& time = compiled.Time.emplace();
    return compilation.Values.Value(authored.From, seconds, where, time.From)
        && compilation.Values.Value(authored.To, seconds, where, time.To) && SetLogicBody(out, std::move(compiled));
}
} // namespace

const LogicStepKind kWaitStep{
    .What = { .Name = "wait",
              .Form = LogicMemberForm::Seconds,
              .Label = "Wait",
              .Summary = "Waits some seconds, or a time drawn between two." },
    .Part = LogicStepPart::Wait,
    .Phrase = "Wait {wait}",
    .Members = {},
    .InCommands = false,
    .Read = ReadWaitStep,
    .Result = nullptr,
    .Compile = CompileWaitStep,
    .Run = nullptr,
};
