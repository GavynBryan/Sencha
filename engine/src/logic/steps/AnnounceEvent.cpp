#include "AnnounceEvent.h"

#include <authored/AuthoredArgumentMatch.h>
#include <authored/AuthoredEventDispatcher.h>
#include <authored/AuthoredLiteral.h>
#include <logic/steps/LogicStepCompiler.h>
#include <logic/steps/LogicStepRun.h>

#include <algorithm>
#include <format>

namespace
{
struct CompiledAnnounceEvent
{
    AuthoredEventHandle Event;
    CompiledAuthoredValue At;
    // One for each field of its payload.
    std::vector<CompiledAuthoredValue> Payload;
    // The field naming who is responsible, where content leaves that to whoever caused the step.
    std::optional<std::size_t> Instigator;
};

bool CompileMissingField(const DataFieldSchema& field, const std::string& where, AuthoredValueCompiler& values,
                         AuthoredValue& out)
{
    std::vector<std::string> errors;
    const bool ok = CompileAuthoredDefault(field, where, field.Key, out, errors);
    for (const std::string& error : errors)
        values.Report(where, error);
    return ok;
}

bool CompilePayload(const AnnounceEventDesc& desc, const AuthoredEventDefinition& event, const std::string& where,
                    AuthoredValueCompiler& values, CompiledAnnounceEvent& out)
{
    std::vector<std::string_view> names;
    for (const AuthoredArgumentDesc& given : desc.With)
        names.push_back(given.Key);
    std::vector<std::string_view> undeclared;
    const std::vector<AuthoredArgumentSlot> slots = MatchAuthoredArguments(event.Payload, names, undeclared);
    for (const std::string_view name : undeclared)
        values.Report(where, std::format("the event has no field '{}'", name));
    bool ok = undeclared.empty();
    for (std::size_t i = 0; i < slots.size(); ++i)
    {
        const DataFieldSchema& field = *slots[i].Field;
        CompiledAuthoredValue& value = out.Payload.emplace_back();
        if (slots[i].Given)
            ok = values.Value(desc.With[*slots[i].Given].Value, field, std::format("{} '{}'", where, field.Key), value)
                && ok;
        else if (field.Key == event.Instigator)
            out.Instigator = i;
        else
            ok = CompileMissingField(field, where, values, value.Constant) && ok;
    }
    return ok;
}

bool ReadPayload(const CompiledAnnounceEvent& compiled, LogicStepRun& run, AuthoredArguments& out)
{
    out.Resize(compiled.Payload.size());
    for (std::size_t i = 0; i < compiled.Payload.size(); ++i)
    {
        AuthoredValue value;
        if (compiled.Instigator == i)
            value = AuthoredValue::Entity(run.Source.Instigator);
        else if (const CompiledAuthoredValue& authored = compiled.Payload[i];
                 !run.Evaluator.Read(authored, run.Read, value) && authored.Source != AuthoredValueSource::Constant)
            return false;
        out.Set(i, std::move(value));
    }
    return true;
}
} // namespace

bool CompileAnnounceEvent(const LogicStepDesc& desc, const std::string& where, LogicStepCompilation& compilation,
                          CompiledLogicStep& out)
{
    const AnnounceEventDesc& authored = LogicBodyOf<AnnounceEventDesc>(desc);
    const AuthoredEventRegistry* events = compilation.Environment().Events;
    CompiledAnnounceEvent compiled;
    compiled.Event = events != nullptr ? events->Resolve(authored.Event) : AuthoredEventHandle{};
    const AuthoredEventDefinition* event = compiled.Event.IsValid() ? events->Get(compiled.Event.Slot) : nullptr;
    if (event == nullptr)
        return compilation.Values.Report(where, std::format("no event '{}'", authored.Event));
    const AuthoredValueDesc at = authored.At.value_or(NamedValueDesc(AuthoredNameKind::Port, "self"));
    const bool placed =
        compilation.Values.ValueOfKind(at, DataFieldKind::Entity, "an entity", where, compiled.At);
    return CompilePayload(authored, *event, where, compilation.Values, compiled) && placed
        && SetLogicBody(out, std::move(compiled));
}

LogicStepResult RunAnnounceEvent(const CompiledLogicStep& step, LogicStepRun& run)
{
    const CompiledAnnounceEvent& compiled = LogicBodyOf<CompiledAnnounceEvent>(step);
    AuthoredValue at;
    EntityId source;
    AuthoredArguments payload;
    if (run.Events == nullptr)
        return { .What = LogicStepResult::Kind::Failed, .Answer = VerbAdmission::Unavailable };
    if (!run.Evaluator.Read(compiled.At, run.Read, at) || !at.TryGetEntity(source)
        || !ReadPayload(compiled, run, payload))
        return { .What = LogicStepResult::Kind::Failed, .Answer = VerbAdmission::InvalidArguments };
    const AuthoredEventReceipt receipt =
        run.Events->AnnounceAuthored(source, compiled.Event, payload, { .Cause = run.Source.Parent });
    if (receipt.Outcome == AuthoredAnnounceOutcome::Refused)
        return { .What = LogicStepResult::Kind::Failed, .Answer = VerbAdmission::Refused };
    return {};
}
