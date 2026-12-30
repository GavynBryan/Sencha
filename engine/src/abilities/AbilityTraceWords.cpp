#include <abilities/AbilityTraceWords.h>

#include <abilities/AbilityDefinition.h>
#include <abilities/AbilityRegistry.h>
#include <authored/VerbRegistry.h>
#include <authored/WorldVocabulary.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <recording/PlayRecordingWriter.h>
#include <world/identity/PersistableRef.h>

#include <format>

namespace
{
struct EventWords
{
    // PlayRecord::Did.
    std::string_view Name;
    std::string_view Label;
};

EventWords WordsOf(AbilityTraceEvent event)
{
    switch (event)
    {
    case AbilityTraceEvent::Refused: return { "refused", "Refused" };
    case AbilityTraceEvent::Started: return { "started", "Started" };
    case AbilityTraceEvent::Ended: return { "ended", "Ended" };
    case AbilityTraceEvent::Transition: return { "transition", "Transition" };
    case AbilityTraceEvent::Skipped: return { "skipped", "Skipped" };
    case AbilityTraceEvent::Operated: return { "operated", "Ran" };
    case AbilityTraceEvent::Cue: return { "cue", "Cue" };
    case AbilityTraceEvent::BindingAmbiguous: return { "binding_ambiguous", "Ambiguous" };
    case AbilityTraceEvent::Blocked: return { "blocked", "Blocked" };
    case AbilityTraceEvent::AlreadyCommitted: return { "already_committed", "Already paid" };
    case AbilityTraceEvent::GrantRefused: return { "grant_refused", "Grant refused" };
    case AbilityTraceEvent::PressForgotten: return { "press_forgotten", "Press forgotten" };
    }
    return { "event", "Event" };
}

template<typename Element>
std::string_view KeyAt(const std::vector<Element>& elements, std::size_t index)
{
    return index < elements.size() ? std::string_view(elements[index].Key) : std::string_view();
}

// Either alone where the other is empty.
std::string WithColon(std::string_view first, std::string_view second)
{
    return std::format("{}{}{}", first, first.empty() || second.empty() ? "" : ": ", second);
}

std::string_view ElementBehindEnd(const AbilityTraceRecord& record, const AbilityDefinition& definition)
{
    switch (record.EndReason)
    {
    case AbilityEndReason::ContinuationFailed:
    case AbilityEndReason::CancelTriggered:
    case AbilityEndReason::TargetLost: return KeyAt(definition.Conditions, record.Element);
    case AbilityEndReason::CommitFailed:
    case AbilityEndReason::LeaseRefused:
    case AbilityEndReason::InvokeRefused: return KeyAt(definition.Ops, record.Element);
    case AbilityEndReason::StepBudget:
        return record.Phase < definition.Phases.size() ? KeyAt(definition.Phases[record.Phase].Then, record.Element)
                                                       : std::string_view();
    default: return {};
    }
}

std::string CalledBy(const AbilityTraceNames& names, std::string_view key)
{
    return key.empty() || !names.Called ? std::string(key) : names.Called(key);
}

std::string DescribeAnswer(const AbilityTraceRecord& record, const AbilityTraceNames& names)
{
    if (names.Verbs == nullptr || names.Definition == nullptr || record.Element >= names.Definition->Ops.size())
        return std::string(VerbAdmissionName(record.Answer.Status));
    return DescribeVerbAnswer(*names.Verbs, names.Definition->Ops[record.Element].Binding.Verb, record.Answer);
}
} // namespace

std::string_view AbilityTraceEventLabel(AbilityTraceEvent event)
{
    return WordsOf(event).Label;
}

std::string AbilityPhaseLabel(const AbilityTraceNames& names, std::uint8_t phase)
{
    if (phase == kAbilityEndPhase)
        return "its end";
    const std::string_view key = names.Definition != nullptr ? KeyAt(names.Definition->Phases, phase) : std::string_view();
    return key.empty() ? std::format("phase {}", phase) : CalledBy(names, key);
}

std::string_view AbilityTraceElement(const AbilityTraceRecord& record, const AbilityDefinition* definition)
{
    if (definition == nullptr)
        return {};
    switch (record.Event)
    {
    case AbilityTraceEvent::Refused: return KeyAt(definition->Conditions, record.Element);
    case AbilityTraceEvent::Ended: return ElementBehindEnd(record, *definition);
    case AbilityTraceEvent::Transition: return KeyAt(definition->Phases, record.Phase);
    case AbilityTraceEvent::Skipped:
    case AbilityTraceEvent::Operated:
    case AbilityTraceEvent::Cue: return KeyAt(definition->Ops, record.Element);
    default: return {};
    }
}

std::string DescribeAbilityTraceRecord(const AbilityTraceRecord& record, const AbilityTraceNames& names)
{
    const std::string element = CalledBy(names, AbilityTraceElement(record, names.Definition));
    switch (record.Event)
    {
    case AbilityTraceEvent::Refused: return WithColon(AbilityRefusalName(record.Refusal), element);
    case AbilityTraceEvent::Ended: return WithColon(AbilityEndReasonName(record.EndReason), element);
    case AbilityTraceEvent::Transition: return std::format("\xE2\x86\x92 {}", AbilityPhaseLabel(names, record.Phase));
    case AbilityTraceEvent::Operated: return WithColon(element, DescribeAnswer(record, names));
    case AbilityTraceEvent::Skipped: return element;
    case AbilityTraceEvent::Cue:
        return names.Tags != nullptr && record.Cue.IsValid() ? std::string(names.Tags->GetName(record.Cue)) : "cue";
    case AbilityTraceEvent::GrantRefused: return std::string(AbilityRefusalName(record.Refusal));
    default: return {};
    }
}

void WriteAbilityTrace(World& world, PlayRecordingWriter& out)
{
    const AbilityTrace* trace = world.TryGetResource<AbilityTrace>();
    const AbilityRegistry* abilities = world.TryGetResource<AbilityRegistry>();
    if (trace == nullptr || abilities == nullptr)
        return;
    AbilityTraceNames names{ .Tags = world.TryGetResource<GameplayTagRegistry>(), .Verbs = FindVerbRegistry(world) };
    const auto write = [&](const AbilityTraceRecord& record) {
        const std::string_view ability = abilities->GetName(record.Key.Ability);
        names.Definition = abilities->Get(record.Key.Ability);
        const std::uint32_t lane = out.Lane(
            std::format("{} {}:{} {}", kAbilityLane, record.Actor.Index, record.Actor.Generation, ability), [&] {
                return PlayLane{ .Kind = std::string(kAbilityLane), .Entity = EntityNameForLog(world, record.Actor),
                                 .Asset = std::string(ability) };
            });
        out.Add({ .Tick = record.Tick,
                  .Lane = lane,
                  .Did = std::string(WordsOf(record.Event).Name),
                  .At = std::string(AbilityTraceElement(record, names.Definition)),
                  .Says = WithColon(AbilityTraceEventLabel(record.Event), DescribeAbilityTraceRecord(record, names)) });
    };
    out.AddLost(kAbilityLane, trace->Records().ForEachSince(out.SeenOf(std::string(kAbilityLane)), write));
}
