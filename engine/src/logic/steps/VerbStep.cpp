#include "LogicStepKindList.h"

#include <logic/steps/LogicStepCompiler.h>
#include <logic/steps/LogicStepReader.h>
#include <logic/steps/LogicStepRun.h>
#include <logic/steps/VerbCall.h>

#include <algorithm>
#include <array>
#include <format>

namespace
{
struct CompiledVerbStep
{
    CompiledVerbCall Call;
    // The exit for each refusal reason that has one.
    std::vector<std::pair<std::uint16_t, std::uint16_t>> Reasons;
    // The exit for any failure without its own; the first exit when there is none.
    std::uint16_t AnyReason = 0;
};

constexpr std::array<LogicMemberChoice, 2> kFailurePolicies = { {
    { "continue", "Continue" },
    { "stop", "Stop" },
} };
constexpr LogicStepMember kOnFailure{ .Name = "on_failure",
                                      .Form = LogicMemberForm::Choice,
                                      .Label = "If it fails",
                                      .Summary = "Continue goes on to the next step; Stop ends the flow.",
                                      .Choices = kFailurePolicies };
constexpr std::array<LogicStepMember, 4> kMembers = { {
    { .Name = "arguments", .Form = LogicMemberForm::Fields },
    kOnFailure,
    { .Name = "on_refused", .Form = LogicMemberForm::RefusalExits, .Label = "If refused",
      .Summary = "Where it goes for each reason the verb refuses for, or for any failure." },
    { .Name = "as", .Form = LogicMemberForm::ResultName, .Label = "Name its result",
      .Summary = "What later steps call what it answered." },
} };

bool ReadFailurePolicy(const JsonValue& authored, std::string_view where, bool& stops, const LogicStepReading& reading)
{
    std::size_t chosen = 0;
    const bool read = reading.Choice(authored, kOnFailure, where, chosen);
    // A misspelled "stop" still stops.
    stops = !read || chosen == 1;
    return read;
}

constexpr std::string_view kRefusalExits = "on_refused.";

bool ReadRefusals(const JsonValue* refusals, std::string_view where, LogicStepDesc& out, LogicStepReading& reading)
{
    if (refusals == nullptr)
        return true;
    if (!refusals->IsObject())
        return reading.Refuse(where, "'on_refused' says what to do for each reason, or for \"*\"");
    bool ok = true;
    for (const auto& [reason, exit] : refusals->AsObject())
        ok = reading.Exit(std::string(kRefusalExits) + reason, &exit, where, out) && ok;
    return ok;
}

bool ReadVerbStep(const JsonValue& authored, const std::string& where, LogicStepDesc& out, LogicStepReading& reading)
{
    VerbCallDesc call;
    return ReadFailurePolicy(authored, where, out.StopsOnFailure, reading)
        && reading.OptionalName(authored, "as", "the verb's result", where, out.As)
        && ReadVerbCall(authored, "verb", where, call, reading)
        && ReadRefusals(authored.Find("on_refused"), where, out, reading) && SetLogicBody(out, std::move(call));
}

std::optional<DataFieldSchema> VerbStepResult(const LogicStepDesc& desc, const LogicStepEnvironment& environment)
{
    const VerbRegistry* verbs = environment.Values.Bindings.Verbs;
    if (desc.As.empty() || verbs == nullptr)
        return std::nullopt;
    const VerbDefinition* verb = verbs->Get(verbs->Find(LogicBodyOf<VerbCallDesc>(desc).Verb));
    return verb != nullptr ? verb->Result : std::nullopt;
}

bool CompileRefusals(const LogicStepDesc& desc, const VerbDefinition& verb, const std::string& where,
                     AuthoredValueCompiler& values, CompiledVerbStep& out)
{
    bool ok = true;
    for (std::uint16_t exit = 1; exit < desc.Exits.size(); ++exit)
    {
        const std::string_view reason = std::string_view(desc.Exits[exit].Name).substr(kRefusalExits.size());
        const auto declared = std::ranges::find(verb.Refusals, reason, &VerbRefusalReason::Name);
        if (reason == kLogicAnyReason)
            out.AnyReason = exit;
        else if (declared != verb.Refusals.end())
            out.Reasons.emplace_back(declared->Code, exit);
        else
            ok = values.Report(where, std::format("'{}' is not a reason it refuses for", reason));
    }
    return ok;
}

bool CompileVerbStep(const LogicStepDesc& desc, const std::string& where, LogicStepCompilation& compilation,
                     CompiledLogicStep& out)
{
    CompiledVerbStep compiled;
    const VerbDefinition* verb = CompileVerbCall(LogicBodyOf<VerbCallDesc>(desc), VerbKind::Instant, where,
                                                 compilation.Values, compiled.Call);
    if (verb == nullptr)
        return false;
    if (!desc.As.empty() && !verb->Result)
        return compilation.Values.Report(where, std::format("'{}' declares no result to name", verb->Name));
    return CompileRefusals(desc, *verb, where, compilation.Values, compiled) && SetLogicBody(out, std::move(compiled));
}

std::uint16_t ExitFor(const CompiledVerbStep& compiled, const VerbAnswer& answer)
{
    if (answer.Status == VerbAdmission::Refused)
        for (const auto& [code, exit] : compiled.Reasons)
            if (code == answer.Detail)
                return exit;
    return compiled.AnyReason;
}

LogicStepResult RunVerbStep(const CompiledLogicStep& step, LogicStepRun& run)
{
    const CompiledVerbStep& compiled = LogicBodyOf<CompiledVerbStep>(step);
    AuthoredValue* answered = step.Result != kNoAuthoredInput ? run.Memory.Writable(step.Result) : nullptr;
    const VerbAnswer answer = run.Evaluator.Invoke(run.Verbs, compiled.Call.Binding, compiled.Call.Inputs, run.Read,
                                                   run.Source, answered);
    if (answer.Accepted())
        return {};
    return { .What = LogicStepResult::Kind::Failed,
             .Exit = ExitFor(compiled, answer),
             .Answer = answer,
             .Verb = compiled.Call.Binding.Verb };
}
} // namespace

const LogicStepKind kVerbStep{
    .What = { .Name = "verb",
              .Form = LogicMemberForm::Verb,
              .Label = "Do",
              .Summary = "Runs a verb. It may go another way for each reason the verb refuses." },
    .Part = LogicStepPart::Act,
    .Phrase = "{verb}[, and call it {as}]",
    .Members = kMembers,
    .InCommands = true,
    .Read = ReadVerbStep,
    .Result = VerbStepResult,
    .Compile = CompileVerbStep,
    .Run = RunVerbStep,
};
