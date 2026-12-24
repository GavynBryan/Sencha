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
constexpr std::string_view kAnyReason = "*";

struct CompiledVerbStep
{
    CompiledVerbCall Call;
    // The exit for each refusal reason that has one.
    std::vector<std::pair<std::uint16_t, std::uint16_t>> Reasons;
    // The exit for any failure without its own; the first exit when there is none.
    std::uint16_t AnyReason = 0;
};

bool ReadFailurePolicy(const JsonValue& authored, std::string_view where, bool& stops,
                       const AuthoredDescReading& reading)
{
    const std::string policy =
        authored.Find("on_failure") != nullptr ? AuthoredTextMember(authored, "on_failure") : "continue";
    if (policy != "continue" && policy != "stop")
        return reading.Refuse(where, "'on_failure' is \"continue\" or \"stop\"");
    stops = policy == "stop";
    return true;
}

bool ReadRefusals(const JsonValue* refusals, std::string_view where, LogicStepDesc& out, LogicStepReading& reading)
{
    if (refusals == nullptr)
        return true;
    if (!refusals->IsObject())
        return reading.Refuse(where, "'on_refused' says what to do for each reason, or for \"*\"");
    bool ok = true;
    for (const auto& [reason, exit] : refusals->AsObject())
        ok = reading.Exit(reason, &exit, where, out) && ok;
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
        const std::string& reason = desc.Exits[exit].Name;
        const auto declared = std::ranges::find(verb.Refusals, reason, &VerbRefusalReason::Name);
        if (reason == kAnyReason)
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

constexpr std::array<std::string_view, 4> kMembers = { "arguments", "on_failure", "on_refused", "as" };
} // namespace

const LogicStepKind kVerbStep{
    .Member = "verb",
    .Label = "Do",
    .Summary = "Runs a verb. It may go another way for each reason the verb refuses.",
    .Part = LogicStepPart::Act,
    .Members = kMembers,
    .InCommands = true,
    .Read = ReadVerbStep,
    .Result = VerbStepResult,
    .Compile = CompileVerbStep,
    .Run = RunVerbStep,
};
