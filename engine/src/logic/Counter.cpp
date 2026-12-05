#include <logic/Counter.h>

#include <ecs/World.h>
#include <gameplay_tags/GameplayTagWire.h>
#include <world/held/HeldRecordIndex.h>

HeldRecordKey CounterKey(GameplayTagId name)
{
    return HeldRecordKey{ .Kind = ResolveComponentTypeId<Counter>(), .Name = name.Value };
}

void ComponentTraits<Counter>::OnAdd(Counter& counter, World& world, EntityId record)
{
    if (HeldRecordIndex* index = world.TryGetResource<HeldRecordIndex>())
        index->Key(record, CounterKey(counter.Name));
}

void ComponentTraits<Counter>::OnRemove(const Counter& counter, World& world, EntityId record)
{
    if (HeldRecordIndex* index = world.TryGetResource<HeldRecordIndex>())
        index->Unkey(record, CounterKey(counter.Name));
}

void ReplicationCodec<Counter>::ToWire(const ReplicationWireContext& context, const Counter& counter,
                                       CounterWire& wire)
{
    wire = CounterWire{ .Name = WireTag(context, counter.Name), .Value = counter.Value };
}

void ReplicationCodec<Counter>::FromWire(const ReplicationWireContext& context, const CounterWire& wire,
                                         Counter& counter)
{
    counter = Counter{ .Name = LocalTag(context, wire.Name), .Value = wire.Value };
}
