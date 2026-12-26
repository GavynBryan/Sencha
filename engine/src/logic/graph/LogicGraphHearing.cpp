#include "LogicGraphHearing.h"

#include "HeardInGraph.h"

#include <world/identity/PersistableRef.h>

#include <vector>

namespace
{
AuthoredValue RecordOf(const AuthoredOccurrence& occurrence)
{
    const std::span<const AuthoredValue> members = occurrence.Payload.Values();
    return AuthoredValue::Record(std::vector<AuthoredValue>(members.begin(), members.end()));
}
} // namespace

ConditionAnswer LogicGraphHearing::HappenedThere(const CompiledHeardEvent& listens, const LogicHeardEvent& heard,
                                                 LogicPlace place)
{
    const auto answer = [](bool there) { return there ? ConditionAnswer::Yes : ConditionAnswer::No; };
    if (listens.Anywhere)
        return answer(heard.Occurrence->At.HeardAnywhere);
    const LogicGraphMemory memory(Run, Host.Entities, place);
    AuthoredValue at;
    const AuthoredReading read = Scratch.Evaluator.ReadToKeep(listens.At, LogicReadContext(Host, memory), at);
    if (read.Value == nullptr)
        return read.Absence == AuthoredAbsence::NotKnown ? ConditionAnswer::NotKnown : ConditionAnswer::No;
    EntityId entity;
    PersistentEntityId identity;
    if (at.TryGetPersistentEntity(identity))
        return answer(identity == heard.SourceIdentity);
    if (!at.TryGetEntity(entity) || !entity.IsValid())
        return ConditionAnswer::No;
    // One a save brought back may have been read before its entity was there.
    return answer(entity == heard.Occurrence->At.Source
                  || (heard.SourceIdentity.IsValid()
                      && PersistableRefOf(Host.Entities, entity).Target == heard.SourceIdentity));
}

bool LogicGraphHearing::Hears(const CompiledHeardEvent& listens, const LogicHeardEvent& heard, LogicPlace place)
{
    const std::optional<ConditionsSettled> judged = Judge(listens, heard, place);
    return judged && judged->Answer == ConditionAnswer::Yes;
}

std::optional<ConditionsSettled> LogicGraphHearing::Judge(const CompiledHeardEvent& listens,
                                                          const LogicHeardEvent& heard, LogicPlace place)
{
    const AuthoredEventAddress& at = heard.Occurrence->At;
    if (listens.Event.Slot != at.Event || listens.Event.Contract != at.Contract
        || HappenedThere(listens, heard, place) != ConditionAnswer::Yes)
        return std::nullopt;
    if (listens.When.empty())
        return ConditionsSettled{};
    const AuthoredValue payload = RecordOf(*heard.Occurrence);
    LogicGraphMemory memory(Run, Host.Entities, place);
    memory.Offer(listens.Payload, payload);
    const std::span<const CompiledAuthoredCondition> table = Run.Graph->Table.Conditions;
    const AuthoredReadContext context = LogicReadContext(Host, memory);
    const std::span<const std::uint16_t> fields = std::span(listens.When).first(listens.Fields);
    if (Scratch.Evaluator.AnswerAll(table, fields, context) != ConditionAnswer::Yes)
        return std::nullopt;
    return Scratch.Evaluator.SettleAll(table, TermsOf(listens), context);
}

ConditionAnswer LogicGraphHearing::IsListenedFor(const LogicHeardEvent& heard)
{
    ConditionAnswer listened = ConditionAnswer::No;
    ForEachEventHeardInGraph(*Run.Graph, [&](const CompiledHeardEvent& listens, std::uint16_t frame) {
        if (listens.Event.Slot != heard.Occurrence->At.Event)
            return;
        for (std::uint16_t i = 0; i < Run.Graph->Table.Frames[frame].Instances && listened != ConditionAnswer::Yes; ++i)
            if (const ConditionAnswer there = HappenedThere(listens, heard, { .Frame = frame, .Instance = i });
                there != ConditionAnswer::No)
                listened = there;
    });
    return listened;
}

PersistableRef LogicGraphHearing::InstigatorOf(const CompiledHeardEvent& listens, const LogicHeardEvent& heard) const
{
    EntityId entity;
    PersistentEntityId identity;
    const AuthoredValue& named = heard.Occurrence->Payload.At(listens.InstigatorMember);
    if (named.TryGetPersistentEntity(identity))
        return { .Entity = {}, .Target = identity };
    return named.TryGetEntity(entity) ? PersistableRefOf(Host.Entities, entity) : PersistableRef{};
}

void LogicGraphHearing::Keep(const CompiledHeardEvent& listens, const LogicHeardEvent& heard, LogicPlace place)
{
    if (listens.Payload == kNoAuthoredInput)
        return;
    AuthoredValue payload = RecordOf(*heard.Occurrence);
    NameEntitiesByIdentity(Host.Entities, payload);
    Run.Values[Run.Graph->Table.PlaceOf(listens.Payload, place.Frame, place.Instance)] = std::move(payload);
}
