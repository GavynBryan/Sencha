#include "LogicGraphMemory.h"

#include <ecs/World.h>
#include <world/identity/PersistableRef.h>

#include <algorithm>

AuthoredReading LogicGraphMemory::Find(std::uint16_t input, AuthoredValue&) const
{
    const bool offered = input == OfferedInput;
    if (offered && Offered == nullptr)
        return AuthoredReading::Without(AuthoredAbsence::NotKnown);
    const std::uint32_t at = offered ? 0 : Run.Graph->Table.PlaceOf(input, Place.Frame, Place.Instance);
    if (!offered && std::ranges::binary_search(Run.Untold, at))
        return AuthoredReading::Without(AuthoredAbsence::NotKnown);
    const AuthoredValue& value = offered ? *Offered : Run.Values[at];
    if (value.IsNone())
        return AuthoredReading::Nothing();
    if (EntityId entity; value.TryGetEntity(entity) && !Entities.IsAlive(entity))
        return AuthoredReading::Without(AuthoredAbsence::Gone);
    return { .Value = &value };
}

AuthoredValue* LogicGraphMemory::Writable(std::uint16_t input)
{
    const std::uint32_t at = Run.Graph->Table.PlaceOf(input, Place.Frame, Place.Instance);
    if (Written != nullptr)
        Written->push_back(at);
    return &Run.Values[at];
}

AuthoredReadContext LogicReadContext(const LogicGraphHost& host, const LogicGraphMemory& memory)
{
    return { .Entities = host.Entities, .Queries = host.Queries, .Tags = host.Tags, .Inputs = memory };
}

void NameEntitiesByIdentity(World& world, AuthoredValue& value)
{
    value.ReplaceEntities([&](EntityId entity) {
        const PersistentEntityId identity = MakePersistableRef(world, entity).Target;
        return identity.IsValid() ? AuthoredValue::PersistentEntity(identity) : AuthoredValue::Entity(entity);
    });
}

void ForgetLogicValue(LogicGraphRun& run, const DataFieldSchema& field, std::uint32_t place)
{
    switch (field.Kind)
    {
    case DataFieldKind::Entity: run.Values[place] = AuthoredValue::Entity({}); break;
    case DataFieldKind::Array: run.Values[place] = AuthoredValue::Array({}); break;
    default: run.Values[place] = AuthoredValue{}; break;
    }
}

namespace
{
AuthoredValue ValueOfSlotEntity(const World& world, const PersistableRef& ref)
{
    const PersistentEntityId identity =
        ref.Target.IsValid() ? ref.Target : PersistableRefOf(world, ref.Entity).Target;
    return identity.IsValid() ? AuthoredValue::PersistentEntity(identity) : AuthoredValue::Entity(ref.Entity);
}

// The entities a slot takes: the first of those given, when they are too many for it.
AuthoredValue ValueOfSlot(const World& world, const DataFieldSchema& field, std::span<const PersistableRef> given)
{
    if (field.Kind != DataFieldKind::Array)
        return ValueOfSlotEntity(world, given.front());
    std::vector<AuthoredValue> entities;
    for (const PersistableRef& ref : given.first(std::min<std::size_t>(given.size(), field.MaxElements.value_or(given.size()))))
        entities.push_back(ValueOfSlotEntity(world, ref));
    return AuthoredValue::Array(std::move(entities));
}

std::size_t MostInSlot(const DataFieldSchema& field)
{
    return field.Kind == DataFieldKind::Array ? field.MaxElements.value_or(kEntitySlotMost) : 1;
}
} // namespace

void KeepLogicGraphRecord(const LogicGraphRun& run, const LogicGraphHost& host, LogicGraphRecord record,
                          std::vector<LogicGraphRecord>& records)
{
    record.Tick = host.Tick;
    record.Self = run.Self;
    record.Graph = run.Graph;
    records.push_back(std::move(record));
}

void FillLogicGraphSlots(LogicGraphRun& run, const LogicGraphHost& host, std::vector<LogicGraphRecord>& records)
{
    const std::vector<CompiledLogicSlot>& slots = run.Graph->Parts.front().Slots;
    if (slots.empty())
        return;
    const EntitySlots* given = std::as_const(host.Entities).TryGetIfRegistered<EntitySlots>(run.Self);
    const EntitySlotLists::HandleType list = given != nullptr ? given->List : EntitySlotLists::HandleType{};
    if (run.Slots.IsOf(list))
        return;
    ++run.Changes;
    run.Slots = HeldList<EntitySlotLists>(EntitySlotStoreOf(host.Entities).Lists(), list);
    for (std::size_t i = 0; i < slots.size(); ++i)
    {
        const CompiledLogicSlot& slot = slots[i];
        const std::uint32_t place = run.Graph->Table.Inputs[slot.Input].First;
        const EntitySlot* filled = FindEntitySlot(run.Slots.Read(), slot.Key);
        const std::size_t count = filled != nullptr ? filled->Entities.size() : 0;
        ForgetLogicValue(run, slot.Field, place);
        if (count > 0)
            run.Values[place] = ValueOfSlot(host.Entities, slot.Field, filled->Entities);
        const bool overfull = count > MostInSlot(slot.Field);
        if (overfull || (count == 0 && !slot.Optional))
            KeepLogicGraphRecord(run, host,
                                 { .Did = overfull ? LogicGraphDid::SlotOverfull : LogicGraphDid::SlotEmpty,
                                   .Exit = static_cast<std::uint16_t>(i) },
                                 records);
    }
}
