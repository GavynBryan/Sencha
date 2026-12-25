#include <authored/SavedOccurrence.h>

#include <authored/AuthoredEvaluator.h>
#include <authored/AuthoredEventRegistry.h>
#include <authored/SavedAuthoredValue.h>
#include <authored/WorldVocabulary.h>
#include <world/identity/PersistableRef.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr std::string_view kEvent = "event";
constexpr std::string_view kAt = "at";
constexpr std::string_view kAnywhere = "anywhere";
constexpr std::string_view kPayload = "payload";

AuthoredArguments ReadPayload(const JsonValue* saved, const DataFieldSchema& declared, const World& world)
{
    AuthoredArguments payload(declared.Children.size());
    for (std::size_t i = 0; saved != nullptr && i < declared.Children.size(); ++i)
        if (const JsonValue* member = saved->Find(declared.Children[i].Key))
            payload.Set(i, ValueFromSavedForm(*member, world).value_or(AuthoredValue{}));
    return payload;
}

bool TakesPayload(const DataFieldSchema& declared, const AuthoredArguments& payload, const World& world)
{
    std::vector<AuthoredValue> here;
    for (const AuthoredValue& value : payload.Values())
        here.push_back(WithEntitiesHere(value, world));
    return AuthoredValuesSatisfyFields(here, declared.Children);
}
} // namespace

JsonValue SavedFormOfOccurrence(const AuthoredOccurrence& occurrence, PersistentEntityId source, const World& world)
{
    JsonValue::Object saved;
    const AuthoredEventRegistry* events = FindAuthoredEventRegistry(world);
    const AuthoredEventDefinition* event = events != nullptr ? events->Get(occurrence.At.Event) : nullptr;
    if (event == nullptr)
        return saved;
    saved.emplace_back(std::string(kEvent), event->Name);
    if (source.IsValid())
        saved.emplace_back(std::string(kAt), PersistentEntityIdToString(source));
    if (!occurrence.At.HeardAnywhere)
        saved.emplace_back(std::string(kAnywhere), false);
    JsonValue::Object payload;
    const std::vector<DataFieldSchema>& fields = event->Payload.Children;
    for (std::size_t i = 0; i < fields.size(); ++i)
        if (const AuthoredValue& value = occurrence.Payload.At(i); !value.IsNone())
            payload.emplace_back(fields[i].Key, SavedFormOfValue(value, world));
    saved.emplace_back(std::string(kPayload), std::move(payload));
    return saved;
}

RecalledOccurrence OccurrenceFromSavedForm(const JsonValue& saved, AuthoredOccurrencePool& pool, const World& world)
{
    RecalledOccurrence recalled;
    const AuthoredEventRegistry* events = FindAuthoredEventRegistry(world);
    const JsonValue* name = saved.Find(kEvent);
    if (events == nullptr || name == nullptr || !name->IsString())
        return recalled;
    const AuthoredEventId event = events->Find(name->AsString());
    const AuthoredEventDefinition* declared = events->Get(event);
    if (declared == nullptr)
        return recalled;
    AuthoredArguments payload = ReadPayload(saved.Find(kPayload), declared->Payload, world);
    if (!TakesPayload(declared->Payload, payload, world))
        return recalled;
    if (const JsonValue* at = saved.Find(kAt); at != nullptr && at->IsString())
        recalled.Source = PersistentEntityIdFromString(at->AsString()).value_or(PersistentEntityId{});
    const JsonValue* anywhere = saved.Find(kAnywhere);
    recalled.Occurrence = pool.Claim();
    pool.Writable(recalled.Occurrence) = {
        .At = { .Event = event,
                .Contract = events->Revision(event),
                .Source = FindEntity(world, recalled.Source).Entity,
                .HeardAnywhere = anywhere == nullptr || !anywhere->IsBool() || anywhere->AsBool() },
        .Sequence = {},
        .Root = {},
        .Cause = {},
        .HappenedAt = {},
        .Payload = std::move(payload),
    };
    return recalled;
}
